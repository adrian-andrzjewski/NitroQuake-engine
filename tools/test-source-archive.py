"""Release source metadata tests; no compiler, hardware or vendor data.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import hashlib
import importlib.util
import json
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('archive', Path(__file__).with_name('source-archive.py'))
archive = importlib.util.module_from_spec(spec)
spec.loader.exec_module(archive)


class ArchiveTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='nq-source-archive-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        (self.root / 'src').mkdir()
        (self.root / 'tools').mkdir()
        (self.root / 'src/main.c').write_bytes(b'/* synthetic source */')
        (self.root / 'tools/build-number.ps1').write_bytes(b'# synthetic build script')
        result = dict(gitRevision='a'*40, status='complete', complete=True, buildNumber=1,
                      accepted=1, rejected=0, attempts=[dict(id='fixture', outcome='accepted')], sources={})
        canonical = json.dumps(dict(attempts=result['attempts'], sources={}), sort_keys=True,
                               ensure_ascii=True, separators=(',', ':')).encode()
        result['inventorySha256'] = hashlib.sha256(canonical).hexdigest()
        self.metadata = dict(schemaVersion=1, engineCommit='a'*40, optimizationAttempts=result,
                             files={p.relative_to(self.root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                                    for p in self.root.rglob('*') if p.is_file()})
        self.save()

    def save(self):
        (self.root / 'SOURCE-BUILD.json').write_text(json.dumps(self.metadata), encoding='utf-8')

    def test_exact_snapshot_without_git(self):
        self.assertEqual(archive.inventory(self.root)['provenance'], 'exact-release-source-archive')

    def test_modified_input(self):
        (self.root / 'src/main.c').write_bytes(b'changed')
        with self.assertRaisesRegex(ValueError, 'differs'):
            archive.inventory(self.root)

    def test_extra_source(self):
        (self.root / 'src/extra.c').write_bytes(b'new input')
        with self.assertRaisesRegex(ValueError, 'inventory changed'):
            archive.inventory(self.root)

    def test_git_checkout_cannot_use_snapshot(self):
        (self.root / '.git').mkdir()
        with self.assertRaisesRegex(ValueError, 'cannot override'):
            archive.inventory(self.root)

    def test_history_hash_mismatch(self):
        self.metadata['optimizationAttempts']['attempts'][0]['id'] = 'changed'
        self.save()
        with self.assertRaisesRegex(ValueError, 'hash mismatch'):
            archive.inventory(self.root)

    def test_wrong_count(self):
        self.metadata['optimizationAttempts']['buildNumber'] = 2
        self.save()
        with self.assertRaisesRegex(ValueError, 'count'):
            archive.inventory(self.root)

    def test_path_traversal(self):
        self.metadata['files']['../outside'] = 'b'*64
        self.save()
        with self.assertRaisesRegex(ValueError, 'Unsafe'):
            archive.inventory(self.root)

    def test_duplicate_metadata_key(self):
        (self.root / 'SOURCE-BUILD.json').write_text('{"files":{},"files":{}}', encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'Duplicate'):
            archive.inventory(self.root)


if __name__ == '__main__':
    unittest.main()
