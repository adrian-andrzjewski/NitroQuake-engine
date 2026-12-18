#!/usr/bin/env python3
"""Tests for the fail-closed complete-code mapping of external COFF sections."""
from __future__ import annotations

import importlib.util
import unittest
from pathlib import Path


MODULE_PATH = Path(__file__).parents[1] / "final-executable-isa-ranges.py"
SPEC = importlib.util.spec_from_file_location("final_executable_isa_ranges", MODULE_PATH)
assert SPEC and SPEC.loader
ranges = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(ranges)


def instruction(address: int, encoded: str, isa: str = "i386") -> dict:
    return {
        "address": address,
        "bytes": encoded.split(),
        "isa": isa,
        "codeMode": 32,
        "rangeLabel": "complete-code-section",
    }


class CompleteCodeRangeTests(unittest.TestCase):
    def setUp(self) -> None:
        self.payload = bytes.fromhex("90 40 c3")
        self.rows = {
            0: instruction(0, "90"),
            1: instruction(1, "40"),
            2: instruction(2, "c3"),
        }

    def test_whole_hash_bound_section_maps_as_code(self) -> None:
        result = ranges.complete_code_range("libc-example.obj", ".text", 0x1000, self.payload, self.rows)
        self.assertEqual((result["start"], result["end"]), (0x1000, 0x1003))
        self.assertEqual(result["instructionRows"], 3)
        self.assertTrue(result["completeCodeDecode"])

    def test_instruction_gap_is_rejected(self) -> None:
        with self.assertRaisesRegex(ValueError, "not completely decoded"):
            ranges.complete_code_range("libc-example.obj", ".text", 0, self.payload, {0: self.rows[0], 2: self.rows[2]})

    def test_unknown_opcode_is_rejected(self) -> None:
        rows = dict(self.rows)
        rows[1] = instruction(1, "40", "unknown")
        with self.assertRaisesRegex(ValueError, "unknown/P6"):
            ranges.complete_code_range("libc-example.obj", ".text", 0, self.payload, rows)

    def test_changed_instruction_bytes_are_rejected(self) -> None:
        rows = dict(self.rows)
        rows[1] = instruction(1, "90")
        with self.assertRaisesRegex(ValueError, "bytes differ"):
            ranges.complete_code_range("libc-example.obj", ".text", 0, self.payload, rows)

    def test_non_text_contribution_is_rejected(self) -> None:
        with self.assertRaisesRegex(ValueError, "must be a .text section"):
            ranges.complete_code_range("libc-example.obj", ".rodata", 0, self.payload, self.rows)


if __name__ == "__main__":
    unittest.main()
