"""Qualify and optionally run the real C/ASM particle observer under DOS.

CPU simulation/presentation-order test only: no game assets or GPU submission.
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

from _nq import dump_flags

import _dos_observer as observer

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT/'tools'/(name+'.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def validate_log(log):
    expected = ['PARTICLE_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE']
    for path in ('C', 'ASM'):
        expected += [f'PARTICLE_CASE PATH={path} PC={pc} RC={rc} SEQUENCES=2 FRAMES=8 PASS'
                     for pc in (24, 53, 64) for rc in range(4)]
        expected += [f'PARTICLE_GRAVITY PATH={path} VALUE=800 PC=53 RC=0 PASS']
    expected += ['PARTICLE_DOS=PASS CASES=24 SEQUENCES=52 FRAMES=208 X87=RESTORED LAYOUT=40']
    require(log.splitlines() == expected, 'Incomplete, reordered or unexpected particle observer output.')


def build(output, tool_root, host_compiler, zero_xy):
    require(not output.exists(), 'Choose a new diagnostic output directory.')
    shell = shutil.which('pwsh')
    require(shell, 'PowerShell 7 is required for complete executable qualification.')
    env, compiler = module('isa-audit-source').toolchain_env(str(tool_root) if tool_root else None)
    host = module('djgpp-assembler-tool').host_compiler(host_compiler)
    output.mkdir(parents=True)
    objects = output/'obj'
    objects.mkdir()
    generated, names = module('test-particle-order').fixture_source()
    source = output/'fixture.c'
    source.write_text(generated, encoding='utf-8')
    assembly_source = ROOT/'src/renderer/asm486_particles.s'
    failure_source = ROOT/'tools/tests/renderer/particle-observer-fail.c'
    names += [assembly_source, ROOT/'src/asm_i386.h', ROOT/'src/renderer/d_ifacea.h',
              ROOT/'src/renderer/asm_draw.h', failure_source, Path(__file__), Path(observer.__file__)]
    for name in re.findall(r'#include "([^"\n]+)"', assembly_source.read_text(encoding='utf-8')):
        # Local traversal templates join the provenance set after extraction.
        if (assembly_source.parent/name).is_file():
            names.append(assembly_source.parent/name)
    flags = dump_flags('-Configuration', 'i486-release')
    switches = ['-DPROFILE486', '-DPROFILE_ACTIVE=1', '-DPARTICLE_DOS_OBSERVER',
                ('-D' if zero_xy else '-U')+'ASM486_GIB_TRAIL_SKIP_ZERO_XY']
    cflags = flags['cFlags']+switches+['-Wall', '-Wextra', '-Werror', '-I'+str(assembly_source.parent)]
    c_assembly, c_object = objects/'fixture.s', objects/'fixture.obj'
    a_assembly, a_object = objects/'particles.s', objects/'particles.obj'
    f_assembly, f_object = objects/'failure.s', objects/'failure.obj'
    subprocess.run([compiler, *cflags, '-S', str(source), '-o', str(c_assembly)], env=env, check=True)
    subprocess.run([compiler, *flags['asmFlags'], *switches, '-E', str(assembly_source),
                    '-o', str(a_assembly)], env=env, check=True)
    subprocess.run([compiler, *cflags, '-S', str(failure_source), '-o', str(f_assembly)], env=env, check=True)
    inputs = []
    for src, listing, obj, hand in ((source, c_assembly, c_object, False),
                                    (assembly_source, a_assembly, a_object, True),
                                    (failure_source, f_assembly, f_object, False)):
        subprocess.run([compiler, '-c', '-x', 'assembler', str(listing), '-o', str(obj)], env=env, check=True)
        inputs.append(dict(source=str(src), object=str(obj), assembly=str(listing), handwrittenAssembly=hand))
    executable, linked_path = observer.qualify(ROOT, output, inputs, compiler, env, host, 'NQPART.EXE')
    report = {'pass': True, 'kind': 'dos-particle-observer', 'renderer': 'none', 'zeroXY': zero_xy,
              'profile': 'compiled-active', 'executable': str(executable), 'executableSha256': sha(executable),
              'compilerSha256': sha(Path(compiler)), 'resolvedFlags': flags, 'cFlags': cflags, 'asmSwitches': switches,
              'generatedSourceSha256': sha(source), 'linkedProof': str(linked_path), 'linkedProofSha256': sha(linked_path),
              'inputSha256': {p.relative_to(ROOT).as_posix(): sha(p) for p in names},
              'scope': 'qualified CPU observer only; runtime pending; no game/GPU/physical acceptance'}
    (output/'particle-diagnostic-manifest.json').write_text(json.dumps(report, indent=2)+'\n')
    return report


def run(output, manifest, dosbox, profile, timeout):
    def validate(drive):
        validate_log((drive/'PART.TXT').read_text())
        return dict(cases=24, frames=208, nativeRendering=False, softwareFallback=False, gameAssetsStaged=False)
    return observer.run(ROOT, output, manifest, dosbox, profile, timeout,
        kind='dos-particle-observer', manifest_name='particle-diagnostic-manifest.json', success_key='pass',
        executable_name='NQPART.EXE', log_name='PART.TXT', status_name='PART.STA', validate=validate,
        scope='DOSBox-X CPU observer only; no native rendering or physical hardware')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--tool-root', type=Path)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--zero-xy', action='store_true')
    parser.add_argument('--dosbox', type=Path)
    parser.add_argument('--profile', type=Path)
    parser.add_argument('--timeout', type=int, default=180)
    args = parser.parse_args()
    require(bool(args.dosbox) == bool(args.profile), 'Supply --dosbox and --profile together, or neither.')
    (ROOT/'out').mkdir(exist_ok=True)
    output = (args.output or Path(tempfile.mkdtemp(prefix='particle-dos-', dir=ROOT/'out'))/'build').resolve()
    manifest = build(output, args.tool_root, args.host_compiler, args.zero_xy)
    if args.dosbox:
        report = run(output, manifest, args.dosbox.resolve(), args.profile.resolve(), args.timeout)
        require(report['pass'], 'DOS observer failed.')
    print('Particle DOS qualification PASS: '+str(output))


if __name__ == '__main__':
    main()
