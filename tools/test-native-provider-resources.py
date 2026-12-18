"""Exercise production resource ownership/packing/upload with modeled device IO.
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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    host = module.host_compiler(args.host_compiler)
    output = Path(tempfile.mkdtemp(prefix='native-provider-resources-', dir=ROOT / 'out'))
    config = json.loads((ROOT / 'tools/native-build.json').read_text())
    fixture = ROOT / 'tools/tests/native/provider-resources.c'
    exe = output / 'provider-resources-test.exe'
    subprocess.run([*module.host_compiler_command(host), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(ROOT / 'src'), '-I' + str(ROOT / 'src/renderer/native'),
                    *[str(ROOT / p) for p in config['sources']], str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    inputs = [fixture, Path(__file__), ROOT / 'src/renderer/r_native_sst_resources.c',
              ROOT / 'src/renderer/r_native_sst_resources.h', ROOT / 'src/renderer/r_native_sst_backend.h',
              ROOT / 'src/renderer/r_native_sst_device.h', ROOT / 'src/renderer/r_native_sst_raster.h',
              ROOT / 'tools/native-build.json',
              *[ROOT / p for p in config['sources'] + config['headers']]]
    report = {'pass': True, 'scope': 'production resource code and upload IO trace; not GPU or game acceptance',
              'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
              'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}
    receipt = output / 'provider-resources-report.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n')
    print('Owned provider resource host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
