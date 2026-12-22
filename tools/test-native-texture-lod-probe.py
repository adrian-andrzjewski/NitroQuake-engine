"""Compile and execute the production mip-label payload helper.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location(
        'djgpp_assembler_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    host = module.host_compiler(args.host_compiler)
    (ROOT / 'out').mkdir(exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='native-texture-lod-probe-',
                                   dir=ROOT / 'out'))
    fixture = ROOT / 'tools/tests/native/texture-lod-probe.c'
    native_texture = ROOT / 'src/renderer/r_native_texture.c'
    texture_core = ROOT / 'src/renderer/native/nq_texture.c'
    frame = ROOT / 'src/renderer/r_native_frame.c'
    compiler_env = os.environ.copy()
    compiler_env['PATH'] = str(host.parent) + os.pathsep + compiler_env.get('PATH', '')
    frame_text = production_source(ROOT)
    if ('R_NativeTextureFillMipLabels(base_upload_pixels' not in frame_text or
            'r_native_texture_lod_probe' not in frame_text or
            'Cvar_RegisterVariable(&r_native_texture_lod_probe)' not in frame_text or
            'r_native_texture_lod_probe.value != 0.0f;' not in frame_text or
            'strncmp(texture->name, "sky", 3) != 0' not in frame_text):
        raise ValueError('The LOD label helper must be registered, unlit, wired into opaque diffuse BSP uploads, and exclude sky textures.')
    executable = output / 'texture-lod-probe.exe'
    subprocess.run([*module.host_compiler_command(host), '-std=c99', '-O2', '-Wall', '-Wextra',
                    '-Werror', '-UNDEBUG', '-I' + str(ROOT / 'src'),
                    str(fixture), str(native_texture), str(texture_core),
                    '-o', str(executable)], check=True, env=compiler_env)
    run = subprocess.run([str(executable)], capture_output=True,
                         text=True, timeout=30, env=compiler_env)
    if run.returncode != 0:
        raise RuntimeError('Mip-label fixture failed with exit code ' +
                str(run.returncode) + ':\n' + run.stdout + run.stderr)
    receipt = output / 'report.json'
    inputs = [fixture, native_texture, texture_core, frame, Path(__file__)]
    receipt.write_text(json.dumps({
        'pass': True,
        'scope': 'production four-level mip-label payload bounds, P8 and RGB565 encodings, and failure atomicity; no Glide execution',
        'hostOutput': run.stdout.strip(),
        'inputSha256': {str(path.relative_to(ROOT)): hashlib.sha256(
            path.read_bytes()).hexdigest() for path in inputs},
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest(),
    }, indent=2) + '\n', encoding='utf-8')
    print(run.stdout.strip())
    print('Receipt: ' + str(receipt))


if __name__ == '__main__':
    main()
