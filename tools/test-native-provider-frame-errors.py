"""Exercise actual frame submission/presentation against owned service IO faults.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import tempfile
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    host = module.host_compiler(args.host_compiler)
    output = Path(tempfile.mkdtemp(prefix='native-provider-frame-errors-', dir=ROOT / 'out'))
    frame = ROOT / 'src/renderer/r_native_frame.c'
    text = production_source(ROOT)
    functions = []
    for name in ('frame_submit_triangle', 'R_NativeFramePresent'):
        matches = re.findall(r'(?ms)^(?:static\s+)?(?:void|int) ' + name + r'\([^)]*\)\s*\n\{.*?^\}', text)
        if len(matches) != 1:
            raise ValueError('Expected exactly one actual frame function: ' + name)
        functions.append(matches[0])
    (output / 'frame-present-fixture.h').write_text('\n'.join(functions), encoding='utf-8')
    config = json.loads((ROOT / 'tools/native-build.json').read_text())
    fixture = ROOT / 'tools/tests/native/provider-frame-errors.c'
    exe = output / 'frame-errors.exe'
    subprocess.run([*module.host_compiler_command(host), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(ROOT / 'src'), '-I' + str(ROOT / 'src/renderer/native'),
                    '-I' + str(output), *[str(ROOT / p) for p in config['sources']],
                    str(fixture), '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    inputs = [fixture, frame, Path(__file__), ROOT / 'tools/tests/native/provider-services.c',
              ROOT / 'tools/native-build.json',
              *[ROOT / p for p in config['sources'] + config['headers'] + config['dosHeaders']],
              *[ROOT / 'src/renderer' / p for p in ('r_native_sst_services.c', 'r_native_sst_services.h',
                  'r_native_backend.h', 'r_native_sst_backend.h', 'r_native_sst_device.h',
                  'r_native_sst_raster.h', 'r_native_sst_frame_bindings.h', 'r_native_lifecycle.h')]]
    receipt = output / 'frame-errors-report.json'
    receipt.write_text(json.dumps({'pass': True,
        'scope': 'actual frame functions/services with modeled lifecycle endpoints and IO; not full-game acceptance',
        'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}, indent=2) + '\n')
    print('Owned frame error host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
