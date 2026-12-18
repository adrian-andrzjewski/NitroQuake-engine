"""Execute the actual driver and existing error model as a qualified DOS CPU observer.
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


def validate_log(text):
    expected = [
        'CONTROL_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE',
        'Native control PASS: three DAC models, 1213 injected I/O failures/retries, cleanup and timeout cases',
        'Native fixed-mode host PASS: three DACs, timing/CLUT, GPU fill/clip model, 815 setup failures/retries',
        'Native post-effect errors PASS: startup=1213 mode=815 shutdown=27; cleanup, no-IO quarantine and reentry',
        'Native combined errors PASS: 260 timeout/cleanup pairs, before/after effects, failed retry, retained original cause and reentry',
        'CONTROL_DOS=PASS POST_EFFECT=2055 COMBINED=260 POINTERS=32',
    ]
    observer.require(text.splitlines() == expected, 'Incomplete or unexpected DOS control model output.')


def validate_negative(text, errors, status):
    observer.require(status.strip() == 'EXPECTED_FAILURE' and text.splitlines() == [
        'CONTROL_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE', 'CONTROL_NEGATIVE=ARMED'],
        'Control negative did not terminate at its armed assertion.')
    observer.require(re.search(r'^Assertion failed at (?:[^\r\n]*[\\/])?device\.c line [1-9]\d*, '
                              r'function write32: m->config & 1U\r?$',errors,re.M),
        'Control negative lacks its actual target assertion diagnostic.')


def build(output, tool_root, host_compiler):
    observer.require(not output.exists(), 'Choose a new control observer output directory.')
    env, compiler = observer.module(ROOT, 'isa-audit-source').toolchain_env(str(tool_root) if tool_root else None)
    host = observer.module(ROOT, 'djgpp-assembler-tool').host_compiler(host_compiler)
    output.mkdir(parents=True); objects = output/'obj'; objects.mkdir()
    config = ROOT/'tools/native-build.json'
    flags = json.loads(config.read_text())['cFlags']
    flags = ['-std=gnu99' if f == '-std=c99' else f for f in flags]
    flags += ['-I'+str(ROOT/'src/renderer/native')]
    sources = [ROOT/'src/renderer/native/nq_sst_core.c',ROOT/'src/renderer/native/nq_sst_device.c',
               ROOT/'tools/tests/native/control-dos.c']
    inputs, headers, commands = [], {}, []
    for source in sources:
        listing, obj = objects/(source.stem+'.s'), objects/(source.stem+'.obj')
        command = [compiler,*flags,'-H','-S',str(source),'-o',str(listing)]
        compiled = subprocess.run(command,env=env,capture_output=True,text=True,timeout=90)
        observer.require(compiled.returncode == 0,'Control observer compile failed: '+compiled.stderr)
        for line in compiled.stderr.splitlines():
            match = re.match(r'^\.+ (.+)$',line)
            if match:
                path = Path(match[1]).resolve(); headers[str(path)] = observer.sha(path)
        subprocess.run([compiler,'-c','-x','assembler',str(listing),'-o',str(obj)],env=env,check=True)
        inputs.append(dict(source=str(source),assembly=str(listing),object=str(obj),handwrittenAssembly=False))
        commands.append(command)
    executable, proof = observer.qualify(ROOT,output,inputs,compiler,env,host,'NQFCTL.EXE')
    names = sources+[ROOT/'tools/tests/native/device.c',config,Path(__file__),Path(observer.__file__)]
    manifest = dict(passed=True,kind='dos-control-model-observer',renderer='none',
        executable=str(executable),executableSha256=observer.sha(executable),compilerSha256=observer.sha(Path(compiler)),
        linkedProof=str(proof),linkedProofSha256=observer.sha(proof),compilerHeaderSha256=headers,commands=commands,
        inputSha256={p.relative_to(ROOT).as_posix():observer.sha(p) for p in names})
    (output/'control-diagnostic-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    return manifest


def run(output, manifest, dosbox, profile, timeout):
    commands = ['@echo off','NQFCTL.EXE --fail-assert > NEG.TXT','if errorlevel 1 goto expected',
        'echo UNEXPECTED_SUCCESS>NEG.STA','goto done',':expected','echo EXPECTED_FAILURE>NEG.STA',
        'NQFCTL.EXE > CONTROL.TXT','if errorlevel 1 goto failed','echo OK>CONTROL.STA','goto done',
        ':failed','echo FAIL>CONTROL.STA',':done','echo COMPLETE>DONE.TXT','exit']
    def validate(drive):
        validate_log((drive/'CONTROL.TXT').read_text())
        validate_negative((drive/'NEG.TXT').read_text(),(drive/'NEGERR.TXT').read_text(),(drive/'NEG.STA').read_text())
        return dict(postEffectCases=2055,combinedFaultCases=260,negativeAssertionDetected=True,
            negativeLogSha256=observer.sha(drive/'NEG.TXT'),assertionDiagnosticSha256=observer.sha(drive/'NEGERR.TXT'),
            negativeStatusSha256=observer.sha(drive/'NEG.STA'),
            faultInjection='guest model callbacks only',rendering=False,hardwareIo=False,gameAssetsStaged=False)
    return observer.run(ROOT,output,manifest,dosbox,profile,timeout,
        kind='dos-control-model-observer',manifest_name='control-diagnostic-manifest.json',success_key='passed',
        executable_name='NQFCTL.EXE',log_name='CONTROL.TXT',status_name='CONTROL.STA',validate=validate,commands=commands,
        scope='DOSBox-X 32-bit CPU/model observer; no physical IO errors, GPU rendering or hardware compatibility acceptance')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('output','tool-root','host-compiler','dosbox','profile'): parser.add_argument('--'+name,type=Path)
    parser.add_argument('--timeout',type=int,default=600)
    args = parser.parse_args()
    observer.require(bool(args.dosbox) == bool(args.profile),'Supply --dosbox and --profile together, or neither.')
    (ROOT/'out').mkdir(exist_ok=True)
    output = (args.output or Path(tempfile.mkdtemp(prefix='control-dos-',dir=ROOT/'out'))/'build').resolve()
    manifest = build(output,args.tool_root,args.host_compiler)
    if args.dosbox: run(output,manifest,args.dosbox.resolve(),args.profile.resolve(),args.timeout)
    print('Control DOS qualification PASS: '+str(output))


if __name__ == '__main__': main()
