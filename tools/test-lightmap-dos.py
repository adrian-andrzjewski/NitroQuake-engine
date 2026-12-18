"""Qualify CPU lighting and optional ASM leaves with real DOS engine layouts.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tempfile

import _dos_observer as observer

ROOT = Path(__file__).resolve().parents[1]


ASM_LEAVES = frozenset('_'+name for name in (
    'R_BuildLightMapFusedNoDlights_asm486','R_BuildLightMapNormalize_asm486',
    'R_AddDynamicLightSamples_asm486'))
ASM_SWITCHES = ['-DASM486_FUSED_LIGHTMAP=1','-DASM486_LIGHTMAP_NORMALIZE=1','-DASM486_DYNAMIC_LIGHTS=1']


def variant(asm_leaves,abi=False):
    path,kind = ('ASM_LEAVES','dos-lightmap-asm-leaf-observer') if asm_leaves else ('C','dos-lightmap-c-observer')
    return path,kind+('-abi' if abi else '')


def validate_log(text,path='C',abi=False):
    observer.require(path in ('C','ASM_LEAVES'),'Unknown lightmap path.')
    expected = ['LIGHTMAP_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE',
                'LIGHTMAP_LAYOUT POINTERS=32 SURFACE=64 DRAWSURF=44 PASS']
    for pc in (24,53,64):
        for rc in range(4):
            expected += ['PASS: 322 CPU lighting oracle/guard checks',
                         f'LIGHTMAP_CASE PATH={path} PC={pc} RC={rc} CHECKS=322 PASS']
            if abi: expected += [f'LIGHTMAP_ABI PATH={path} PC={pc} RC={rc} CALLS=74 CONTROLS=9 PASS']
    suffix = ' ABI_CALLS=888 ABI_CONTROLS=108' if abi else ''
    expected += [f'LIGHTMAP_DOS=PASS PATH={path} CHECKS=3864{suffix} CW=RESTORED']
    observer.require(text.splitlines() == expected,'Incomplete or unexpected DOS lightmap output.')


def validate_negative(text,errors,status):
    observer.require(status.strip() == 'EXPECTED_FAILURE' and text.splitlines() == [
        'LIGHTMAP_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE','LIGHTMAP_NEGATIVE=ARMED'],
        'Lightmap negative did not stop at its armed oracle.')
    lines = errors.splitlines()
    observer.require(len(lines) == 2 and lines[0] == 'negative-oracle sample 0: got 16320 expected 0' and
        re.fullmatch(r'negative-oracle: lightmap oracle mismatch \(line [1-9]\d*\)',lines[1]),
        'Lightmap negative lacks the actual target mismatch.')


def leaf_binding(c_object,asm_object=None):
    """Require actual C call relocations and exactly the maintained leaf exports."""
    boundary = observer.module(ROOT,'coff-code-data')
    sections,symbols = boundary.coff(c_object)
    undefined = {s['name'] for s in symbols if s['storage'] == 2 and s['section'] == 0}
    text = sections['.text']
    calls = {name:sum(r[1] == 20 and r[2] == name and r[0] > 0 and
                     text['bytes'][r[0]-1] in (0xe8,0xe9) for r in text['relocations'])
             for name in ASM_LEAVES}
    if asm_object is None:
        observer.require(not undefined.intersection(ASM_LEAVES) and not any(calls.values()),
                         'C lightmap observer unexpectedly selects ASM leaves.')
        return dict(selected=False)
    sections,symbols = boundary.coff(asm_object)
    exports = {s['name'] for s in symbols if s['storage'] == 2 and s['section'] > 0}
    observer.require(exports == ASM_LEAVES and
                     all(s['section'] == sections['.text']['number'] for s in symbols if s['storage'] == 2) and
                     undefined.intersection(ASM_LEAVES) == ASM_LEAVES and all(calls.values()),
                     'Lightmap observer must call exactly the three standalone ASM leaves, without stubs.')
    return dict(selected=True,exports=sorted(exports),directTransferRelocations=calls,
                assemblyObjectSha256=observer.sha(asm_object))


def build(output,tool_root,host_compiler,asm_leaves=False,abi=False):
    observer.require(not output.exists(),'Choose a fresh lightmap observer output directory.')
    env,compiler = observer.module(ROOT,'isa-audit-source').toolchain_env(str(tool_root) if tool_root else None)
    host = observer.module(ROOT,'djgpp-assembler-tool').host_compiler(host_compiler)
    contract = observer.module(ROOT,'test-native-lightmap-contract')
    texts = {p:(ROOT/p).read_text() for p in contract.INPUTS}
    functions = {key:contract.function(texts[p],name) for key,(p,name) in contract.FUNCTIONS.items()}
    if abi: functions['samples'] = contract.function(texts[contract.SURF],'R_AddDynamicLightSamples_C')
    cases = contract.fixtures()
    observer.require(len(cases) == 221,'Review the target protocol after changing lightmap cases.')
    owner_source = ROOT/'tools/tests/native/lightmap-owners.c'
    dos_source = ROOT/'tools/tests/native/lightmap-dos.c'
    marker = 'static struct { unsigned before[4]; BLOCKLIGHT_DECL unsigned after[4]; } guarded;'
    observer.require(contract.OWNERS.count(marker) == 1,'Review lightmap guard backing boundary.')
    owners = owner_source.read_text()+'\n'+contract.OWNERS[contract.OWNERS.index(marker):]
    generated = contract.harness(texts,functions,cases,
        types='#include "quakedef.h"\n#include "renderer/r_local.h"\n',owners=owners,
        boolean_contribution=asm_leaves)
    output.mkdir(parents=True); objects = output/'obj'; objects.mkdir()
    source = output/'fixture.c'
    abi_text = ''
    if abi:
        abi_model = observer.module(ROOT,'_lightmap_abi')
        abi_text,count = abi_model.cases(contract)
        observer.require(count == 74,'Review the protocol after changing ABI cases.')
        (output/'lightmap-abi-cases.h').write_text(abi_text)
        abi_c = ROOT/'tools/tests/native/lightmap-abi.c'
        abi_text = abi_c.read_text()+'\n'
    source.write_text('#define main lightmap_case_main\n'+generated+'\n#undef main\n'+abi_text+dos_source.read_text())
    config = ROOT/'tools/native-build.json'
    flags = ['-std=gnu99' if f == '-std=c99' else f for f in json.loads(config.read_text())['cFlags']]
    # Retain the original C function's declaration used only by its ASM path.
    flags += ['-fno-inline','-Wno-error=unused-variable','-I'+str(ROOT/'src')]
    if asm_leaves: flags += ASM_SWITCHES+['-DNQ_LIGHTMAP_ASM_LEAVES=1']
    if abi: flags += ['-DNQ_LIGHTMAP_ABI=1']
    listing,obj = objects/'fixture.s',objects/'fixture.obj'
    command = [compiler,*flags,'-H','-S',str(source),'-o',str(listing)]
    compiled = subprocess.run(command,env=env,capture_output=True,text=True,timeout=90)
    (output/'compile.txt').write_text(compiled.stdout+compiled.stderr)
    observer.require(compiled.returncode == 0,'Lightmap observer compile failed; see '+str(output/'compile.txt')+'\n'+
                     '\n'.join(s for s in compiled.stderr.splitlines() if 'error:' in s))
    headers = {}
    for line in compiled.stderr.splitlines():
        match = re.match(r'^\.+ (.+)$',line)
        if match:
            path = Path(match[1]).resolve(); headers[str(path)] = observer.sha(path)
    subprocess.run([compiler,'-c','-x','assembler',str(listing),'-o',str(obj)],env=env,check=True)
    inputs = [dict(source=str(source),assembly=str(listing),object=str(obj),handwrittenAssembly=False)]
    commands = [command]
    asm_object = None
    if asm_leaves:
        asm_source = ROOT/'src/renderer/asm486_lighting.s'
        asm_listing,asm_object = objects/'lighting.s',objects/'lighting.obj'
        asm_command = [compiler,'-march=i486','-mtune=i486','-I'+str(ROOT/'src'),
                       '-x','assembler-with-cpp','-H','-E',str(asm_source),'-o',str(asm_listing)]
        preprocessed = subprocess.run(asm_command,env=env,capture_output=True,text=True,timeout=90)
        (output/'assembly-compile.txt').write_text(preprocessed.stdout+preprocessed.stderr)
        observer.require(preprocessed.returncode == 0,'Lightmap ASM preprocessing failed.')
        for line in preprocessed.stderr.splitlines():
            match = re.match(r'^\.+ (.+)$',line)
            if match:
                path = Path(match[1]).resolve(); headers[str(path)] = observer.sha(path)
        subprocess.run([compiler,'-c','-x','assembler',str(asm_listing),'-o',str(asm_object)],env=env,check=True)
        inputs.append(dict(source=str(asm_source),assembly=str(asm_listing),object=str(asm_object),handwrittenAssembly=True))
        commands.append(asm_command)
    binding = leaf_binding(obj,asm_object)
    if abi:
        abi_source = ROOT/'tools/tests/native/lightmap-abi.S'
        abi_listing,abi_object = objects/'lightmap-abi.s',objects/'lightmap-abi.obj'
        abi_command = [compiler,'-march=i486','-mtune=i486','-x','assembler-with-cpp',
                       '-E',str(abi_source),'-o',str(abi_listing)]
        subprocess.run(abi_command,env=env,check=True)
        subprocess.run([compiler,'-c','-x','assembler',str(abi_listing),'-o',str(abi_object)],env=env,check=True)
        inputs.append(dict(source=str(abi_source),assembly=str(abi_listing),object=str(abi_object),handwrittenAssembly=True))
        commands.append(abi_command)
    executable,proof = observer.qualify(ROOT,output,inputs,compiler,env,host,'NQLIGHT.EXE',link_math=True)
    names = [ROOT/p for p in contract.INPUTS]+[owner_source,dos_source,config,Path(__file__),
        Path(contract.__file__),Path(observer.__file__)]
    if asm_leaves: names.append(asm_source)
    if abi: names += [abi_c,abi_source,Path(abi_model.__file__)]
    path,kind = variant(asm_leaves,abi)
    manifest = dict(passed=True,kind=kind,renderer='none',path=path,abi=abi,asmLeafBinding=binding,
        executable=str(executable),executableSha256=observer.sha(executable),
        compilerSha256=observer.sha(Path(compiler)),linkedProof=str(proof),linkedProofSha256=observer.sha(proof),
        inputSha256={p.relative_to(ROOT).as_posix():observer.sha(p) for p in names},
        compilerHeaderSha256=headers,generatedSourceSha256=observer.sha(source),commands=commands,
        functionSha256={k:contract.digest(v.encode()) for k,v in functions.items()},linkMath=True)
    if abi: manifest['generatedAbiCasesSha256'] = observer.sha(output/'lightmap-abi-cases.h')
    (output/'lightmap-diagnostic-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    return manifest


def run(output,manifest,dosbox,profile,timeout):
    abi = manifest['abi']
    path,kind = variant(manifest['asmLeafBinding']['selected'],abi)
    observer.require(manifest['path'] == path,'Conflicting lightmap selection.')
    commands = ['@echo off','NQLIGHT.EXE --negative-oracle > NEG.TXT','if errorlevel 1 goto expected',
        'echo UNEXPECTED_SUCCESS>NEG.STA','goto done',':expected','echo EXPECTED_FAILURE>NEG.STA',
        'NQLIGHT.EXE > LIGHT.TXT','if errorlevel 1 goto failed','echo OK>LIGHT.STA','goto done',
        ':failed','echo FAIL>LIGHT.STA',':done','echo COMPLETE>DONE.TXT','exit']
    def validate(drive):
        observer.require((drive/'LIGHTERR.TXT').read_bytes() == b'','Lightmap target reported errors.')
        validate_log((drive/'LIGHT.TXT').read_text(),path,abi)
        validate_negative((drive/'NEG.TXT').read_text(),(drive/'NEGERR.TXT').read_text(),(drive/'NEG.STA').read_text())
        return dict(path=path,checks=3864,x87Environments=12,
            abiCalls=888 if abi else 0,abiFaultControls=108 if abi else 0,
            x87Evidence='control-word-and-TOP' if abi else 'control-word-only',negativeOracleDetected=True,
            positiveDiagnosticSha256=observer.sha(drive/'LIGHTERR.TXT'),
            negativeLogSha256=observer.sha(drive/'NEG.TXT'),negativeStatusSha256=observer.sha(drive/'NEG.STA'),
            mismatchDiagnosticSha256=observer.sha(drive/'NEGERR.TXT'),rendering=False,gameAssetsStaged=False)
    return observer.run(ROOT,output,manifest,dosbox,profile,timeout,
        kind=kind,manifest_name='lightmap-diagnostic-manifest.json',success_key='passed',
        executable_name='NQLIGHT.EXE',log_name='LIGHT.TXT',status_name='LIGHT.STA',validate=validate,commands=commands,
        scope='Source-extracted C lighting with real DOS engine types; '+
              ('three selected ASM leaves; ' if path == 'ASM_LEAVES' else 'C-only; ')+
              ('bounded register/stack/DF/CW/TOP observer; ' if abi else '')+
              'no full ASM dispatcher, full x87 environment, GPU lightmaps, Glide ABI or physical acceptance')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('output','tool-root','host-compiler','dosbox','profile'): parser.add_argument('--'+name,type=Path)
    parser.add_argument('--timeout',type=int,default=600)
    parser.add_argument('--asm-leaves',action='store_true',help='Select the three existing standalone ASM leaf kernels.')
    parser.add_argument('--abi',action='store_true',help='Also observe bounded direct calls and nine ABI failure controls.')
    args = parser.parse_args()
    observer.require(bool(args.dosbox) == bool(args.profile),'Supply --dosbox and --profile together, or neither.')
    (ROOT/'out').mkdir(exist_ok=True)
    output = (args.output or Path(tempfile.mkdtemp(prefix='lightmap-dos-',dir=ROOT/'out'))/'build').resolve()
    manifest = build(output,args.tool_root,args.host_compiler,args.asm_leaves,args.abi)
    if args.dosbox: run(output,manifest,args.dosbox.resolve(),args.profile.resolve(),args.timeout)
    print(manifest['path']+' lightmap DOS qualification PASS: '+str(output))


if __name__ == '__main__': main()
