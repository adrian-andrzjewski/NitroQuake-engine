"""Compile and run the deterministic RGB565 pixel-reference oracle.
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

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'tools/tests/native/texel-oracle.c'
MIN_VECTORS = 28
MIN_CHECKS = 65564
PASS_LINE = re.compile(r'Texel oracle PASS: vectors=(\d+) checks=(\d+)')


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    assembler_tools = module('djgpp-assembler-tool')
    compiler_selector = module('native_host_test_compiler')
    compiler_command, host = compiler_selector.select_host_compiler(
        assembler_tools, args.host_compiler)
    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='texel-oracle-', dir=out))
    exe = work / 'texel-oracle-test.exe'
    compile_command = [*compiler_command, '-std=c99', '-O2', '-UNDEBUG',
                       '-Wall', '-Wextra', '-Werror', str(SOURCE), '-o', str(exe)]
    subprocess.run(compile_command, check=True)
    result = subprocess.run([str(exe)], check=True, timeout=30,
                            capture_output=True, text=True)
    match = PASS_LINE.fullmatch(result.stdout.strip())
    if match is None:
        raise ValueError('unexpected oracle output: ' + repr(result.stdout))
    vectors, checks = int(match.group(1)), int(match.group(2))
    if vectors < MIN_VECTORS or checks < MIN_CHECKS:
        raise ValueError('oracle coverage regressed: vectors=%d checks=%d' % (vectors, checks))
    report = {
        'pass': True,
        'scope': 'host-only deterministic reference model; not GPU, emulator or physical hardware verification',
        'fixture': 'tools/tests/native/texel-oracle.c',
        'vectors': vectors,
        'checks': checks,
        'testSourcesSha256': {
            'texel-oracle.c': hashlib.sha256(SOURCE.read_bytes()).hexdigest()},
        'hostCompiler': str(host),
        'hostCompilerCommand': compiler_command,
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest(),
        'compileCommand': compile_command,
    }
    target = work / 'texel-oracle-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Texel oracle qualification PASS: ' + str(target))


if __name__ == '__main__':
    main()
