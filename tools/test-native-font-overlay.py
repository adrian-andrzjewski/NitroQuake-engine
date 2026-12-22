"""Compile and run the production Glide font-overlay helpers on the host.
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
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
OVERLAY_SOURCE = ROOT / 'src/renderer/r_native_overlay.c'
FIXTURE = ROOT / 'tools/tests/native/font-overlay.c'
MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
FUNCTIONS = (
    'frame_gu_texture_source',
    'frame_overlay_palette_pixel',
    'frame_overlay_palette_pixel_rgb565',
    'frame_overlay_palette_hash',
    'frame_overlay_palette_lut',
    'frame_overlay_picture_format',
    'frame_overlay_build_tile',
    'frame_overlay_note_drop',
    'frame_overlay_report_drops',
    'frame_overlay_cache_clear',
    'frame_overlay_lod',
    'frame_overlay_texture_plan',
    'frame_overlay_slot_plan',
    'frame_overlay_evict_scratch',
    'frame_overlay_allocate_texture_format',
    'frame_overlay_allocate_texture',
    'frame_overlay_scratch_texture',
    'frame_overlay_reserve_slots',
    'frame_overlay_fade_texture',
    'frame_overlay_picture_texture',
    'frame_overlay_font_texture',
    'frame_glide_uv_scale',
    'frame_overlay_vertex',
    'frame_submit_triangle',
    'frame_overlay_quad',
    'frame_overlay_clip_rect',
    'frame_overlay_scale_x',
    'frame_overlay_scale_y',
    'R_NativeFrameDrawGlyph',
    'R_NativeFrameDrawIndexed',
    'frame_overlay_draw_tile_clear',
    'R_NativeFrameDarkFade',
)
PASS_LINE = re.compile(r'FONT_OVERLAY_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def production_functions():
    # NB-16: overlay definitions moved to their own TU; the aggregate source
    # covers every frame-frontend TU, so require exactly one definition there.
    texts = [production_source(ROOT)]
    functions = {}
    for name in FUNCTIONS:
        pattern = re.compile(
            r'(?ms)^(?:static\s+)?(?:[A-Za-z_][A-Za-z0-9_]*[\s*]+)+'
            + re.escape(name)
            + r'\s*\([^)]*\)\s*\n\{.*?^\}')
        matches = []
        for text in texts:
            matches += pattern.findall(text)
        if len(matches) != 1:
            raise ValueError('Expected one production definition for ' + name)
        functions[name] = matches[0]
    return texts[0], functions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()

    tool_spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(tool_spec)
    tool_spec.loader.exec_module(host_tools)
    if args.host_compiler:
        compiler_command = host_tools.host_compiler_command(host_tools.host_compiler(args.host_compiler))
    else:
        try:
            compiler_command = host_tools.host_compiler_command(host_tools.host_compiler())
        except ValueError:
            zig = shutil.which('zig')
            if not zig:
                raise
            compiler_command = [zig, 'cc']

    source_text, functions = production_functions()
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(MARKER) != 1:
        raise ValueError('Expected one production-function insertion marker')
    generated = fixture_text.replace(MARKER, '\n\n'.join(
        ('#define NQ_DOS_SST1 1\n' + functions[name] + '\n#undef NQ_DOS_SST1')
        if name in ('frame_overlay_texture_plan', 'frame_overlay_reserve_slots')
        else functions[name]
        for name in FUNCTIONS))

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-font-overlay-', dir=out))
    generated_source = work / 'font-overlay.c'
    executable = work / 'font-overlay-test.exe'
    generated_source.write_text(generated, encoding='utf-8')
    command = [*compiler_command, '-std=gnu89', '-O2', '-Wall', '-Wextra',
               '-Werror', str(generated_source), '-o', str(executable)]
    compiled = subprocess.run(command, capture_output=True, text=True,
                              timeout=90)
    (work / 'compile.txt').write_text(compiled.stdout + compiled.stderr,
                                      encoding='utf-8')
    if compiled.returncode:
        raise RuntimeError('host compile failed:\n' + compiled.stdout +
                           compiled.stderr)
    ran = subprocess.run([str(executable)], capture_output=True, text=True,
                         timeout=30)
    if ran.returncode:
        raise RuntimeError('host fixture failed:\n' + ran.stdout + ran.stderr)
    match = PASS_LINE.fullmatch(ran.stdout.strip())
    if match is None:
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))
    checks = int(match.group(1))
    if checks < 35:
        raise ValueError('fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('actual overlay allocation, draw, and failure-diagnostic '
                  'function definitions extracted from r_native_frame.c and '
                  'compiled as C89 host code with Glide stubs; no GPU or '
                  'hardware validation'),
        'checks': checks,
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'overlaySourceSha256': sha(OVERLAY_SOURCE.read_bytes()),
        'productionFunctionsSha256': {
            name: sha(functions[name].encode('utf-8')) for name in FUNCTIONS},
        'command': command,
    }
    target = work / 'font-overlay-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native font-overlay fixture PASS: checks=%d report=%s' %
          (checks, target))


if __name__ == '__main__':
    main()
