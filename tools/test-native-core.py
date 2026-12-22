"""Execute host protocol tests and qualify the production native control library.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    tool = module('djgpp-assembler-tool')
    host = tool.host_compiler(args.host_compiler)
    config = json.loads((ROOT / 'tools/native-build.json').read_text(encoding='utf-8'))
    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-core-', dir=out))
    include = ROOT / 'src/renderer/native'
    for fixture in ('core', 'device', 'raster', 'present', 'wbuffer', 'clip', 'texture', 'fog', 'download', 'storage', 'intensity-texture', 'gouraud', 'fade', 'blend', 'clut', 'base', 'depthrect', 'depthstate', 'arena', 'bsp', 'identity', 'tmu-startup', 'tmu-identity', 'texture-upload', 'textured-sampling', 'textured-triangle'):
        exe = work / (fixture + '-test.exe')
        subprocess.run([*tool.host_compiler_command(host), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                        '-UNDEBUG',
                        '-I' + str(include), *[str(ROOT / p) for p in config['sources']],
                        str(ROOT / 'tools/tests/native' / (fixture + '.c')), '-o', str(exe)], check=True)
        subprocess.run([str(exe)], check=True, timeout=30)
    module('build-native').build(work / 'dos', args.tool_root)
    report = {'pass': True, 'scope': 'host mock behavior and source-bound i486 COFF; not physical hardware',
        'libraryManifest': 'dos/native-build-manifest.json',
        'testSourcesSha256': {n: hashlib.sha256((ROOT / 'tools/tests/native' / n).read_bytes()).hexdigest()
                             for n in ('core.c', 'device.c', 'raster.c', 'present.c', 'wbuffer.c', 'clip.c', 'texture.c', 'fog.c', 'download.c', 'storage.c', 'intensity-texture.c', 'gouraud.c', 'fade.c', 'blend.c', 'clut.c', 'base.c', 'depthrect.c', 'depthstate.c', 'arena.c', 'bsp.c', 'identity.c', 'identity-read.h', 'tmu-startup.c', 'tmu-identity.c', 'texture-upload.c', 'textured-sampling.c', 'textured-triangle.c')},
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}
    (work / 'native-core-report.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native core qualification PASS: ' + str(work / 'native-core-report.json'))


if __name__ == '__main__':
    main()
