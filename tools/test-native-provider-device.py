"""Exercise owned provider ownership against modeled lower-layer contracts.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import tempfile
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    host = module.host_compiler(args.host_compiler)
    output = Path(tempfile.mkdtemp(prefix='native-provider-device-', dir=ROOT / 'out'))
    sources = [ROOT / p for p in ('src/renderer/r_native_sst_device.c',
                                 'tools/tests/native/provider-device.c')]
    frame = ROOT / 'src/renderer/r_native_frame.c'
    match = re.search(r'^static int frame_stop_device\([^)]*\)\s*\n\{.*?^\}',
                      production_source(ROOT), re.M | re.S)
    if not match:
        raise ValueError('Missing actual frame device cleanup callback')
    (output / 'frame-stop-fixture.h').write_text('''
#define NQ_DOS_SST1
#include "renderer/r_native_sst_frame_bindings.h"
typedef struct { int glide_initialized, glide_open; } r_native_frame_owner_t;
static unsigned r_native_frame_sprite_draw_calls, r_native_frame_sprite_triangles;
static unsigned r_native_frame_sprite_uploads, r_native_frame_sprite_skipped_triangles;
static int r_native_frame_warp_failure_reported, r_native_frame_warp_success_reported;
static unsigned sampler_invalidations;
static void frame_tmu0_sampler_invalidate(void) { ++sampler_invalidations; }
static void Con_DPrintf(const char *format, ...) { (void)format; }
''' + match[0] + '\n', encoding='utf-8')
    exe = output / 'provider-device-test.exe'
    subprocess.run([*module.host_compiler_command(host), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(ROOT / 'src'), '-I' + str(output),
                    *map(str, sources), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
    inputs = [*sources, frame, ROOT / 'tools/test-native-provider-device.py',
              ROOT / 'src/renderer/r_native_sst_device.h', ROOT / 'src/renderer/r_native_sst_backend.h',
              ROOT / 'src/renderer/r_native_sst_resources.h', ROOT / 'src/renderer/r_native_sst_raster.h',
              *[ROOT / p for p in ('src/renderer/native/nq_sst.h', 'src/renderer/native/nq_sst_dos.h',
                                  'src/renderer/native/nq_sst_tmu.h', 'src/renderer/native/nq_sst_upload.h',
                                  'src/renderer/native/nq_sst_arena.h', 'src/renderer/native/nq_sst_texture.h',
                                  'src/renderer/native/nq_texture.h')]]
    report = {'pass': True, 'scope': 'provider ownership with modeled lower layers; not GPU or game acceptance',
              'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
              'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}
    receipt = output / 'provider-device-report.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n')
    print('Owned provider device host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
