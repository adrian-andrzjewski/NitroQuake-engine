"""Validate exact release source/build metadata without publishing Git history.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import re


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unique(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "Duplicate source metadata key: " + key)
        result[key] = value
    return result


def inventory(root):
    root = root.resolve()
    require(not (root / ".git").exists(), "Archive metadata cannot override a Git checkout")
    metadata = json.loads((root / "SOURCE-BUILD.json").read_text(encoding="utf-8-sig"),
                          object_pairs_hook=unique)
    require(isinstance(metadata, dict), "Expected source metadata object")
    require(metadata["schemaVersion"] == 1, "Unsupported source archive metadata")
    revision = metadata["engineCommit"]
    require(re.fullmatch(r"[0-9a-f]{40}", revision), "Invalid source revision")
    files = metadata["files"]
    require(isinstance(files, dict) and files and "tools/build-number.ps1" in files,
            "Missing source file inventory")
    current_sources = {p.relative_to(root).as_posix() for p in (root / "src").rglob("*") if p.is_file()}
    require(current_sources == {p for p in files if p.startswith("src/")}, "Source file inventory changed")
    for name, expected in files.items():
        path = PurePosixPath(name)
        require(not path.is_absolute() and "\\" not in name and ":" not in name and
                all(p not in ("", ".", "..") for p in name.split("/")), "Unsafe source path")
        target = root.joinpath(*path.parts)
        require(target.resolve().is_relative_to(root) and target.is_file() and not target.is_symlink(),
                "Missing/non-regular source input: " + name)
        require(hashlib.sha256(target.read_bytes()).hexdigest() == expected,
                "Source differs from release snapshot: " + name)
    result = metadata["optimizationAttempts"]
    require(isinstance(result, dict), "Expected optimization inventory object")
    require(result["gitRevision"] == revision and result["status"] == "complete" and result["complete"] is True,
            "Incomplete release optimization inventory")
    attempts = result["attempts"]
    require(isinstance(attempts, list) and all(isinstance(a, dict) and isinstance(a.get("id"), str) and
            a.get("outcome") in ("accepted", "rejected") for a in attempts),
            "Invalid optimization attempts")
    require(len({a["id"] for a in attempts}) == len(attempts), "Duplicate optimization attempt")
    require(result["buildNumber"] == len(attempts) and
            result["accepted"] == sum(a["outcome"] == "accepted" for a in attempts) and
            result["rejected"] == sum(a["outcome"] == "rejected" for a in attempts),
            "Optimization count mismatch")
    canonical = json.dumps(dict(attempts=attempts, sources=result["sources"]), sort_keys=True,
                           ensure_ascii=True, separators=(",", ":")).encode()
    require(hashlib.sha256(canonical).hexdigest() == result["inventorySha256"],
            "Optimization inventory hash mismatch")
    return dict(result, provenance="exact-release-source-archive")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--repo-root", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    try:
        result = inventory(args.repo_root)
        output = json.dumps(result)
        if args.output:
            args.output.write_text(output + "\n", encoding="utf-8")
        print(output)
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, "Source archive validation failed: " + str(error) + "\n")


if __name__ == "__main__":
    main()
