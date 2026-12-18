"""Build a standalone i486 DOS diagnostic with the existing full ISA proofs.

No full Quake game-loop link, downloads, exemptions or source-profile changes.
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
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def build(output, tool_root=None, host_compiler=None):
    if output.exists():
        raise ValueError('Diagnostic output already exists; choose a new directory.')
    core = json.loads((ROOT / 'tools/native-build.json').read_text(encoding='utf-8'))
    versions = re.findall(r'^\s*puts\("NQCTRL_VERSION=(\d+)"\);$',
                          (ROOT / 'tools/native-diagnostic.c').read_text(encoding='utf-8'), re.M)
    if len(versions) != 1:
        raise ValueError('Diagnostic source must declare exactly one protocol version.')
    protocol_version = int(versions[0])
    native = module('build-native')
    names = native.native_inputs(core,ROOT)
    # Engine bridge ownership stays outside the DOS-neutral device library.
    engine_sources = core['engineSources']
    sources = core['sources'] + core['dosSources'] + engine_sources + ['tools/native-diagnostic.c']
    native.check_object_names(sources)
    native.require(core['dosSources'], 'Diagnostic requires a DOS transport source set')
    shell = shutil.which('pwsh')
    if not shell:
        raise ValueError('PowerShell 7 is required for complete executable qualification.')
    isa = module('isa-audit-source')
    env, compiler = isa.toolchain_env(str(tool_root) if tool_root else None)
    cache = Path(compiler).parents[2]
    host = module('djgpp-assembler-tool').host_compiler(host_compiler)
    output.mkdir(parents=True)
    module('check-native-inputs').check(ROOT)
    objects = output / 'obj'
    objects.mkdir()
    flags = core['cFlags']
    flags = ['-std=gnu99' if f == '-std=c99' else f for f in flags]
    inputs, header_hashes = [], {}
    for name in sources:
        source = ROOT / name
        assembly, obj = objects / (source.stem + '.s'), objects / (source.stem + '.obj')
        compiled = subprocess.run([compiler, *flags, '-I' + str(ROOT / 'src/renderer/native'),
            '-I' + str(ROOT / 'src'), '-H', '-S', str(source), '-o', str(assembly)],
            env=env, capture_output=True, text=True)
        if compiled.returncode:
            raise ValueError('Diagnostic compilation failed for ' + name + ': ' + compiled.stderr)
        for line in compiled.stderr.splitlines():
            match = re.match(r'^\.+ (.+)$', line)
            if match:
                header = Path(match[1]).resolve()
                header_hashes[str(header)] = sha(header)
        subprocess.run([compiler, '-c', '-x', 'assembler', str(assembly), '-o', str(obj)], env=env, check=True)
        inputs.append(dict(source=str(source), object=str(obj), assembly=str(assembly), handwrittenAssembly=False))
    input_path = output / 'inputs.json'
    input_path.write_text(json.dumps(inputs))
    proofs = output / 'proofs'
    subprocess.run([sys.executable, str(ROOT / 'tools/project-source-proofs.py'), '--inputs', str(input_path),
        '--compiler', compiler, '--output', str(proofs)], env=env, check=True)
    executable, mapping = output / 'NQCTRL.EXE', output / 'NQCTRL.MAP'
    subprocess.run([compiler, '-march=i486', '-mtune=i486', '-s',
        *[i['object'] for i in inputs], '-lm', '-Wl,-Map=' + str(mapping), '-o', str(executable)], env=env, check=True)
    djasm = output / 'djasm'
    module('djgpp-assembler-tool').build(ROOT / 'tools/isa-runtime-reference', host, djasm)
    module('dos-cpu-guard').install(cache / 'downloads/djlsr205.zip', djasm / 'djasm-host.exe', executable)
    # Splat a structured JSON parameter map in PowerShell: native -File cannot
    # reliably marshal an array of multiple -ObjectNames without shell parsing.
    settings = dict(BuildRoot=str(output), ObjectRoot=str(objects), ObjectNames=[Path(i['object']).name for i in inputs],
        MapPath=str(mapping), ProjectProofIndex=str(proofs / 'proof-index.json'), ReportRoot=str(output / 'isa'),
        ExecutableName=executable.name, ToolRoot=str(cache), HostCompiler=str(host))
    (output / 'verify-parameters.json').write_text(json.dumps(settings))
    verifier = output / 'verify.ps1'
    verifier.write_text('param([string]$Verifier)\n$ErrorActionPreference="Stop"\n' +
        '$p=Get-Content -LiteralPath (Join-Path $PSScriptRoot "verify-parameters.json") -Raw | ConvertFrom-Json -AsHashtable\n' +
        '& $Verifier @p\n')
    subprocess.run([shell, '-NoProfile', '-File', str(verifier),
        str(ROOT / 'tools/verify-executable-isa.ps1')], env=env, check=True)
    linked_path = output / 'isa/isa-audit-linked.json'
    linked = json.loads(linked_path.read_text(encoding='utf-8-sig'))
    if not linked['pass'] or not linked['sourceBoundCodeData'] or linked['actualRelocatedIsa']['instructionExemptions']:
        raise ValueError('Diagnostic complete executable qualification did not pass.')
    report = {'pass': True, 'kind': 'native-dos-device-diagnostic', 'modes': ['probe', 'identity', 'control', 'display', 'raster', 'gradient', 'present', 'wbuffer', 'camera', 'texture-prep', 'download-prep', 'storage-prep', 'gouraud', 'fade', 'blend', 'clut-upload', 'base-prep', 'depth-rect', 'depth-state', 'arena-prep', 'bsp-prep', 'tmu-startup', 'tmu-identity', 'texture-upload', 'texture-upload-fault', 'texture-sample'],
        'protocolVersion': protocol_version, 'capabilities': ['raw-identity-observations', 'fifo-drain', 'graphics-aperture', 'fixed-mode-gpu-fill-readback', 'flat-triangle-depth', 'depth-gradients', 'double-buffer-presentation', 'w-buffer-depth', 'camera-clip-project', 'cpu-texture-preparation', 'cpu-download-preparation', 'cpu-storage-accounting', 'gouraud-z-w-depth', 'spatial-screen-fade', 'solid-alpha-overlays', 'clut-upload-submission-only', 'cpu-nonwrapping-base-encoding', 'auxiliary-depth-encoding-ownership', 'cpu-logical-texture-arena', 'cpu-bsp-topology-preparation', 'cpu-engine-brush-view', 'cpu-engine-textured-face-preparation', 'cpu-engine-glide-reciprocal-z-depth', 'gpu-bsp-reciprocal-z-strict-greater-readback', 'cpu-engine-texture-mip-conversion', 'tmu-cold-start-sequence', 'tmu-display-lifecycle', 'tmu-rendered-identity-observation', 'bounded-tmu0-texture-upload', 'tmu0-textured-rectangle-readback', 'tmu0-perspective-textured-triangle-readback', 'sst1-wide-mip-storage-readback', 'tmu0-depth-tested-textured-occlusion-readback', 'tmu0-textured-post-submit-fault-quarantine', 'tmu0-texture-upload-after-effect-fault-quarantine', 'tmu0-texture-upload-mid-row-partial-word-fault-quarantine', 'tmu0-upload-lod-bounds-readback-probe', 'engine-quake-texture-to-owned-sst-upload', 'engine-quake-high-address-upload-readback-2mib', 'owned-i8-lightmap-upload-sampling', 'owned-lightmap-multiply-mask-depth-pass', 'owned-engine-placement-texture-upload'],
        'renderer': 'none', 'cpuTarget': 'i486',
        'sourceGroups': {g: core[g] for g in ('sources','headers','dosSources','dosHeaders','engineSources','engineHeaders')},
        'engineBridgeSources': engine_sources, 'compilerHeaderSha256': header_hashes,
        'executable': str(executable), 'executableSha256': sha(executable), 'compilerSha256': sha(Path(compiler)),
        'linkedProof': str(linked_path), 'linkedProofSha256': sha(linked_path),
        'actualRelocatedIsa': linked['actualRelocatedIsa'], 'embeddedStartupIsa': linked['embeddedStartupIsa'],
        'externalDpmiProvider': linked['externalDpmiProvider'],
        'inputSha256': {n: sha(ROOT / n) for n in names + engine_sources +
            [Path(n).relative_to(ROOT).as_posix() for n in header_hashes if Path(n).is_relative_to(ROOT)] + ['tools/native-diagnostic.c',
            'tools/native-build.json', 'tools/build-native.py', 'tools/build-native-diagnostic.py', 'tools/native-reference/manifest.json',
            'tools/native-reference/port-origins.json']},
        'scope': 'exact i486 DOS diagnostic; no runtime, physical-hardware, Glide ABI or rendering acceptance'}
    report['capabilities'].append('owned-frame-provider-device-lifecycle')
    report['capabilities'].append('owned-frame-provider-managed-raw-mip-resources')
    report['capabilities'].append('owned-frame-provider-float-planes-render-state')
    (output / 'native-diagnostic-manifest.json').write_text(json.dumps(report, indent=2) + '\n')
    print('Native DOS diagnostic qualified: ' + str(executable))
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--tool-root', type=Path)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    if args.output:
        output = args.output.resolve()
    else:
        (ROOT / 'out').mkdir(exist_ok=True)
        output = Path(tempfile.mkdtemp(prefix='native-diagnostic-', dir=ROOT / 'out')) / 'build'
    build(output, args.tool_root, args.host_compiler)


if __name__ == '__main__':
    main()
