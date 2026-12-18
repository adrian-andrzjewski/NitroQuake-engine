#!/usr/bin/env python3
"""Focused tests for hash-matched per-build Glide source listing bundles."""
from __future__ import annotations

import hashlib
import importlib.util
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch


MODULE_PATH = Path(__file__).parents[1] / "glide-source-bundle.py"
SPEC = importlib.util.spec_from_file_location("glide_source_bundle", MODULE_PATH)
assert SPEC and SPEC.loader
bundle = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(bundle)


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest().upper()


class GlideSourceBundleTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.glide = self.root / "glide"
        self.runtime = self.root / "retained"
        self.output = self.root / "generated"
        self.glide.mkdir()
        self.runtime.mkdir()
        for directory in [
            "glide2x/sst1/glide/src",
            "glide2x/sst1/incsrc",
            "glide2x/sst1/init",
            "glide2x/sst1/init/initvg",
            "swlibs/fxmisc",
            "swlibs/newpci/pcilib",
            "swlibs/fxmemmap",
        ]:
            (self.glide / directory).mkdir(parents=True, exist_ok=True)
        (self.glide / "LICENSE").write_text("public Glide license\n", encoding="ascii")
        self.c_object = self.glide / "glide2x/sst1/glide/src/texture.o"
        self.c_object.write_bytes(b"exact linked object bytes")
        self.c_source = self.c_object.with_suffix(".c")
        self.c_source.write_text("int texture_probe(void) { return 1; }\n", encoding="ascii")
        self.cpuid_object = self.glide / "glide2x/sst1/glide/src/cpuid.o"
        self.cpuid_object.write_bytes(b"NASM object bytes")
        self.cpuid_source = self.cpuid_object.with_name("cpudtect.asm")
        self.cpuid_source.write_text("global _cpu_detect_asm\n", encoding="ascii")
        self.compiler = self.root / "compiler.exe"
        self.compiler.write_bytes(b"compiler identity")
        (self.runtime / "libglide2x-texture.obj").write_bytes(self.c_object.read_bytes())
        (self.runtime / "libglide2x-cpuid.obj").write_bytes(self.cpuid_object.read_bytes())
        self.providers = [
            {"object": "libglide2x-texture.obj", "member": "texture.o",
             "archive": "libglide2x.a", "sha256": sha256(self.c_object)},
            {"object": "libglide2x-cpuid.obj", "member": "cpuid.o",
             "archive": "libglide2x.a", "sha256": sha256(self.cpuid_object)},
        ]

    def tearDown(self) -> None:
        self.temp.cleanup()

    @staticmethod
    def fake_compiler(command, **_kwargs):
        output = Path(command[command.index("-o") + 1])
        output.write_text(".text\n__isa_boundary_code32_000000_begin:\nret\n", encoding="ascii")
        return SimpleNamespace(returncode=0, stdout="", stderr="")

    def test_only_hash_matched_glide_c_objects_receive_listings(self) -> None:
        with patch.object(bundle.subprocess, "run", side_effect=self.fake_compiler):
            manifest = bundle.prepare_glide_bundle(
                self.glide, self.runtime, self.providers, self.compiler, self.output
            )
        self.assertEqual([entry["object"] for entry in manifest["entries"]], ["libglide2x-texture.obj"])
        self.assertEqual(manifest["unprovedCodeOnlyObjects"][0]["object"], "libglide2x-cpuid.obj")
        self.assertEqual(manifest["entries"][0]["objectSha256"], sha256(self.c_object))
        self.assertTrue((self.output / manifest["entries"][0]["assembly"]).is_file())

    def test_changed_linked_member_fails_before_listing(self) -> None:
        (self.runtime / "libglide2x-texture.obj").write_bytes(b"different object bytes")
        with self.assertRaisesRegex(ValueError, "Retained linked Glide object hash changed"):
            bundle.prepare_glide_bundle(
                self.glide, self.runtime, self.providers, self.compiler, self.output
            )

    def test_unmatched_source_tree_object_fails_closed(self) -> None:
        self.c_object.write_bytes(b"changed source-tree object")
        with self.assertRaisesRegex(ValueError, "same-hash source-tree object"):
            bundle.prepare_glide_bundle(
                self.glide, self.runtime, self.providers, self.compiler, self.output
            )


if __name__ == "__main__":
    unittest.main()
