"""Shared complete-image qualification and isolated CPU-observer launch.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import configparser
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def module(root, name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), root/'tools'/(name+'.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def project_snapshot(root, output, inputs, linked):
    """Bind the exact project inputs and proof artifacts checked by qualification."""
    require(inputs, 'No observer project inputs.')
    files = {}

    def capture(path, expected=None):
        path = Path(path).resolve()
        data = path.read_bytes()
        digest = hashlib.sha256(data).hexdigest()
        require(expected is None or digest == expected.lower(), 'Observer project input changed: '+str(path))
        key = str(path)
        require(key not in files or files[key] == digest, 'Observer project capture raced: '+key)
        files[key] = digest
        return data

    require(json.loads(capture(output/'inputs.json')) == inputs, 'Observer input inventory changed.')
    index = json.loads(capture(output/'proofs/proof-index.json'))
    require(index['pass'] and index['projectInputs'] == len(inputs) and
            len(index['sourceBindings']) == len(inputs) and len(index['proofs']) == len(inputs),
            'Incomplete observer project proof inventory.')
    for item, binding, proof_path in zip(inputs,index['sourceBindings'],index['proofs']):
        for original, recorded, digest in [('source','source','sourceSha256'),
                ('assembly','builtAssembly','builtAssemblySha256'), ('object','object','objectSha256')]:
            require(Path(item[original]).resolve() == Path(binding[recorded]).resolve(),
                    'Observer project input/proof mismatch: '+original)
            capture(binding[recorded],binding[digest])
        proof = json.loads(capture(proof_path))
        require(Path(proof['object']).resolve() == Path(item['object']).resolve() and
                proof['objectSha256'].lower() == binding['objectSha256'].lower() and
                proof['compilerAssemblySha256'].lower() == binding['builtAssemblySha256'].lower() and
                proof['allocatedBytesAndRelocationsMatch'] and proof['functionEntriesAndDirectTargetsAreCode'],
                'Observer project code/data proof mismatch.')
        require(proof['handwrittenAssembly'] == item['handwrittenAssembly'] and
                ('source' not in proof or proof['sourceSha256'].lower() == binding['sourceSha256'].lower()),
                'Observer project source/proof mismatch.')
        capture(root/'tools/coff-code-data.py',proof['annotationPolicySha256'])
        for name in ('object','compilerAssembly','annotatedAssembly','annotatedObject','source'):
            if name in proof: capture(proof[name],proof[name+'Sha256'])
    capture(linked['objectCodeDataProofJson'])
    return files


def qualify(root, output, inputs, compiler, env, host, executable_name, *, link_math=False):
    """Link only caller-compiled objects, install the CPU guard, and prove the image."""
    shell = shutil.which('pwsh')
    require(shell, 'PowerShell 7 is required for complete observer qualification.')
    (output/'inputs.json').write_text(json.dumps(inputs))
    proofs = output/'proofs'
    subprocess.run([sys.executable, str(root/'tools/project-source-proofs.py'), '--inputs', str(output/'inputs.json'),
                    '--compiler', compiler, '--output', str(proofs)], env=env, check=True)
    executable = output/executable_name
    mapping = executable.with_suffix('.MAP')
    subprocess.run([compiler, '-march=i486', '-mtune=i486', '-s', *[i['object'] for i in inputs],
                    *(['-lm'] if link_math else []),
                    '-Wl,-Map='+str(mapping), '-o', str(executable)], env=env, check=True)
    cache = Path(compiler).parents[2]
    module(root, 'djgpp-assembler-tool').build(root/'tools/isa-runtime-reference', host, output/'djasm')
    module(root, 'dos-cpu-guard').install(cache/'downloads/djlsr205.zip', output/'djasm/djasm-host.exe', executable)
    settings = dict(BuildRoot=str(output), ObjectRoot=str(output/'obj'), ObjectNames=[Path(i['object']).name for i in inputs],
        MapPath=str(mapping), ProjectProofIndex=str(proofs/'proof-index.json'), ReportRoot=str(output/'isa'),
        ExecutableName=executable.name, ToolRoot=str(cache), HostCompiler=str(host))
    (output/'verify-parameters.json').write_text(json.dumps(settings))
    verifier = output/'verify.ps1'
    verifier.write_text('param([string]$Verifier)\n$ErrorActionPreference="Stop"\n'
        '$p=Get-Content -LiteralPath (Join-Path $PSScriptRoot "verify-parameters.json") -Raw | ConvertFrom-Json -AsHashtable\n'
        '& $Verifier @p\n')
    subprocess.run([shell, '-NoProfile', '-File', str(verifier), str(root/'tools/verify-executable-isa.ps1')], env=env, check=True)
    linked_path = output/'isa/isa-audit-linked.json'
    linked = json.loads(linked_path.read_text(encoding='utf-8-sig'))
    require(linked['pass'] and linked['sourceBoundCodeData'] and linked['cpuTarget'] == 'i486' and
            linked['executableSha256'].lower() == sha(executable) and
            all(linked[g]['instructionExemptions'] == 0 for g in
                ('actualRelocatedIsa', 'embeddedStartupIsa', 'externalDpmiProvider')), 'Incomplete observer image proof.')
    linked['observerProjectInputSha256'] = project_snapshot(root,output,inputs,linked)
    linked_path.write_text(json.dumps(linked,indent=2)+'\n',encoding='utf-8')
    return executable, linked_path


def snapshot(root, manifest, kind, success_key):
    """Bind launch inputs to their recorded direct proofs before any staging."""
    require(manifest[success_key] is True and manifest['kind'] == kind and manifest['renderer'] == 'none',
            'Not a qualified CPU observer.')
    require(all(sha(root/p) == digest for p, digest in manifest['inputSha256'].items()), 'Observer inputs changed.')
    require(all(sha(Path(p)) == digest for p, digest in manifest.get('compilerHeaderSha256', {}).items()),
            'Observer headers changed.')
    executable = Path(manifest['executable'])
    image_sha = sha(executable)
    require(image_sha == manifest['executableSha256'], 'Observer executable changed.')
    linked_path = Path(manifest['linkedProof'])
    require(sha(linked_path) == manifest['linkedProofSha256'], 'Observer linked proof changed.')
    linked = json.loads(linked_path.read_text(encoding='utf-8-sig'))
    require(linked['pass'] and linked['sourceBoundCodeData'] and linked['cpuTarget'] == 'i486' and
            linked['executableSha256'].lower() == image_sha, 'Observer image proof mismatch.')
    project = linked.get('observerProjectInputSha256')
    require(isinstance(project,dict) and project, 'Observer lacks project input binding; rebuild it.')
    require(all(sha(Path(p)) == digest for p,digest in project.items()), 'Observer project artifact changed.')
    for group, key in [('actualRelocatedIsa', 'report'), ('embeddedStartupIsa', 'proof'), ('externalDpmiProvider', 'proof')]:
        record = linked[group]
        require(record['instructionExemptions'] == 0 and record['instructionCount'] > 0 and
                sha(Path(record[key])) == record[key+'Sha256'].lower(), 'Observer direct proof changed: '+group)
    require(linked['actualRelocatedIsa']['sourceBound'] and linked['embeddedStartupIsa']['exactFinalBytes'] and
            linked['externalDpmiProvider']['exactMaintainedProvider'], 'Incomplete observer proof binding.')
    provider = root/'src/cwsdpmi.exe'
    provider_sha = sha(provider)
    require(provider_sha == linked['externalDpmiProvider']['executableSha256'].lower(), 'DPMI provider changed.')
    return executable, image_sha, provider, provider_sha


def run(root, output, manifest, dosbox, profile, timeout, *, kind, manifest_name,
        success_key, executable_name, log_name, status_name, validate, scope, commands=None):
    """Run only the staged observer/provider in a fresh private DOS mount."""
    evidence = output/'runtime'
    evidence.mkdir()
    report = {success_key: False, 'scope': scope}
    try:
        require(timeout > 0, 'Timeout must be positive.')
        executable, image_sha, provider, provider_sha = snapshot(root, manifest, kind, success_key)
        manifest_path = output/manifest_name
        manifest_bytes = manifest_path.read_bytes()
        require(json.loads(manifest_bytes) == manifest, 'Observer manifest changed after preflight.')
        config_text = profile.read_text(encoding='utf-8')
        config = configparser.ConfigParser(interpolation=None, strict=True)
        config.read_string(config_text)
        require(not config.has_section('autoexec'), 'Observer profile must not contain guest commands.')
        required = {'cpu': {'core': 'normal', 'cputype': '486', 'fpu': '387'}, 'sdl': {'output': 'surface'},
                    'voodoo': {'glide': 'false', 'voodoo_card': 'software'}}
        require(all(config.get(section, key) == value for section, values in required.items()
                    for key, value in values.items()), 'Use the isolated normal-core 486 native-Voodoo profile.')
        drive = evidence/'drive'
        drive.mkdir()
        for src, name, expected in [(executable, executable_name, image_sha), (provider, 'CWSDPMI.EXE', provider_sha)]:
            shutil.copyfile(src, drive/name)
            require(sha(drive/name) == expected, 'Staged observer input changed.')
        if commands is None:
            commands = ['@echo off', executable_name+' > '+log_name, 'if errorlevel 1 goto failed',
                'echo OK>'+status_name, 'goto done', ':failed', 'echo FAIL>'+status_name,
                ':done', 'echo COMPLETE>DONE.TXT', 'exit']
        batch = drive/'RUN.BAT'
        batch.write_bytes(('\r\n'.join(commands)+'\r\n').encode('ascii'))
        require(not any(c in str(drive) for c in ('"', '\r', '\n')), 'Invalid guest mount path.')
        runtime_config = evidence/'dosbox-x.conf'
        runtime_config.write_text(config_text+'\n[autoexec]\nmount c "'+str(drive)+'"\nc:\ncall RUN.BAT\n')
        report.update(emulatorSha256=sha(dosbox), profileSha256=sha(profile), commandsSha256=sha(batch),
            runtimeConfigSha256=sha(runtime_config), executableSha256=image_sha, providerSha256=provider_sha,
            manifestSha256=hashlib.sha256(manifest_bytes).hexdigest())
        kwargs = {}
        if os.name == 'nt':
            startup = subprocess.STARTUPINFO()
            startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            startup.wShowWindow = 0
            kwargs = dict(startupinfo=startup, creationflags=subprocess.CREATE_NO_WINDOW)
        with (evidence/'stdout.log').open('wb') as stdout, (evidence/'stderr.log').open('wb') as stderr:
            process = subprocess.Popen([str(dosbox), '-conf', str(runtime_config), '-noconsole', '-fastlaunch'],
                cwd=evidence, stdout=stdout, stderr=stderr, **kwargs)
            try:
                report['exitCode'] = process.wait(timeout=timeout)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
                raise ValueError('CPU observer timed out; evidence retained.')
        require(report['exitCode'] == 0, 'DOSBox-X process failed.')
        report['emulatorBuild'] = re.findall(r'DOSBox-X version ([^\r\n]+)', (evidence/'stderr.log').read_text(errors='replace'))
        require(report['emulatorBuild'], 'No emulator runtime version recorded.')
        require((drive/'DONE.TXT').read_text().strip() == 'COMPLETE' and
                (drive/status_name).read_text().strip() == 'OK', 'DOS observer failed or did not finish.')
        report.update(validate(drive))
        report.update({success_key: True, 'logSha256': sha(drive/log_name)})
    except (OSError, ValueError, KeyError, configparser.Error) as error:
        report['error'] = str(error)
        raise
    finally:
        (evidence/'verification.json').write_text(json.dumps(report, indent=2)+'\n')
    return report
