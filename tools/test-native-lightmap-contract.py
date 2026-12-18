"""Characterize the existing CPU lightmap stage; no hardware policy or engine hooks.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
from fractions import Fraction
import hashlib
import importlib.util
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SURF = 'src/renderer/r_surf.c'
LIGHT = 'src/renderer/r_light.c'
FUNCTIONS = {
    'normalize': (SURF, 'R_BuildLightMapNormalize_C'),
    'styles': (SURF, 'R_BuildLightMapStyles_C'),
    'fused': (SURF, 'R_BuildLightMapFusedNoDlights_C'),
    'dynamic': (SURF, 'R_AddDynamicLights'),
    'build': (SURF, 'R_BuildLightMap'),
    'animate': (LIGHT, 'R_AnimateLight_C'),
}
INPUTS = [SURF, LIGHT, 'src/model.h', 'src/d_iface.h', 'src/client.h',
          'src/cvar.h', 'src/mathlib.h', 'src/q_types.h', 'src/q_shared.h',
          'src/bspfile.h', 'src/vid.h', 'src/renderer/r_main.c']


def digest(data):
    return hashlib.sha256(data).hexdigest()


def one(pattern, text, name):
    matches = re.findall(pattern, text, re.M | re.S)
    if len(matches) != 1:
        raise ValueError('Expected one reviewed declaration/definition: ' + name)
    return matches[0]


def function(text, name):
    # Reviewed definitions close at column zero. Some signatures are selected by
    # an outer #ifdef; take their body, retaining all conditionals *inside* it.
    signature = one(r'^((?:void|int) ' + re.escape(name) + r'\s*\([^)]*\))', text, name)
    start = text.index(signature) + len(signature)
    body = one(r'\A.*?(\n\{.*?^\})', text[start:], name + ' body')
    return signature + body


def typedef(text, name):
    ends = list(re.finditer(r'^}\s*' + re.escape(name) + r'\s*;', text, re.M))
    if len(ends) != 1:
        raise ValueError('Expected one reviewed typedef: ' + name)
    end = ends[0].end()
    start = text.rfind('typedef ', 0, ends[0].start())
    if start < 0:
        raise ValueError('Missing typedef start: ' + name)
    return text[start:end]


def norm(value):
    # Wide integer oracle: inverse fractional lookup coordinate, not GPU energy.
    return max(64, (65280 - value) // 4)


def samples(size, seed):
    return [(index * 37 + plane * 73 + seed * 19) % 256
            for plane in range(4) for index in range(size)]


def light(index=0, x=0, y=0, z=0, radius=32, minimum=0):
    return (index, Fraction(x), Fraction(y), Fraction(z),
            Fraction(radius), Fraction(minimum))


def case(name, width=3, height=2, maps=1, ambient=0, weights=(256, 264, 22, 550),
         seed=0, marked=False, lights=(), fullbright=False, world=True,
         have_samples=True, texturemins=(0, 0), translation=(0, 0), plane_dist=0):
    size = width * height
    data = samples(size, seed)
    raw = [ambient * 256 + (sum(data[p * size + i] * weights[p]
                               for p in range(maps)) if have_samples else 0)
           for i in range(size)]
    contributed = False
    if marked:
        for _, x, y, z, radius, minimum in lights:
            radius -= abs(z - plane_dist)
            if radius < minimum:
                continue
            # All fixture geometry is axial and exactly representable binary
            # fractions. A rational oracle avoids reproducing host FP rounding.
            limit = math.ceil(radius - minimum)
            local_x = x + translation[0] - texturemins[0]
            local_y = y + translation[1] - texturemins[1]
            for t in range(height):
                for s in range(width):
                    dx = abs(int(local_x) - 16 * s)
                    dy = abs(int(local_y - 16 * t))
                    distance = max(dx, dy) + min(dx, dy) // 2
                    if distance < limit:
                        raw[t * width + s] += int(radius * 256) - distance * 256
                        contributed = True
    early = fullbright or not world
    expected = [0] * size if early else list(map(norm, raw))
    # Dispatcher only resets the sticky flag on the non-early, marked path.
    flag = 7 if early or not marked else int(contributed)
    assert all(0 <= v < 2**31 for v in raw)
    return dict(name=name, width=width, height=height, maps=maps, ambient=ambient,
                weights=weights, seed=seed, marked=marked, lights=lights,
                fullbright=fullbright, world=world, have_samples=have_samples,
                texturemins=texturemins, translation=translation, plane_dist=plane_dist,
                expected=expected, flag=flag)


def fixtures():
    cases = []
    # Widths cover the four-wide loop and each tail; dimensions include the
    # loader/cache maximum. Zero maps is a valid styles[0]==255 terminator.
    for w, h in [(1, 1), (2, 1), (3, 2), (4, 3), (5, 3), (17, 17)]:
        for maps in range(5):
            for ambient in [0, 8, 255]:
                for marked in [False, True]:
                    cases.append(case(f'static-{w}x{h}-{maps}-{ambient}-{marked}',
                                      w, h, maps, ambient, marked=marked))
    # Deliberately adjacent single-style calls exercise both persistent LUT keys.
    for ambient, weight in [(0, 0), (0, 22), (8, 22), (255, 22), (0, 550), (0, 256)]:
        cases.append(case(f'lut-{ambient}-{weight}', ambient=ambient,
                          weights=(weight, 0, 0, 0)))
    scenarios = [
        ('unmarked-bits', False, (light(radius=128),)),
        ('marked-no-bits', True, ()),
        ('below-minimum', True, (light(radius=7, minimum=8),)),
        ('equal-minimum', True, (light(radius=8, minimum=8),)),
        ('threshold-exact', True, (light(radius=24, minimum=8),)),
        ('threshold-quarter-above', True, (light(radius=Fraction(97, 4), minimum=8),)),
        ('threshold-quarter-below', True, (light(radius=Fraction(95, 4), minimum=8),)),
        ('fraction-positive', True, (light(x=Fraction(3, 4), y=Fraction(1, 4)),)),
        ('fraction-negative', True, (light(x=Fraction(-3, 4), y=Fraction(-3, 4)),)),
        ('plane-attenuation', True, (light(x=16, y=16, z=8, radius=40),)),
        ('no-intersection', True, (light(x=256, y=256, radius=16),)),
        ('bit31', True, (light(index=31, radius=40),)),
        ('multiple-bits', True, (light(index=0, radius=32), light(index=7, x=32, radius=40),
                                 light(index=31, y=16, radius=24))),
    ]
    for name, marked, lights in scenarios:
        for w, h in [(3, 2), (5, 3)]:
            cases.append(case(name + f'-{w}x{h}', w, h, 2, 8, marked=marked, lights=lights))
    for early in ['fullbright', 'no-world-lightdata']:
        for maps in [0, 1, 4]:
            cases.append(case(early + str(maps), maps=maps, marked=True,
                              lights=(light(radius=128),), fullbright=early == 'fullbright',
                              world=early != 'no-world-lightdata'))
    cases.extend([
        case('null-samples', have_samples=False, maps=4, marked=True, lights=(light(radius=32),)),
        case('sentinel-first-with-samples', maps=0, marked=True, lights=(light(radius=32),)),
        case('translated-negative-mins', marked=True, lights=(light(x=-8, y=4, z=12, radius=40),),
             texturemins=(-16, -32), translation=(8, -4), plane_dist=4),
    ])
    return cases


def array(values):
    return '{' + ','.join(str(v) for v in values) + '}'


def cfloat(value):
    return float(value).hex() + 'f'


PREFIX = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <limits.h>
'''

OWNERS = r'''
/* Only these owning aggregates are modeled; leaf types above are extracted.
 * Host pointer size/layout is deliberately not asserted as the DJGPP ABI. */
typedef struct { byte *lightdata; } model_t;
static model_t world;
static struct { double time; model_t *worldmodel; } cl;
static struct { int ambientlight; } r_refdef;
static drawsurf_t r_drawsurf;
static dlight_t cl_dlights[MAX_DLIGHTS];
static lightstyle_t cl_lightstyle[MAX_LIGHTSTYLES];
static cvar_t r_fullbright;
static int r_framecount, r_dlight_contributed;
static struct { unsigned before[4]; BLOCKLIGHT_DECL unsigned after[4]; } guarded;
#define blocklights guarded.blocklights
static msurface_t surface;
static mplane_t plane;
static mtexinfo_t texinfo;
static byte sample_data[4*18*18];
static unsigned checks;
static const char *case_name;
#define REQUIRE(test, message) do { if (!(test)) { \
    fprintf(stderr,"%s: %s (line %d)\n",case_name,message,__LINE__); exit(1); } } while (0)
static void reset(int width,int height,int maps,int ambient,int seed,int marked) {
    unsigned i;
    memset(&surface,0,sizeof(surface)); memset(&plane,0,sizeof(plane));
    memset(&texinfo,0,sizeof(texinfo)); memset(&r_drawsurf,0,sizeof(r_drawsurf));
    memset(cl_dlights,0,sizeof(cl_dlights)); memset(&r_fullbright,0,sizeof(r_fullbright));
    memset(sample_data,0xa5,sizeof(sample_data));
    plane.normal[2]=1; texinfo.vecs[0][0]=1; texinfo.vecs[1][1]=1;
    surface.plane=&plane; surface.texinfo=&texinfo; surface.samples=sample_data;
    surface.extents[0]=(short)((width-1)*16); surface.extents[1]=(short)((height-1)*16);
    for (i=0;i<MAXLIGHTMAPS;i++) surface.styles[i]=(byte)(i<(unsigned)maps ? i : 255);
    for (i=0;i<(unsigned)(4*width*height);i++)
        sample_data[i]=(byte)(((i%(width*height))*37+(i/(width*height))*73+seed*19)%256);
    world.lightdata=sample_data; cl.worldmodel=&world; r_refdef.ambientlight=ambient;
    r_framecount=42; surface.dlightframe=marked ? 42 : 41;
    r_drawsurf.surf=&surface; r_dlight_contributed=7;
    for (i=0;i<4;i++) guarded.before[i]=guarded.after[i]=0x456789ab;
    for (i=0;i<324;i++) blocklights[i]=0x6789abcd;
    /* Do not reset production LUT state: consecutive calls must invalidate it. */
}
static void guards(int size) {
    int i;
    for (i=0;i<4;i++) REQUIRE(guarded.before[i]==0x456789ab && guarded.after[i]==0x456789ab,"guard overwrite");
    for (i=size;i<324;i++) REQUIRE(blocklights[i]==0x6789abcd,"tail overwrite");
}
static void verify(const unsigned *want,int size) {
    int i;
    for(i=0;i<size;i++) {
        if (blocklights[i]!=want[i]) {
            fprintf(stderr,"%s sample %d: got %u expected %u\n",case_name,i,blocklights[i],want[i]);
            REQUIRE(0,"lightmap oracle mismatch");
        }
    }
    guards(size); checks++;
}
'''


def declarations(texts):
    parts = [texts['src/q_types.h']]
    for path, name in [('src/bspfile.h', 'MIPLEVELS'), ('src/bspfile.h', 'MAXLIGHTMAPS'),
                       ('src/client.h', 'MAX_DLIGHTS'), ('src/q_shared.h', 'MAX_LIGHTSTYLES'),
                       ('src/q_shared.h', 'MAX_STYLESTRING'), ('src/vid.h', 'VID_CBITS')]:
        parts.append(one(r'^(#define\s+' + name + r'\s+[^\n]+)', texts[path], name))
    for name in ['vec_t', 'vec3_t', 'fixed8_t']:
        parts.append(one(r'^(typedef[^;\n]*\s' + name + r'(?:\[[^]\n]*\])?;)', texts['src/mathlib.h'], name))
    parts.append(one(r'^(#define DotProduct[^\n]+)', texts['src/mathlib.h'], 'DotProduct'))
    parts.append(one(r'^(typedef byte pixel_t;)', texts['src/vid.h'], 'pixel_t'))
    for name in ['mplane_t', 'texture_t', 'mtexinfo_t', 'msurface_t']:
        parts.append(typedef(texts['src/model.h'], name))
    for path, names in [('src/d_iface.h', ['drawsurf_t']), ('src/client.h', ['lightstyle_t', 'dlight_t']),
                        ('src/cvar.h', ['cvar_t'])]:
        parts.extend(typedef(texts[path], name) for name in names)
    return '\n'.join(parts)


def generated_tests(cases, *, boolean_contribution=False):
    parts = []
    for c in cases:
        # The ASM sample kernel returns a nonzero count on its partial path;
        # software cache consumers test truth. Preserve exact sticky sentinels.
        flag = f'r_dlight_contributed=={c["flag"]}'
        if boolean_contribution and c['flag'] in (0,1):
            flag = f'(r_dlight_contributed!=0)=={c["flag"]}'
        lines = ['{', 'static const unsigned want[]=' + array(c['expected']) + ';',
                 f'case_name="{c["name"]}";',
                 'reset(' + ','.join(str(int(c[k])) for k in
                                    ['width', 'height', 'maps', 'ambient', 'seed', 'marked']) + ');',
                 'int before_flag; uint32_t bits=0;',
                 'r_drawsurf.lightadj[0]=' + str(c['weights'][0]) + ';']
        lines.extend(f'r_drawsurf.lightadj[{i}]={c["weights"][i]};' for i in range(1, 4))
        lines.extend([f'r_fullbright.value={int(c["fullbright"])};',
                      f'world.lightdata={"sample_data" if c["world"] else "NULL"};',
                      f'surface.samples={"sample_data" if c["have_samples"] else "NULL"};'])
        for axis in range(2):
            lines.extend([f'surface.texturemins[{axis}]={c["texturemins"][axis]};',
                          f'texinfo.vecs[{axis}][3]={cfloat(c["translation"][axis])};'])
        lines.append('plane.dist=' + cfloat(c['plane_dist']) + ';')
        for index, x, y, z, radius, minimum in c['lights']:
            lines.append(f'bits |= UINT32_C(1)<<{index};')
            lines.extend(f'cl_dlights[{index}].origin[{axis}]={cfloat(value)};'
                         for axis, value in enumerate([x, y, z]))
            lines.extend([f'cl_dlights[{index}].radius={cfloat(radius)};',
                          f'cl_dlights[{index}].minlight={cfloat(minimum)};'])
        lines += ['memcpy(&surface.dlightbits,&bits,sizeof(bits));',
                  'msurface_t old_surface=surface; mplane_t old_plane=plane;',
                  'mtexinfo_t old_texinfo=texinfo; drawsurf_t old_drawsurf=r_drawsurf;',
                  'dlight_t old_lights[MAX_DLIGHTS]; byte old_samples[sizeof(sample_data)];',
                  'memcpy(old_lights,cl_dlights,sizeof(old_lights));',
                  'memcpy(old_samples,sample_data,sizeof(old_samples));',
                  'before_flag=r_dlight_contributed; (void)before_flag;',
                  'R_BuildLightMap();',
                  f'verify(want,{c["width"]*c["height"]});',
                  f'REQUIRE({flag},"contribution flag mismatch");',
                  'REQUIRE(!memcmp(&surface,&old_surface,sizeof(surface)),"surface mutated");',
                  'REQUIRE(!memcmp(&plane,&old_plane,sizeof(plane)),"plane mutated");',
                  'REQUIRE(!memcmp(&texinfo,&old_texinfo,sizeof(texinfo)),"texinfo mutated");',
                  'REQUIRE(!memcmp(&r_drawsurf,&old_drawsurf,sizeof(r_drawsurf)),"drawsurf mutated");',
                  'REQUIRE(!memcmp(cl_dlights,old_lights,sizeof(cl_dlights)),"lights mutated");',
                  'REQUIRE(!memcmp(sample_data,old_samples,sizeof(sample_data)),"samples mutated");', '}']
        parts.extend(lines)
    return '\n'.join(parts)


def helper_tests():
    parts = []
    for size in [1, 2, 3, 4, 5, 17, 289]:
        for maps in range(1, 5):
            data = samples(size, 2)
            weights = [0, 22, 264, 550]
            raw = [8 * 256 + sum(data[p * size + i] * weights[p] for p in range(maps))
                   for i in range(size)]
            parts.append('{ static const unsigned raw[]=' + array(raw) + ';')
            parts += ['static const unsigned normalized[]=' + array(list(map(norm, raw))) + ';',
                      f'case_name="helpers-{size}-{maps}"; reset({size if size<18 else 17},{1 if size<18 else 17},{maps},8,2,0);',
                      'int adj[4]={0,22,264,550};',
                      f'R_BuildLightMapStyles_C(blocklights,sample_data,{size},{maps},2048,adj);',
                      f'verify(raw,{size});',
                      f'R_BuildLightMapNormalize_C(blocklights,{size}); verify(normalized,{size});',
                      f'R_BuildLightMapFusedNoDlights_C(blocklights,sample_data,{size},{maps},2048,adj);',
                      f'verify(normalized,{size});', '}']
    boundary = [0, 1, 255, 256, 65019, 65020, 65021, 65023, 65024, 65279, 65280, 65281, 65536, 1 << 20]
    parts.extend(['{ static const unsigned input[]=' + array(boundary) + ';',
                  'static const unsigned want[]=' + array(list(map(norm, boundary))) + ';',
                  'case_name="normalize-signed-thresholds"; reset(14,1,1,0,0,0);',
                  'memcpy(blocklights,input,sizeof(input));',
                  'R_BuildLightMapNormalize_C(blocklights,14); verify(want,14); }'])
    return '\n'.join(parts)


def animation_tests():
    # Valid protocol maps, independent absolute-time oracle. Persistent C state
    # is retained across small steps, rewinds, jumps, empty and changed lengths.
    timeline = [Fraction(0), Fraction(1, 8), Fraction(1, 4), Fraction(1, 2), Fraction(5, 4),
                Fraction(1, 4), Fraction(-1, 8), Fraction(-5, 4), Fraction(15, 2),
                Fraction(15, 2), Fraction(15, 2), Fraction(8)]
    parts = ['memset(cl_lightstyle,0,sizeof(cl_lightstyle));']
    for step, time in enumerate(timeline):
        maps = ['maz', 'az', 'm', '', 'abcdefghijklmnopqrstuvwxyza']
        if step >= 9:
            maps = ['zam', 'a', '', 'zz', 'az']
        output = [256] * 64
        for i, pattern in enumerate(maps):
            if pattern:
                output[i] = (ord(pattern[int(time * 10) % len(pattern)]) - ord('a')) * 22
        parts.extend(['{ static const int want[]=' + array(output) + ';',
                      f'case_name="animation-{step}"; cl.time={float(time).hex()};'])
        for i, pattern in enumerate(maps):
            parts.append(f'cl_lightstyle[{i}].length={len(pattern)}; strcpy(cl_lightstyle[{i}].map,"{pattern}");')
        parts.extend(['lightstyle_t old_styles[MAX_LIGHTSTYLES];',
                      'memcpy(old_styles,cl_lightstyle,sizeof(old_styles)); R_AnimateLight_C();',
                      'REQUIRE(!memcmp(want,d_lightstylevalue,sizeof(want)),"lightstyle oracle mismatch");',
                      'REQUIRE(!memcmp(old_styles,cl_lightstyle,sizeof(old_styles)),"style maps mutated"); checks++; }'])
    # Explicitly demonstrate the ownership seam: globals are copied into
    # r_drawsurf by D_CacheSurface; R_BuildLightMap does not fetch them itself.
    parts.append(r'''
    { static const unsigned frozen[]={16320,13952,11584};
      static const unsigned refreshed[]={16320,11232,6145};
      case_name="drawsurf-weight-ownership"; reset(3,1,1,0,0,0);
      r_drawsurf.lightadj[0]=256; d_lightstylevalue[0]=550;
      R_BuildLightMap(); verify(frozen,3);
      r_drawsurf.lightadj[0]=d_lightstylevalue[surface.styles[0]];
      R_BuildLightMap(); verify(refreshed,3); }
    ''')
    return '\n'.join(parts), len(timeline)


FRACTION_WITNESS = r'''
{ static const unsigned current[]={8192,4096,0};
  case_name="current-fractional-X-quantization"; reset(3,1,0,0,0,1);
  surface.dlightbits=1; cl_dlights[0].origin[0]=0.75f; cl_dlights[0].radius=32;
  blocklights[0]=blocklights[1]=blocklights[2]=0; r_dlight_contributed=0;
  R_AddDynamicLights(); verify(current,3);
  cl_dlights[0].origin[0]=-0.75f;
  blocklights[0]=blocklights[1]=blocklights[2]=0;
  R_AddDynamicLights(); verify(current,3); }
'''


def harness(texts, functions, cases, *, types=None, owners=None, boolean_contribution=False):
    block = one(r'^(unsigned\s+blocklights\[18\*18\];)', texts[SURF], 'blocklights')
    cache = one(r'#else\n(static unsigned\s+lightmap_single_table\[256\];.*?lightmap_single_table_valid;)\n#endif',
                texts[SURF], 'LUT globals')
    animation = one(r'^(static int r_light_last_i;.*?static qboolean r_light_inited;)', texts[LIGHT], 'animation globals')
    style_values = one(r'^(int\s+d_lightstylevalue\[256\];)', texts['src/renderer/r_main.c'], 'style table')
    animation_cases, _ = animation_tests()
    return (PREFIX + (declarations(texts) if types is None else types) +
            (OWNERS if owners is None else owners).replace('BLOCKLIGHT_DECL', block) +
            '\n' + cache + '\n' + animation + '\n' + style_values + '\n' +
            '\n'.join(functions.values()) + '\nint main(void) {\n' +
            'case_name="host-domain"; REQUIRE(sizeof(int)==4 && sizeof(unsigned)==4 && CHAR_BIT==8,"host integer domain");\n' +
            'REQUIRE(MAX_DLIGHTS==32 && MAXLIGHTMAPS==4 && VID_CBITS==6 && MAX_LIGHTSTYLES==64 && MAX_STYLESTRING==64,"reviewed fixture domain");\n' +
            helper_tests() + '\n' + generated_tests(cases,boolean_contribution=boolean_contribution) + '\n' + FRACTION_WITNESS +
            '\n' + animation_cases +
            f'\nREQUIRE(checks=={85 + len(cases) + 2 + animation_tests()[1] + 2},"fixture check count");\n' +
            'printf("PASS: %u CPU lighting oracle/guard checks\\n",checks); return 0; }\n')


def replace_checked(text, old, new, count=1):
    if text.count(old) != count:
        raise ValueError('Reviewed mutation site changed: ' + old)
    return text.replace(old, new)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('assembler', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    selector_spec = importlib.util.spec_from_file_location(
        'native_host_test_compiler', ROOT / 'tools/native_host_test_compiler.py')
    selector = importlib.util.module_from_spec(selector_spec)
    selector_spec.loader.exec_module(selector)
    compiler_command, compiler = selector.select_host_compiler(
        module, args.host_compiler)
    texts = {path: (ROOT / path).read_text(encoding='utf-8') for path in INPUTS}
    hashes = {path: digest((ROOT / path).read_bytes()) for path in INPUTS}
    functions = {key: function(texts[path], name) for key, (path, name) in FUNCTIONS.items()}
    cases = fixtures()
    (ROOT / 'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-lightmap-contract-', dir=ROOT / 'out'))
    # The original C dynamic routine declares all_lit outside its ASM-only use.
    # Preserve the extracted body, recording that existing unused declaration.
    flags = ['-std=c99', '-O2', '-UNDEBUG', '-fno-inline', '-Wall', '-Wextra',
             '-Werror', '-Wno-error=unused-variable']

    def run(name, selected, expected, invariant=None, failing_case=None):
        source = work / (name + '.c')
        source.write_text(harness(texts, selected, cases), encoding='utf-8')
        executable = work / (name + '.exe')
        compile_command = [*compiler_command, *flags, str(source), '-o',
                           str(executable), '-lm']
        build = subprocess.run(compile_command,
                               capture_output=True, text=True, timeout=60)
        (work / (name + '.compile.txt')).write_text(build.stdout + build.stderr, encoding='utf-8')
        if build.returncode:
            raise RuntimeError(name + ' compile failed: ' + build.stderr)
        result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=15)
        (work / (name + '.stdout.txt')).write_text(result.stdout, encoding='utf-8')
        (work / (name + '.stderr.txt')).write_text(result.stderr, encoding='utf-8')
        if (expected and result.returncode != 0) or (not expected and
                (result.returncode != 1 or invariant not in result.stderr or
                 failing_case not in result.stderr)):
            raise RuntimeError(name + ' unexpected result: ' + result.stdout + result.stderr)
        return dict(exitCode=result.returncode, expectedPass=expected, failedInvariant=invariant,
                    expectedFailingCase=failing_case,
                    stdout=result.stdout, stderr=result.stderr,
                    harnessSha256=digest(source.read_bytes()),
                    executableSha256=digest(executable.read_bytes()),
                    compileCommand=compile_command)

    results = {'current': run('current', functions, True)}
    mutations = [
        ('normalization-inversion', 'normalize', '255*256 - (int)lights[i]', '(int)lights[i]', 1, 'helpers-1-1'),
        ('plane-stride', 'styles', 'plane += size;', 'plane += size - 1;', 1, 'helpers-1-2'),
        ('dynamic-inclusive-threshold', 'dynamic', 'idist < idist_limit', 'idist <= idist_limit', 6, 'equal-minimum-3x2'),
        ('lut-ambient-key', 'build', 'lightmap_single_inverse_scale != inverse_scale',
         '0', 1, 'static-1x1-1-8-False'),
    ]
    for name, key, old, new, count, failing_case in mutations:
        selected = dict(functions)
        selected[key] = replace_checked(selected[key], old, new, count)
        results[name] = run(name, selected, False, 'lightmap oracle mismatch', failing_case)
    report = dict(pass_=True, scope='source-extracted C CPU lighting with modeled host owners',
                  dispatcherCases=len(cases), helperChecks=85, animationSteps=animation_tests()[1],
                  currentFractionalWitnesses=2, legacyFunctionExecuted=False, sourceSha256=hashes,
                  functionSha256={key: digest(value.encode('utf-8')) for key, value in functions.items()},
                  testRunnerSha256=digest(Path(__file__).read_bytes()),
                  hostCompiler=str(compiler), hostCompilerCommand=compiler_command,
                  hostCompilerSha256=digest(compiler.read_bytes()),
                  compilerFlags=flags, productionCodeChanged=False, dosAssemblyValidated=False,
                  targetAbiValidated=False, gpuValidated=False, physicalHardwareValidated=False,
                  results=results)
    report['pass'] = report.pop('pass_')
    target = work / 'report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native CPU lightmap contract PASS: ' + str(target))


if __name__ == '__main__':
    main()
