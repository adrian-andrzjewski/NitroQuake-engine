#!/usr/bin/env python3
"""Build a source listing bundle for the exact Glide archive members in a link.

The linked COFF objects remain the audited inputs. This helper only generates
compiler listings from the adjacent C sources after matching each linked
member to a same-hash object in the caller-provided Glide source/build tree.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import subprocess
from pathlib import Path
from typing import Any


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


def load_json(path: Path) -> dict[str, Any]:
    value = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(value, dict):
        raise ValueError(f"Expected a JSON object in {path}")
    return value


def include_paths(source_root: Path) -> list[Path]:
    paths = [
        source_root / "glide2x/sst1/glide/src",
        source_root / "glide2x/sst1/incsrc",
        source_root / "glide2x/sst1/init",
        source_root / "glide2x/sst1/init/initvg",
        source_root / "swlibs/fxmisc",
        source_root / "swlibs/newpci/pcilib",
        source_root / "swlibs/fxmemmap",
    ]
    missing = [str(path) for path in paths if not path.is_dir()]
    if missing:
        raise ValueError("Glide source tree is missing required include directories: " + ", ".join(missing))
    return paths


def compiler_flags(source_root: Path) -> list[str]:
    return [
        "-Wall",
        *[f"-I{path}" for path in include_paths(source_root)],
        "-D__DOS__",
        "-D__DOS32__",
        "-DINIT_DOS",
        "-DGLIDE_HARDWARE",
        "-DGLIDE_DEFAULT_GAMMA=1.3f",
        "-DGLIDE_LIB=1",
        "-DSST1",
        "-DGLIDE_USE_C_TRISETUP",
        "-O2",
        "-march=i486",
    ]


def source_objects(source_root: Path) -> dict[str, list[Path]]:
    result: dict[str, list[Path]] = {}
    for path in source_root.rglob("*.o"):
        result.setdefault(path.name.lower(), []).append(path)
    return result


def prepare_glide_bundle(
    source_root: Path,
    runtime_directory: Path,
    runtime_inputs: list[dict[str, Any]],
    compiler: Path,
    output: Path,
) -> dict[str, Any]:
    source_root = source_root.resolve()
    runtime_directory = runtime_directory.resolve()
    compiler = compiler.resolve()
    output.mkdir(parents=True, exist_ok=False)
    (output / "listings").mkdir()
    (output / "primary").mkdir()
    object_index = source_objects(source_root)
    flags = compiler_flags(source_root)
    env = None
    files: list[dict[str, Any]] = []
    entries: list[dict[str, Any]] = []
    code_only: list[dict[str, Any]] = []
    seen: set[str] = set()

    for provider in runtime_inputs:
        object_name = str(provider.get("object", ""))
        if not object_name.lower().startswith("libglide2x-"):
            continue
        if object_name.lower() in seen:
            raise ValueError(f"Duplicate linked Glide object: {object_name}")
        seen.add(object_name.lower())
        member = Path(str(provider.get("member", ""))).name
        if not member:
            raise ValueError(f"Glide provider lacks an archive member name: {object_name}")
        expected_hash = str(provider.get("sha256", "")).upper()
        candidates = object_index.get(member.lower(), [])
        if member.lower() == "cpuid.o":
            # The linker adds COFF archive/string metadata that changes the
            # full object hash. Its source correspondence is checked on the
            # exact no-relocation .text hash by the guarded CPUID verifier.
            matches = candidates
        else:
            matches = [path for path in candidates if sha256(path) == expected_hash]
        if len(matches) != 1:
            raise ValueError(
                f"Expected one same-hash source-tree object for {object_name} ({member}); found {len(matches)}"
            )
        native_object = matches[0]
        if sha256(runtime_directory / object_name) != expected_hash:
            raise ValueError(f"Retained linked Glide object hash changed: {object_name}")
        if member.lower() == "cpuid.o":
            source = native_object.with_name("cpudtect.asm")
            if not source.is_file():
                raise ValueError(f"The guarded CPUID object lacks its NASM source: {source}")
            code_only.append({
                "object": object_name,
                "objectSha256": expected_hash,
                "source": str(source.resolve()),
                "sourceSha256": sha256(source),
                "reason": "handwritten NASM code; qualified by the guarded CPUID proof",
            })
            continue

        c_source = native_object.with_suffix(".c")
        if not c_source.is_file():
            raise ValueError(f"No adjacent C source for linked Glide object {object_name}: {native_object}")
        assembly_rel = f"listings/{object_name}.s"
        source_rel = f"primary/{object_name}.c"
        assembly = output / assembly_rel
        primary = output / source_rel
        shutil.copy2(c_source, primary)
        process = subprocess.run(
            [str(compiler), *flags, "-S", str(c_source), "-o", str(assembly)],
            capture_output=True,
            text=True,
            env=env,
            check=False,
        )
        if process.returncode:
            raise ValueError(f"Compiler listing failed for {object_name}:\n{process.stderr}")
        for rel, path in ((assembly_rel, assembly), (source_rel, primary)):
            files.append({"path": rel, "bytes": path.stat().st_size, "sha256": sha256(path)})
        entries.append({
            "object": object_name,
            "objectSha256": expected_hash,
            "assembly": assembly_rel,
            "assemblySha256": sha256(assembly),
            "handwrittenAssembly": False,
            "primarySource": source_rel,
            "primarySourceSha256": sha256(primary),
            "cSource": source_rel,
            "reproduction": {
                "compiler": str(compiler),
                "compilerSha256": sha256(compiler),
                "flags": flags,
                "kind": "C source compiler listing",
                "archive": provider.get("archive"),
                "member": member,
                "sourceObject": str(native_object.resolve()),
                "sourceObjectSha256": sha256(native_object),
            },
        })

    expected_glide_inputs = {str(item["object"]).lower() for item in runtime_inputs
                             if str(item.get("object", "")).lower().startswith("libglide2x-")}
    if seen != expected_glide_inputs:
        raise ValueError("Not every linked Glide archive object was matched to its source tree entry")
    if not entries:
        raise ValueError("The linked Glide archive supplied no C objects for source listing proof")
    license_path = source_root / "LICENSE"
    if not license_path.is_file():
        raise ValueError(f"Glide source license is missing: {license_path}")
    license_copy = output / "LICENSE"
    shutil.copy2(license_path, license_copy)
    files.append({"path": "LICENSE", "bytes": license_copy.stat().st_size, "sha256": sha256(license_copy)})
    manifest = {
        "schemaVersion": 1,
        "purpose": "Per-build source listings for hash-matched public Glide archive members.",
        "sourceRoot": str(source_root),
        "license": "See the supplied GlideRoot LICENSE.",
        "compiler": str(compiler),
        "compilerSha256": sha256(compiler),
        "compilerFlags": flags,
        "files": files,
        "entries": entries,
        "unprovedCodeOnlyObjects": code_only,
    }
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest


def merge_bundles(base_bundle: Path, glide_bundle: Path, output: Path) -> Path:
    base_bundle = base_bundle.resolve()
    glide_bundle = glide_bundle.resolve()
    output.mkdir(parents=True, exist_ok=False)
    shutil.copytree(base_bundle, output, dirs_exist_ok=True)
    base_manifest = load_json(output / "manifest.json")
    glide_manifest = load_json(glide_bundle / "manifest.json")
    prefix = "glide-source/"
    for item in glide_manifest["files"]:
        source = glide_bundle / item["path"]
        target_rel = prefix + item["path"]
        target = output / target_rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
        base_manifest["files"].append({**item, "path": target_rel})
    for entry in glide_manifest["entries"]:
        base_manifest["entries"].append({
            **entry,
            "assembly": prefix + entry["assembly"],
            "primarySource": prefix + entry["primarySource"],
            "cSource": prefix + entry["cSource"],
        })
    base_manifest["glideSourceRoot"] = glide_manifest["sourceRoot"]
    base_manifest["glideCompilerSha256"] = glide_manifest["compilerSha256"]
    base_manifest["glideCompilerFlags"] = glide_manifest["compilerFlags"]
    base_manifest["unprovedGlideCodeOnlyObjects"] = glide_manifest["unprovedCodeOnlyObjects"]
    (output / "manifest.json").write_text(json.dumps(base_manifest, indent=2) + "\n", encoding="utf-8")
    return output


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-bundle", type=Path, required=True)
    parser.add_argument("--source-root", type=Path, required=True)
    parser.add_argument("--runtime-directory", type=Path, required=True)
    parser.add_argument("--runtime-inputs", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    providers = json.loads(args.runtime_inputs.read_text(encoding="utf-8-sig"))
    if not isinstance(providers, list):
        raise ValueError("Runtime input index must contain an array")
    root = args.output.resolve()
    glide = root / "glide"
    combined = root / "combined"
    prepare_glide_bundle(args.source_root, args.runtime_directory, providers, args.compiler, glide)
    merge_bundles(args.base_bundle, glide, combined)
    print(f"Glide source bundle PASS: {len(load_json(glide / 'manifest.json')['entries'])} C objects; {combined}")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, KeyError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(f"Glide source bundle FAIL: {error}")
