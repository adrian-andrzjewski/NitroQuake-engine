"""Compare Glide's indexed crop packer against an independent texel oracle."""
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import tempfile

from native_host_test_compiler import select_host_compiler
from native_production_source import production_source


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
FIXTURE = ROOT / 'tools/tests/native/crop-row-copy.c'
MARKER = '/* PRODUCTION_CROP_PACKER */'


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / 'tools' / (name + '.py'))
    instance = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(instance)
    return instance


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    compiler, host = select_host_compiler(module('djgpp-assembler-tool'), args.host_compiler)
    source = production_source(ROOT)
    packer = module('test-native-texture-oracle').function(
        source, 'frame_texture_crop_prepare', 'int')
    fixture = FIXTURE.read_text(encoding='utf-8')
    if fixture.count(MARKER) != 1:
        raise ValueError('expected one production crop packer marker')

    output = ROOT / 'out'
    output.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-crop-row-copy-', dir=output))
    generated = work / 'crop-row-copy.c'
    executable = work / 'crop-row-copy.exe'
    generated.write_text(fixture.replace(MARKER, packer), encoding='utf-8')
    command = [*compiler, '-std=gnu89', '-O2', '-Wall', '-Wextra', '-Werror',
               '-Wno-unused-function',
               '-I' + str(ROOT / 'src'), str(generated),
               str(ROOT / 'src/renderer/native/nq_texture.c'), '-o', str(executable)]
    subprocess.run(command, check=True, timeout=90)
    result = subprocess.run([str(executable)], check=True, capture_output=True,
                            text=True, timeout=30)
    counts = re.fullmatch(r'Crop copies match (\d+) P8 and (\d+) RGB565 bytes in (\d+) cases',
                          result.stdout.strip())
    if not counts or int(counts[1]) < 10_000_000 or int(counts[2]) != 2 * int(counts[1]) or int(counts[3]) < 900:
        raise ValueError('unexpected or incomplete crop coverage: ' + result.stdout)
    report = {
        'pass': True,
        'checkedBytes': int(counts[1]),
        'rgb565CheckedBytes': int(counts[2]),
        'cases': int(counts[3]),
        'sha256': {str(path.relative_to(ROOT)): hashlib.sha256(path.read_bytes()).hexdigest()
                   for path in (SOURCE, FIXTURE, generated, executable)},
        'compilerSha256': hashlib.sha256(host.read_bytes()).hexdigest(),
    }
    receipt = work / 'verification.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print(result.stdout.strip())
    print(receipt)


if __name__ == '__main__':
    main()
