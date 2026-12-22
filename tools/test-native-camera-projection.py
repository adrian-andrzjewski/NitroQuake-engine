"""Compile and check the production Glide camera projection setup as host C.
SPDX-License-Identifier: GPL-2.0-or-later
"""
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
FIXTURE = ROOT / 'tools/tests/native/camera-projection.c'
MARKER = '/* PRODUCTION_FUNCTION_INSERTED_HERE */'
PASS_LINE = re.compile(r'CAMERA_PROJECTION_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def extract_function(text, name):
    signature = re.compile(r'(?m)^static int ' + re.escape(name) + r'\s*\(')
    matches = list(signature.finditer(text))
    if len(matches) != 1:
        raise ValueError('expected one production ' + name + ' definition')
    start = matches[0].start()
    brace = text.find('{', matches[0].end())
    if brace < 0:
        raise ValueError('production ' + name + ' has no body')
    depth = 0
    state = 'code'
    escaped = False
    index = brace
    while index < len(text):
        char = text[index]
        following = text[index + 1] if index + 1 < len(text) else ''
        if state == 'line-comment':
            if char == '\n':
                state = 'code'
        elif state == 'block-comment':
            if char == '*' and following == '/':
                state = 'code'
                index += 1
        elif state in ('string', 'character'):
            if escaped:
                escaped = False
            elif char == '\\':
                escaped = True
            elif ((state == 'string' and char == '"') or
                  (state == 'character' and char == "'")):
                state = 'code'
        else:
            if char == '/' and following == '/':
                state = 'line-comment'
                index += 1
            elif char == '/' and following == '*':
                state = 'block-comment'
                index += 1
            elif char == '"':
                state = 'string'
            elif char == "'":
                state = 'character'
            elif char == '{':
                depth += 1
            elif char == '}':
                depth -= 1
                if depth == 0:
                    return text[start:index + 1]
        index += 1
    raise ValueError('unterminated production ' + name + ' body')


def compiler_command():
    spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(host_tools)
    try:
        return host_tools.host_compiler_command(host_tools.host_compiler())
    except ValueError:
        zig = shutil.which('zig')
        if not zig:
            raise
        return [zig, 'cc']


def main():
    production = production_source(ROOT)
    fixture = FIXTURE.read_text(encoding='utf-8')
    if fixture.count(MARKER) != 1:
        raise ValueError('expected one production function marker')
    function = extract_function(production, 'frame_camera')
    liquid_projection = production[
        production.index('static struct {\n    int active;\n    float xscale, yscale;'):
        production.index('static int frame_camera(')]
    bounds_types = production[production.index('typedef struct {\n    int16_t corner[6];'):
                              production.index('static r_native_frame_face_bounds_t r_native_frame_face_bounds')]
    bounds_functions = '\n\n'.join(extract_function(production, name) for name in
                                  ('frame_face_planes', 'frame_face_classify'))
    generated = fixture.replace(MARKER, '\n\n'.join(
        (liquid_projection, function, bounds_types, bounds_functions)))
    compiler = compiler_command()
    output = ROOT / 'out'
    output.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-camera-projection-', dir=output))
    generated_source = work / 'camera-projection.c'
    executable = work / 'camera-projection-test.exe'
    generated_source.write_text(generated, encoding='utf-8')
    command = [*compiler, '-std=gnu89', '-O2', '-Wall', '-Wextra', '-Werror',
               '-I', str(SOURCE.parent), str(generated_source), '-o', str(executable)]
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
        raise RuntimeError('camera fixture failed:\n' + ran.stdout + ran.stderr)
    match = PASS_LINE.fullmatch(ran.stdout.strip())
    if match is None:
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))
    checks = int(match.group(1))
    if checks < 36:
        raise ValueError('camera projection check count regressed: %d' % checks)

    report = {
        'passed': True,
        'checks': checks,
        'scope': ('production frame_camera compiled directly; validates '
                  'software projection scaling, logical viewport mapping, '
                  '320x200 and 320x240 modes, reduced viewsize, and rejects '
                  'invalid dimensions/scales; production box classification '
                  'checks conservative margins and the six frustum planes'),
        'compilerSha256': sha(Path(compiler[0]).read_bytes()),
        'compilerCommand': compiler,
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'productionHeaderSha256': sha(SOURCE.with_suffix('.h').read_bytes()),
        'productionFunctionSha256': sha(function.encode('utf-8')),
        'boundsFunctionsSha256': sha(bounds_functions.encode('utf-8')),
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'command': command,
    }
    report_path = work / 'camera-projection-report.json'
    report_path.write_text(json.dumps(report, indent=2) + '\n',
                           encoding='utf-8')
    print('Native camera-projection fixture PASS: checks=%d report=%s' %
          (checks, report_path))


if __name__ == '__main__':
    main()
