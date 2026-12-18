"""Compile and validate the production native RGB565 water-warp kernel."""
import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_warp.c'
FIXTURE = ROOT / 'tools/tests/native/water-warp-rgb565.c'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    if args.host_compiler:
        compiler = [str(args.host_compiler)]
        if Path(compiler[0]).stem.lower() == 'zig':
            compiler.append('cc')
    elif os.environ.get('CC'):
        compiler = [part.strip('"') for part in shlex.split(
                os.environ['CC'], posix=(os.name != 'nt'))]
        if compiler and Path(compiler[0]).stem.lower() == 'zig':
            compiler.insert(1, 'cc')
    elif shutil.which('gcc'):
        compiler = [shutil.which('gcc')]
    elif shutil.which('clang'):
        compiler = [shutil.which('clang')]
    elif shutil.which('zig'):
        compiler = [shutil.which('zig'), 'cc']
    else:
        raise RuntimeError('A host C compiler is required for the pure warp fixture.')
    with tempfile.TemporaryDirectory(prefix='nq-native-warp-') as temporary:
        executable = Path(temporary) / 'water-warp-test.exe'
        command = compiler + ['-std=c89', '-Wall', '-Wextra', '-Werror',
                              '-I', str(ROOT / 'src'), str(SOURCE),
                              str(FIXTURE), '-o', str(executable)]
        subprocess.run(command, check=True, cwd=ROOT)
        result = subprocess.run([str(executable)], check=True, cwd=ROOT,
                                text=True, capture_output=True)
        print(result.stdout, end='')


if __name__ == '__main__':
    main()
