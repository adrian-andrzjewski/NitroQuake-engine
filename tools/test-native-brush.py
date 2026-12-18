"""Qualify the engine-owned brush view with actual headers and strict i486 code.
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
from _nq import dump_flags, EXPERIMENTAL_BUILD_SCRIPT

ROOT = Path(__file__).resolve().parents[1]
SOURCES = ('src/renderer/r_native_bsp.c', 'src/renderer/r_native_texture.c')
HOST_RASTER_SOURCES = ('src/renderer/native/nq_sst_core.c',
                       'src/renderer/native/nq_sst_raster.c')
FIXTURE = 'tools/tests/native/brush.c'
TEXTURE_FIXTURE = 'tools/tests/native/engine-texture.c'
TEXTURE_STAGE_FIXTURE = 'tools/tests/native/engine-texture-stage.c'
FULLBRIGHT_FIXTURE = 'tools/tests/native/engine-fullbright.c'


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    host_tools = module('djgpp-assembler-tool')
    host = host_tools.host_compiler(args.host_compiler)
    host_command = host_tools.host_compiler_command(host)
    env, compiler = module('isa-audit-source').toolchain_env(str(args.tool_root) if args.tool_root else None)
    config = json.loads((ROOT / 'tools/native-build.json').read_text())
    # A bridge qualification must not pass while recursive software discovery
    # accidentally selects this freestanding-only engine module (B3 regression).
    software = {}
    native_names = {Path(p).name for group in ('sources','dosSources','engineSources') for p in config[group]}
    for profile in ('i486-release', 'c-reference'):
        for benchmark in (False, True):
            if benchmark:
                name = 'i486-asm-selectable-current.json' if profile == 'i486-release' else 'i486-c-reference.json'
                selectors = json.loads((ROOT / 'tools/renderer-profiles' / name).read_text())['selectors']
                arguments = ['-Benchmark']
                for key, value in selectors.items():
                    arguments += ['-' + key, str(value)]
                resolved = dump_flags(*arguments, builder=EXPERIMENTAL_BUILD_SCRIPT)
            else:
                resolved = dump_flags('-Configuration', profile)
            selected = resolved['cSources'] + resolved['assemblySources'] + resolved['includedCSources']
            if native_names.intersection(selected) or resolved['cSourceCount'] != 83 + int(benchmark):
                raise ValueError('Native code entered software profile: ' + profile)
            software[profile + ('-benchmark' if benchmark else '')] = resolved
    flags = config['cFlags']
    if '-ffreestanding' not in flags:
        raise ValueError('Engine reference types require the freestanding contract')
    (ROOT / 'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-brush-', dir=ROOT / 'out'))
    objdir = work / 'obj'
    objdir.mkdir()
    commands, headers = [], {}

    def run(command, environment=None, includes=False):
        result = subprocess.run(list(map(str, command)), env=environment, capture_output=True, text=True, timeout=60)
        index = str(len(commands))
        (work / (index + '.stdout.txt')).write_text(result.stdout)
        (work / (index + '.stderr.txt')).write_text(result.stderr)
        commands.append({'command': list(map(str, command)), 'exitCode': result.returncode})
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        if includes:
            for line in result.stderr.splitlines():
                match = re.match(r'^\.+ (.+)$', line)
                if match:
                    path = Path(match[1]).resolve()
                    headers[str(path)] = sha(path)
        return result

    required_headers = [ROOT / 'src/renderer/r_native_bsp.h', ROOT / 'src/model.h',
        ROOT / 'src/renderer/r_native_texture.h',
        ROOT / 'src/renderer/native/nq_sst.h',
        ROOT / 'src/renderer/native/nq_sst_sampling.h',
        ROOT / 'src/renderer/native/nq_sst_texture.h',
        ROOT / 'src/renderer/native/nq_sst_arena.h']
    header_probe = work / 'engine-headers.c'
    header_probe.write_text('\n'.join(
        '#include "' + path.relative_to(ROOT / 'src').as_posix() + '"'
        for path in required_headers) + '\n', encoding='utf-8')
    run([*host_command, '-std=c99', '-O2', '-ffreestanding', '-Wall', '-Wextra',
        '-Werror', '-I' + str(ROOT / 'src'), '-H', '-c', header_probe,
        '-o', work / 'engine-headers.obj'], includes=True)

    executable = work / 'brush-test.exe'
    result = run([*host_command, '-std=c99', '-O2', '-ffreestanding', '-Wall', '-Wextra', '-Werror',
        '-I' + str(ROOT / 'src'), *(ROOT / source for source in SOURCES),
        ROOT / 'src/renderer/native/nq_bsp.c', ROOT / 'src/renderer/native/nq_sst_clip.c',
        *(ROOT / source for source in HOST_RASTER_SOURCES),
        ROOT / 'src/renderer/native/nq_texture.c',
        ROOT / 'src/renderer/native/nq_sst_texture.c',
        ROOT / 'src/renderer/native/nq_sst_arena.c', ROOT / FIXTURE,
        ROOT / TEXTURE_STAGE_FIXTURE, '-o', executable])
    result = run([executable])
    lines = result.stdout.splitlines()
    expected_checks = {
        'BSP_ENGINE': 79,
        'BSP_TEXTURE_ENGINE': 23,
        'BSP_TEXTURE_STAGE': 84,
        'BSP_FULLBRIGHT_ENGINE': 88114}
    expected_lines = {f'{name}=PASS CHECKS={count}'
                      for name, count in expected_checks.items()}
    if len(lines) != len(expected_lines) or set(lines) != expected_lines:
        raise ValueError('Incomplete brush consumer fixture: ' + result.stdout)
    inputs = []
    objects = {}
    for source in SOURCES:
        stem = Path(source).stem
        assembly, obj = objdir / (stem + '.s'), objdir / (stem + '.obj')
        run([compiler, *flags, '-I' + str(ROOT / 'src'), '-H', '-S', ROOT / source,
            '-o', assembly], env, True)
        run([compiler, '-c', '-x', 'assembler', assembly, '-o', obj], env)
        inputs.append(dict(source=str(ROOT / source), assembly=str(assembly), object=str(obj),
            handwrittenAssembly=False))
        objects[stem] = obj
    module('project-source-proofs').build(inputs, Path(compiler), work / 'proofs')
    shell = shutil.which('pwsh')
    if not shell:
        raise ValueError('PowerShell 7 is required for the existing object audit')
    command = [shell, '-NoProfile', '-File', str(ROOT / 'tools/isa-audit.ps1'),
        '-BuildRoot', str(work), '-ObjectRoot', str(objdir), '-MaxIsa', 'i486',
        '-SkipExecutable', '-FailOnViolation', '-ObjectCodeDataProofJson', str(work / 'proofs/proof-index.json')]
    if args.tool_root:
        command += ['-ToolRoot', str(args.tool_root)]
    run(command, env)
    audit_path = work / 'isa-audit.json'
    audit = json.loads(audit_path.read_text(encoding='utf-8-sig'))
    if (audit['result'] != 'PASS' or audit['maxIsa'] != 'i486' or
            audit['instructionCount'] <= 0 or audit['exemptedCount'] or
            audit['violationCount'] or audit['unclassifiedCount']):
        raise ValueError('Incomplete target brush object audit')
    nm = Path(compiler).with_name(Path(compiler).name.replace('-gcc.exe', '-nm.exe'))
    expected_symbols = {
        'r_native_bsp': ({'_NQ_BSP_FaceVisit', '_NQ_BSP_FaceVisitValidatedRing',
                           '_NQ_SST_ClipProjectFan', '_NQ_SST_TexturedTriangle',
                           '_r_notexture_mip'},
            {'_R_NativeBSP_FaceView', '_R_NativeBSP_TextureMember',
             '_R_NativeBSP_TextureMemberCached',
             '_R_NativeBSP_SubmitBaseTextureFaceSST1',
             '_R_NativeBSP_VisitTexturedFace', '_R_NativeBSP_VisitGlideFace'}),
        'r_native_texture': ({'_NQ_TextureBuildFullbrightTable', '_NQ_TextureBuildTable',
            '_NQ_TextureConvert', '_NQ_TexturePlan', '_memcpy', '_memset'},
            {'_R_NativeTextureFillMipLabels', '_R_NativeTexturePrepare',
             '_R_NativeTexturePrepareFullbright'}),
    }
    for stem, obj in objects.items():
        unresolved = {line.split()[-1] for line in run([nm, '-u', obj], env).stdout.splitlines() if line.split()}
        symbols = run([nm, '-g', '--defined-only', obj], env).stdout.splitlines()
        defined = {line.split()[-1] for line in symbols if line.split()}
        if unresolved != expected_symbols[stem][0]:
            raise ValueError('Unexpected ' + stem + ' bridge dependencies: ' + repr(sorted(unresolved)))
        if defined != expected_symbols[stem][1]:
            raise ValueError('Unexpected ' + stem + ' bridge export contract: ' + repr(sorted(defined)))
    if any(str(path.resolve()) not in headers for path in required_headers):
        raise ValueError('Actual engine headers were not compiled')
    report = {'pass': True, 'scope': 'Actual engine brush view, Quake texture staging through SST download packing, storage placement and CPU arena, and per-texel fullbright-mask preparation; host consumers and source-bound i486 bridge objects only',
        'hostChecks': sum(expected_checks.values()),
        'engineBrushChecks': expected_checks['BSP_ENGINE'],
        'engineTextureMipChecks': expected_checks['BSP_TEXTURE_ENGINE'],
        'engineTextureStageChecks': expected_checks['BSP_TEXTURE_STAGE'],
        'engineFullbrightChecks': expected_checks['BSP_FULLBRIGHT_ENGINE'],
        'targetExecuted': False, 'gpuValidated': False, 'physicalHardwareValidated': False,
        'hostCompilerSha256': sha(host), 'targetCompilerSha256': sha(Path(compiler)),
        'runnerSha256': sha(Path(__file__)), 'fixtureSha256': sha(ROOT / FIXTURE),
        'textureFixtureSha256': sha(ROOT / TEXTURE_FIXTURE),
        'textureStageFixtureSha256': sha(ROOT / TEXTURE_STAGE_FIXTURE),
        'fullbrightFixtureSha256': sha(ROOT / FULLBRIGHT_FIXTURE),
        'sourceSha256': {source: sha(ROOT / source) for source in SOURCES},
        'hostRasterSourceSha256': {source: sha(ROOT / source) for source in HOST_RASTER_SOURCES},
        'nativeBspSha256': sha(ROOT / 'src/renderer/native/nq_bsp.c'),
        'nativeTextureSha256': sha(ROOT / 'src/renderer/native/nq_texture.c'),
        'nativeSstTextureSha256': sha(ROOT / 'src/renderer/native/nq_sst_texture.c'),
        'nativeSstArenaSha256': sha(ROOT / 'src/renderer/native/nq_sst_arena.c'),
        'nativeBuildConfigSha256': sha(ROOT / 'tools/native-build.json'), 'cFlags': flags,
        'softwareProfileFlags': software, 'flagResolverSha256': sha(ROOT / 'tools/_nq.py'),
        'headerSha256': headers, 'commands': commands, 'hostExecutableSha256': sha(executable),
        'objectSha256': {stem: sha(obj) for stem, obj in objects.items()},
        'proofIndexSha256': sha(work / 'proofs/proof-index.json'),
        'isaAuditSha256': sha(audit_path), 'instructionCount': audit['instructionCount'],
        'auditedObjectCount': len(objects)}
    target = work / 'report.json'
    target.write_text(json.dumps(report, indent=2) + '\n')
    print('Native brush bridge qualification PASS: ' + str(target))


if __name__ == '__main__':
    main()
