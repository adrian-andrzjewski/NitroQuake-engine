"""Compile and run the actual BSP visitor's Glide aspect-UV conversion.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCES = (
    'src/renderer/r_native_bsp.c',
    'src/renderer/r_native_texture.c',
    'src/renderer/r_native_sst_texture.c',
    'src/renderer/native/nq_bsp.c',
    'src/renderer/native/nq_sst_clip.c',
    'src/renderer/native/nq_sst_arena.c',
    'src/renderer/native/nq_sst_core.c',
    'src/renderer/native/nq_sst_raster.c',
    'src/renderer/native/nq_sst_sampling.c',
    'src/renderer/native/nq_sst_texture.c',
    'src/renderer/native/nq_sst_upload.c',
    'src/renderer/native/nq_texture.c',
    'tools/tests/native/bsp-uv-aspect.c',
)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()

    tool_spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(tool_spec)
    tool_spec.loader.exec_module(host_tools)
    if args.host_compiler:
        host = Path(host_tools.host_compiler(args.host_compiler))
        compiler = host_tools.host_compiler_command(host)
    else:
        try:
            host = Path(host_tools.host_compiler())
            compiler = host_tools.host_compiler_command(host)
        except ValueError:
            zig = shutil.which('zig')
            if not zig:
                raise
            host = Path(zig)
            compiler = [zig, 'cc']

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-bsp-uv-aspect-', dir=out))
    executable = work / 'bsp-uv-aspect.exe'
    command = [*compiler, '-std=gnu99', '-O2', '-ffreestanding', '-Wall',
               '-Wextra', '-Werror', '-I' + str(ROOT / 'src'),
               *(str(ROOT / source) for source in SOURCES), '-o', str(executable)]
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
        raise RuntimeError('BSP UV aspect fixture failed:\n' + ran.stdout +
                           ran.stderr)
    prefix = 'BSP_UV_ASPECT_PASS CHECKS='
    output = ran.stdout.strip()
    if not output.startswith(prefix):
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))
    checks = int(output[len(prefix):])
    if checks < 35:
        raise ValueError('UV fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('Host fixture calls the production BSP face visitor, world-UV '
                  'helpers, and owned SST-1 face-submission bridge. A fake-MMIO '
                  'device verifies textured-triangle register submissions and '
                  'masked-face rejection; no DOS GPU pixels or hardware '
                  'qualification'),
        'checks': checks,
        'compilerSha256': digest(host),
        'compilerCommand': compiler,
        'sourceSha256': {source: digest(ROOT / source) for source in SOURCES},
        'helperSha256': digest(ROOT / 'src/renderer/r_native_world_uv.h'),
        'phaseHelperSha256': digest(ROOT / 'src/renderer/r_native_texture_phase.h'),
        'runnerSha256': digest(Path(__file__)),
        'executableSha256': digest(executable),
        'command': command,
    }
    report_path = work / 'report.json'
    report_path.write_text(json.dumps(report, indent=2) + '\n',
                           encoding='utf-8')
    print('Native BSP UV aspect fixture PASS: checks=%d report=%s' %
          (checks, report_path))


if __name__ == '__main__':
    main()
