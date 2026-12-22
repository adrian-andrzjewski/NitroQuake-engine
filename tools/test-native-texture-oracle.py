"""Verify the opt-in Glide texture oracle route and its production RGB565 math."""
import argparse
import importlib.util
from pathlib import Path
import re
import subprocess
import tempfile
from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
FIXTURE = ROOT / 'tools/tests/native/texture-oracle.c'
MARKER = '/* PRODUCTION_TEXTURE_ORACLE_HELPERS_INSERTED_HERE */'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def module(name):
    path = ROOT / 'tools' / (name + '.py')
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), path)
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def block(text, brace):
    """Return a balanced C block, ignoring braces in comments and strings."""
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
                    return text[brace:index + 1]
        index += 1
    raise ValueError('unterminated C block')


def function(text, name, return_type):
    signature = re.compile(
        r'(?m)^(?:static\s+)?' + re.escape(return_type) + r'\s+'
        + re.escape(name) + r'\s*\([^;]*?\)\s*\{')
    matches = list(signature.finditer(text))
    require(len(matches) == 1, 'expected one production function: ' + name)
    match = matches[0]
    brace = text.find('{', match.start(), match.end())
    return text[match.start():brace] + block(text, brace)


def source_checks(source):
    checks = 0
    require('cvar_t r_native_texture_oracle = '
            '{"r_native_texture_oracle", "0"};' in source,
            'oracle cvar must default off')
    checks += 1
    require('static cvar_t r_native_texture_oracle_face = {\n'
            '    "r_native_texture_oracle_face", "0"\n};' in source,
            'oracle face selector must default to automatic selection')
    checks += 1

    start = function(source, 'R_NativeFrameStart', 'r_native_life_result_t')
    require('r_native_texture_oracle_done = 0;' in start and
            'Cvar_RegisterVariable(&r_native_texture_oracle);' in start and
            'if (!r_native_texture_oracle_registered)' in start,
            'oracle cvar registration/reset is missing from frame startup')
    checks += 1
    require('if (!r_native_texture_oracle_face_registered)' in start and
            'Cvar_RegisterVariable(&r_native_texture_oracle_face);' in start,
            'oracle face-selector cvar registration is missing from frame startup')
    checks += 1
    require(0 <= start.find('mib != 1 && mib != 2 && mib != 4') <
            start.find('if (capability_failure)') < start.find('grSstWinOpen('),
            'invalid reported capacities must be rejected before opening Glide')
    open_guard = start.find('if (!frame_check_video_size() || !frame_check_texture_memory(config))')
    require(open_guard >= 0, 'a newly opened Glide context must validate mode and texture memory')
    guard_body = block(start, start.index('{', open_guard))
    require(0 <= start.find('grSstWinOpen(') <
            open_guard <
            start.find('frame_texture_cache_reset(0, "device-open")') and
            'frame_stop_device(owner);' in guard_body and 'return R_NATIVE_LIFE_BACKEND;' in guard_body,
            'an inconsistent mode or aperture must close Glide before any frame allocation')
    checks += 2

    triangle = function(source, 'frame_triangle', 'int')
    face_selector = function(source,
            'frame_texture_oracle_face_matches', 'int')
    require('target == 0.0f' in face_selector and
            'target > 0.0f && target <= 65535.0f' in face_selector and
            'target == (float)surface_index' in face_selector,
            'face selector must allow automatic or bounded exact-face selection')
    checks += 1
    required_gates = (
        'r_native_texture_oracle.value != 0.0f',
        '!r_native_texture_oracle_done',
        'frame_texture_oracle_face_matches(surface_index)',
        'r_native_frame_tmu_count <= 2U',
        '!sink->brush_model', '!sky', '!turbulent',
        "texture->name[0] != '{'", '!oracle_view->cropped',
        'oracle_view->width == texture->width',
        'oracle_view->height == texture->height')
    for gate in required_gates:
        require(gate in triangle, 'oracle face-selection gate missing: ' + gate)
        checks += 1
    require(triangle.find('frame_lightmap_upload_profiled(surface') <
            triangle.find('frame_texture_upload_profiled(texture, surface') <
            triangle.find('r_native_frame_texture_oracle_selected = 1;'),
            'selection must follow production base/lightmap preparation')
    require('if (r_native_frame_texture_oracle_selected) return 1;' in triangle,
            'selected diagnostic face must stop ordinary triangle submission')
    require('r_native_frame_tmu_count != 1U ||' in triangle and
            triangle.find('frame_texture_oracle_prepare_base_reference(texture,') <
            triangle.find('frame_texture_oracle_repeat_samples(') and
            'frame_texture_oracle_repeat_samples(' in triangle,
            'one-TMU selection must refresh the base reference before edge checks')
    checks += 3

    base_reference = function(source,
            'frame_texture_oracle_prepare_base_reference', 'int')
    require('format != GR_TEXFMT_RGB_565' in base_reference and
            'R_NativeTexturePrepare(texture, storage_bytes' in base_reference,
            'repeat-edge checks must use a freshly prepared diffuse RGB565 reference')
    checks += 1

    upload = function(source, 'frame_texture_upload', 'int')
    guard = 'if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)'
    require(0 <= upload.find('frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,') <
            upload.find(guard),
            'a later base texture must still get its first reservation attempt')
    require('r_native_texture_oracle.value != 0.0f' in upload and
            'R_NativeTexturePrepare(texture, storage_bytes' in upload,
            'the opt-in repeat oracle must prepare RGB565 references on cache hits and misses')
    reset_guard = ('if (!frame_texture_cache_reset(1, "texture-allocation-failed"))\n'
                   '            return 0;')
    retry = None
    for position in [m.start() for m in re.finditer(re.escape(guard), upload)]:
        candidate = block(upload, upload.index('{', position))
        if 'frame_texture_cache_reset(1, "texture-allocation-failed")' in candidate:
            retry = candidate
            break
    require(retry is not None,
            'base allocation failure must keep its arena-reset recovery block')
    require(upload.index('frame_world_texture_retry(texture,') <
            upload.index('frame_texture_cache_reset(1, "texture-allocation-failed")'),
            'owned LRU eviction must be attempted before the arena reset')
    require(0 <= retry.find(reset_guard) <
            retry.find('frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,') <
            retry.find('if (handle == GR_NULL_MIPMAP_HANDLE)\n'
                       '            r_native_frame_base_retry_failed = 1;'),
            'base reset must be suppressed after the empty-arena retry fails')
    checks += 1
    render = function(source, 'frame_render', 'int')
    require(0 <= render.find('r_native_frame_base_retry_failed = 0;') <
            render.find('frame_render_scene_with_fp(&sink)'),
            'base reset recovery must reopen before rendering the next frame')
    visit = function(source, 'frame_flush_face_batch', 'int')
    require(0 <= visit.find('draw.base_failed = 0;') <
            visit.find('R_NativeBSP_VisitGlideFace(') and
            'textured = texture != NULL && !draw->base_failed;' in triangle and
            'draw->base_failed = 1;' in triangle,
            'flat fallback must be limited to the current face')
    checks += 5

    draw = function(source, 'frame_texture_oracle_draw', 'int')
    require(re.search(r'frame_texture_upload\(texture,\s*surface,\s*'
                      r'&base_mipmap,\s*NULL,\s*NULL,\s*0\)', draw) and
            re.search(r'frame_lightmap_upload\(surface,\s*texture,\s*'
                      r'&lightmap,\s*&uploaded,\s*NULL\)', draw),
            'oracle must re-upload through production base and lightmap paths')
    checks += 1
    repeat_draw = function(source, 'frame_texture_oracle_draw_repeat', 'void')
    require(0 <= repeat_draw.find('frame_bind_lightmap(lightmap);') <
            repeat_draw.find('frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR') <
            repeat_draw.find('frame_world_texture_source(mipmap, 0);') <
            repeat_draw.find('frame_texture_oracle_patch_at(0, 48,') and
            'frame_tmu0_clamp_mode(' not in repeat_draw,
            'repeat probe must force stale sampler state through the lightmap-to-world bind')
    require(all(call in repeat_draw for call in (
            'frame_texture_oracle_patch_at(0, 48,',
            'frame_texture_oracle_patch_at(40, 48,',
            'frame_texture_oracle_patch_at(80, 48,',
            'frame_texture_oracle_patch_at(120, 48,')),
            'repeat probe must capture origin and period samples on both axes')
    checks += 2
    dual_draw = function(source, 'frame_texture_oracle_draw_dual', 'void')
    require('frame_use_textured_pipeline_mode(1, 0, 0, 1);' in dual_draw and
            'frame_world_texture_source(base_mipmap, 0);' in dual_draw and
            'frame_bind_lightmap(lightmap);' in dual_draw and
            'GR_TEXTURECOMBINE_OTHER' in dual_draw and 'grHints(' not in dual_draw,
            'dual oracle must use production bindings, combining, and startup hints')
    require(0 <= start.find('grSstQueryHardware(&hwconfig)') <
            start.find('grSstWinOpen(') <
            start.find('grHints(GR_HINT_STWHINT, GR_STWHINT_ST_DIFF_TMU1);'),
            'startup must install the split TMU coordinates after opening the context')
    dual_samples = re.findall(r'frame_texture_oracle_draw_dual\(base_mipmap, lightmap, '
                              r'(\d+), s, t, (high|low)_s, \2_t, ([01])\);', draw)
    require(dual_samples == [('48', 'high', '0'), ('88', 'high', '1'),
                            ('128', 'low', '0'), ('168', 'low', '1')],
            'dual patches must isolate TMU1 and combine it with fixed base coordinates')
    checks += 3
    mip_probe = function(source, 'frame_texture_oracle_mip_probe', 'int')
    mip_shape_probe = function(source, 'frame_texture_oracle_mip_probe_shape', 'int')
    require('frame_texture_oracle_mip_probe_shape(256U, 256U, 96,' in mip_probe and
            'frame_texture_oracle_mip_probe_shape(256U, 32U, 144,' in mip_probe and
            'frame_texture_oracle_mip_probe_shape(32U, 256U, 192,' in mip_probe,
            'mip oracle must exercise square, 8:1, and 1:8 texture shapes')
    require('"ARGB1555-1x1", GR_TEXFMT_ARGB_1555' in mip_probe and
            '"ARGB1555-8x1", GR_TEXFMT_ARGB_1555' in mip_probe and
            '"ARGB1555-1x8", GR_TEXFMT_ARGB_1555' in mip_probe,
            'mip oracle must sample masked ARGB1555 chains for all texture axes')
    mip_patch = function(source, 'frame_texture_oracle_mip_patch', 'void')
    require('vary_t ? 0.0f : span' in mip_patch and
            'vary_t ? span : 0.0f' in mip_patch and
            'float span = 32.0f * texel_footprint;' in mip_patch and
            'frame_texture_oracle_mip_patch(8 + (int)level * 40, patch_y,' in
            mip_shape_probe,
            'mip oracle must scale mip samples on both texture axes')
    require('enum { mip_sample_count = 9U };' in mip_shape_probe and
            '1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f' in
            mip_shape_probe and
            'mip_lower_lod[level], mip_upper_lod[level], actual[level]' in
            mip_shape_probe,
            'mip oracle must sample exact levels and intermediate footprints')
    require(0 <= mip_shape_probe.find(
                'if (!frame_texture_cache_reset(1, "texture-mip-oracle-start"))') <
            mip_shape_probe.find('frame_texture_upload(texture, &surface, &mipmap, NULL, NULL, 0)') <
            mip_shape_probe.find('frame_world_texture_source(mipmap, 0);'),
            'mip probe must upload and bind through production world-texture paths')
    require('grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);' in mip_shape_probe and
            'GR_TEXTUREFILTER_POINT_SAMPLED' in mip_shape_probe and
            'grTexLodBiasValue(GR_TMU0, 0.0f);' in mip_shape_probe,
            'mip probe must use the production nearest-mip/point-sample state')
    require('texture->name[0] = \'{\';' in mip_shape_probe and
            'r_native_frame_p8_fullbright_supported = 0;' in mip_shape_probe and
            'r_native_frame_p8_fullbright_supported = p8_fullbright_supported;' in mip_shape_probe and
            'GR_CMP_GREATER' in mip_shape_probe and
            'stage=alpha-map' in mip_shape_probe and
            'frame_texture_oracle_1555_to_565(expected[level])' in mip_shape_probe and
            'frame_texture_oracle_green_patch(8 + (int)level * 40, patch_y);' in mip_shape_probe and
            'grBufferClear(' not in mip_shape_probe,
            'ARGB1555 probe must verify keyed alpha without clearing prior LFB samples')
    require('grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER' in mip_shape_probe and
            'frame_texture_oracle_nearest_choice_matches(expected_565,' in
            mip_shape_probe and
            'if (cache_reset && !frame_texture_cache_reset(1,' in mip_shape_probe and
            'texture-mip-oracle-end"))' in mip_shape_probe,
            'mip probe must verify nearest-only LFB samples and retire its temporary texture')
    nearest_choice = function(source,
            'frame_texture_oracle_nearest_choice_matches', 'int')
    require('lower_lod > 3U' in nearest_choice and
            'upper_lod > 3U' in nearest_choice and
            'upper_lod != lower_lod' in nearest_choice,
            'mip transition verifier must admit either adjacent level, never a blend')
    checks += 9
    bank_probe = function(source, 'frame_texture_oracle_banks', 'void')
    require(0 <= bank_probe.find('r_native_frame_tmu_count != 2U') <
            bank_probe.find('if (!frame_texture_cache_reset(1, "texture-bank-oracle-start"))') <
            bank_probe.find('frame_texture_oracle_reserve('),
            'bank diagnostics must check the context and drain before reserving scratch')
    require(0 <= draw.find('if (r_native_texture_oracle.value == 2.0f)\n'
                          '        frame_texture_oracle_banks();') <
            draw.rfind('frame_texture_oracle_forget_state();'),
            'bank diagnostics must remain opt-in and use ordinary oracle cleanup')
    checks += 2
    wrapper = function(source, 'frame_use_textured_pipeline', 'void')
    require('frame_use_textured_pipeline_mode(lightmapped, 0, 0, 0);' in wrapper,
            'oracle reset must select the ordinary textured pipeline')
    checks += 1
    pipeline = function(source, 'frame_use_textured_pipeline_mode', 'void')
    for state in ('grDepthBufferFunction(opaque_alias || opaque_lightmap_base ? GR_CMP_GEQUAL : GR_CMP_GREATER);',
                  'grDepthMask(FXTRUE);',
                  'grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,',
                  'grAlphaTestReferenceValue(0);',
                  'grAlphaTestFunction(GR_CMP_GREATER);'):
        require(state in pipeline,
                'normal textured pipeline reset is missing: ' + state)
        checks += 1
    reset_start = draw.find('frame_texture_oracle_patch(88,')
    reset_end = draw.find('Con_DPrintf("Glide: TEXTURE_ORACLE base_x=24',
                           reset_start)
    reset = draw[reset_start:reset_end]
    require(0 <= reset_start < reset_end and
            0 <= reset.find('r_native_frame_texture_pipeline = 255U;') <
            reset.find('frame_use_textured_pipeline(0);') <
            reset.find('grDepthMask(FXTRUE);'),
            'oracle must restore the normal depth/blend pipeline before logging')
    forget = function(source, 'frame_texture_oracle_forget_state', 'void')
    for state in ('r_native_frame_texture_pipeline = 255U;',
                  'r_native_frame_overlay_pipeline = 255U;',
                  'r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;',
                  'r_native_frame_bound_lightmap = NULL;',
                  'r_native_frame_gamma_valid = 0;'):
        require(state in forget,
                'oracle must invalidate the normal state shadow: ' + state)
        checks += 1
    require('grCullMode(GR_CULL_DISABLE);' in draw and
            draw.find('grCullMode(GR_CULL_DISABLE);') <
            draw.find('frame_texture_oracle_draw_texture(base_mipmap'),
            'oracle must explicitly use the renderer baseline cull mode')
    checks += 2
    draw_texture = function(source, 'frame_texture_oracle_draw_texture', 'void')
    require('frame_world_texture_source(mipmap, 0);' in draw_texture and
            'frame_bind_lightmap(lightmap);' in draw_texture and
            'frame_texture_oracle_patch(x, s, t, 0.0f, 0.0f);' in draw_texture,
            'oracle must bind a Glide texture and submit its sample patches')
    patch = function(source, 'frame_texture_oracle_patch_at', 'void')
    require(patch.count('frame_submit_triangle(') == 3,
            'oracle patch must use the production Glide triangle API')
    require('vertex[i].tmuvtx[1].sow = s1;' in patch and
            'vertex[i].tmuvtx[1].tow = t1;' in patch and
            'vertex[i].tmuvtx[1].oow = 1.0f;' in patch,
            'oracle patch must populate the independently routed TMU1 fields')
    patch_wrapper = function(source, 'frame_texture_oracle_patch', 'void')
    require('frame_texture_oracle_patch_at(x, 8, s, t, s1, t1);' in patch_wrapper,
            'legacy sample patches must share the generalized patch geometry')
    checks += 4

    require(re.search(r'base_coordinate_side\s*=\s*texture->width\s*>\s*'
                      r'texture->height\s*\?\s*\(uint32_t\)texture->width'
                      r'\s*:\s*\(uint32_t\)texture->height\s*;', draw) and
            'base_scale_s = frame_glide_uv_scale(base_coordinate_side);' in draw and
            'base_scale_t = base_scale_s;' in draw,
            'rectangular base-texture oracle coordinates must preserve aspect ratio')
    checks += 1

    present = function(source, 'R_NativeFramePresent', 'int')
    require(present.find('frame_texture_oracle_draw();') <
            present.find('frame_capture_lfb();') <
            present.find('grBufferSwap(1);'),
            'oracle draw and LFB capture must precede the buffer swap')
    checks += 1
    capture = function(source, 'frame_capture_lfb', 'int')
    require('r_native_lfb_capture.value == 0.0f' in capture and
            'r_native_lfb_capture_attempted' in capture,
            'LFB capture must remain default-off and one-shot')
    checks += 1

    for name, return_type in (('frame_stop_submissions', 'void'),
                              ('frame_release_map_references', 'void')):
        body = function(source, name, return_type)
        require('r_native_frame_texture_oracle_selected = 0;' in body and
                'r_native_frame_texture_oracle_surface = NULL;' in body and
                'r_native_frame_texture_oracle_texture = NULL;' in body,
                name + ' must drop borrowed oracle map references')
        checks += 1
    require('TEXTURE_ORACLE base_x=24 base_y=24' in draw and
            'light_x=64 light_y=24' in draw and
            'composite_x=104 composite_y=24' in draw and
            'TEXTURE_REPEAT_ORACLE width=%u height=%u' in draw and
            'mip_probe_passed = frame_texture_oracle_mip_probe();' in draw and
            'if (!mip_probe_passed)' in draw and
            'TEXTURE_ORACLE status=FAIL stage=mipmap' in draw,
            'mip-probe failure must fail the opt-in oracle before its success record')
    checks += 1
    return checks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    source = production_source(ROOT)
    source_count = source_checks(source)

    helpers = '\n\n'.join((
        function(source, 'frame_texture_shape', 'int'),
        function(source, 'frame_texture_oracle_face_matches', 'int'),
        function(source, 'frame_texture_oracle_prepare_base_reference', 'int'),
        function(source, 'frame_texture_oracle_pack565', 'uint16_t'),
        function(source, 'frame_texture_oracle_composite565', 'uint16_t'),
        function(source, 'frame_texture_oracle_1555_to_565', 'uint16_t'),
        function(source, 'frame_texture_oracle_repeat_contrast', 'int'),
        function(source, 'frame_texture_oracle_sample_matches', 'int'),
        function(source, 'frame_texture_oracle_nearest_choice_matches', 'int'),
        function(source, 'frame_texture_oracle_repeat_samples', 'int'),
        function(source, 'frame_check_texture_memory', 'int')))
    fixture = FIXTURE.read_text(encoding='utf-8')
    require(fixture.count(MARKER) == 1,
            'expected one production helper insertion marker')
    generated = fixture.replace(MARKER, helpers)

    assembler_tools = module('djgpp-assembler-tool')
    compiler_selector = module('native_host_test_compiler')
    compiler, host = compiler_selector.select_host_compiler(
        assembler_tools, args.host_compiler)
    with tempfile.TemporaryDirectory(prefix='native-texture-oracle-') as temporary:
        work = Path(temporary)
        generated_source = work / 'texture-oracle.c'
        executable = work / 'texture-oracle-test.exe'
        generated_source.write_text(generated, encoding='utf-8')
        command = [*compiler, '-std=c89', '-O2', '-Wall', '-Wextra', '-Werror',
                   str(generated_source), '-o', str(executable)]
        compiled = subprocess.run(command, capture_output=True, text=True,
                                  timeout=90)
        require(compiled.returncode == 0,
                'host C89 compile failed with ' + str(host) + ' (exit ' +
                str(compiled.returncode) + ')\ncommand: ' + repr(command) +
                '\n' + compiled.stdout + compiled.stderr)
        ran = subprocess.run([str(executable)], capture_output=True, text=True,
                             timeout=30)
        require(ran.returncode == 0 and
                ran.stdout.strip() == 'TEXTURE_ORACLE_HOST_PASS checks=23 startup_ranges=7 liquid_lods=3',
                'production texture helper oracle failed:\n' +
                ran.stdout + ran.stderr)
    print('Native texture oracle source pass: checks=' + str(source_count) +
          ' host_checks=23 startup_ranges=7 liquid_lods=3 compiler=' +
          host.name)


if __name__ == '__main__':
    main()
