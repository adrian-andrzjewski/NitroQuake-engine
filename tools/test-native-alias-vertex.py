"""Compile production Glide alias-vertex conversion and depth-state block.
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
ENTITY_SOURCE = ROOT / 'src/renderer/r_native_entity.c'
FIXTURE = ROOT / 'tools/tests/native/alias-vertex.c'
FUNCTION_MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
DEPTH_MARKER = '/* PRODUCTION_DEPTH_BLOCK_INSERTED_HERE */'
CACHE_MARKERS = {
    'declarations': '/* PRODUCTION_CACHE_DECLARATIONS_INSERTED_HERE */',
    'reset': '/* PRODUCTION_CACHE_RESET_INSERTED_HERE */',
    'loop': '/* PRODUCTION_CACHE_LOOP_INSERTED_HERE */',
}
FUNCTIONS = ('frame_finite', 'frame_glide_uv_scale',
             'frame_alias_grade_fit', 'frame_alias_grade_prepare',
             'frame_alias_vertex')
PASS_LINE = re.compile(r'ALIAS_VERTEX_PASS CHECKS=(\d+)')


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


def extract_draw_function(text):
    signature = re.compile(
        r'(?m)^int\s+R_NativeFrameDrawAliasTriangles\s*'
        r'\([^;]*?\)\s*\{')
    matches = list(signature.finditer(text))
    if len(matches) != 1:
        raise ValueError('expected one production alias draw definition')
    match = matches[0]
    brace = text.find('{', match.start(), match.end())
    body, _ = braced_block(text, brace)
    return body


def production_depth_block(text, entity_text):
    draw = extract_draw_function(entity_text)
    pipeline_call = 'frame_use_alias_pipeline();'
    pipeline_position = draw.find(pipeline_call)
    if pipeline_position < 0:
        raise ValueError('alias draw no longer uses frame_use_alias_pipeline')
    draw_position = draw.find('frame_submit_triangle(', pipeline_position)
    if draw_position < 0:
        raise ValueError('alias draw no longer uses the guarded triangle submitter')
    submit = extract_definition(text, 'frame_submit_triangle', 'void')
    if 'grDrawTriangle(a, b, c);' not in submit:
        raise ValueError('guarded alias submission must reach Glide')
    if re.search(r'grDepth(?:BufferFunction|Mask)\(', draw):
        raise ValueError('alias draws must use the shared depth state for both entities and weapons')
    alias_mode = extract_definition(text, 'frame_use_alias_pipeline', 'void')
    if 'frame_use_textured_pipeline_mode(0, 1, 0, 0);' not in alias_mode:
        raise ValueError('alias pipeline must request the opaque alias depth mode')
    textured_mode = extract_definition(text, 'frame_use_textured_pipeline_mode', 'void')
    statements = re.findall(r'grDepth(?:BufferFunction|Mask)\([^)]+\);', textured_mode)
    if len(statements) != 2 or not statements[0].startswith('grDepthBufferFunction('):
        raise ValueError('expected the textured pipeline to set depth comparison before writes')
    return '\n'.join(statements)


def production_cache_blocks(text):
    draw = extract_draw_function(text)
    declaration_start = draw.index('enum { vertex_cache_size')
    declaration_end = draw.index('const affinetridesc_t', declaration_start)
    keys = re.search(r'uint16_t vertex_keys\[vertex_cache_size\];', draw)
    if keys is None:
        raise ValueError('production alias cache key array is missing')
    reset_start = draw.index('reuse_vertices = descriptor->numtriangles')
    reset_end = draw.index('triangle_index = reverse_order', reset_start)
    after_cull = draw.index('if (determinant >= 0) continue;')
    loop_start = draw.index('for (i = 0; i < 3; ++i)', after_cull)
    _, loop_end = braced_block(draw, draw.index('{', loop_start))
    return {
        'declarations': draw[declaration_start:declaration_end] + keys.group(),
        'reset': draw[reset_start:reset_end],
        'loop': draw[loop_start:loop_end],
    }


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
    entity_text = ENTITY_SOURCE.read_text(encoding='utf-8')
    functions = {
        'frame_finite': extract_definition(source_text, 'frame_finite', 'int'),
        'frame_glide_uv_scale': extract_definition(
            source_text, 'frame_glide_uv_scale', 'float'),
        'frame_alias_grade_fit': extract_definition(
            entity_text, 'frame_alias_grade_fit', 'int'),
        'frame_alias_grade_prepare': extract_definition(
            entity_text, 'frame_alias_grade_prepare', 'int'),
        'frame_alias_vertex': extract_definition(
            entity_text, 'frame_alias_vertex', 'int'),
    }
    depth_block = production_depth_block(source_text, entity_text)
    cache_blocks = production_cache_blocks(entity_text)
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(FUNCTION_MARKER) != 1:
        raise ValueError('expected one production-function insertion marker')
    if fixture_text.count(DEPTH_MARKER) != 1:
        raise ValueError('expected one production-depth insertion marker')
    generated = fixture_text.replace(
        FUNCTION_MARKER, '\n\n'.join(functions[name] for name in FUNCTIONS))
    generated = generated.replace(DEPTH_MARKER, depth_block)
    for name, marker in CACHE_MARKERS.items():
        if generated.count(marker) != 1:
            raise ValueError('expected one production cache insertion marker for ' + name)
        generated = generated.replace(marker, cache_blocks[name])

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-alias-vertex-', dir=out))
    generated_source = work / 'alias-vertex.c'
    executable = work / 'alias-vertex-test.exe'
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
    if checks < 100:
        raise ValueError('fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('production alias vertex conversion, per-skin colormap grade '
                  'fit with fullbright exclusion, world-only grade selection, '
                  'batch cache and textured depth state compiled as host C; '
                  'tests seam/slot reuse, batch reset, depth and UV conversion, '
                  'and invalid inputs'),
        'checks': checks,
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'productionFunctionsSha256': {
            name: sha(functions[name].encode('utf-8')) for name in FUNCTIONS},
        'productionDepthBlockSha256': sha(depth_block.encode('utf-8')),
        'productionCacheBlocksSha256': {
            name: sha(block.encode('utf-8')) for name, block in cache_blocks.items()},
        'command': command,
    }
    target = work / 'alias-vertex-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native alias-vertex fixture PASS: checks=%d report=%s' %
          (checks, target))


if __name__ == '__main__':
    main()
