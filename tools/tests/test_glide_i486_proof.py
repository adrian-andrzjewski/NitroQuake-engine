#!/usr/bin/env python3
"""Regression tests for the hash-bound Glide i486 link qualification helper."""
from __future__ import annotations

import hashlib
import importlib.util
import struct
import tempfile
import unittest
from unittest import mock
from pathlib import Path


PROOF_PATH = Path(__file__).parents[1] / "glide-i486-proof.py"
SPEC = importlib.util.spec_from_file_location("glide_i486_proof", PROOF_PATH)
assert SPEC and SPEC.loader
proof = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(proof)


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest().upper()


def write_coff(path: Path, section_name: str, payload: bytes, vma: int) -> None:
    """Write the single-section COFF subset consumed by coff_sections()."""
    header = bytearray(20)
    struct.pack_into("<H", header, 0, 0x14C)
    struct.pack_into("<H", header, 2, 1)
    section = bytearray(40)
    section[:8] = section_name.encode("ascii").ljust(8, b"\0")
    struct.pack_into("<I", section, 12, vma)
    struct.pack_into("<II", section, 16, len(payload), 60)
    path.write_bytes(header + section + payload)


class UnknownDataBoundaryTests(unittest.TestCase):
    def setUp(self) -> None:
        self.section = bytearray(0x990)
        self.section[0x97F:0x987] = bytes.fromhex("65 64 00 8d b4 26 00 00")
        self.section[0x982:0x989] = bytes.fromhex("8d b4 26 00 00 00 00")
        self.data_range = {
            "section": ".text",
            "kind": "data",
            "start": 0x970,
            "end": 0x982,
            "sha256": sha256(bytes(self.section[0x970:0x982])),
        }
        self.raw = {
            "object": "libglide2x-gtex.obj",
            "section": ".text",
            "address": 0x97F,
            "bytes": ["65", "64", "00", "8d", "b4", "26", "00", "00"],
        }
        self.boundary = {
            "object": "libglide2x-gtex.obj",
            "section": ".text",
            "address": 0x982,
            "rangeLabel": "proved-compiler-code",
            "bytes": ["8d", "b4", "26", "00", "00", "00", "00"],
        }

    def test_gtex_data_decode_crossing_resumes_code_at_982(self) -> None:
        crossing = proof.validate_unknown_data_site(
            self.raw,
            {"ranges": [self.data_range]},
            bytes(self.section),
            {0x982: self.boundary},
        )
        self.assertEqual(crossing, {
            "object": "libglide2x-gtex.obj",
            "decodeStart": 0x97F,
            "dataEnd": 0x982,
            "decodedEnd": 0x987,
            "resumeCodeBytes": 5,
        })

    def test_gtex_crossing_fails_if_code_at_982_is_not_audited(self) -> None:
        with self.assertRaisesRegex(proof.ProofError, r"not re-audited at .*\+0x982"):
            proof.validate_unknown_data_site(
                self.raw,
                {"ranges": [self.data_range]},
                bytes(self.section),
                {},
            )

    def test_gtex_crossing_fails_if_resumed_code_bytes_differ(self) -> None:
        changed_boundary = dict(self.boundary)
        changed_boundary["bytes"] = ["90", "b4", "26", "00", "00", "00", "00"]
        with self.assertRaisesRegex(proof.ProofError, r"Decoded bytes mismatch.*\+0x982"):
            proof.validate_unknown_data_site(
                self.raw,
                {"ranges": [self.data_range]},
                bytes(self.section),
                {0x982: changed_boundary},
            )


class GuardManifestTests(unittest.TestCase):
    def make_guard_text(self) -> bytes:
        value = bytearray(0x90)
        value[:len(proof.GUARD_PREFIX)] = proof.GUARD_PREFIX
        value[0x33:0x35] = proof.CPUID_BYTES
        value[0x4E:0x4E + len(proof.NOT_PENTIUM)] = proof.NOT_PENTIUM
        return bytes(value)

    def test_exact_eflags_id_probe_and_return_path(self) -> None:
        self.assertEqual(proof.validate_guard_text(self.make_guard_text()), 0x4E)

    def test_changed_probe_branch_is_rejected(self) -> None:
        value = bytearray(self.make_guard_text())
        value[0x11] ^= 0x01
        with self.assertRaisesRegex(proof.ProofError, "EFLAGS.ID probe bytes changed"):
            proof.validate_guard_text(bytes(value))

    def test_only_the_two_cpuid_sites_are_allowed(self) -> None:
        records = [
            {"object": proof.CPUID_OBJECT, "section": ".text", "address": site,
             "bytes": ["0f", "a2"], "isa": "i586", "decoded": "cpuid"}
            for site in proof.CPUID_OFFSETS
        ]
        self.assertEqual(len(proof.validate_cpuid_sites(records)), 2)
        with self.assertRaisesRegex(proof.ProofError, "not exactly the two guarded"):
            proof.validate_cpuid_sites(records + [{**records[0], "address": 0x44}])


class LinkedTextCoverageTests(unittest.TestCase):
    def test_opcode_and_linker_fill_are_covered_in_final_coff_text(self) -> None:
        code = bytes.fromhex("e8 00 00 00 00")
        fill = bytes.fromhex("66 90 66 90")
        linked_text = code + fill
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            objects = root / "objects"
            objects.mkdir()
            object_path = objects / "one.obj"
            image_path = root / "linked.coff"
            map_path = root / "linked.map"
            write_coff(object_path, ".text", code, 0)
            write_coff(image_path, ".text", linked_text, 0x1000)
            map_path.write_text(
                "Linker script and memory map\n"
                ".text 0x00001000 0x9\n"
                " *(.text)\n"
                " .text 0x00001000 0x5 one.obj\n"
                " *fill* 0x00001005 0x4\n",
                encoding="utf-8",
            )
            instruction = {
                "object": "one.obj", "section": ".text", "address": 0,
                "bytes": ["e8", "00", "00", "00", "00"],
            }
            result = proof.verify_linked_text_bytes(
                map_path,
                image_path,
                objects,
                [instruction],
                {"one.obj": {"ranges": [{"section": ".text", "kind": "code"}]}},
            )
            self.assertTrue(result["continuousTextCoverage"])
            self.assertEqual(result["linkedInstructionSitesVerified"], 1)
            self.assertEqual(result["fillBytes"], 4)

    def test_opcode_mismatch_in_linked_text_fails(self) -> None:
        code = bytes.fromhex("e8 00 00 00 00")
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            objects = root / "objects"
            objects.mkdir()
            write_coff(objects / "one.obj", ".text", code, 0)
            write_coff(root / "linked.coff", ".text", bytes.fromhex("90 00 00 00 00"), 0x1000)
            map_path = root / "linked.map"
            map_path.write_text(
                "Linker script and memory map\n"
                ".text 0x00001000 0x5\n"
                " .text 0x00001000 0x5 one.obj\n",
                encoding="utf-8",
            )
            instruction = {
                "object": "one.obj", "section": ".text", "address": 0,
                "bytes": ["e8", "00", "00", "00", "00"],
            }
            with self.assertRaisesRegex(proof.ProofError, "Linked opcode mismatch"):
                proof.verify_linked_text_bytes(
                    map_path, root / "linked.coff", objects, [instruction], {}
                )


class EntryRelocationTests(unittest.TestCase):
    def test_relocation_scan_uses_the_audited_object_count(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            object_path = root / "libglide2x-gpci.obj"
            object_path.write_bytes(b"coff fixture")
            stdout = (
                str(object_path) + ": file format coff-go32\n\n"
                "RELOCATION RECORDS FOR [.text]:\n"
                "000002c3 DISP32 __cpu_detect_asm\n"
            )
            completed = proof.subprocess.CompletedProcess(
                ["objdump"], 0, stdout=stdout, stderr="")
            with mock.patch.object(proof.subprocess, "run", return_value=completed):
                result = proof.verify_entry_relocations(Path("objdump"), root, 1)
            self.assertEqual(result["objectsScanned"], 1)
            self.assertEqual(result["references"], [{
                "object": "libglide2x-gpci.obj",
                "offset": "0x2c3",
                "type": "DISP32",
                "entryAddend": 0,
            }])

    def test_relocation_scan_rejects_an_object_set_changed_after_audit(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "one.obj").write_bytes(b"coff fixture")
            with self.assertRaisesRegex(
                    proof.ProofError,
                    r"Expected 2 linked object inputs, found 1"):
                proof.verify_entry_relocations(Path("objdump"), root, 2)


if __name__ == "__main__":
    unittest.main()
