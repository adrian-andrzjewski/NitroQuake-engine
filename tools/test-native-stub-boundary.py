"""Guard the owned-backend stub-fail boundary in the native frontend (NB-04).

Source-level reachability audit: every frontend call into an owned-backend
always-fail API (palette upload, TMU1 texture combine, non-DECAL presets)
must sit behind a guard that excludes the owned 1-TMU profile, and the
texture-oracle diagnostic must skip itself in the owned build instead of
faulting the device through combine presets it does not implement.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import importlib.util
from pathlib import Path

from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools' / (name + '.py'))
    instance = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(instance)
    return instance


def require(condition, message):
    if not condition:
        raise ValueError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.parse_args()
    production = production_source(ROOT)
    extract = module('test-native-texture-oracle').function

    # The diagnostic oracle must skip itself in the owned build before any
    # cache reset or draw, using the same cleanup as the TMU-count skip.
    oracle_draw = extract(production, 'frame_texture_oracle_draw', 'int')
    guard = oracle_draw.index('#ifdef NQ_DOS_SST1')
    require('TEXTURE_ORACLE skipped owned backend' in oracle_draw[guard:],
            'owned-backend oracle skip must log its reason')
    require(guard < oracle_draw.index('frame_texture_cache_reset(1, "texture-oracle-start")'),
            'owned-backend oracle guard must precede the arena reset')
    require(oracle_draw.index('frame_texture_oracle_draw_dual(') > guard,
            'oracle dual draws must stay behind the owned-backend guard')

    # The only dual-draw call sites live inside the guarded oracle entry.
    require(production.count('frame_texture_oracle_draw_dual(') == 5,
            'expected one definition and four call sites for the dual oracle draw')
    require(oracle_draw.count('frame_texture_oracle_draw_dual(') == 4,
            'all dual oracle draws must be called from the guarded entry')

    # Bank oracle requires exactly two 4 MiB TMUs before any combine preset.
    banks = extract(production, 'frame_texture_oracle_banks', 'void')
    require(banks.index('r_native_frame_tmu_count != 2U') <
            banks.index('guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_OTHER)'),
            'bank oracle combine preset must stay behind the two-TMU guard')

    # P8 palette upload is unreachable when the backend has no palette:
    # prepare returns before download, and indexed selection stays gated
    # on the world-fullbright P8 flag that only prepare can set.
    palette_prepare = extract(production, 'frame_world_fullbright_palette_prepare', 'void')
    require(palette_prepare.index('!r_native_frame_p8_fullbright_supported') <
            palette_prepare.index('grTexDownloadTable('),
            'palette download must stay behind the palette-supported guard')
    indexed_prepare = extract(production, 'frame_world_indexed_palette_prepare', 'void')
    require('!r_native_frame_world_fullbright_p8' in indexed_prepare,
            'indexed palette prepare must stay gated on the P8 fullbright flag')

    # The BSP path forces one-TMU multipass before pipeline selection, so
    # the simultaneous two-TMU combine branch cannot run in the owned build.
    triangle = extract(production, 'frame_triangle', 'int')
    require(triangle.index('r_native_frame_tmu_count < 2U') <
            triangle.index('frame_use_textured_pipeline_mode(lightmapped, 0,'),
            'one-TMU multipass forcing must precede pipeline selection')
    require('multipass = 1;' in triangle and 'lightmapped = 0;' in triangle,
            'one-TMU forcing must clear the simultaneous-lightmap path')

    print('Native stub-boundary PASS: oracle skip, bank guard, palette guards, one-TMU multipass forcing')


if __name__ == '__main__':
    main()
