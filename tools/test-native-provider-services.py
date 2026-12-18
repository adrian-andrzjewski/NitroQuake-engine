"""Qualify actual owned services and the explicit DOS LFB pointer adapter.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile

from native_host_test_compiler import select_host_compiler

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    compiler, host = select_host_compiler(module, args.host_compiler)
    output = Path(tempfile.mkdtemp(prefix='native-provider-services-', dir=ROOT / 'out'))
    config = json.loads((ROOT / 'tools/native-build.json').read_text())
    fixture = ROOT / 'tools/tests/native/provider-services.c'
    pointer_fixture = ROOT / 'tools/tests/native/dos-lfb-pointer.c'
    pointer_source = ROOT / 'src/renderer/native/nq_sst_dos_lfb.c'
    flags = [*compiler, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
             '-I' + str(ROOT / 'src'), '-I' + str(ROOT / 'src/renderer/native')]
    exe = output / 'provider-services-test.exe'
    subprocess.run([*flags, *[str(ROOT / p) for p in config['sources']], str(fixture), '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    pointer_exe = output / 'pointer-test.exe'
    subprocess.run([*flags, '-I' + str(ROOT / 'tools/tests/native/dos-shim'),
                    str(pointer_source), str(pointer_fixture), '-o', str(pointer_exe)], check=True)
    subprocess.run([str(pointer_exe)], check=True, timeout=30)
    inputs = [fixture, pointer_fixture, pointer_source, Path(__file__), ROOT / 'tools/native-build.json',
              *[ROOT / p for p in config['sources'] + config['headers'] + config['dosHeaders']],
              *[ROOT / 'src/renderer' / p for p in ('r_native_sst_services.c','r_native_sst_services.h',
                  'r_native_sst_backend.h','r_native_sst_device.h','r_native_sst_raster.h')],
              ROOT / 'tools/tests/native/dos-shim/go32.h', ROOT / 'tools/tests/native/dos-shim/sys/nearptr.h']
    report = {'pass': True, 'scope': 'production services with modeled IO and DOS pointer arithmetic; not GPU/game acceptance',
              'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
              'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}
    receipt = output / 'provider-services-report.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n')
    print('Owned provider services host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
