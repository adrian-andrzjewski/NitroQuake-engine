"""Compile the actual owned raster provider with numeric/IO host oracles.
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

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    host = module.host_compiler(args.host_compiler)
    host_command = module.host_compiler_command(host)
    output = Path(tempfile.mkdtemp(prefix='native-provider-raster-', dir=ROOT / 'out'))
    config = json.loads((ROOT / 'tools/native-build.json').read_text())
    fixture = ROOT / 'tools/tests/native/provider-raster.c'
    exe = output / 'provider-raster-test.exe'
    subprocess.run([*host_command, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(ROOT / 'src'), '-I' + str(ROOT / 'src/renderer/native'),
                    *[str(ROOT / p) for p in config['sources']], str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    # Compile the actual frontend formatter with worst-case unsigned words.
    # This checks both its fixed buffer bound and lossless JSON serialization.
    # NB-16: trace formatters moved from r_native_frame.c to their own TU.
    trace_source = ROOT / 'src/renderer/r_native_raster_trace.c'
    matches = re.findall(r'(?ms)^static void frame_raster_trace_record\(.*?^}', trace_source.read_text(encoding='utf-8'))
    if len(matches) != 1:
        raise ValueError('Expected one actual raster trace formatter')
    formatter = output / 'formatter.c'
    formatter.write_text('#include <stdio.h>\n#include <stdint.h>\n#include <string.h>\n'
        '#include "renderer/r_native_sst_raster.h"\n#define Con_DPrintf printf\n'
        'static int r_native_raster_trace_frame = 59;\n'
        'static uint32_t r_native_raster_trace_sequence, r_native_raster_trace_face = 4936;\n'
        + matches[0] + '\nint main(void) { rnb_raster_trace_t value; '
        'memset(&value,255,sizeof(value)); frame_raster_trace_record(0,&value); return 0; }\n', encoding='utf-8')
    formatter_exe = output / 'formatter.exe'
    subprocess.run([*host_command, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
        '-I' + str(ROOT / 'src'), str(formatter), '-o', str(formatter_exe)], check=True)
    formatted = subprocess.check_output([str(formatter_exe)], text=True, timeout=30).strip()
    assert len(formatted) < 1024 and formatted.startswith('NQRASTER_TRIANGLE_JSON:')
    record = json.loads(formatted.split(':', 1)[1])
    assert record['frame'] == 59 and record['seq'] == 1 and record['face'] == 4936
    assert record['usedPlanes'] == record['command'] == 0xffffffff
    for name, count in [('state', 13), ('xy', 6), ('planes', 24)]:
        assert record[name] == [0xffffffff] * count
    # Compile the actual opt-in surface formatter; mode 1 must emit nothing.
    surfaces = re.findall(r'(?ms)^void frame_raster_trace_surface\(.*?^}', trace_source.read_text(encoding='utf-8'))
    assert len(surfaces) == 1
    surface_c = output / 'surface-formatter.c'
    surface_c.write_text('#include <stdio.h>\n#include <stdint.h>\n'
        '#define Con_DPrintf printf\n'
        'typedef struct { int unused; } texture_t;\n'
        'typedef struct { texture_t **textures; int numtextures; } model_t;\n'
        'static int r_native_raster_trace_frame = 59, r_native_raster_trace_mode;\n'
        + surfaces[0] + '\nint main(void) { texture_t a={0}, b={0}; '
        'texture_t *textures[2]={&a,&b}; model_t model={textures,2}; '
        'r_native_raster_trace_mode=1; frame_raster_trace_surface(&model,4936,&a,0); '
        'r_native_raster_trace_mode=2; frame_raster_trace_surface(&model,4937,&b,31); '
        'r_native_raster_trace_frame=-1; frame_raster_trace_surface(&model,4938,&a,0); '
        'return 0; }\n', encoding='utf-8')
    surface_exe = output / 'surface-formatter.exe'
    subprocess.run([*host_command, '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(surface_c), '-o', str(surface_exe)], check=True)
    surface_lines = subprocess.check_output([str(surface_exe)], text=True, timeout=30).strip().splitlines()
    assert len(surface_lines) == 1 and surface_lines[0].startswith('NQRASTER_SURFACE_JSON:')
    assert json.loads(surface_lines[0].split(':', 1)[1]) == {'frame': 59, 'pass': 31, 'face': 4937, 'textureIndex': 1}
    inputs = [fixture, Path(__file__), trace_source, ROOT / 'src/renderer/r_native_sst_raster.c',
              ROOT / 'src/renderer/r_native_sst_raster.h', ROOT / 'src/renderer/r_native_sst_backend.h',
              ROOT / 'src/renderer/r_native_sst_device.h', ROOT / 'src/renderer/r_native_sst_resources.h',
              ROOT / 'tools/native-build.json',
              *[ROOT / p for p in config['sources'] + config['headers']]]
    report = {'pass': True, 'scope': 'production raster provider with modeled IO, not GPU/game acceptance',
              'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
              'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}
    receipt = output / 'provider-raster-report.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n')
    print('Owned provider raster host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
