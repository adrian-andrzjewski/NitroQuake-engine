"""Exercise the actual opt-in CPU lightmap export and IO failures.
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
    compiler_command = [str(host)]
    if host.name.lower() in ('zig', 'zig.exe'):
        compiler_command.append('cc')
    output = Path(tempfile.mkdtemp(prefix='native-lightmap-input-', dir=ROOT / 'out'))
    source = ROOT / 'src/renderer/r_native_frame.c'
    # NB-16: light-input/trace functions moved to their own TU; accept the
    # exported (non-static) definitions there as well as frame.c statics.
    trace_source = ROOT / 'src/renderer/r_native_raster_trace.c'
    texts = [source.read_text(encoding='utf-8'),
             trace_source.read_text(encoding='utf-8')]
    functions = []
    for name in ('frame_span', 'frame_member_index', 'frame_light_input_record_from', 'frame_light_input_record', 'frame_world_lightmap_begin',
                 'frame_brush_lightmap_trace',
                 'frame_world_lightmap_surface', 'frame_texture_oracle_lightmap_input'):
        matches = []
        for text in texts:
            matches += re.findall(r'(?ms)^(?:static )?(?:int|void) ' + name + r'\([^)]*\)\s*\n\{.*?^\}',
                                  text)
        if len(matches) != 1:
            raise ValueError('Expected exactly one actual diagnostic function: ' + name)
        functions.append(matches[0])
    (output / 'lightmap-input-function.h').write_text('\n'.join(functions), encoding='utf-8')
    fixture = ROOT / 'tools/tests/native/lightmap-input-export.c'
    exe = output / 'lightmap-input-export.exe'
    subprocess.run(compiler_command + ['-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(output), str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    inputs = [source, trace_source, fixture, Path(__file__)]
    receipt = output / 'lightmap-input-export-report.json'
    receipt.write_text(json.dumps({'pass': True,
        'scope': 'Actual tile/world diagnostic identity, exact light words/styles/masks, bounds and file faults; modeled IO, not runtime lightmap fidelity',
        'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
        'hostCompilerCommand': compiler_command,
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}, indent=2) + '\n')
    print('Native lightmap input export host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
