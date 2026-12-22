"""Check Glide's PVS collection and view-local plane cache."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import importlib.util
from pathlib import Path
import re
import subprocess
import tempfile

from native_host_test_compiler import select_host_compiler
from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools' / (name + '.py'))
    instance = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(instance)
    return instance


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    compiler, _ = select_host_compiler(module('djgpp-assembler-tool'), args.host_compiler)
    production = production_source(ROOT)
    bsp_limits = (ROOT / 'src/bspfile.h').read_text(encoding='utf-8')
    model = (ROOT / 'src/model.h').read_text(encoding='utf-8')
    renderer = (ROOT / 'src/renderer/r_local.h').read_text(encoding='utf-8')
    face_limit = re.search(r'^#define\s+MAX_MAP_FACES\s+(\d+)', bsp_limits, re.M)[1]
    plane_back = re.search(r'^#define\s+SURF_PLANEBACK\s+(\d+)', model, re.M)[1]
    epsilon = re.search(r'^#define\s+BACKFACE_EPSILON\s+([0-9.]+)', renderer, re.M)[1]
    extract = module('test-native-texture-oracle').function
    plane_start = production.index('#define R_NATIVE_WORLD_PLANE_SLOTS ')
    plane_end = production.index('\n\ntypedef struct {', production.index(
        'static r_native_frame_plane_side_t r_native_frame_world_plane_sides[', plane_start))
    state_start = production.index('static uint8_t r_native_frame_seen[')
    state_end = production.index('static int r_native_frame_pvs_valid;', state_start)
    state = production[state_start:production.index('\n', state_end)]
    for name, result_type in (('frame_texture_cache_world', 'int'),
                              ('frame_release_map_references', 'void')):
        if 'r_native_frame_pvs_valid = 0;' not in extract(production, name, result_type):
            raise ValueError(f'{name} must invalidate the world PVS cache')
    world_draw = extract(production, 'frame_render_visible_faces', 'int')
    reset = 'memset(r_native_frame_world_plane_sides,'
    if reset not in world_draw or world_draw.index(reset) > world_draw.index('frame_face_visible('):
        raise ValueError('world planes must be cleared before testing visibility')
    brush_draw = extract(production, 'frame_render_brush_model', 'int')
    if 'frame_face_visible(model, surface, camera->origin, NULL)' not in brush_draw:
        raise ValueError('brush visibility must use the brush-local camera')
    helpers = [extract(production, name, 'int') for name in (
        'frame_span', 'frame_member_index', 'frame_collect_visible_faces',
        'frame_finite', 'frame_face_side', 'frame_face_visible')]
    member = '    uintptr_t delta;'
    if helpers[1].count(member) != 1:
        raise ValueError('expected one member check instrumentation point')
    helpers[1] = helpers[1].replace(member, member + '\n    ++member_checks;')
    fixture = (ROOT / 'tools/tests/native/pvs-cache.c').read_text(encoding='utf-8')
    output = ROOT / 'out'
    output.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-pvs-cache-', dir=output))
    generated = work / 'pvs-cache.c'
    executable = work / 'pvs-cache.exe'
    definitions = [state, production[plane_start:plane_end], *helpers]
    generated.write_text(fixture.replace('/* PRODUCTION */', '\n\n'.join(definitions)),
                         encoding='utf-8')
    subprocess.run([*compiler, '-std=gnu89', '-O2', '-UNDEBUG', '-Wall', '-Wextra',
                    '-Werror', '-DMAX_MAP_FACES=' + face_limit,
                    '-DSURF_PLANEBACK=' + plane_back, '-DBACKFACE_EPSILON=' + epsilon,
                    str(generated),
                    '-o', str(executable)], check=True, timeout=90)
    subprocess.run([str(executable)], check=True, timeout=30)


if __name__ == '__main__':
    main()
