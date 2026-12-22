"""Lock the native fog enable boundary at the frame/overlay seam.

Table fog begins before the 3D scene, is suspended only around sky draws
(and restored before non-sky geometry), ends before any 2D overlay, and
the frontend's grFog* vocabulary binds to the owned RNB/NQ_SST backend
operations rather than to a vendor Glide ABI.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import importlib.util
from pathlib import Path

from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]
FOG_SOURCE = ROOT / 'src/renderer/r_native_fog.c'
FRAME_SOURCE = ROOT / 'src/renderer/r_native_frame.c'
OVERLAY_SOURCE = ROOT / 'src/renderer/r_native_overlay.c'
BACKEND_SOURCE = ROOT / 'src/renderer/r_native_sst_raster.c'
BACKEND_HEADER = ROOT / 'src/renderer/r_native_sst_backend.h'
BINDINGS_SOURCE = ROOT / 'src/renderer/r_native_sst_frame_bindings.h'


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    instance = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(instance)
    return instance


def require(condition, message):
    if not condition:
        raise ValueError(message)


def ordered(text, *parts):
    at = -1
    for part in parts:
        found = text.find(part, at + 1)
        if found < 0:
            return False
        at = found
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    fog = FOG_SOURCE.read_text(encoding='utf-8')
    frame = FRAME_SOURCE.read_text(encoding='utf-8')
    overlay = OVERLAY_SOURCE.read_text(encoding='utf-8')
    backend = BACKEND_SOURCE.read_text(encoding='utf-8')
    backend_header = BACKEND_HEADER.read_text(encoding='utf-8')
    bindings = BINDINGS_SOURCE.read_text(encoding='utf-8')
    aggregate = production_source(ROOT)
    oracle = module('test-native-texture-oracle')
    function = oracle.function

    # Fog begins once, before the whole 3D scene render.
    render = function(aggregate, 'frame_render', 'int')
    require('Table fog covers the whole 3D scene' in render,
            'frame render must document that fog covers the whole 3D scene')
    require(ordered(render, 'R_NativeFogBegin();',
                    'frame_render_scene_with_fp(&sink);'),
            'fog must begin before the 3D scene is rendered')
    require(aggregate.count('R_NativeFogBegin();') == 1,
            'the scene must begin fog at exactly one call site')
    begin = function(fog, 'R_NativeFogBegin', 'void')
    require(ordered(begin, 'if (r_fog.value == 0) {', 'R_NativeFogEnd();',
                    'fog_generate(table);'),
            'a disabled r_fog must end fog instead of generating a table')
    require(ordered(begin, 'grFogColorValue(color);', 'grFogTable(table);',
                    'grFogMode(GR_FOG_WITH_TABLE_ON);', 'fog_active = 1;'),
            'begin must install color, table, then table-fog mode')
    require('16777215.0f ? 0xffffffU' in begin and
            '!(color_value > 0.0f) ? 0U' in begin,
            'begin must clamp the fog color cvar into the 24-bit range')

    # Cvars and their registration at frame start.
    register = function(fog, 'R_NativeFogRegisterCvars', 'void')
    require(ordered(register,
                    'Cvar_RegisterVariable(&r_fog);',
                    'Cvar_RegisterVariable(&r_fog_mode);',
                    'Cvar_RegisterVariable(&r_fog_density);',
                    'Cvar_RegisterVariable(&r_fog_color);',
                    'Cvar_RegisterVariable(&r_fog_start);',
                    'Cvar_RegisterVariable(&r_fog_end);',
                    'Cvar_RegisterVariable(&r_fog_anchor_distance);',
                    'Cvar_RegisterVariable(&r_native_fog_calibrate);'),
            'fog cvars must register in policy order')
    for declaration in ('{"r_fog", "0"}', '{"r_fog_mode", "2"}',
                        '{"r_fog_density", "0.001"}', '{"r_fog_color", "0"}',
                        '{"r_fog_start", "256"}', '{"r_fog_end", "4096"}',
                        '{"r_fog_anchor_distance", "256"}',
                        '{"r_native_fog_calibrate", "0"}'):
        require(declaration in fog,
                'fog cvar default missing: ' + declaration)
    start = function(aggregate, 'R_NativeFrameStart', 'r_native_life_result_t')
    require('R_NativeFogRegisterCvars();' in start and
            aggregate.count('R_NativeFogRegisterCvars();') == 1,
            'frame start must register the fog cvars exactly once')

    # Frontend table generation: anchor scale, mode map, failure zeroing.
    generate = function(fog, 'fog_generate', 'void')
    require('fog_distance_scale[32] = 1.0f;' in generate and
            generate.count('1.1892071150027211f') >= 2,
            'the distance scale must anchor index 32 and step one quarter '
            'octave per entry in both directions')
    require('if (!(anchor > 0.0f) || anchor > 1.0e9f) anchor = 256.0f;' in
            generate,
            'an invalid anchor distance must fall back to 256')
    require('mode == 0 ? NQ_FOG_LINEAR' in generate and
            '(mode == 1 ? NQ_FOG_EXP : NQ_FOG_EXP2)' in generate,
            'cvar modes 0/1/else must map to LINEAR/EXP/EXP2')
    require('NQ_FogFactor(owned, anchor * fog_distance_scale[i],' in generate and
            'table[i] = 0.0f;' in generate,
            'each entry must be the owned factor at its anchored distance, '
            'zeroed on rejection')

    # End and sky suspend/restore are idempotent state transitions.
    end = function(fog, 'R_NativeFogEnd', 'void')
    require(ordered(end, 'fog_sky_paused = 0;', 'if (!fog_active) return;',
                    'grFogMode(GR_FOG_DISABLE);', 'fog_active = 0;'),
            'end must be an idempotent table-fog disable')
    sky_begin = function(fog, 'R_NativeFogSkyBegin', 'void')
    require(ordered(sky_begin, 'if (!fog_active || fog_sky_paused) return;',
                    'grFogMode(GR_FOG_DISABLE);', 'fog_sky_paused = 1;'),
            'sky begin must pause active fog exactly once')
    sky_end = function(fog, 'R_NativeFogSkyEnd', 'void')
    require(ordered(sky_end, 'if (!fog_sky_paused) return;',
                    'grFogMode(GR_FOG_WITH_TABLE_ON);', 'fog_sky_paused = 0;'),
            'sky end must restore table fog only after a sky pause')

    # Sky: suspended before the sky draw, restored before non-sky faces,
    # and no fog-mode emission on the sky path itself.
    triangle = function(aggregate, 'frame_triangle', 'int')
    require(triangle.count('R_NativeFogSkyBegin();') == 1 and
            triangle.count('if (!sky) R_NativeFogSkyEnd();') == 1 and
            aggregate.count('R_NativeFogSkyBegin();') == 1 and
            aggregate.count('R_NativeFogSkyEnd();') == 1,
            'sky fog suspend/restore must each have one call site')
    sky_at = triangle.index('R_NativeFogSkyBegin();')
    sky_draw = triangle.index(
        'return frame_sky_draw_triangle(sink, raster_triangle);', sky_at)
    sky_block = triangle[sky_at:sky_draw]
    require('grFogMode' not in sky_block and 'GR_FOG_WITH_TABLE_ON' not in
            sky_block and 'RNB_Fog' not in sky_block,
            'sky faces must not emit a fog mode')
    sky_draw_fn = function(aggregate, 'frame_sky_draw_triangle', 'int')
    require('Fog' not in sky_draw_fn and 'fog' not in sky_draw_fn,
            'the sky rasterizer must stay fog-free')
    require(triangle.index('if (!sky) R_NativeFogSkyEnd();') < sky_at,
            'non-sky faces must restore fog before the sky branch')

    # Overlay: calibration may still see fog, then fog ends before 2D.
    ready = function(overlay, 'R_NativeFrameOverlayReady', 'int')
    require('must not inherit table fog' in ready,
            'overlay readiness must document the fog boundary')
    require(ordered(ready, 'R_NativeFogCalibrationDraw();',
                    'R_NativeFogEnd();', 'R_NativeEngineBeginFrame();'),
            'fog must end after calibration and before the overlay frame')
    require(overlay.count('R_NativeFogEnd();') == 1 and
            'R_NativeFogEnd();' in begin,
            'overlay must end fog once; begin reuses end when disabled')

    # Owned backend binding: frontend vocabulary maps onto RNB fog ops,
    # which drive the owned NQ_SST fog registers.
    for define in ('#define GR_FOG_DISABLE RNB_FOG_DISABLE',
                   '#define GR_FOG_WITH_TABLE_ON RNB_FOG_TABLE',
                   '#define grFogColorValue RNB_FogColor',
                   '#define grFogMode RNB_FogMode',
                   '#define grFogTable RNB_FogTable'):
        require(define in bindings, 'missing fog binding: ' + define)
    require('enum { RNB_FOG_DISABLE, RNB_FOG_TABLE };' in backend_header and
            'void RNB_FogMode(int mode);' in backend_header and
            'void RNB_FogColor(uint32_t rgb);' in backend_header and
            'void RNB_FogTable(const float table[RNB_FOG_ENTRIES]);' in
            backend_header,
            'the owned backend must declare the fog operations')
    mode = function(backend, 'RNB_FogMode', 'void')
    require('mode == RNB_FOG_DISABLE) value = 0;' in mode and
            'mode == RNB_FOG_TABLE) value = 1;' in mode and
            'if (raster.fog_mode == value) return;' in mode and
            'raster.valid &= ~(1U << 5);' in mode,
            'fog mode must map to the cached SST-1 fogMode word with a '
            'shadowed transition')
    color = function(backend, 'RNB_FogColor', 'void')
    require('NQ_SST_SetFogColor(&owned->gpu, rgb)' in color,
            'fog color must drive the owned SST fog color register')
    table = function(backend, 'RNB_FogTable', 'void')
    require(ordered(table, 'NQ_FogPackTable(table, words)',
                    'NQ_SST_SetFogTable(&owned->gpu, words);'),
            'fog table must pack with the owned helper and drive the owned '
            'SST fog table registers')
    require('NQ_SST_SetFog' not in fog and 'RNB_Fog' not in fog,
            'the frontend fog policy must not bypass the Glide vocabulary')
    require('grFogMode(' not in frame and 'grFogTable(' not in frame and
            'grFogColorValue(' not in frame and
            'grFogMode(' not in overlay and 'grFogTable(' not in overlay and
            'grFogColorValue(' not in overlay,
            'frame and overlay must not emit fog modes outside the policy TU')
    require(aggregate.count('grFogMode(') == fog.count('grFogMode('),
            'all fog mode emissions must live in the fog policy TU')

    print('Native fog-policy PASS: scene begin, sky suspend/restore, '
          'overlay end, and owned-backend fog binding locked')


if __name__ == '__main__':
    main()
