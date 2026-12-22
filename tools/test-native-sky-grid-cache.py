"""Check sky triangle reuse and bounded texture allocation recovery."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import importlib.util
from pathlib import Path
import subprocess
import tempfile
from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
OVERLAY_SOURCE = ROOT / 'src/renderer/r_native_overlay.c'
FIXTURE = ROOT / 'tools/tests/native/sky-grid-cache.c'
MARKER = '/* PRODUCTION_SKY_GRID_HELPERS_INSERTED_HERE */'


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    production = production_source(ROOT)
    overlay_production = OVERLAY_SOURCE.read_text(encoding='utf-8')
    texture_oracle = module('test-native-texture-oracle')
    require = texture_oracle.require
    extract = texture_oracle.function
    require('#define R_NATIVE_SKY_GRID_MAX_DIVISIONS 32' in production,
            'cached row extent must track the production subdivision cap')
    require('r_native_frame_sky_allocation_blocked = 0;' in
            extract(production, 'frame_render', 'int'),
            'sky allocation must rearm at the start of the rendered frame')

    names = (
        ('frame_finite', 'int'),
        ('frame_sky_sqrt', 'double'),
        ('frame_sky_vertex', 'int'),
        ('frame_sky_grid_point', 'void'),
        ('frame_sky_draw_vertices', 'int'),
        ('frame_sky_grid_vertices', 'int'),
        ('frame_sky_draw_triangle', 'int'),
        ('frame_overlay_palette_hash', 'uint32_t'),
        ('frame_sky_texture_upload', 'int'))
    # NB-16: palette hash moved to the overlay TU.
    helpers = '\n\n'.join(
        extract(overlay_production if name == 'frame_overlay_palette_hash'
                else production, name, result)
        for name, result in names)
    instrument = 'static int frame_sky_vertex(float x, float y, GrVertex *vertex)\n{'
    require(instrument in helpers, 'production sky vertex function not extracted')
    helpers = helpers.replace(instrument,
            instrument + '\n    ++sky_vertex_calls;', 1)

    fixture = FIXTURE.read_text(encoding='utf-8')
    require(fixture.count(MARKER) == 1,
            'production helper insertion marker missing or duplicated')
    generated = fixture.replace(MARKER, helpers)

    assembler_tools = module('djgpp-assembler-tool')
    compiler_selector = module('native_host_test_compiler')
    compiler, _ = compiler_selector.select_host_compiler(
        assembler_tools, args.host_compiler)
    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-sky-grid-cache-', dir=out))
    source = work / 'sky-grid-cache-test.c'
    executable = work / 'sky-grid-cache-test.exe'
    source.write_text(generated, encoding='utf-8')
    subprocess.run([*compiler, '-std=c99', '-O2', '-UNDEBUG', '-Wall',
                    '-Wextra', '-Werror', str(source), '-o', str(executable)],
                   check=True)
    result = subprocess.run([str(executable)], check=True, timeout=30,
                            capture_output=True, text=True)
    print(result.stdout.strip())


if __name__ == '__main__':
    main()
