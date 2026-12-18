"""Qualify the first-party DJGPP transport with host faults and real i486 COFF.

No DOS executable, device access or physical-hardware acceptance is implied.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    host_tools = module('djgpp-assembler-tool')
    host = host_tools.host_compiler(args.host_compiler)
    host_command = host_tools.host_compiler_command(host)
    (ROOT / 'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-dos-', dir=ROOT / 'out'))
    source = ROOT / 'src/renderer/native/nq_sst_dos.c'
    core = ROOT / 'src/renderer/native/nq_sst_core.c'
    fixture = ROOT / 'tools/tests/native/dos.c'
    shim = ROOT / 'tools/tests/native/dos-shim'
    include = ROOT / 'src/renderer/native'
    exe = work / 'host-test.exe'
    subprocess.run([*host_command, '-std=gnu99', '-O2', '-Wall', '-Wextra', '-Werror', '-UNDEBUG',
        '-I' + str(shim), '-I' + str(include), str(source), str(core),
        str(fixture), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True, timeout=30)
    isa = module('isa-audit-source')
    env, compiler = isa.toolchain_env(str(args.tool_root) if args.tool_root else None)
    flags = json.loads((ROOT / 'tools/native-build.json').read_text())['cFlags']
    flags = ['-std=gnu99' if f == '-std=c99' else f for f in flags]
    objects = work / 'obj'
    objects.mkdir()
    assembly, obj = objects / 'nq_sst_dos.s', objects / 'nq_sst_dos.obj'
    subprocess.run([compiler, *flags, '-S', str(source), '-o', str(assembly)], env=env, check=True)
    subprocess.run([compiler, '-c', '-x', 'assembler', str(assembly), '-o', str(obj)], env=env, check=True)
    inputs = work / 'inputs.json'
    inputs.write_text(json.dumps([dict(source=str(source), object=str(obj), assembly=str(assembly), handwrittenAssembly=False)]))
    subprocess.run([sys.executable, str(ROOT / 'tools/project-source-proofs.py'), '--inputs', str(inputs),
        '--compiler', compiler, '--output', str(work / 'proofs')], env=env, check=True)
    command = [shutil.which('pwsh') or 'powershell', '-NoProfile', '-File', str(ROOT / 'tools/isa-audit.ps1'),
        '-BuildRoot', str(work), '-ObjectRoot', str(objects), '-MaxIsa', 'i486', '-SkipExecutable', '-FailOnViolation',
        '-ObjectCodeDataProofJson', str(work / 'proofs/proof-index.json')]
    if args.tool_root:
        command += ['-ToolRoot', str(args.tool_root)]
    subprocess.run(command, check=True)
    target = json.loads((ROOT / 'tools/dos-toolchain.json').read_text())['djgpp']['target']
    nm = Path(compiler).parent / (target + '-nm.exe')
    undefined = subprocess.check_output([str(nm), '-u', str(obj)], env=env, text=True)
    calls = {row.split()[-1] for row in undefined.splitlines() if row.strip()}
    project_dependencies = {'_NQ_SST_Drain'}
    expected_runtime_calls = {'___dpmi_' + name for name in ('int', 'allocate_ldt_descriptors', 'free_ldt_descriptor',
        'set_segment_base_address', 'set_segment_limit', 'physical_address_mapping', 'free_physical_address_mapping')}
    expected = project_dependencies | expected_runtime_calls
    if calls != expected:
        raise ValueError('Unexpected transport dependencies: ' + repr(calls ^ expected))
    paths = [source, core, include / 'nq_sst.h', include / 'nq_sst_dos.h',
        fixture, *shim.rglob('*.h')]
    report = {'pass': True, 'scope': 'host fault model and source-bound target object; not DOS runtime or hardware',
        'inputSha256': {p.relative_to(ROOT).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in paths},
        'directRuntimeCalls': sorted(calls - project_dependencies),
        'directProjectDependencies': sorted(calls & project_dependencies), 'cFlags': flags}
    report['compilerSha256'] = hashlib.sha256(Path(compiler).read_bytes()).hexdigest()
    report['hostCompilerSha256'] = hashlib.sha256(host.read_bytes()).hexdigest()
    report['objectSha256'] = hashlib.sha256(obj.read_bytes()).hexdigest()
    (work / 'transport-report.json').write_text(json.dumps(report, indent=2) + '\n')
    print('DOS transport qualification PASS: ' + str(work / 'transport-report.json'))


if __name__ == '__main__':
    main()
