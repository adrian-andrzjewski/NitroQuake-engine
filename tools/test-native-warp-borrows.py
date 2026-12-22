"""Exercise actual frame warp with relocated LFB windows and every band fault.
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
    compiler_tool = ROOT / 'tools/djgpp-assembler-tool.py'
    spec = importlib.util.spec_from_file_location('host_tool', compiler_tool)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    compiler_selector = ROOT / 'tools/native_host_test_compiler.py'
    compiler_spec = importlib.util.spec_from_file_location(
        'native_host_test_compiler', compiler_selector)
    compiler_module = importlib.util.module_from_spec(compiler_spec)
    compiler_spec.loader.exec_module(compiler_module)
    compiler, compiler_executable = compiler_module.select_host_compiler(
        module, args.host_compiler)
    output = Path(tempfile.mkdtemp(prefix='native-warp-borrows-', dir=ROOT / 'out'))
    frame = ROOT / 'src/renderer/r_native_frame.c'
    text = production_source(ROOT)
    functions = []
    for name in ('frame_warp_failure', 'R_NativeFrameWarpScreen'):
        matches = re.findall(r'(?ms)^(?:static int|static void|int) ' + name + r'\([^)]*\)\s*\n\{.*?^\}', text)
        if len(matches) != 1:
            raise ValueError('Expected exactly one actual frame function: ' + name)
        functions.append(matches[0])
    (output / 'warp-frame-functions.h').write_text('\n'.join(functions), encoding='utf-8')
    kernel = ROOT / 'src/renderer/r_native_warp.c'
    header = kernel.with_suffix('.h')
    fixture = ROOT / 'tools/tests/native/warp-borrows.c'
    exe = output / 'warp-borrows.exe'
    subprocess.run(compiler + ['-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(ROOT / 'src'), '-I' + str(output),
                    str(kernel), str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    inputs = [fixture, frame, kernel, header, Path(__file__), compiler_tool,
              compiler_selector]
    receipt = output / 'warp-borrows-report.json'
    receipt.write_text(json.dumps({'pass': True,
        'scope': 'Actual frame warp across five viewports in logical 320x200 and 640x480 modes, including scaled physical-LFB bounds and unaligned RGB565 reads; phase/x87 controls, relocated/poisoned LFB windows, no mixer/log callback inside a borrow, full-source snapshot before writes and all 156 band fault positions including after-effect lock failures with retained restore ownership; modeled IO/lifecycle, not full-game recovery',
        'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
        'hostCompilerSha256': hashlib.sha256(compiler_executable.read_bytes()).hexdigest()}, indent=2) + '\n')
    print('Native warp borrow qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
