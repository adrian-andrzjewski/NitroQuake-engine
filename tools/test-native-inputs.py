"""Native dependency acceptance rejects changed or unreviewed inputs.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import importlib.util
import json
from pathlib import Path
import shutil
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('inputs', Path(__file__).with_name('check-native-inputs.py'))
inputs = importlib.util.module_from_spec(spec)
spec.loader.exec_module(inputs)


class NativeInputTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nq-native-inputs-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.base = self.root / 'tools/native-reference'
        shutil.copytree(Path(__file__).resolve().parent / 'native-reference', self.base)

    def test_admitted_files(self):
        self.assertEqual(inputs.check(self.root)['includes'], 11)

    def test_changed_reference(self):
        with (self.base / 'linux/sstfb.c').open('ab') as output:
            output.write(b'/* unreviewed change */\n')
        with self.assertRaisesRegex(ValueError, 'differs'):
            inputs.check(self.root)

    def test_missing_transitive_disposition(self):
        path = self.base / 'manifest.json'
        manifest = json.loads(path.read_text())
        del manifest['includes']['asm/io.h']
        path.write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError, 'transitive'):
            inputs.check(self.root)

    def test_extra_dependency(self):
        path = self.base / 'manifest.json'
        manifest = json.loads(path.read_text())
        manifest['files'].append(dict(path='../outside.c'))
        path.write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError, 'Unreviewed'):
            inputs.check(self.root)

    def test_unlisted_reference_file(self):
        (self.base / 'linux/extra.h').write_bytes(b'/* synthetic unreviewed input */')
        with self.assertRaisesRegex(ValueError, 'Unlisted'):
            inputs.check(self.root)


if __name__ == '__main__':
    unittest.main()
