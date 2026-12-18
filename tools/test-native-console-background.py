"""Compile the production native console-background scaler on the host.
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

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/client/draw.c'
FIXTURE = ROOT / 'tools/tests/native/console-background.c'
MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
PASS_LINE = re.compile(r'CONBACK_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def production_function():
    text = SOURCE.read_text(encoding='utf-8')
    pattern = re.compile(
        r'(?ms)^static\s+int\s+Draw_NativeConsoleBackground\s*'
        r'\([^)]*\)\s*\n\{.*?^\}')
    matches = pattern.findall(text)
    if len(matches) != 1:
        raise ValueError('Expected one production Draw_NativeConsoleBackground definition')
    return text, matches[0]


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

    _, function = production_function()
    fixture = FIXTURE.read_text(encoding='utf-8')
    if fixture.count(MARKER) != 1:
        raise ValueError('Expected one production-function insertion marker')
    generated = fixture.replace(MARKER, function)
    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-console-background-', dir=out))
    generated_source = work / 'console-background.c'
    executable = work / 'console-background-test.exe'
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
        raise RuntimeError('host fixture failed:\n' + ran.stdout + ran.stderr)
    match = PASS_LINE.fullmatch(ran.stdout.strip())
    if match is None:
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))
    checks = int(match.group(1))
    if checks < 5:
        raise ValueError('fixture check count regressed: %d' % checks)
    source = SOURCE.read_bytes()
    report = {
        'passed': True,
        'scope': ('production console-background tile scaler extracted from '
                  'draw.c; verifies exact software nearest-neighbour sampling '
                  'and native overlay dispatch with stubs, not a GPU'),
        'checks': checks,
        'productionSourceSha256': sha(source),
        'productionFunctionSha256': sha(function.encode('utf-8')),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'command': command,
    }
    report_path = work / 'console-background-report.json'
    report_path.write_text(json.dumps(report, indent=2) + '\n',
                           encoding='utf-8')
    print('Native console-background fixture PASS: checks=%d report=%s' %
          (checks, report_path))


if __name__ == '__main__':
    main()
