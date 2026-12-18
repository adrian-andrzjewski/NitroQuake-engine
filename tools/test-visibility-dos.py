"""Qualify and optionally execute actual C/ASM leaf marking in an isolated DOS observer.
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

import _dos_observer as observer

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-','_'),ROOT/'tools'/(name+'.py'))
    result = importlib.util.module_from_spec(spec); spec.loader.exec_module(result)
    return result


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(condition,message):
    if not condition: raise ValueError(message)


def validate_log(text):
    lines = ['VISIBILITY_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE','VISIBILITY_ABI_CONTROLS=5 PASS']
    lines += [f'VISIBILITY_CASE PATH={path} PC={pc} RC={rc} CASES=792 CALLS=2376 PASS'
              for path in ('C','ASM') for pc in (24,53,64) for rc in range(4)]
    lines += ['VISIBILITY_DOS=PASS CASES=19008 CALLS=57024 ABI=PASS CW=RESTORED LEAF=48']
    require(text.splitlines() == lines,'Incomplete, reordered or unexpected visibility observer output.')


def build(output,tool_root,host_compiler):
    require(not output.exists(),'Choose a new observer output directory.')
    shell = shutil.which('pwsh'); require(shell,'PowerShell 7 is required for complete qualification.')
    env,compiler = module('isa-audit-source').toolchain_env(str(tool_root) if tool_root else None)
    host = module('djgpp-assembler-tool').host_compiler(host_compiler)
    output.mkdir(parents=True); objects = output/'obj'; objects.mkdir()
    header,count = module('test-native-visibility-contract').generated_cases()
    require(count == 792,'Review DOS protocol after changing the visibility scenarios.')
    (output/'visibility-cases.h').write_text(header)
    fixture = ROOT/'tools/tests/native/visibility.c'
    observer_source = ROOT/'tools/tests/native/visibility-dos.c'
    source = output/'fixture.c'
    source.write_text('static void visibility_observe(void);\n'
        '#define NQ_VISIBILITY_INVOKE() visibility_observe()\n'
        '#define NQ_VISIBILITY_REPORT(cases,calls) ((void)0)\n'+fixture.read_text()+'\n'
        '#define R_MarkLeaves R_MarkLeaves_C\n#include "renderer/r_visibility_mark.inc"\n'
        '#undef R_MarkLeaves\n'+observer_source.read_text())
    config = ROOT/'tools/native-build.json'
    flags = ['-std=gnu99' if f == '-std=c99' else f for f in json.loads(config.read_text())['cFlags']]
    flags += ['-fno-strict-aliasing','-I'+str(ROOT/'src'),'-I'+str(output)]
    asm_source = ROOT/'tools/tests/native/visibility-asm.S'
    listings = [(source,objects/'fixture.s',objects/'fixture.obj',False),
                (asm_source,objects/'visibility.s',objects/'visibility.obj',True)]
    headers,commands,inputs = {},[],[]
    for src,listing,obj,hand in listings:
        command = [compiler,*flags,'-H','-E' if hand else '-S',str(src),'-o',str(listing)]
        compiled = subprocess.run(command,env=env,capture_output=True,text=True,timeout=90)
        require(compiled.returncode == 0,'Observer compilation failed: '+compiled.stderr)
        for line in compiled.stderr.splitlines():
            match = re.match(r'^\.+ (.+)$',line)
            if match:
                path = Path(match[1]).resolve(); headers[str(path)] = sha(path)
        subprocess.run([compiler,'-c','-x','assembler',str(listing),'-o',str(obj)],env=env,check=True)
        inputs.append(dict(source=str(src),object=str(obj),assembly=str(listing),handwrittenAssembly=hand))
        commands.append(command)
    exe, linked_path = observer.qualify(ROOT, output, inputs, compiler, env, host, 'NQVIS.EXE')
    names = [fixture,observer_source,asm_source,config,Path(__file__),Path(observer.__file__),ROOT/'tools/test-native-visibility-contract.py',
             ROOT/'src/renderer/r_visibility_mark.inc',ROOT/'src/renderer/r_visibility_mark_asm.inc']
    manifest = dict(passed=True,kind='dos-visibility-observer',renderer='none',compilerSha256=sha(Path(compiler)),
        executable=str(exe),executableSha256=sha(exe),linkedProof=str(linked_path),linkedProofSha256=sha(linked_path),
        inputSha256={p.relative_to(ROOT).as_posix():sha(p) for p in names},compilerHeaderSha256=headers,
        generatedSourceSha256=sha(source),generatedCasesSha256=sha(output/'visibility-cases.h'),commands=commands)
    (output/'visibility-diagnostic-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    return manifest


def run(output,manifest,dosbox,profile,timeout):
    def validate(drive):
        validate_log((drive/'VIS.TXT').read_text())
        return dict(cases=19008, calls=57024, abiFaultControls=5, rendering=False,
                    gameAssetsStaged=False, x87Evidence='control-word-only')
    return observer.run(ROOT, output, manifest, dosbox, profile, timeout,
        kind='dos-visibility-observer', manifest_name='visibility-diagnostic-manifest.json', success_key='passed',
        executable_name='NQVIS.EXE', log_name='VIS.TXT', status_name='VIS.STA', validate=validate,
        scope='DOSBox-X CPU observer only; no rendering or physical-hardware acceptance')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('output','tool-root','host-compiler','dosbox','profile'): parser.add_argument('--'+name,type=Path)
    parser.add_argument('--timeout',type=int,default=300)
    args = parser.parse_args()
    require(bool(args.dosbox) == bool(args.profile),'Supply --dosbox and --profile together, or neither.')
    (ROOT/'out').mkdir(exist_ok=True)
    output = (args.output or Path(tempfile.mkdtemp(prefix='visibility-dos-',dir=ROOT/'out'))/'build').resolve()
    manifest = build(output,args.tool_root,args.host_compiler)
    if args.dosbox: run(output,manifest,args.dosbox.resolve(),args.profile.resolve(),args.timeout)
    print('Visibility DOS qualification PASS: '+str(output))


if __name__ == '__main__': main()
