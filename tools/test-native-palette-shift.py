"""Compile and check the production native palette-shift composition helper.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
FIXTURE = ROOT / 'tools/tests/native/palette-shift.c'
MARKER = '/* PRODUCTION_FUNCTION_INSERTED_HERE */'
FUNCTION = 'frame_palette_shift_compose'
PASS_LINE = re.compile(r'PALETTE_SHIFT_PASS CHECKS=(\d+)')
CASE_LINE = re.compile(
    r'PALETTE_SHIFT_CASE ([a-z-]+) max_error=(\d+) limit=(\d+)')
EXPECTED_CASES = (
    'damage', 'bonus', 'water', 'slime', 'lava', 'overlap', 'clamped',
    'opaque-last')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def production_function():
    source = production_source(ROOT)
    pattern = re.compile(
        r'(?ms)^static\s+int\s+' + re.escape(FUNCTION) +
        r'\s*\([^)]*\)\s*\n\{.*?^\}')
    matches = pattern.findall(source)
    if len(matches) != 1:
        raise ValueError('Expected one production definition of ' + FUNCTION)
    return source, matches[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()

    tool_spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(tool_spec)
    tool_spec.loader.exec_module(host_tools)
    if args.host_compiler:
        compiler_command = host_tools.host_compiler_command(host_tools.host_compiler(args.host_compiler))
    else:
        try:
            compiler_command = host_tools.host_compiler_command(host_tools.host_compiler())
        except ValueError:
            zig = shutil.which('zig')
            if not zig:
                raise
            compiler_command = [zig, 'cc']

    source, function = production_function()
    fixture = FIXTURE.read_text(encoding='utf-8')
    if fixture.count(MARKER) != 1:
        raise ValueError('Expected one production-function insertion marker')
    generated = fixture.replace(MARKER, function)

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-palette-shift-', dir=out))
    generated_source = work / 'palette-shift.c'
    executable = work / 'palette-shift-test.exe'
    generated_source.write_text(generated, encoding='utf-8')
    command = [*compiler_command, '-std=gnu89', '-O2', '-Wall', '-Wextra',
               '-Werror', str(generated_source), '-o', str(executable)]
    compiled = subprocess.run(command, capture_output=True, text=True,
                              timeout=90)
    (work / 'compile.txt').write_text(compiled.stdout + compiled.stderr,
                                      encoding='utf-8')
    if compiled.returncode:
        raise RuntimeError('host compile failed:\n' + compiled.stdout +
                           compiled.stderr)
    ran = subprocess.run([str(executable)], capture_output=True, text=True,
                         timeout=30)
    if ran.returncode:
        raise RuntimeError('palette-shift fixture failed:\n' + ran.stdout +
                           ran.stderr)
    lines = ran.stdout.splitlines()
    match = PASS_LINE.fullmatch(lines[-1]) if lines else None
    case_matches = [CASE_LINE.fullmatch(line) for line in lines[:-1]]
    if match is None or any(case is None for case in case_matches):
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))
    case_results = [
        {'name': case.group(1), 'maxChannelError': int(case.group(2)),
         'limit': int(case.group(3))}
        for case in case_matches]
    if tuple(case['name'] for case in case_results) != EXPECTED_CASES:
        raise ValueError('fixture coverage changed: ' + repr(case_results))
    checks = int(match.group(1))
    # Eight shift cases each make three assertions, plus three zero-shift
    # assertions. Each assertion exhaustively checks a 16x16x16 RGB lattice.
    if checks < 27:
        raise ValueError('fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('actual frame_palette_shift_compose definition extracted '
                  'from r_native_frame.c and compared with ordered Quake '
                  'palette-shift arithmetic; no GPU or hardware validation'),
        'checks': checks,
        'caseResults': case_results,
        'maxChannelError': max(
            case['maxChannelError'] for case in case_results),
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'productionFunctionSha256': sha(function.encode('utf-8')),
        'command': command,
    }
    target = work / 'palette-shift-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native palette-shift fixture PASS: checks=%d maxChannelError=%d '
          'report=%s' % (checks, report['maxChannelError'], target))


if __name__ == '__main__':
    main()
