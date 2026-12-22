"""Exercise production TMU sampler-state tracking for world and brush binds."""
import argparse
import importlib.util
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
SAMPLER_SOURCE = ROOT / 'src/renderer/r_native_tmu0_sampler.c'
ENTITY_SOURCE = ROOT / 'src/renderer/r_native_entity.c'
FIXTURE = ROOT / 'tools/tests/native/sampler-state.c'
MARKER = '/* PRODUCTION_SAMPLER_STATE_HELPERS_INSERTED_HERE */'


def require(condition, message):
    if not condition:
        raise ValueError(message)


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def source_checks(source, sampler_source, entity_source, oracle):
    checks = 0
    # NB-16: TMU0 writes now live in the sampler TU; the aggregate source
    # covers it, so census it once.
    combined = source
    clamp_calls = re.findall(r'\bgrTexClampMode\s*\(\s*([^,]+)', combined)
    filter_calls = re.findall(r'\bgrTexFilterMode\s*\(\s*([^,]+)', combined)
    require(sorted(clamp_calls) == ['GR_TMU0', 'GR_TMU1'] and
            sorted(filter_calls) == ['GR_TMU0', 'GR_TMU1'],
            'all TMU0 clamp/filter writes must pass through the state shadow')
    checks += 1

    clamp = oracle.function(sampler_source, 'frame_tmu0_clamp_mode', 'void')
    filter_mode = oracle.function(sampler_source, 'frame_tmu0_filter_mode', 'void')
    invalidate = oracle.function(sampler_source, 'frame_tmu0_sampler_invalidate', 'void')
    managed_source = oracle.function(source, 'frame_gu_texture_source', 'void')
    binder = oracle.function(source, 'frame_world_texture_source', 'void')
    world_sampler = oracle.function(source, 'frame_world_texture_sampler', 'void')
    world_lod_bias = oracle.function(
        sampler_source, 'frame_world_texture_lod_bias', 'void')
    lightmap = oracle.function(source, 'frame_bind_lightmap', 'void')
    textured_pipeline = oracle.function(
        source, 'frame_use_textured_pipeline_mode', 'void')
    alias_allocate = oracle.function(
        entity_source, 'frame_alias_skin_allocate', 'GrMipMapId_t')
    require('!r_native_frame_tmu0_clamp_known' in clamp and
            'r_native_frame_tmu0_s_clamp != s' in clamp and
            'r_native_frame_tmu0_t_clamp != t' in clamp and
            'grTexClampMode(GR_TMU0, s, t);' in clamp,
            'clamp shadow must write unknown or changed state only')
    require('!r_native_frame_tmu0_filter_known' in filter_mode and
            'r_native_frame_tmu0_min_filter != min_filter' in filter_mode and
            'r_native_frame_tmu0_mag_filter != mag_filter' in filter_mode and
            'grTexFilterMode(GR_TMU0, min_filter, mag_filter);' in filter_mode,
            'filter shadow must write unknown or changed state only')
    require('r_native_frame_tmu0_clamp_known = 0;' in invalidate and
            'r_native_frame_tmu0_filter_known = 0;' in invalidate,
            'context invalidation must clear both tracked state groups')
    checks += 3

    require('bilinear ? GR_TEXTUREFILTER_BILINEAR :' in world_sampler and
            'GR_TEXTUREFILTER_POINT_SAMPLED' in world_sampler and
            'frame_tmu0_clamp_mode(GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);' in world_sampler and
            'frame_tmu0_filter_mode(filter, filter);' in world_sampler and
            'frame_world_texture_lod_bias();' in world_sampler,
            'the BSP sampler must select filtering and reapply cached LOD bias')
    checks += 1

    gu_bind = binder.find('frame_gu_texture_source(handle)')
    gu_path = binder[gu_bind:] if gu_bind >= 0 else ''
    tail_end = binder.find('} else if')
    tail_path = binder[:tail_end] if tail_end >= 0 else binder
    require(gu_bind >= 0 and
            0 <= gu_path.find('frame_world_texture_sampler(bilinear);'),
            'ordinary Gu BSP binds must restore their requested sampler')
    require('guTexSource(handle);' in managed_source and
            'frame_tmu0_lod_bias_invalidate();' in managed_source and
            len(re.findall(r'\bguTexSource\s*\(', source)) == 1,
            'all managed binds must invalidate the LOD-bias shadow after sourcing')
    require(0 <= tail_path.find('grTexMipMapMode(') <
            tail_path.find('frame_world_texture_sampler(bilinear);') <
            tail_path.find('grTexSource('),
            'tail BSP binds must establish mip and shared sampler state before sourcing')
    require('frame_world_texture_lod_bias();' in binder and
            'if (!frame_finite((double)bias)) bias = 0.0f;' in world_lod_bias and
            'bias < -8.0f' in world_lod_bias and
            'bias > 7.75f' in world_lod_bias and
            'r_native_frame_tmu0_lod_bias != bias' in world_lod_bias and
            'grTexLodBiasValue(GR_TMU0, bias);' in world_lod_bias and
            'r_native_frame_tmu0_lod_bias_known = 1;' in world_lod_bias and
            'r_native_frame_tmu0_lod_bias_known = 0;' in invalidate,
            'BSP LOD bias must be finite, Glide-range bounded, cached and reset with TMU state')
    require('entry->lod_dither' in tail_path and
            'GR_MIPMAP_NEAREST_DITHER' in tail_path and 'FXFALSE' in tail_path,
            'raw-tail world texture binds must restore dithered nearest-mip selection without LOD blending')
    require('if (!r_native_bsp_lod_bias_registered)' in source and
            'Cvar_RegisterVariable(&r_native_bsp_lod_bias);' in source and
            '"r_native_bsp_lod_bias", "0"' in source,
            'the BSP LOD-bias control must be registered with Quake cvars')
    checks += 3

    face_draw = oracle.function(source, 'frame_triangle', 'int')
    masked_draw = oracle.function(source, 'frame_draw_masked_light', 'int')
    require('frame_world_texture_source(mipmap, 1);' in face_draw and
            'frame_world_texture_sampler(1);' in face_draw and
            'frame_world_texture_source(fullbright_mipmap, 1);' in face_draw and
            'frame_world_texture_sampler(1);' in masked_draw,
            'BSP diffuse and fullbright draws must reapply bilinear sampling after state changes')
    checks += 1

    alias_branch = textured_pipeline.find('if (opaque_alias)')
    alias_restore = textured_pipeline.find(
        'frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR', alias_branch)
    require(alias_branch >= 0 and alias_restore > alias_branch and
            'GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR,' in alias_allocate,
            'alias skin pipelines and allocations must use bilinear filtering')
    checks += 1

    clamp_switch = lightmap.find('frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP')
    lightmap_filter = lightmap.find(
        'frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR')
    invalidate_bind = lightmap.find(
        'r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;')
    require(0 <= lightmap.find('if (tmu == GR_TMU0)') < clamp_switch <
            lightmap_filter < invalidate_bind,
            'one-TMU lightmaps must clamp, select bilinear filtering, then invalidate the cached world source')
    require('r_native_frame_tmu_count >= 2U ? GR_TMU1 : GR_TMU0' in lightmap,
            'two-TMU lightmaps must bind TMU1 without changing TMU0 state')
    checks += 2

    start = oracle.function(source, 'R_NativeFrameStart',
                            'r_native_life_result_t')
    lightmap_block = oracle.function(source, 'frame_lightmap_gu_block', 'int')
    open_context = start.find('grSstWinOpen(')
    allow_lod_dither = start.find(
        'grHints(GR_HINT_ALLOW_MIPMAP_DITHER, FXTRUE);')
    initial_mipmap_mode = start.find(
        'grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);')
    require(0 <= open_context < allow_lod_dither < initial_mipmap_mode,
            'the owned frame must allow LOD dithering after opening its Glide context')
    checks += 1
    require('GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR,' in lightmap_block,
            'lightmap allocations must describe bilinear sampling')
    require('grTexFilterMode(GR_TMU1, GR_TEXTUREFILTER_BILINEAR,' in start and
            'GR_TEXTUREFILTER_BILINEAR);' in start,
            'TMU1 must retain bilinear sampling for dedicated lightmaps')
    checks += 2

    upload = oracle.function(source, 'frame_texture_upload', 'int')
    crop_upload = oracle.function(source, 'frame_texture_stream_crop', 'int')
    allocation = upload.find('frame_texture_allocate(')
    fullbright_scratch = oracle.function(
        source, 'frame_p8_fullbright_scratch_allocate', 'int')
    world_uploads = re.findall(
        r'frame_texture_upload_profiled\(texture,\s*surface,\s*&mipmap,\s*'
        r'&fullbright_mipmap,\s*&fullbright_fallback,\s*1\)', face_draw)
    require('mipmap_mode = small_lod == large_lod ? GR_MIPMAP_DISABLE :' in upload and
            'lod_dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST;' in upload and
            allocation >= 0 and
            'mipmap_mode, small_lod, large_lod, aspect,' in upload[allocation:] and
            'GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,' in upload[allocation:] and
            'GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,' in upload[allocation:] and
            '0.0f, FXFALSE' in upload[allocation:] and
            '(!lod_probe || r_native_texture_lod_probe_dither.value != 0.0f)' in upload and
            '!r_native_frame_texture_oracle_selected' in upload and
            'r_native_texture_oracle.value == 0.0f' in upload and
            len(world_uploads) == 3 and
            re.search(r'frame_texture_upload\(texture,\s*surface,\s*&draw->mipmap,\s*'
                      r'NULL,\s*NULL,\s*1\)', masked_draw) and
            'lod_dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST' in fullbright_scratch and
            'compact ? 2.0f : 0.0f, FXFALSE' in fullbright_scratch and
            '0.0f, FXFALSE' in upload,
            'mipmapped BSP base and emissive textures must use one-pass LOD dithering while diagnostic uploads stay isolated')
    checks += 1
    require('if (!r_native_texture_lod_probe_dither_registered)' in source and
            'Cvar_RegisterVariable(&r_native_texture_lod_probe_dither);' in source and
            '"r_native_texture_lod_probe_dither", "0"' in source,
            'the LOD-label diagnostic override must be registered with a disabled default')
    checks += 1
    require('slot->lod_dither == (uint8_t)(lod_dither != 0)' in crop_upload and
            'GR_MIPMAP_NEAREST_DITHER' in crop_upload and
            'different mip-selection mode requires a new managed handle' in crop_upload,
            'streamed crop textures must preserve their selected LOD mode across cache reuse')
    checks += 1

    stop = oracle.function(source, 'frame_stop_device', 'int')
    require(start.count('frame_tmu0_sampler_invalidate();') == 2,
            'frame startup must invalidate sampler shadow around Glide context creation')
    shutdown = stop.find('grGlideShutdown();')
    invalidation = stop.find('frame_tmu0_sampler_invalidate();', shutdown)
    require(shutdown >= 0 and invalidation > shutdown,
            'frame shutdown must invalidate sampler shadow after Glide closes')
    checks += 2
    return checks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    source = production_source(ROOT)
    sampler_source = SAMPLER_SOURCE.read_text(encoding='utf-8')
    entity_source = ENTITY_SOURCE.read_text(encoding='utf-8')
    oracle = module('test-native-texture-oracle')
    checks = source_checks(source, sampler_source, entity_source, oracle)
    helpers = oracle.function(source, 'frame_finite', 'int') + '\n\n' + \
        '\n\n'.join(oracle.function(sampler_source, name, 'void') for name in (
        'frame_world_texture_lod_bias', 'frame_tmu0_clamp_mode',
        'frame_tmu0_filter_mode',
        'frame_tmu0_sampler_invalidate', 'frame_tmu0_lod_bias_invalidate')) + \
        '\n\n' + '\n\n'.join(oracle.function(source, name, 'void') for name in (
        'frame_gu_texture_source',
        'frame_world_texture_sampler',
        'frame_world_texture_source', 'frame_bind_lightmap'))
    fixture = FIXTURE.read_text(encoding='utf-8')
    require(fixture.count(MARKER) == 1,
            'expected one production sampler helper insertion marker')
    generated = fixture.replace(MARKER, helpers)

    if args.host_compiler:
        compiler = [str(args.host_compiler)]
    else:
        zig = shutil.which('zig')
        gcc = shutil.which('gcc') or shutil.which('cc')
        if zig:
            compiler = [zig, 'cc']
        elif gcc:
            compiler = [gcc]
        else:
            raise ValueError('install Zig/GCC or pass --host-compiler')
    work = Path(tempfile.mkdtemp(prefix='native-sampler-state-'))
    try:
        generated_source = work / 'sampler-state.c'
        executable = work / 'sampler-state-test.exe'
        generated_source.write_text(generated, encoding='utf-8')
        compiled = subprocess.run(
            [*compiler, '-std=c89', '-O2', '-Wall', '-Wextra', '-Werror',
             str(generated_source), '-o', str(executable)],
            capture_output=True, text=True, timeout=90)
        require(compiled.returncode == 0,
                'host C89 compile failed (exit ' + str(compiled.returncode) +
                ', source ' + str(generated_source) + '):\n' +
                compiled.stdout + compiled.stderr)
        result = subprocess.run([str(executable)], capture_output=True, text=True,
                                timeout=30)
        require(result.returncode == 0 and
                re.fullmatch(r'NATIVE_SAMPLER_STATE_HOST_PASS checks=[1-9][0-9]*',
                             result.stdout.strip()),
                'production sampler state fixture failed:\n' +
                result.stdout + result.stderr)
    finally:
        shutil.rmtree(work)
    print('Native TMU sampler-state pass: source_checks=' + str(checks) +
          ' ' + result.stdout.strip())


if __name__ == '__main__':
    main()
