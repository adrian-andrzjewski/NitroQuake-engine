"""Host-test Quake fullbright masks and production Glide state restoration.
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
TEXTURE_FIXTURE = ROOT / 'tools/tests/native/engine-fullbright.c'
STATE_FIXTURE = ROOT / 'tools/tests/native/fullbright-state.c'
FRAME_SOURCE = ROOT / 'src/renderer/r_native_frame.c'
SAMPLER_SOURCE = ROOT / 'src/renderer/r_native_tmu0_sampler.c'
ENTITY_SOURCE = ROOT / 'src/renderer/r_native_entity.c'
FUNCTION_MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
PASS = re.compile(r'^(?:NATIVE_FULLBRIGHT|FULLBRIGHT_STATE)_PASS CHECKS=(\d+)$')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def braced_block(text, brace):
    if text[brace] != '{':
        raise ValueError('expected function body')
    depth, state, escaped, index = 0, 'code', False, brace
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
        elif char == '/' and following == '/':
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
            if not depth:
                return index + 1
        index += 1
    raise ValueError('unterminated function body')


def extract_definition(text, name, return_type):
    signature = re.compile(r'(?m)^(?:static\s+)?' + re.escape(return_type) +
        r'\s+' + re.escape(name) + r'\s*\([^;]*?\)\s*\{')
    matches = list(signature.finditer(text))
    if len(matches) != 1:
        raise ValueError('expected one production definition for ' + name)
    match = matches[0]
    brace = text.find('{', match.start(), match.end())
    return text[match.start():braced_block(text, brace)]


def compile_run(command, label, timeout=90):
    result = subprocess.run(command, capture_output=True, text=True,
                            timeout=timeout)
    if result.returncode:
        raise RuntimeError(label + ' failed:\n' + result.stdout + result.stderr)
    lines = result.stdout.splitlines()
    if len(lines) != 1:
        raise ValueError(label + ' produced unexpected output: ' + result.stdout)
    match = PASS.fullmatch(lines[0])
    if match is None:
        raise ValueError(label + ' produced unexpected output: ' + result.stdout)
    return int(match.group(1)), result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    tool_spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(tool_spec)
    tool_spec.loader.exec_module(host_tools)
    if args.host_compiler:
        compiler = host_tools.host_compiler(args.host_compiler)
        compiler_command = host_tools.host_compiler_command(compiler)
    else:
        try:
            compiler = host_tools.host_compiler()
            compiler_command = host_tools.host_compiler_command(compiler)
        except ValueError:
            zig = shutil.which('zig')
            if not zig:
                raise
            compiler = Path(zig)
            compiler_command = host_tools.host_compiler_command(compiler)

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-fullbright-', dir=out))
    texture_exe = work / 'fullbright-texture.exe'
    state_exe = work / 'fullbright-state.exe'
    texture_command = compiler_command + ['-std=c99', '-O2', '-ffreestanding',
        '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'src'),
        str(ROOT / 'src/renderer/r_native_texture.c'),
        str(ROOT / 'src/renderer/native/nq_texture.c'),
        str(TEXTURE_FIXTURE), '-o', str(texture_exe)]
    built = subprocess.run(texture_command, capture_output=True, text=True,
                           timeout=90)
    if built.returncode:
        raise RuntimeError('fullbright texture compile failed:\n' +
                           built.stdout + built.stderr)
    texture_checks, texture_output = compile_run([str(texture_exe)],
                                                  'fullbright texture fixture')

    source = production_source(ROOT)
    # NB-16: TMU0 sampler helpers moved to their own TU.
    sampler_source = SAMPLER_SOURCE.read_text(encoding='utf-8')
    entity_source = ENTITY_SOURCE.read_text(encoding='utf-8')
    functions = {
        'frame_world_grade_histogram_add': extract_definition(
            source, 'frame_world_grade_histogram_add', 'uint32_t'),
        'frame_tmu0_clamp_mode': extract_definition(
            sampler_source, 'frame_tmu0_clamp_mode', 'void'),
        'frame_tmu0_filter_mode': extract_definition(
            sampler_source, 'frame_tmu0_filter_mode', 'void'),
        'frame_tmu0_sampler_invalidate': extract_definition(
            sampler_source, 'frame_tmu0_sampler_invalidate', 'void'),
        'frame_use_textured_pipeline_mode': extract_definition(
            source, 'frame_use_textured_pipeline_mode', 'void'),
        'frame_use_textured_pipeline': extract_definition(
            source, 'frame_use_textured_pipeline', 'void'),
        'frame_use_single_tmu_lightmap_pipeline': extract_definition(
            source, 'frame_use_single_tmu_lightmap_pipeline', 'void'),
        'frame_use_fullbright_pipeline': extract_definition(
            source, 'frame_use_fullbright_pipeline', 'void'),
        'frame_use_alias_pipeline': extract_definition(
            source, 'frame_use_alias_pipeline', 'void'),
        'frame_p8_fullbright_side_for_view': extract_definition(
            source, 'frame_p8_fullbright_side_for_view', 'uint32_t'),
        'frame_p8_fullbright_scratch_allocate': extract_definition(
            source, 'frame_p8_fullbright_scratch_allocate', 'int'),
        'frame_p8_fullbright_size_blocked': extract_definition(
            source, 'frame_p8_fullbright_size_blocked', 'int'),
        'frame_p8_fullbright_recover': extract_definition(
            source, 'frame_p8_fullbright_recover', 'int'),
        'frame_world_fullbright_p8_download': extract_definition(
            source, 'frame_world_fullbright_p8_download', 'int'),
    }
    world_grade = extract_definition(source, 'frame_world_grade_prepare', 'void')
    compact_world_grade = re.sub(r'\s+', '', world_grade)
    if 'shaded_texels+=frame_world_grade_histogram_add(pixels,texels,histogram)' not in compact_world_grade or \
            'frame_world_grade_weights_normalize(histogram,shaded_texels)' not in compact_world_grade or \
            'histogram,R_NATIVE_WORLD_GRADE_SHADED_COLORS,VID_GRADES' not in compact_world_grade:
        raise ValueError('world lightmap fit must use shaded non-fullbright texels')
    if STATE_FIXTURE.read_text(encoding='utf-8').count(FUNCTION_MARKER) != 1:
        raise ValueError('expected one production state insertion marker')
    state_source = STATE_FIXTURE.read_text(encoding='utf-8').replace(
        FUNCTION_MARKER, '\n\n'.join(functions.values()))
    generated_state = work / 'fullbright-state.c'
    generated_state.write_text(state_source, encoding='utf-8')
    state_command = compiler_command + ['-std=gnu89', '-O2', '-Wall', '-Wextra',
        '-Werror', str(generated_state), '-o', str(state_exe)]
    built = subprocess.run(state_command, capture_output=True, text=True,
                           timeout=90)
    if built.returncode:
        raise RuntimeError('fullbright state compile failed:\n' +
                           built.stdout + built.stderr)
    state_checks, state_output = compile_run([str(state_exe)],
                                              'fullbright state fixture')

    frame_source = extract_definition(source, 'frame_triangle', 'int')
    base_draw = frame_source.find(
        'frame_submit_triangle_profiled(&vertices[0], &vertices[1], &vertices[2]);')
    if base_draw < 0:
        base_draw = frame_source.find(
            'frame_submit_triangle(&vertices[0], &vertices[1], &vertices[2]);')
    mask_draw = frame_source.find(
        'frame_submit_triangle_profiled(&fullbright_vertices[0]')
    if mask_draw < 0:
        mask_draw = frame_source.find(
            'frame_submit_triangle(&fullbright_vertices[0]')
    restore = frame_source.find('frame_use_textured_pipeline_mode(lightmapped, 0, multipass, opaque_lightmap_base);',
                                mask_draw)
    if min(base_draw, mask_draw, restore) < 0 or not base_draw < mask_draw < restore:
        raise ValueError('BSP fullbright pass must follow base and restore textured state')
    alias_segment = (entity_source
                     if 'int R_NativeFrameDrawAliasTriangles(' in entity_source
                     else source)
    alias_draw = alias_segment[alias_segment.find('int R_NativeFrameDrawAliasTriangles('):]
    alias_mask = alias_draw.find('frame_use_fullbright_pipeline(fullbright_paletted,')
    alias_restore = alias_draw.find('frame_use_alias_pipeline();', alias_mask)
    if alias_mask < 0 or alias_restore < 0 or alias_mask >= alias_restore:
        raise ValueError('alias fullbright pass must restore alias pipeline')
    retire_mark = frame_source.find(
        'r_native_frame_fullbright_p8_scratch_in_flight = 1;', mask_draw)
    retire_guard = frame_source.rfind(
        'if (r_native_frame_world_fullbright_p8)', mask_draw, retire_mark)
    if retire_mark < mask_draw or retire_guard < mask_draw or \
            retire_mark >= restore:
        raise ValueError('P8 scratch must be marked in flight after its mask draw')
    if 'r_native_frame_fullbright_failed_sizes = 0U;' not in extract_definition(
            source, 'frame_render', 'int'):
        raise ValueError('fullbright reservations must rearm in each rendered frame')

    report = {
        'passed': True,
        'scope': ('actual loaded texture_t mip-mask converter and actual ' +
                  'Glide state functions compiled with host stubs; checks ' +
                  'palette indices, crop wrapping, all four mips, mask ' +
                  'invariance across light values, failure atomicity, depth ' +
                  'state restoration, and BSP/alias pass ordering; no GPU'),
        'textureChecks': texture_checks,
        'stateChecks': state_checks,
        'compilerSha256': sha(compiler.read_bytes()),
        'compiler': str(compiler),
        'textureCommand': texture_command,
        'stateCommand': state_command,
        'frameSourceSha256': sha(source.encode('utf-8')),
        'samplerSourceSha256': sha(sampler_source.encode('utf-8')),
        'productionStateFunctionsSha256': {
            name: sha(function.encode('utf-8'))
            for name, function in functions.items()},
        'textureFixtureSha256': sha(TEXTURE_FIXTURE.read_bytes()),
        'stateFixtureSha256': sha(STATE_FIXTURE.read_bytes()),
        'outputs': [texture_output.strip(), state_output.strip()],
    }
    target = work / 'native-fullbright-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native fullbright fixtures PASS: texture=%d state=%d report=%s' %
          (texture_checks, state_checks, target))


if __name__ == '__main__':
    main()
