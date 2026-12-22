"""Check production Quake-colormap to Glide-I8 transfer arithmetic.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = ROOT / 'tools/tests/native/lightmap-transfer.c'
SOURCE = ROOT / 'src/renderer/r_native_lightmap_layout.c'
HEADER = ROOT / 'src/renderer/r_native_lightmap_layout.h'
FRAME = ROOT / 'src/renderer/r_native_frame.c'


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()

    frame = production_source(ROOT)
    layout_header = HEADER.read_text(encoding='utf-8')
    layout_source = SOURCE.read_text(encoding='utf-8')
    bindings = (
        'R_NativeLightmapBuildIntensityTransfer(host_basepal, colormap,\n'
        '                    NULL, 256U, VID_GRADES,',
        'R_NativeLightmapBuildIntensityTransfer(host_basepal, colormap,\n'
        '                histogram, R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES,',
        'R_NativeLightmapBuildTextureSetIntensityTransfer(host_basepal,',
        'frame_lightmap_pack_i8(blocklights, transfer, r_native_frame_lightmap_pixels,',
        'weight_budget = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT - weighted_sources;',
        'grade_transfer = frame_world_grade_material_transfer(texture,',
        'frame_world_grade_animation_collect(group->primary,',
        'frame_world_grade_animation_collect(group->alternate,',
        'texture->alternate_anims != root->alternate_anims',
        'entry->grade_texture != grade_texture',
        'frame_lightmap_build(light_surface, grade_transfer, lightadj,',
    )
    if (not all(binding in frame for binding in bindings) or
            '#define R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT 8192U' not in layout_header or
            '#define R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT 128U' not in layout_header or
            'weight > R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT - total_weight' not in layout_source or
            'texture_count > R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT' not in layout_source or
            'R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT - total_texels' not in layout_source):
        raise ValueError('world, material and fallback lightmap paths must use the shared transfer helper')

    assembler = module('djgpp-assembler-tool')
    selector = module('native_host_test_compiler')
    compiler_command, compiler = selector.select_host_compiler(
        assembler, args.host_compiler)
    if args.output:
        work = args.output.resolve()
        if work.exists():
            raise ValueError('Choose a fresh lightmap transfer output directory.')
        work.mkdir(parents=True)
    else:
        (ROOT / 'out').mkdir(exist_ok=True)
        work = Path(tempfile.mkdtemp(prefix='native-lightmap-transfer-',
                                     dir=ROOT / 'out'))

    executable = work / 'lightmap-transfer.exe'
    command = [*compiler_command, '-std=c99', '-O2', '-UNDEBUG', '-Wall',
               '-Wextra', '-Werror', '-I', str(ROOT / 'src'), str(FIXTURE),
               str(SOURCE), '-o', str(executable)]
    build = subprocess.run(command, capture_output=True, text=True, timeout=60)
    (work / 'compile.txt').write_text(build.stdout + build.stderr,
                                      encoding='utf-8')
    if build.returncode:
        raise RuntimeError('lightmap transfer fixture compile failed: ' + build.stderr)
    result = subprocess.run([str(executable)], capture_output=True, text=True,
                            timeout=30)
    if result.returncode:
        raise RuntimeError('lightmap transfer oracle failed: ' + result.stderr)

    report = {
        'pass': True,
        'scope': 'production scalar-transfer and bounded texture-set helpers against independent 64-bit rational checks',
        'checks': 76,
        'rendererSourceSha256': hashlib.sha256(FRAME.read_bytes()).hexdigest(),
        'helperSourceSha256': hashlib.sha256(SOURCE.read_bytes()).hexdigest(),
        'helperHeaderSha256': hashlib.sha256(HEADER.read_bytes()).hexdigest(),
        'fixtureSha256': hashlib.sha256(FIXTURE.read_bytes()).hexdigest(),
        'hostCompiler': str(compiler),
        'hostCompilerSha256': hashlib.sha256(compiler.read_bytes()).hexdigest(),
        'compileCommand': command,
        'hostExecution': 'PASS',
    }
    receipt = work / 'report.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native lightmap transfer PASS: 76 independent transfer checks')
    print('Receipt: ' + str(receipt))


if __name__ == '__main__':
    main()
