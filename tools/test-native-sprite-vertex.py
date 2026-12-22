"""Compile production Glide sprite clipping and UV conversion as host C.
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
OVERLAY_SOURCE = ROOT / 'src/renderer/r_native_overlay.c'
ENTITY_SOURCE = ROOT / 'src/renderer/r_native_entity.c'
FIXTURE = ROOT / 'tools/tests/native/sprite-vertex.c'
FUNCTION_MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
FUNCTIONS = ('frame_finite', 'frame_overlay_lod', 'frame_glide_uv_scale',
             'frame_overlay_texture_plan', 'frame_sprite_uv_scale',
             'frame_project_sprite_point', 'frame_clip_sprite_near',
             'frame_sprite_vertex')
PASS_LINE = re.compile(r'SPRITE_VERTEX_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def braced_block(text, brace):
    """Return the C block beginning at brace, respecting comments/strings."""
    if text[brace] != '{':
        raise ValueError('expected opening brace')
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
            elif (state == 'string' and char == '"') or (
                    state == 'character' and char == "'"):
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
                    return text[brace:index + 1], index + 1
        index += 1
    raise ValueError('unterminated C block')


def extract_definition(text, name, return_type):
    signature = re.compile(
        r'(?m)^(?:static\s+)?' + re.escape(return_type) + r'\s+'
        + re.escape(name) + r'\s*\([^;]*?\)\s*\{')
    matches = list(signature.finditer(text))
    if len(matches) != 1:
        raise ValueError('expected one production definition for ' + name)
    match = matches[0]
    brace = text.find('{', match.start(), match.end())
    _, end = braced_block(text, brace)
    return text[match.start():end]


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

    source_text = production_source(ROOT)
    overlay_text = OVERLAY_SOURCE.read_text(encoding='utf-8')
    entity_text = ENTITY_SOURCE.read_text(encoding='utf-8')
    return_types = {
        'frame_finite': 'int',
        'frame_overlay_lod': 'int',
        'frame_glide_uv_scale': 'float',
        'frame_overlay_texture_plan': 'int',
        'frame_sprite_uv_scale': 'int',
        'frame_project_sprite_point': 'void',
        'frame_clip_sprite_near': 'int',
        'frame_sprite_vertex': 'int',
    }
    # NB-16: overlay LOD/side helpers moved to the overlay TU; sprite
    # projection helpers moved to the entity TU.
    overlay_funcs = {'frame_overlay_lod', 'frame_overlay_texture_plan'}
    entity_funcs = {'frame_sprite_uv_scale', 'frame_project_sprite_point',
                    'frame_clip_sprite_near', 'frame_sprite_vertex'}
    functions = {
        name: extract_definition(
            entity_text if name in entity_funcs
            else overlay_text if name in overlay_funcs else source_text,
            name, return_types[name])
        for name in FUNCTIONS
    }
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(FUNCTION_MARKER) != 1:
        raise ValueError('expected one production-function insertion marker')
    generated = fixture_text.replace(
        FUNCTION_MARKER, '\n\n'.join(functions[name] for name in FUNCTIONS))

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-sprite-vertex-', dir=out))
    generated_source = work / 'sprite-vertex.c'
    executable = work / 'sprite-vertex-test.exe'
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
    if checks < 35:
        raise ValueError('fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('production near-plane clipping, projection, texture-side, '
                  'LOD0 UV scale and vertex packing definitions compiled as host C; '
                  'tests power-of-two and rectangular sprites, texel bounds, '
                  'perspective interpolation, and rejected inputs without '
                  'GPU rasterization'),
        'checks': checks,
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'productionFunctionsSha256': {
            name: sha(functions[name].encode('utf-8')) for name in FUNCTIONS},
        'command': command,
    }
    target = work / 'sprite-vertex-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native sprite-vertex fixture PASS: checks=%d report=%s' %
          (checks, target))


if __name__ == '__main__':
    main()
