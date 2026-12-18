#!/usr/bin/env python3
"""Verify the narrowly guarded CPUID exception in a source-bound DOS Glide link.

The ordinary ISA audit remains the authority for instruction classification.
This checker only accepts a diagnostic i586 audit as i486-safe when its two
above-i486 instructions are the exact, hash-pinned Glide CPUID probe, while all
other code/data ranges and final linked bytes have been source-bound and checked.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import re
import struct
import subprocess
import sys
from collections import Counter, defaultdict
from pathlib import Path
from typing import Any, Iterable


class ProofError(ValueError):
    pass


CPUID_OBJECT = "libglide2x-cpuid.obj"
CPUID_OFFSETS = (0x14, 0x33)
CPUID_BYTES = bytes.fromhex("0f a2")
GUARD_PREFIX = bytes.fromhex(
    "60 9c 58 89 c1 35 00 00 20 00 50 9d 9c 58 31 c8 74 3c 31 c0 0f a2"
)
NOT_PENTIUM = bytes.fromhex("61 b8 04 00 00 00 c3")
REFERENCE_CPUID_SOURCE_SHA256 = "BF019FE6AFEC761B09E56E916842F53AEB58A778524117749D88442699BBD4C7"
REFERENCE_CPUID_TEXT_SHA256 = "7C11722422DFF6B424B904F0162B70D8D2A120F21879DEA4525EAA7F4F44AC51"


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest().upper()


def file_sha256(path: Path) -> str:
    return sha256(path.read_bytes())


def require(condition: bool, message: str) -> None:
    if not condition:
        raise ProofError(message)


def coff_sections(path: Path) -> dict[str, dict[str, Any]]:
    """Read COFF sections and relocation counts for the DJGPP GO32 image format."""
    data = path.read_bytes()
    require(len(data) >= 20, f"Truncated COFF header: {path}")
    section_count = struct.unpack_from("<H", data, 2)[0]
    symbol_table = struct.unpack_from("<I", data, 8)[0]
    symbol_count = struct.unpack_from("<I", data, 12)[0]
    optional_size = struct.unpack_from("<H", data, 16)[0]
    section_table = 20 + optional_size
    string_table = b""
    string_table_start = symbol_table + symbol_count * 18
    if symbol_table and string_table_start + 4 <= len(data):
        string_table_size = struct.unpack_from("<I", data, string_table_start)[0]
        if string_table_size >= 4 and string_table_start + string_table_size <= len(data):
            string_table = data[string_table_start : string_table_start + string_table_size]
    result: dict[str, dict[str, Any]] = {}
    for index in range(section_count):
        header = section_table + 40 * index
        require(header + 40 <= len(data), f"Truncated COFF section table: {path}")
        raw_name = data[header : header + 8].split(bytes([0]), 1)[0]
        long_name = re.fullmatch(rb"/(\d+)", raw_name)
        if long_name and string_table:
            name_offset = int(long_name.group(1))
            require(4 <= name_offset < len(string_table), f"Invalid COFF long section name in {path}")
            name_end = string_table.find(b"\0", name_offset)
            require(name_end >= 0, f"Unterminated COFF long section name in {path}")
            raw_name = string_table[name_offset:name_end]
        name = raw_name.decode("ascii", "replace")
        virtual_address = struct.unpack_from("<I", data, header + 12)[0]
        raw_size, raw_pointer = struct.unpack_from("<II", data, header + 16)
        reloc_pointer = struct.unpack_from("<I", data, header + 24)[0]
        reloc_count = struct.unpack_from("<H", data, header + 32)[0]
        if raw_size and raw_pointer:
            require(raw_pointer + raw_size <= len(data), f"Truncated {name} bytes in {path}")
            content = data[raw_pointer : raw_pointer + raw_size]
        else:
            # COFF .bss sections have a virtual size but no file-backed bytes.
            content = b""
        result[name] = {
            "vma": virtual_address,
            "size": raw_size,
            "bytes": content,
            "relocationPointer": reloc_pointer,
            "relocationCount": reloc_count,
        }
    return result


def load_json(path: Path) -> dict[str, Any]:
    value = json.loads(path.read_text(encoding="utf-8-sig"))
    require(isinstance(value, dict), f"Expected JSON object at {path}")
    return value


def read_jsonl(path: Path) -> list[dict[str, Any]]:
    rows: list[dict[str, Any]] = []
    with path.open("r", encoding="utf-8") as handle:
        for line_number, line in enumerate(handle, 1):
            if not line.strip():
                continue
            try:
                row = json.loads(line)
            except json.JSONDecodeError as error:
                raise ProofError(f"Invalid JSONL row {line_number} in {path}: {error}") from error
            require(isinstance(row, dict), f"Expected object on JSONL row {line_number} in {path}")
            rows.append(row)
    return rows


def load_code_data_proofs(index_path: Path) -> tuple[dict[str, dict[str, Any]], dict[str, Any]]:
    index = load_json(index_path)
    require(index.get("pass") is True and not index.get("failures"), "Source proof index is not complete")
    proofs: dict[str, dict[str, Any]] = {}
    for proof_path_text in index.get("proofs", []):
        proof_path = Path(proof_path_text)
        proof = load_json(proof_path)
        object_name = Path(proof["object"]).name.lower()
        require(object_name not in proofs, f"Duplicate source proof for {object_name}")
        require(proof.get("allocatedBytesAndRelocationsMatch") is True, f"Unverified bytes/relocations: {object_name}")
        require(proof.get("functionEntriesAndDirectTargetsAreCode") is True, f"Unverified code entries: {object_name}")
        proofs[object_name] = proof
    return proofs, index


def verify_code_data_index(index_path: Path) -> str:
    verifier = Path(__file__).with_name("coff-code-data.py")
    run = subprocess.run(
        [sys.executable, str(verifier), "--verify-proof-index", str(index_path)],
        check=False,
        capture_output=True,
        text=True,
    )
    require(run.returncode == 0, "Code/data proof verification failed: " + (run.stdout + run.stderr).strip())
    return (run.stdout + run.stderr).strip()


def parse_text_map(map_path: Path, member_name: str) -> tuple[int, int, int, int]:
    output_text: tuple[int, int] | None = None
    contribution: tuple[int, int] | None = None
    for line in map_path.read_text(encoding="utf-8", errors="replace").splitlines():
        if not re.match(r"^\s*\.text\s+0x[0-9a-fA-F]+\s+0x[0-9a-fA-F]+", line):
            continue
        tokens = line.split()
        address, size = int(tokens[1], 16), int(tokens[2], 16)
        if member_name.lower() in line.lower():
            require(contribution is None, f"Duplicate {member_name} .text contribution in map")
            contribution = (address, size)
        elif len(tokens) == 3 and output_text is None:
            output_text = (address, size)
    require(output_text is not None, "Could not find the output .text range in linker map")
    require(contribution is not None, f"Could not find {member_name} .text contribution in linker map")
    return output_text[0], output_text[1], contribution[0], contribution[1]


def archive_object_name(origin: str) -> str:
    match = re.fullmatch(r"(?P<archive>.+\.a)\((?P<member>[^)]+)\)", origin.strip(), re.IGNORECASE)
    if match:
        archive = Path(match.group("archive").replace("\\", "/")).stem
        member = Path(match.group("member").replace("\\", "/")).stem
        return f"{archive}-{member}.obj".lower()
    return Path(origin.strip().replace("\\", "/")).name.lower()


def parse_output_text_map(map_path: Path) -> tuple[tuple[int, int], list[dict[str, Any]], list[dict[str, int]]]:
    output_text: tuple[int, int] | None = None
    current_output: str | None = None
    contributions: list[dict[str, Any]] = []
    fills: list[dict[str, int]] = []
    started = False
    pending_section: str | None = None
    output_header = re.compile(r"^(?P<section>\.\S+)\s+0x(?P<address>[0-9a-fA-F]+)\s+0x(?P<size>[0-9a-fA-F]+)\s*$")
    input_line = re.compile(r"^\s+\.(?P<section>\S+)\s+0x(?P<address>[0-9a-fA-F]+)\s+0x(?P<size>[0-9a-fA-F]+)\s+(?P<input>.+?)\s*$")
    input_section = re.compile(r"^\s+\.(?P<section>\S+)\s*$")
    wrapped_input = re.compile(r"^\s+0x(?P<address>[0-9a-fA-F]+)\s+0x(?P<size>[0-9a-fA-F]+)\s+(?P<input>.+?)\s*$")
    fill_line = re.compile(r"^\s+\*fill\*\s+0x(?P<address>[0-9a-fA-F]+)\s+0x(?P<size>[0-9a-fA-F]+)\s*$")
    for line in map_path.read_text(encoding="utf-8", errors="replace").splitlines():
        if line.strip() == "Linker script and memory map":
            started = True
            continue
        if not started:
            continue
        match = output_header.match(line)
        if match:
            current_output = match.group("section")
            pending_section = None
            if current_output == ".text":
                require(output_text is None, "Linker map contains more than one output .text section")
                output_text = (int(match.group("address"), 16), int(match.group("size"), 16))
            continue
        if current_output != ".text":
            continue
        match = fill_line.match(line)
        if match:
            fills.append({"address": int(match.group("address"), 16), "size": int(match.group("size"), 16)})
            pending_section = None
            continue
        match = input_line.match(line)
        if match:
            contributions.append({
                "section": "." + match.group("section"),
                "address": int(match.group("address"), 16),
                "size": int(match.group("size"), 16),
                "origin": match.group("input").strip(),
                "object": archive_object_name(match.group("input")),
            })
            pending_section = None
            continue
        match = input_section.match(line)
        if match:
            pending_section = "." + match.group("section")
            continue
        if pending_section:
            match = wrapped_input.match(line)
            if match:
                contributions.append({
                    "section": pending_section,
                    "address": int(match.group("address"), 16),
                    "size": int(match.group("size"), 16),
                    "origin": match.group("input").strip(),
                    "object": archive_object_name(match.group("input")),
                })
                pending_section = None
                continue
            if line.strip():
                pending_section = None
    require(output_text is not None and contributions, "Linker map has no output .text or input contributions")
    return output_text, [entry for entry in contributions if entry["size"] > 0], [fill for fill in fills if fill["size"] > 0]


def opcode_key_length(byte_values: list[str]) -> int:
    prefixes = {"66", "67", "2e", "36", "3e", "26", "64", "65", "f0", "f2", "f3"}
    prefix_count = 0
    while prefix_count < len(byte_values) and byte_values[prefix_count].lower() in prefixes:
        prefix_count += 1
    require(prefix_count < len(byte_values), "Instruction has prefixes but no opcode")
    opcode = byte_values[prefix_count].lower()
    count = prefix_count + 1
    if opcode == "0f":
        require(count < len(byte_values), "Incomplete 0F opcode")
        second = byte_values[count].lower()
        count += 1
        if second in {"01", "ba"}:
            count += 1
        elif second == "0f":
            count += 2
        elif second in {"38", "3a"}:
            count += 1
    elif opcode in {"f6", "f7", "d8", "d9", "da", "db", "dc", "dd", "de", "df"}:
        count += 1
    require(count <= len(byte_values), "Instruction lacks all ISA-defining opcode bytes")
    return count


def verify_linked_text_bytes(
    linker_map: Path, linked_coff: Path, input_root: Path,
    records: list[dict[str, Any]], proofs: dict[str, dict[str, Any]],
) -> dict[str, Any]:
    output_text, contributions, fills = parse_output_text_map(linker_map)
    image = coff_sections(linked_coff).get(".text")
    require(image is not None, "Linked COFF image has no .text section")
    text_address, text_size = output_text
    require((image["vma"], image["size"]) == (text_address, text_size), "Linked COFF .text does not match linker map")
    image_bytes = image["bytes"]
    end_address = text_address + text_size
    instruction_rows = records_by_object_address(records)
    spans: list[tuple[int, int, str]] = []
    seen_sections: set[tuple[str, str]] = set()
    verified_sites = 0
    verified_code_ranges = 0
    total_input_bytes = 0
    for contribution in contributions:
        mapped_name = contribution["object"]
        section_name = contribution["section"]
        start_address = contribution["address"]
        size = contribution["size"]
        require(text_address <= start_address and start_address + size <= end_address, f"Mapped contribution outside .text: {mapped_name}:{section_name}")
        object_path = input_root / mapped_name
        if not object_path.is_file():
            # Some DJGPP linker maps name a standalone runtime object (for
            # example crt0.o), while the ISA pipeline retains it under a
            # canonical archive-style name (libc-crt1.obj). Resolve only by
            # exact bytes from the map's original path, then require one
            # unique retained-object hash match.
            origin_path = Path(contribution["origin"].replace("/", "\\"))
            require(origin_path.is_file(), f"Map object is absent from retained set and original path: {mapped_name}")
            origin_hash = file_sha256(origin_path)
            matches = [path for path in input_root.glob("*.obj") if file_sha256(path) == origin_hash]
            require(len(matches) == 1, f"Map object does not resolve to exactly one retained object by SHA-256: {mapped_name}")
            object_path = matches[0]
        name = object_path.name.lower()
        key = (name, section_name)
        require(key not in seen_sections, f"Split or duplicate linked input section is unsupported: {key}")
        seen_sections.add(key)
        section = coff_sections(object_path).get(section_name)
        require(section is not None, f"Object {name} has no mapped section {section_name}")
        object_bytes = section["bytes"]
        require(len(object_bytes) == size, f"Linker changed section size for {name}:{section_name}")
        spans.append((start_address, start_address + size, name + ":" + section_name))
        total_input_bytes += size
        rows = instruction_rows.get(key, {})
        for record in rows.values():
            address = int(record["address"])
            raw = verify_instruction_bytes(record, object_bytes)
            require(address + len(raw) <= size, f"Input instruction is outside mapped section: {name}+0x{address:x}")
            linked_offset = start_address - text_address + address
            key_length = opcode_key_length(record["bytes"])
            original_opcode = bytes(int(value, 16) for value in record["bytes"][:key_length])
            linked_opcode = image_bytes[linked_offset : linked_offset + key_length]
            require(linked_opcode == original_opcode, f"Linked opcode mismatch at {name}:{section_name}+0x{address:x}")
            verified_sites += 1
        proof = proofs.get(name)
        if proof:
            for range_record in proof["ranges"]:
                if range_record["section"] != section_name or range_record["kind"] != "code":
                    continue
                verified_code_ranges += 1
        else:
            require(all(record.get("rangeLabel") == "complete-code-section" for record in rows.values()), f"Unproved object was not disassembled as a complete code section: {name}")
    fill_bytes = 0
    for fill in fills:
        start_address, size = fill["address"], fill["size"]
        require(text_address <= start_address and start_address + size <= end_address, "Linker fill falls outside output .text")
        require(size % 2 == 0, "Linker fill length is not a whole number of 66 90 pairs")
        offset = start_address - text_address
        content = image_bytes[offset : offset + size]
        require(content == bytes.fromhex("66 90") * (size // 2), f"Linker fill at 0x{start_address:x} differs from 486-safe 66 90 policy")
        spans.append((start_address, start_address + size, "linker-fill"))
        fill_bytes += size
    spans.sort(key=lambda item: (item[0], item[1]))
    cursor = text_address
    for start, stop, label in spans:
        require(start == cursor, f"Executable .text coverage gap/overlap at 0x{cursor:x} before {label} (next 0x{start:x})")
        require(stop > start, f"Empty .text coverage span: {label}")
        cursor = stop
    require(cursor == end_address, f"Executable .text tail is uncovered at 0x{cursor:x}")
    require(verified_sites == len(records), f"Mapped linked instruction count mismatch: verified {verified_sites}, expected {len(records)}")
    return {
        "continuousTextCoverage": True,
        "textAddress": hex(text_address),
        "textBytes": text_size,
        "inputSectionBytes": total_input_bytes,
        "fillBytes": fill_bytes,
        "linkedInstructionSitesVerified": verified_sites,
        "sourceProvedCodeRanges": verified_code_ranges,
        "opcodeMismatches": 0,
    }


def verify_guard_manifest(manifest_path: Path) -> dict[str, Any]:
    manifest = load_json(manifest_path)
    build = manifest["build"]
    source = manifest["source"]
    contribution = build["mapContribution"]

    def checked_file(path_text: str, expected_hash: str, label: str) -> Path:
        path = Path(path_text)
        require(path.is_file(), f"Missing {label}: {path}")
        require(file_sha256(path) == expected_hash.upper(), f"{label} hash mismatch: {path}")
        return path

    executable = checked_file(build["executable"], build["executableSha256"], "executable")
    linked_coff = checked_file(build["linkedCoff"], build["linkedCoffSha256"], "linked COFF image")
    linker_map = checked_file(build["linkerMap"], build["linkerMapSha256"], "linker map")
    linked_object = checked_file(contribution["linkedObject"], contribution["linkedObjectSha256"], "linked CPUID object")
    source_file = checked_file(source["path"], source["sha256"], "Glide source")
    source_object = checked_file(source["sourceObject"], source["sourceObjectSha256"], "source-tree CPUID object")
    rebuilt_object_path = source.get("reassembly", {}).get("rebuiltObject")
    require(source_file.is_file() and source_object.is_file() and executable.is_file(), "Missing guard source evidence")
    require(file_sha256(source_file) == REFERENCE_CPUID_SOURCE_SHA256,
            "Glide CPUID source does not match the reviewed source revision")
    input_sections = coff_sections(linked_object)
    source_sections = coff_sections(source_object)
    image_sections = coff_sections(linked_coff)
    require(".text" in input_sections and ".text" in source_sections and ".text" in image_sections,
            "Missing CPUID or linked .text section")
    object_text = input_sections[".text"]["bytes"]
    source_text = source_sections[".text"]["bytes"]
    require(input_sections[".text"]["relocationCount"] == 0, "CPUID object .text contains relocations")
    require(source_sections[".text"]["relocationCount"] == 0, "Source-tree CPUID .text contains relocations")
    require(sha256(source_text) == REFERENCE_CPUID_TEXT_SHA256,
            "Source-tree CPUID .text differs from the hash-pinned NASM reproduction")
    require(source_text == object_text, "Source-tree object .text differs from linked CPUID object")
    reassembly = source["reassembly"]
    if rebuilt_object_path:
        rebuilt_object = checked_file(rebuilt_object_path, file_sha256(Path(rebuilt_object_path)), "reassembled CPUID object")
        rebuilt_sections = coff_sections(rebuilt_object)
        require(rebuilt_sections[".text"]["relocationCount"] == 0, "Reassembled CPUID .text contains relocations")
        require(rebuilt_sections[".text"]["bytes"] == object_text, "NASM reproduction differs from linked CPUID object .text")
    else:
        require(reassembly.get("referenceTextSha256", "").upper() == REFERENCE_CPUID_TEXT_SHA256,
                "Missing hash-pinned NASM reproduction reference")
        require(reassembly.get("sourceTextExactlyReproduced") is True,
                "NASM reproduction of the pinned CPUID source is not established")
    require(sha256(object_text) == contribution["objectTextSha256"].upper(), "CPUID object .text hash mismatch")
    require(len(object_text) == int(contribution["linkedTextSize"], 16), "CPUID object .text size mismatch")

    output_text_address, output_text_size, member_address, member_size = parse_text_map(linker_map, "libglide2x.a(cpuid.o)")
    require(output_text_address == int(contribution["executableTextAddress"], 16), "Link-map output .text address mismatch")
    require(output_text_size == int(contribution["executableTextSize"], 16), "Link-map output .text size mismatch")
    require(member_address == int(contribution["linkedTextAddress"], 16), "Link-map CPUID contribution address mismatch")
    require(member_size == len(object_text), "Link-map CPUID contribution size mismatch")
    image_text = image_sections[".text"]
    require(image_text["vma"] == output_text_address and image_text["size"] == output_text_size, "Linked COFF .text differs from map")
    offset = member_address - image_text["vma"]
    linked_slice = image_text["bytes"][offset : offset + member_size]
    require(len(linked_slice) == member_size and linked_slice == object_text, "Linked executable CPUID bytes differ from object")
    require(sha256(linked_slice) == contribution["linkedTextSliceSha256"].upper(), "Linked CPUID slice hash mismatch")

    target = validate_guard_text(object_text)
    manifest_offsets = tuple(int(site, 0) if isinstance(site, str) else int(site) for site in manifest["guard"]["cpuidOffsets"])
    require(manifest_offsets == CPUID_OFFSETS, "Guard manifest CPUID offsets changed")
    for site in CPUID_OFFSETS:
        require(object_text[site : site + 2] == CPUID_BYTES, f"CPUID bytes changed at .text+0x{site:x}")
    return {
        "executableSha256": file_sha256(executable),
        "linkerMapSha256": file_sha256(linker_map),
        "linkedCoffSha256": file_sha256(linked_coff),
        "cpuidObjectSha256": file_sha256(linked_object),
        "sourceObjectSha256": file_sha256(source_object),
        "cpuidObjectTextSha256": sha256(object_text),
        "linkedCpuidTextOffset": offset,
        "linkedCpuidAbsoluteAddress": member_address,
        "cpuidOffsets": list(CPUID_OFFSETS),
        "guardBranchTarget": target,
        "linkedBytesMatch": True,
    }


def create_guard_manifest(
    executable: Path, linker_map: Path, linked_coff: Path, input_root: Path,
    glide_source_root: Path, output: Path,
) -> dict[str, Any]:
    """Bind a live link to the reviewed, hash-pinned Glide CPUID source/text."""
    executable = executable.resolve()
    linker_map = linker_map.resolve()
    linked_coff = linked_coff.resolve()
    input_root = input_root.resolve()
    glide_source_root = glide_source_root.resolve()
    source_file = glide_source_root / "glide2x/sst1/glide/src/cpudtect.asm"
    source_object = source_file.with_name("cpuid.o")
    linked_object = input_root / CPUID_OBJECT
    for path, label in ((executable, "executable"), (linker_map, "link map"),
                        (linked_coff, "linked COFF"), (source_file, "CPUID NASM source"),
                        (source_object, "source-tree CPUID object"), (linked_object, "linked CPUID object")):
        require(path.is_file(), f"Missing {label}: {path}")
    require(file_sha256(source_file) == REFERENCE_CPUID_SOURCE_SHA256,
            "Glide CPUID source does not match the reviewed source revision")
    source_sections = coff_sections(source_object)
    linked_sections = coff_sections(linked_object)
    image_sections = coff_sections(linked_coff)
    require(".text" in source_sections and ".text" in linked_sections and ".text" in image_sections,
            "Missing CPUID or linked .text section")
    source_text = source_sections[".text"]["bytes"]
    object_text = linked_sections[".text"]["bytes"]
    require(source_sections[".text"]["relocationCount"] == 0, "Source-tree CPUID .text contains relocations")
    require(linked_sections[".text"]["relocationCount"] == 0, "Linked CPUID .text contains relocations")
    require(sha256(source_text) == REFERENCE_CPUID_TEXT_SHA256,
            "Source-tree CPUID .text differs from the hash-pinned NASM reproduction")
    require(source_text == object_text, "Linked CPUID bytes differ from the source-tree object")
    validate_guard_text(object_text)

    text_address, text_size, member_address, member_size = parse_text_map(linker_map, "libglide2x.a(cpuid.o)")
    image_text = image_sections[".text"]
    require(image_text["vma"] == text_address and image_text["size"] == text_size,
            "Linked COFF .text differs from the link map")
    require(member_size == len(object_text), "Link-map CPUID contribution size differs from source bytes")
    offset = member_address - image_text["vma"]
    linked_slice = image_text["bytes"][offset:offset + member_size]
    require(linked_slice == object_text, "Final linked CPUID bytes differ from the exact source object")

    manifest = {
        "schema": 1,
        "claim": "The exact hash-pinned Glide CPUID probe executes CPUID only after its EFLAGS.ID test succeeds.",
        "build": {
            "executable": str(executable),
            "executableSha256": file_sha256(executable),
            "linkedCoff": str(linked_coff),
            "linkedCoffSha256": file_sha256(linked_coff),
            "linkerMap": str(linker_map),
            "linkerMapSha256": file_sha256(linker_map),
            "mapContribution": {
                "archiveMember": "libglide2x.a(cpuid.o)",
                "linkedObject": str(linked_object),
                "linkedObjectSha256": file_sha256(linked_object),
                "linkedTextAddress": hex(member_address),
                "linkedTextSize": hex(member_size),
                "executableTextAddress": hex(text_address),
                "executableTextSize": hex(text_size),
                "executableTextOffset": hex(offset),
                "objectTextSha256": sha256(object_text),
                "linkedTextSliceSha256": sha256(linked_slice),
                "allBytesMatch": True,
                "objectTextRelocations": 0,
            },
        },
        "source": {
            "path": str(source_file),
            "sha256": file_sha256(source_file),
            "sourceObject": str(source_object),
            "sourceObjectSha256": file_sha256(source_object),
            "reassembly": {
                "assembler": "NASM 2.16.01 reviewed reference",
                "flagsFromMakefileDJ": "-O2 -fcoff -D__DJGPP__ --prefix _ -D__DOS__ -D__DOS32__ -DINIT_DOS -DGLIDE_HARDWARE -DGLIDE_DEFAULT_GAMMA=1.3f -DGLIDE_LIB=1 -DSST1",
                "referenceTextSha256": REFERENCE_CPUID_TEXT_SHA256,
                "sourceTextExactlyReproduced": True,
            },
        },
        "guard": {
            "function": "__cpu_detect_asm",
            "functionOffset": "0x0",
            "idFlagMask": "0x00200000",
            "testSequenceOffset": "0x00",
            "testSequenceBytesThroughFirstCPUID": GUARD_PREFIX.hex(" "),
            "conditionalBranchOffset": "0x10",
            "conditionalBranchBytes": "74 3c",
            "branchCondition": "JZ after XOR of new EFLAGS and saved EFLAGS",
            "branchTargetOffset": "0x4e",
            "notPentiumBytes": NOT_PENTIUM.hex(" "),
            "notPentiumBehavior": "popad; return CPU type 4; ret",
            "cpuidOffsets": [hex(value) for value in CPUID_OFFSETS],
        },
    }
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return manifest


def validate_guard_text(object_text: bytes) -> int:
    require(object_text[: len(GUARD_PREFIX)] == GUARD_PREFIX, "EFLAGS.ID probe bytes changed")
    branch_offset = 0x10
    displacement = struct.unpack_from("<b", object_text, branch_offset + 1)[0]
    target = branch_offset + 2 + displacement
    require(object_text[branch_offset : branch_offset + 2] == bytes.fromhex("74 3c"), "EFLAGS.ID branch opcode changed")
    require(target == 0x4E, "EFLAGS.ID branch no longer targets NotPentium")
    require(object_text[target : target + len(NOT_PENTIUM)] == NOT_PENTIUM, "NotPentium block no longer returns CPU type 4")
    for site in CPUID_OFFSETS:
        require(object_text[site : site + 2] == CPUID_BYTES, f"CPUID bytes changed at .text+0x{site:x}")
    return target


def records_by_object_address(records: Iterable[dict[str, Any]]) -> dict[tuple[str, str], dict[int, dict[str, Any]]]:
    result: dict[tuple[str, str], dict[int, dict[str, Any]]] = defaultdict(dict)
    for record in records:
        key = (record["object"].lower(), record["section"])
        address = int(record["address"])
        require(address not in result[key], f"Duplicate instruction address {key} +0x{address:x}")
        result[key][address] = record
    return result


def verify_instruction_bytes(record: dict[str, Any], text_bytes: bytes) -> bytes:
    raw = bytes(int(value, 16) for value in record["bytes"])
    address = int(record["address"])
    require(text_bytes[address : address + len(raw)] == raw, f"Decoded bytes mismatch at {record['object']}+0x{address:x}")
    return raw


def validate_unknown_data_site(
    record: dict[str, Any], proof: dict[str, Any], text_bytes: bytes,
    sourcebound_rows: dict[int, dict[str, Any]],
) -> dict[str, Any] | None:
    start = int(record["address"])
    raw = verify_instruction_bytes(record, text_bytes)
    spans = [
        span for span in proof["ranges"]
        if span["section"] == record["section"] and span["kind"] == "data"
        and int(span["start"]) <= start < int(span["end"])
    ]
    require(len(spans) == 1, f"Raw unknown decode does not start in exactly one proved data range: {record['object']}+0x{start:x}")
    span = spans[0]
    span_start, span_end = int(span["start"]), int(span["end"])
    require(sha256(text_bytes[span_start:span_end]) == span["sha256"].upper(), f"Data-range bytes changed: {record['object']}+0x{span_start:x}")
    if start + len(raw) <= span_end:
        return None
    boundary = sourcebound_rows.get(span_end)
    require(boundary is not None and boundary.get("rangeLabel") == "proved-compiler-code", f"Code after data range is not re-audited at {record['object']}+0x{span_end:x}")
    verify_instruction_bytes(boundary, text_bytes)
    return {"object": record["object"], "decodeStart": start, "dataEnd": span_end, "decodedEnd": start + len(raw), "resumeCodeBytes": start + len(raw) - span_end}


def validate_cpuid_sites(records: list[dict[str, Any]]) -> list[dict[str, Any]]:
    cpuid = [record for record in records if record.get("isa") == "i586"]
    expected = {(CPUID_OBJECT, ".text", CPUID_OFFSETS[0]), (CPUID_OBJECT, ".text", CPUID_OFFSETS[1])}
    actual = {(record["object"], record["section"], int(record["address"])) for record in cpuid}
    require(actual == expected and len(cpuid) == 2, "Above-i486 code is not exactly the two guarded Glide CPUID instructions")
    for record in cpuid:
        require(bytes(int(value, 16) for value in record["bytes"]) == CPUID_BYTES and record.get("decoded", "").strip().lower() == "cpuid", "Unexpected instruction at guarded CPUID site")
    return cpuid


def verify_raw_unknown_data_starts(
    raw_report: dict[str, Any], raw_records: list[dict[str, Any]], proofs: dict[str, dict[str, Any]],
    sourcebound_records: list[dict[str, Any]],
) -> dict[str, Any]:
    unknown = [record for record in raw_records if record.get("isa") == "unknown"]
    require(len(unknown) == int(raw_report["unclassifiedCount"]), "Raw unknown count disagrees with instruction details")
    require(len(unknown) == 95, f"Expected the inspected 95 raw Glide data decodes, found {len(unknown)}")
    sourcebound = records_by_object_address(sourcebound_records)
    object_texts: dict[str, bytes] = {}
    counts: Counter[str] = Counter()
    crossings: list[dict[str, Any]] = []
    for record in unknown:
        name = record["object"].lower()
        require(name in proofs, f"Unknown decode is outside source-backed proof: {record['object']}")
        proof = proofs[name]
        object_path = Path(record["path"])
        require(file_sha256(object_path) == proof["objectSha256"].upper(), f"Object hash differs from data proof: {record['object']}")
        sections = coff_sections(object_path)
        require(record["section"] in sections, f"Missing section for {record['object']}")
        text_bytes = sections[record["section"]]["bytes"]
        object_texts[name] = text_bytes
        crossing = validate_unknown_data_site(record, proof, text_bytes, sourcebound.get((name, record["section"]), {}))
        if crossing:
            crossings.append(crossing)
        counts[record["object"]] += 1
    return {
        "rawUnknownCount": len(unknown),
        "provedDataStarts": sum(counts.values()),
        "objects": len(counts),
        "crossingDecodes": crossings,
        "perObject": dict(sorted(counts.items())),
    }


def verify_sourcebound_object_audit(
    report: dict[str, Any], records: list[dict[str, Any]], proofs: dict[str, dict[str, Any]], input_root: Path,
) -> dict[str, Any]:
    require(report.get("result") == "PASS", "Source-bound diagnostic object audit did not pass")
    require(report.get("maxIsa") == "i586", "Diagnostic object audit must preserve i586 classification for guarded CPUID")
    require(report.get("unclassifiedCount") == 0 and report.get("isaTotals", {}).get("unknown") == 0, "Source-bound audit still has unknown code")
    require(report.get("isaTotals", {}).get("p6") == 0, "P6 instructions are not permitted")
    require(report.get("exemptedCount") == 0 and not report.get("exemptions") and not report.get("rangeExemptions"), "ISA exemptions are not permitted")
    require(report.get("instructionCount") == len(records), "Instruction details count differs from object audit")
    object_paths = sorted(input_root.glob("*.obj"))
    require(type(report.get("objectCount")) is int and
            report["objectCount"] == len(object_paths),
            "Linked input object count differs from the source-bound audit")
    totals = Counter(record["isa"] for record in records)
    reported_totals = report.get("isaTotals", {})
    require(set(totals).issubset(reported_totals), "Instruction details contain an ISA category absent from object audit")
    require(all(totals.get(name, 0) == count for name, count in reported_totals.items()), "Instruction details ISA totals differ from object audit")
    grouped = records_by_object_address(records)
    covered_code_bytes = 0
    source_proof_objects = set(proofs)
    for name, proof in proofs.items():
        object_path = input_root / Path(proof["object"]).name
        require(object_path.is_file(), f"Missing linked input object for source proof: {object_path}")
        require(file_sha256(object_path) == proof["objectSha256"].upper(), f"Linked input object hash differs from source proof: {object_path.name}")
        sections = coff_sections(object_path)
        for span in proof["ranges"]:
            section = span["section"]
            require(section in sections, f"Missing {section} section for {object_path.name}")
            payload = sections[section]["bytes"]
            start, end = int(span["start"]), int(span["end"])
            require(sha256(payload[start:end]) == span["sha256"].upper(), f"Source proof range hash changed: {object_path.name}+0x{start:x}")
            rows = grouped.get((name, section), {})
            if span["kind"] == "data":
                require(not any(start <= offset < end for offset in rows), f"Source-bound audit decoded a proved data byte: {object_path.name}+0x{start:x}")
                continue
            cursor = start
            while cursor < end:
                instruction = rows.get(cursor)
                require(instruction is not None, f"Code range has an unaudited gap: {object_path.name}+0x{cursor:x}")
                require(instruction.get("rangeLabel") == "proved-compiler-code", f"Code range is not compiler-proof-bound: {object_path.name}+0x{cursor:x}")
                raw = verify_instruction_bytes(instruction, payload)
                require(cursor + len(raw) <= end, f"Instruction crosses a source code boundary: {object_path.name}+0x{cursor:x}")
                cursor += len(raw)
            covered_code_bytes += end - start
    # Unproved external sections are still fully decoded as code; fail closed on
    # any undecoded byte, unknown instruction, or additional above-i486 opcode.
    for object_path in object_paths:
        name = object_path.name.lower()
        if name in source_proof_objects:
            continue
        sections = coff_sections(object_path)
        text = sections.get(".text")
        if not text or not text["size"]:
            continue
        rows = grouped.get((name, ".text"), {})
        cursor = 0
        while cursor < text["size"]:
            instruction = rows.get(cursor)
            require(instruction is not None, f"Unproved external .text has an unaudited gap: {name}+0x{cursor:x}")
            require(instruction.get("rangeLabel") == "complete-code-section", f"Unproved external section was not completely decoded: {name}+0x{cursor:x}")
            raw = verify_instruction_bytes(instruction, text["bytes"])
            cursor += len(raw)
    cpuid = validate_cpuid_sites(records)
    return {"objectCount": len(object_paths), "sourceProofObjects": len(proofs), "codeRanges": sum(1 for proof in proofs.values() for span in proof["ranges"] if span["kind"] == "code"), "coveredCodeBytes": covered_code_bytes, "instructionCount": len(records), "isaTotals": dict(totals), "guardedCpuidSites": [hex(offset) for offset in CPUID_OFFSETS]}


def verify_entry_relocations(
    objdump: Path, input_root: Path, expected_object_count: int,
) -> dict[str, Any]:
    objects = sorted(input_root.glob("*.obj"))
    require(type(expected_object_count) is int and expected_object_count > 0,
            "Source-bound audit has no valid linked object count")
    require(len(objects) == expected_object_count,
            f"Expected {expected_object_count} linked object inputs, found {len(objects)}")
    references: list[tuple[str, int, str]] = []
    current_object = ""
    for start in range(0, len(objects), 32):
        result = subprocess.run([str(objdump), "-r", *map(str, objects[start : start + 32])], capture_output=True, text=True, check=False)
        require(result.returncode == 0, "objdump relocation scan failed: " + result.stderr.strip())
        for line in result.stdout.splitlines():
            header = re.match(r"^(?P<path>.+):\s+file format coff-go32\s*$", line)
            if header:
                current_object = Path(header.group("path").replace("\\", "/")).name
            match = re.match(r"^\s*(?P<offset>[0-9a-fA-F]+)\s+(?P<type>\S+)\s+__cpu_detect_asm\s*$", line)
            if match:
                references.append((current_object, int(match.group("offset"), 16), match.group("type")))
    require(references == [("libglide2x-gpci.obj", 0x2C3, "DISP32")], f"CPUID function has unexpected entry references: {references}")
    return {"objectsScanned": len(objects), "references": [{"object": name, "offset": hex(offset), "type": kind, "entryAddend": 0} for name, offset, kind in references]}


def verify_full_linked_report(
    path: Path, guard: dict[str, Any], sourcebound_report_path: Path,
    sourcebound_instructions_path: Path, proof_index_path: Path,
) -> dict[str, Any]:
    report = load_json(path)
    require(report.get("pass") is True and report.get("sourceBoundCodeData") is True, "Full linked audit did not pass with source-bound code/data")
    require(report.get("cpuTarget") == "i586", "Full linked diagnostic must keep CPUID classified as i586")
    require(report.get("executableSha256", "").upper() == guard["executableSha256"], "Linked report executable does not match guard proof")
    require(report.get("linkerMapSha256", "").upper() == guard["linkerMapSha256"], "Linked report map does not match guard proof")
    audit = report.get("instructionAudit", {})
    require(Path(audit.get("inputObjectAudit", "")).resolve() == sourcebound_report_path.resolve(), "Linked report used a different object audit")
    require(Path(audit.get("inputInstructionDetailsJsonl", "")).resolve() == sourcebound_instructions_path.resolve(), "Linked report used different instruction details")
    require(Path(report.get("objectCodeDataProofJson", "")).resolve() == proof_index_path.resolve(), "Linked report used a different proof index")
    require(audit.get("linkedOpcodeMismatches") == 0 and audit.get("fullExecutableDisassemblyCompleted") is True, "Final linked opcode comparison is incomplete or mismatched")
    require(int(audit.get("linkedInstructionsVerified", 0)) > 0, "Final linked executable contains no verified instruction sites")
    require(not audit.get("inputExempted"), "Linked audit contains instruction exemptions")
    return {"path": str(path), "linkedInstructionsVerified": audit["linkedInstructionsVerified"], "opcodeMismatches": 0, "fullExecutableDisassemblyCompleted": True}


def run(args: argparse.Namespace) -> dict[str, Any]:
    raw_report = load_json(args.raw_report)
    raw_records = read_jsonl(args.raw_instructions)
    sourcebound_report = load_json(args.sourcebound_report)
    sourcebound_records = read_jsonl(args.sourcebound_instructions)
    proofs, source_index = load_code_data_proofs(args.proof_index)
    proof_verification = verify_code_data_index(args.proof_index)
    raw_data = verify_raw_unknown_data_starts(raw_report, raw_records, proofs, sourcebound_records)
    sourcebound_input_root = args.sourcebound_instructions.parent / sourcebound_report["objectDirectories"][0]
    require(sourcebound_input_root.is_dir(), f"Could not locate retained linked input objects: {sourcebound_input_root}")
    sourcebound = verify_sourcebound_object_audit(sourcebound_report, sourcebound_records, proofs, sourcebound_input_root)
    guard = verify_guard_manifest(args.guard_proof)
    relocations = verify_entry_relocations(
        args.objdump, sourcebound_input_root, sourcebound["objectCount"])
    guard_manifest = load_json(args.guard_proof)
    linked_text = verify_linked_text_bytes(
        Path(guard_manifest["build"]["linkerMap"]),
        Path(guard_manifest["build"]["linkedCoff"]),
        sourcebound_input_root,
        sourcebound_records,
        proofs,
    )
    linked_report = verify_full_linked_report(
        args.linked_report, guard, args.sourcebound_report, args.sourcebound_instructions, args.proof_index
    ) if args.linked_report else None
    return {
        "schema": 1,
        "status": "PATH_SENSITIVE_I486_PASS" if linked_text["continuousTextCoverage"] else "OBJECT_AND_GUARD_PASS_LINKED_AUDIT_PENDING",
        "staticAuditTarget": "i586",
        "effectiveBaseline": "i486" if linked_text["continuousTextCoverage"] else None,
        "instructionExemptions": 0,
        "sourceProofIndex": str(args.proof_index),
        "sourceProofVerification": proof_verification,
        "rawUnknownDataClassification": raw_data,
        "sourceBoundObjectAudit": sourcebound,
        "guardProof": guard,
        "entryRelocationProof": relocations,
        "directLinkedTextProof": linked_text,
        "fullLinkedAudit": linked_report,
        "unprovenExternalInputs": source_index.get("unprovenExternalInputs", []),
    }


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--create-guard-manifest", action="store_true")
    parser.add_argument("--executable", type=Path)
    parser.add_argument("--linker-map", type=Path)
    parser.add_argument("--linked-coff", type=Path)
    parser.add_argument("--input-root", type=Path)
    parser.add_argument("--glide-source-root", type=Path)
    parser.add_argument("--guard-output", type=Path)
    parser.add_argument("--raw-report", type=Path)
    parser.add_argument("--raw-instructions", type=Path)
    parser.add_argument("--sourcebound-report", type=Path)
    parser.add_argument("--sourcebound-instructions", type=Path)
    parser.add_argument("--proof-index", type=Path)
    parser.add_argument("--guard-proof", type=Path)
    parser.add_argument("--objdump", type=Path)
    parser.add_argument("--linked-report", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    try:
        if args.create_guard_manifest:
            required = (args.executable, args.linker_map, args.linked_coff, args.input_root,
                        args.glide_source_root, args.guard_output)
            require(all(required), "Guard manifest creation requires executable, map, COFF, input root, Glide source root, and output")
            create_guard_manifest(*required)
            print(f"Hash-pinned Glide guard manifest: {args.guard_output}")
            return 0
        required = (args.raw_report, args.raw_instructions, args.sourcebound_report,
                    args.sourcebound_instructions, args.proof_index, args.guard_proof,
                    args.objdump, args.output)
        require(all(required), "The linked-proof verification arguments are incomplete")
        report = run(args)
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
        print(f"{report['status']}: {args.output}")
        return 0
    except (OSError, KeyError, ValueError, struct.error, subprocess.SubprocessError) as error:
        print(f"Glide i486 proof FAIL: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
