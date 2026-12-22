"""Check production masked lightmap cell clipping over perspective triangles."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
from ctypes import CDLL, POINTER, Structure, c_float, c_uint
import importlib.util
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile

from native_host_test_compiler import select_host_compiler
from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]
PROLOGUE = '''
#include <stdint.h>
#include <string.h>
typedef uint8_t byte;
typedef struct { float sow, tow, oow; } Tmu;
typedef struct { float x, y, oow, ooz, r, g, b, a; Tmu tmuvtx[1]; } GrVertex;
static uint8_t r_native_frame_lightmap_pixels[1024];
static GrVertex *output;
static unsigned written;
static void grDrawTriangle(const GrVertex *a, const GrVertex *b, const GrVertex *c)
{
    output[written++] = *a;
    output[written++] = *b;
    output[written++] = *c;
}
static void frame_submit_triangle_profiled(const GrVertex *a, const GrVertex *b,
        const GrVertex *c)
{
    grDrawTriangle(a, b, c);
}
'''
ENTRY = '''
#ifdef _WIN32
__declspec(dllexport)
#endif
unsigned run(const frame_masked_vertex_t *triangle, unsigned width,
        unsigned height, unsigned uniform, GrVertex *target)
{
    unsigned i, result;
    for (i = 0; i < width * height; ++i)
        r_native_frame_lightmap_pixels[i] = uniform ? 64U : (i * 37U + 13U) % 251U;
    written = 0;
    output = target;
    result = frame_masked_light_cells(triangle, width, height);
    return written == 3 * result ? result : 0U;
}
'''
STATE_PROLOGUE = '''
#define GR_TMU0 0
#define GR_TEXTABLE_PALETTE 1
#define FXTRUE 1
#define FXFALSE 0
typedef int GuTexPalette;
static GuTexPalette r_native_frame_masked_palette;
static GuTexPalette r_native_frame_world_indexed_palette;
static GuTexPalette r_native_frame_fullbright_palette;
static int r_native_frame_world_indexed_palette_active;
static unsigned r_native_frame_texture_pipeline = 1U;
static unsigned palette_uploads, alpha_enables, alpha_disables, base_setups;
static const GuTexPalette *last_palette;
static void grTexDownloadTable(int tmu, int table, const GuTexPalette *palette)
{
    (void)tmu;
    (void)table;
    ++palette_uploads;
    last_palette = palette;
}
static void grAlphaControlsITRGBLighting(int enable)
{
    if (enable) ++alpha_enables;
    else ++alpha_disables;
}
static void grConstantColorValue(unsigned color) { (void)color; }
static void frame_use_textured_pipeline(int lightmapped)
{
    if (!lightmapped) ++base_setups;
}
'''
STATE_ENTRY = '''
#ifdef _WIN32
__declspec(dllexport)
#endif
unsigned palette_runs(void)
{
    unsigned i;
    r_native_frame_world_indexed_palette_active = 1;
    for (i = 0; i < 40; ++i) frame_use_masked_light_pipeline();
    if (palette_uploads != 1 || alpha_enables != 1 || base_setups != 1 ||
        last_palette != &r_native_frame_masked_palette) return 0;
    frame_finish_masked_light_run();
    frame_finish_masked_light_run();
    if (palette_uploads != 2 || alpha_disables != 1 ||
        last_palette != &r_native_frame_world_indexed_palette ||
        r_native_frame_texture_pipeline != 1U) return 0;
    r_native_frame_world_indexed_palette_active = 0;
    frame_use_masked_light_pipeline();
    frame_finish_masked_light_run();
    return palette_uploads == 4 && alpha_enables == 2 && alpha_disables == 2 &&
        last_palette == &r_native_frame_fullbright_palette &&
        r_native_frame_texture_pipeline == 1U;
}
'''


class Point(Structure):
    _fields_ = [('x', c_float), ('y', c_float), ('w', c_float),
                ('base', c_float * 2), ('light', c_float * 2)]


class Vertex(Structure):
    _fields_ = [(name, c_float) for name in ('x', 'y', 'oow', 'ooz', 'r', 'g', 'b', 'a', 's', 't', 'w')]


def load(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools' / f'{name}.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def build(compiler_path):
    compiler, _ = select_host_compiler(load('djgpp-assembler-tool'), compiler_path)
    production = production_source(ROOT)
    extract = load('test-native-texture-oracle').function
    point, = re.findall(r'typedef struct \{[^{}]+\} frame_masked_vertex_t;', production)
    helpers = [extract(production, symbol, result) for symbol, result in (
        ('frame_masked_clip', 'unsigned'), ('frame_masked_vertex', 'void'),
        ('frame_masked_light_cells', 'unsigned'))]
    pipeline_header = (ROOT / 'src/renderer/r_native_pipeline.h').read_text(encoding='utf-8')
    masked_pipeline, = re.findall(r'^#define R_NATIVE_MASKED_LIGHT_PIPELINE .*$', pipeline_header, re.M)
    state = [extract(production, name, 'void') for name in
             ('frame_use_masked_light_pipeline', 'frame_finish_masked_light_run')]
    output = ROOT / 'out'
    output.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='masked-light-cells-', dir=output))
    source, library = work / 'probe.c', work / 'probe.dll'
    source.write_text('\n'.join((PROLOGUE, point, *helpers, ENTRY, STATE_PROLOGUE,
                                 masked_pipeline, *state, STATE_ENTRY)), encoding='utf-8')
    flags = [] if os.name == 'nt' else ['-fPIC']
    subprocess.run([*compiler, '-O2', '-Wall', '-Wextra', '-Werror', '-shared', *flags,
                    '-o', str(library), str(source)], check=True)
    dll = CDLL(str(library))
    dll.run.argtypes = (POINTER(Point), c_uint, c_uint, c_uint, POINTER(Vertex))
    dll.run.restype = c_uint
    dll.palette_runs.argtypes = ()
    dll.palette_runs.restype = c_uint
    return dll


def edge(a, b, x, y):
    return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x)


def barycentric(a, b, c, x, y):
    area = edge(a, b, c.x, c.y)
    return edge(b, c, x, y) / area, edge(c, a, x, y) / area, edge(a, b, x, y) / area


def sample_centers(triangle):
    for y in range(math.floor(min(p.y for p in triangle)), math.ceil(max(p.y for p in triangle))):
        for x in range(math.floor(min(p.x for p in triangle)), math.ceil(max(p.x for p in triangle))):
            yield x, y, barycentric(*triangle, x + .5, y + .5)


def check_triangle(dll, width, height, points, *, uniform=False, exact_s=None):
    original = (Point * 3)(*(Point(x, y, w, (x * w * .75, y * w * .8), (s * w, t * w))
                            for x, y, w, s, t in points))
    output = (Vertex * (4096 * 3))()
    count = dll.run(original, width, height, uniform, output)
    assert 0 < count < 4096
    assert not uniform or count == 1
    original_area = edge(original[0], original[1], original[2].x, original[2].y)
    winding = math.copysign(1.0, original_area)
    covered, boundaries, area = {}, set(), 0.0
    for i in range(count):
        subtriangle = output[3 * i:3 * i + 3]
        a, b, c = subtriangle
        determinant = edge(a, b, c.x, c.y)
        assert determinant * winding > -1e-5
        area += determinant
        if abs(determinant) < 1e-7:
            continue
        assert all(v.r == v.g == v.b == a.r for v in subtriangle)
        for v in subtriangle:
            weights = barycentric(*original, v.x, v.y)
            for actual, values in ((v.oow, [p.w for p in original]),
                                   (v.s, [p.base[0] for p in original]),
                                   (v.t, [p.base[1] for p in original])):
                expected = sum(weight * value for weight, value in zip(weights, values))
                assert abs(actual - expected) < 5e-6
        for x, y, weights in sample_centers(subtriangle):
            margin = min(weights)
            if abs(margin) <= 1e-5:
                boundaries.add((x, y))
            elif margin > 0:
                assert (x, y) not in covered
                covered[x, y] = a.r
    assert abs(area - original_area) < .04

    checked_coverage, checked_lights = 0, 0
    for x, y, weights in sample_centers(original):
        if min(weights) < .001 or (x, y) in boundaries:
            continue
        assert (x, y) in covered
        checked_coverage += 1
        w = sum(p.w * factor for p, factor in zip(original, weights))
        u, v = (sum(p.light[axis] * factor for p, factor in zip(original, weights)) / w
                for axis in (0, 1))
        if abs(v - round(v)) < .001 or (exact_s is None and abs(u - round(u)) < .001):
            continue
        row, column = int(v), int(u) if exact_s is None else exact_s
        intensity = 64 if uniform else ((row * width + column) * 37 + 13) % 251
        assert covered[x, y] == intensity, (width, height, x, y, u, v, covered[x, y], intensity)
        checked_lights += 1
    assert checked_coverage > 1000
    print(f'{width}x{height}: {count} triangles, {checked_coverage} coverage and {checked_lights} intensity samples')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    dll = build(args.host_compiler)
    assert dll.palette_runs() == 1
    print('Palette run: 40 masked faces use one palette upload and one restore')
    check_triangle(dll, 18, 18, ((10, 15, .03, .2, .1), (247, 45, .006, 16.9, 2.2), (127, 198, .013, 5, 17)))
    check_triangle(dll, 9, 9, ((10, 12, .019, 0, 0), (155, 34, .012, 7, 1), (94, 203, .011, 3, 8)), uniform=True)
    check_triangle(dll, 7, 11, ((20, 190, .002, 0, 10), (200, 220, .009, 5.99, 9.99), (66, 44, .031, 0, 0)))
    check_triangle(dll, 6, 4, ((30, 42, 1/64, 3, 0), (178, 53, 1/128, 3, 2), (100, 220, 1/32, 3, 3)), exact_s=3)
    check_triangle(dll, 8, 4, ((30, 42, .019, 3, 0), (178, 53, .008, 3, 2), (100, 220, .013, 3, 3)))


if __name__ == '__main__':
    main()
