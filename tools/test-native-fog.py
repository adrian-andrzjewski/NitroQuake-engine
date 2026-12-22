"""Compile and run the production fog table/device fixture on the host.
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
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]
FOG_SOURCE = ROOT / 'src/renderer/r_native_fog.c'
FIXTURE = ROOT / 'tools/tests/native/fog.c'
MARKER = '/* PRODUCTION_FOG_GENERATE_INSERTED_HERE */'
SOURCES = (
    'src/renderer/native/nq_fog.c',
    'src/renderer/native/nq_sst_core.c',
    'src/renderer/native/nq_sst_raster.c',
)
PASS_LINE = ('Fog host PASS: linear/exp/exp2 oracle, invalid controls, '
             'exact SST-1 packing, register writes, frontend anchor/mode '
             'mapping')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def digest(path):
    return sha(path.read_bytes())


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def compiler_command_for(args):
    tool_spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(tool_spec)
    tool_spec.loader.exec_module(host_tools)
    if args.host_compiler:
        host = Path(host_tools.host_compiler(args.host_compiler))
        return host, host_tools.host_compiler_command(host)
    try:
        host = Path(host_tools.host_compiler())
        return host, host_tools.host_compiler_command(host)
    except ValueError:
        zig = shutil.which('zig')
        if not zig:
            raise
        return Path(zig), [zig, 'cc']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()

    host, compiler = compiler_command_for(args)
    oracle = module('test-native-texture-oracle')

    # fog_generate is the production frontend table builder (anchor scale,
    # cvar mode mapping); extract its single definition from the aggregate
    # frame-frontend source and compile the owned branch it selects.
    function = oracle.function(production_source(ROOT), 'fog_generate', 'void')
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(MARKER) != 1:
        raise ValueError('expected one production fog_generate insertion marker')
    generated = fixture_text.replace(
        MARKER,
        '#define NQ_DOS_SST1 1\n' + function + '\n#undef NQ_DOS_SST1')

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-fog-', dir=out))
    generated_source = work / 'fog.c'
    executable = work / 'fog-test.exe'
    generated_source.write_text(generated, encoding='utf-8')
    # -UNDEBUG: the fixture's checks are asserts; some host drivers define
    # NDEBUG by default, which would compile them out silently.
    command = [*compiler, '-std=gnu99', '-O2', '-UNDEBUG', '-Wall', '-Wextra',
               '-Werror',
               '-I', str(ROOT / 'src/renderer/native'),
               str(generated_source),
               *(str(ROOT / source) for source in SOURCES),
               '-o', str(executable), '-lm']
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
    if ran.stdout.strip() != PASS_LINE:
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))

    report = {
        'passed': True,
        'scope': ('production NQ_FogFactor/NQ_FogGenerateTable/NQ_FogPackTable, '
                  'production fog_generate frontend anchor/mode mapping, and '
                  'production SST-1 fog register writes compiled as host code '
                  'against mock device IO; no GPU or hardware validation'),
        'compilerSha256': digest(host),
        'compilerCommand': compiler,
        'runnerSha256': digest(Path(__file__)),
        'fixtureSha256': digest(FIXTURE),
        'productionSourceSha256': digest(FOG_SOURCE),
        'productionFunctionSha256': sha(function.encode('utf-8')),
        'sourceSha256': {source: digest(ROOT / source) for source in SOURCES},
        'command': command,
    }
    target = work / 'fog-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native fog fixture PASS: report=%s' % target)


if __name__ == '__main__':
    main()
