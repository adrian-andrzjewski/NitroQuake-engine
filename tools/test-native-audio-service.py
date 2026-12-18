"""Compile actual sound-service functions against clock, DMA and mixer controls.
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
    output = Path(tempfile.mkdtemp(prefix='native-audio-service-', dir=ROOT / 'out'))
    source = ROOT / 'src/audio/snd_dma.c'
    text = source.read_text(encoding='utf-8')
    functions = []
    for name in ('S_ServiceStats_f', 'S_ServiceStart', 'S_ServiceEnd',
                 'S_ExtraUpdateDuringRender', 'S_ExtraUpdateAtRenderBoundary'):
        matches = re.findall(r'(?ms)^(?:static void|static double|void) ' + name + r'\s*\([^)]*\)\s*\n\{.*?^\}', text)
        if len(matches) != 1:
            raise ValueError('Expected exactly one actual audio function: ' + name)
        functions.append(matches[0])
    (output / 'audio-service-functions.h').write_text('\n'.join(functions), encoding='utf-8')
    fixture = ROOT / 'tools/tests/native/audio-service.c'
    exe = output / 'audio-service.exe'
    subprocess.run([*module.host_compiler_command(host), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
                    '-I' + str(output), str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=60)
    inputs = [source, fixture, Path(__file__)]
    receipt = output / 'audio-service-report.json'
    receipt.write_text(json.dumps({'pass': True,
        'scope': 'Actual audio service throttling, disabled paths, DMA ring scaling, x87 restoration and optional service diagnostics; modeled clock/mixer, not runtime audio quality',
        'inputSha256': {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest()}, indent=2) + '\n')
    print('Native audio service host qualification PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
