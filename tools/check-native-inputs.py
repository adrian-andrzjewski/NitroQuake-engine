"""Verify the admitted native-device source references, offline.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import json
from pathlib import Path
import re


def check(root):
    base = root / 'tools/native-reference'
    manifest = json.loads((base / 'manifest.json').read_text(encoding='utf-8'))
    if manifest['schemaVersion'] != 1 or manifest['license'] != 'GPL-2.0-only':
        raise ValueError('Unsupported native input manifest')
    expected = {'linux/sstfb.c', 'linux/sstfb.h', 'linux/GPL-2.0'}
    if {e['path'] for e in manifest['files']} != expected or len(manifest['files']) != len(expected):
        raise ValueError('Unreviewed/duplicate native input')
    actual = {p.relative_to(base).as_posix() for p in (base / 'linux').rglob('*') if p.is_file()}
    if actual != expected:
        raise ValueError('Unlisted native reference file')
    includes = set()
    for entry in manifest['files']:
        data = (base / entry['path']).read_bytes()
        blob = b'blob ' + str(len(data)).encode() + b'\0' + data
        if (len(data) != entry['bytes'] or hashlib.sha256(data).hexdigest() != entry['sha256'] or
                hashlib.sha1(blob).hexdigest() != entry['gitBlob']):
            raise ValueError('Native reference differs from admitted upstream: ' + entry['path'])
        if entry['path'].endswith(('.c', '.h')):
            includes.update(re.findall(r'^\s*#\s*include\s+[<"]([^>"]+)', data.decode('utf-8'), re.M))
    if includes != manifest['includes'].keys() or not all(manifest['includes'].values()):
        raise ValueError('Incomplete native transitive-include disposition')
    return {'pass': True, 'revision': manifest['revision'], 'files': len(expected),
            'includes': len(includes), 'scope': 'source references; not a DOS driver or hardware qualification'}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo-root', type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    try:
        print(json.dumps(check(args.repo_root)))
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
