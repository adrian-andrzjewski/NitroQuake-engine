"""Build and qualify the isolated native Voodoo1 control library with DJGPP.

No download, engine link, device access, instruction exemption or output reuse.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def require(condition, message):
    if not condition:
        raise ValueError(message)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_object_names(sources):
    stems = [PurePosixPath(p).stem.casefold() for p in sources]
    require(len(stems) == len(set(stems)) and stems, 'Empty/colliding native object names')


def native_inputs(config, root=None):
    """One complete library/DOS input contract, checked before any tool runs."""
    root = (root or ROOT).resolve()
    require(config['schemaVersion'] == 4 and config['cpuTarget'] == 'i486', 'Unsupported native target')
    require(isinstance(config.get('cFlags'),list) and
        all(isinstance(f,str) for f in config['cFlags']) and
        all(f in config['cFlags'] for f in ('-march=i486','-mtune=i486','-mfpmath=387','-ffreestanding')),
        'Native baseline flags are missing')
    native = root / 'src/renderer/native'
    names = []
    for group, suffix in (('sources','.c'),('headers','.h'),('dosSources','.c'),('dosHeaders','.h'),
                          ('engineSources','.c'),('engineHeaders','.h'),
                          ('runtimeSources','.c'),('runtimeHeaders','.h')):
        paths = config.get(group)
        require(isinstance(paths,list) and all(isinstance(p,str) and p for p in paths),
            'Missing/invalid native ownership group: '+group)
        for name in paths:
            path = PurePosixPath(name)
            engine = group.startswith('engine') or group.startswith('runtime')
            location = (path.parent == PurePosixPath('src/renderer') and
                        re.fullmatch(r'r_native_[a-z0-9_]+\.[ch]',path.name)
                        if engine else name.startswith('src/renderer/native/'))
            require(name == path.as_posix() and not path.is_absolute() and '..' not in path.parts and
                location and '\\' not in name and path.suffix == suffix,
                'Unapproved native input path: '+name)
            resolved = (root/name).resolve()
            require(resolved.is_relative_to(native.parent if engine else native) and resolved.is_file(),
                    'Missing/escaping native input: '+name)
        names.extend(paths)
    require(config['sources'], 'Empty native library source set')
    require(len(names) == len({p.casefold() for p in names}), 'Duplicate native source/header ownership')
    check_object_names(config['sources']+config['dosSources']+config['engineSources']+
                       config['runtimeSources'])
    actual = {p.relative_to(root).as_posix() for p in native.rglob('*') if p.is_file() and
        p.suffix.lower() in ('.c','.h','.s','.inc','.asm','.cc','.cpp','.cxx','.hpp')}
    actual.update(p.relative_to(root).as_posix() for p in native.parent.glob('r_native_*') if p.is_file() and
        p.suffix.lower() in ('.c','.h','.s','.inc','.asm','.cc','.cpp','.cxx','.hpp'))
    require(actual == set(names), 'Unowned/missing native code inputs: '+', '.join(sorted(actual ^ set(names))))
    origins = json.loads((root/'tools/native-reference/port-origins.json').read_text(encoding='utf-8'))['files']
    require(isinstance(origins,list) and all(isinstance(p,dict) and isinstance(p.get('path'),str) for p in origins),
        'Invalid native origin records')
    require({p['path'] for p in origins} == set(names) and len(origins) == len(names), 'Incomplete native origin records')
    for origin in origins:
        require(origin.get('license') in ('GPL-2.0-only', 'GPL-2.0-or-later') and
                all(isinstance(origin.get(k),str) and origin[k].strip() for k in ('origin','evidence')),
                'Unreviewed native origin record')
    return names


def build(output, tool_root=None):
    config = json.loads((ROOT / 'tools/native-build.json').read_text(encoding='utf-8'))
    names = native_inputs(config)
    module('check-native-inputs').check(ROOT)
    isa = module('isa-audit-source')
    env, compiler = isa.toolchain_env(str(tool_root) if tool_root else None)
    tool_manifest = json.loads((ROOT / 'tools/dos-toolchain.json').read_text(encoding='utf-8'))['djgpp']
    tools = {name: Path(compiler).parent / (tool_manifest['target'] + '-' + name + '.exe')
             for name in ('ar', 'ld', 'nm')}
    require(all(p.is_file() for p in tools.values()), 'Pinned target archive/link/symbol tools unavailable')
    shell = shutil.which('pwsh') or shutil.which('powershell')
    require(shell, 'PowerShell is required for the existing strict instruction audit')
    require(not output.exists(), 'Native output already exists; choose a new directory')
    output.mkdir(parents=True)
    objdir = output / 'obj'
    objdir.mkdir()
    inputs = []
    objects = []
    instruction_count = 0
    for name in config['sources']:
        source = ROOT / name
        assembly = objdir / (source.stem + '.s')
        obj = objdir / (source.stem + '.obj')
        subprocess.run([compiler, *config['cFlags'], '-S', str(source), '-o', str(assembly)], env=env, check=True)
        subprocess.run([compiler, '-c', '-x', 'assembler', str(assembly), '-o', str(obj)], env=env, check=True)
        for line, mnemonic, operands in isa.iter_instructions(assembly.read_text(encoding='utf-8')):
            level = isa.classify(mnemonic, operands)
            require(isa.ISA_RANK[level] <= isa.ISA_RANK['i486'],
                    f'{name}:{line}: unqualified instruction {mnemonic}: {level}')
            instruction_count += 1
        inputs.append(dict(source=str(source), assembly=str(assembly), object=str(obj), handwrittenAssembly=False))
        objects.append(obj)
    inputs_path = output / 'proof-inputs.json'
    inputs_path.write_text(json.dumps(inputs), encoding='utf-8')
    subprocess.run(['python', str(ROOT / 'tools/project-source-proofs.py'), '--inputs', str(inputs_path),
                    '--compiler', compiler, '--output', str(output / 'proofs')], env=env, check=True)
    command = [shell, '-NoProfile', '-File', str(ROOT / 'tools/isa-audit.ps1'),
        '-BuildRoot', str(output), '-ObjectRoot', str(objdir), '-MaxIsa', 'i486',
        '-SkipExecutable', '-FailOnViolation', '-ObjectCodeDataProofJson', str(output / 'proofs/proof-index.json')]
    if tool_root:
        command += ['-ToolRoot', str(tool_root)]
    subprocess.run(command, check=True)
    library = output / 'NQSST1.A'
    # The pinned archiver defaults to real timestamps. Deterministic headers
    # make identical source/tool inputs produce identical archive bytes.
    subprocess.run([str(tools['ar']), 'rcsD', str(library), *map(str, objects)], env=env, check=True)
    members = subprocess.check_output([str(tools['ar']), 't', str(library)], env=env).decode().splitlines()
    require(members == [p.name for p in objects], 'Native archive member set differs from qualified objects')
    # This Windows ar translates LF on stdout for `ar p`. Extract the already
    # checked flat member set into a new directory and compare actual files;
    # never normalize arbitrary binary payloads to hide a mismatch.
    extracted = output / 'archive-members'
    extracted.mkdir()
    subprocess.run([str(tools['ar']), 'x', str(library.resolve())], cwd=extracted, env=env, check=True)
    for obj in objects:
        require((extracted / obj.name).read_bytes() == obj.read_bytes(),
                'Native archive changed an audited object: ' + obj.name)
    exports = config['exports']
    require(exports and len(exports) == len(set(exports)), 'Empty/duplicate native export contract')
    rows = subprocess.check_output([str(tools['nm']), '-g', '--defined-only', *map(str, objects)], env=env).decode().splitlines()
    defined = {parts[-1] for row in rows if len(parts := row.split()) == 3}
    require(defined == {'_' + name for name in exports}, 'Native global symbols differ from the owned ABI')
    # Force every declared public entry out of the actual archive, not just its
    # loose objects; this checks the archive index and its direct link closure.
    closure = output / 'NQSST1.OBJ'
    forced = [arg for name in exports for arg in ('-u', '_' + name)]
    subprocess.run([str(tools['ld']), '-r', *forced, str(library), '-o', str(closure)], env=env, check=True)
    unresolved = subprocess.check_output([str(tools['nm']), '-u', str(closure)], env=env).strip()
    require(not unresolved, 'Unqualified direct native-library dependencies: ' + unresolved.decode(errors='replace'))
    report = {'pass': True, 'scope': 'source-bound i486 control library; not DOS callbacks, startup or physical hardware',
        'cpuTarget': 'i486', 'sourceInstructions': instruction_count, 'projectObjects': len(objects),
        'cFlags': config['cFlags'], 'exports': exports, 'archiveMembers': members,
        'sourceGroups': {g: config[g] for g in ('sources','headers','dosSources','dosHeaders','engineSources','engineHeaders')},
        'unresolvedDirectDependencies': [], 'archiveLinkSha256': sha(closure),
        'inputSha256': {name: sha(ROOT / name) for name in names + ['tools/native-build.json',
                        'tools/native-reference/manifest.json', 'tools/native-reference/port-origins.json']},
        'qualificationSha256': {name: sha(ROOT / 'tools' / name) for name in (
            'build-native.py', 'check-native-inputs.py', 'dos-toolchain.json', '_nq.py',
            'project-source-proofs.py', 'coff-code-data.py', 'isa-audit-source.py',
            'isa-audit.ps1', 'isa-disassemble.py')},
        'compilerSha256': sha(Path(compiler)), 'toolsSha256': {n: sha(p) for n, p in tools.items()},
        'objectSha256': {p.name: sha(p) for p in objects}, 'librarySha256': sha(library),
        'library': str(library), 'proofIndex': 'proofs/proof-index.json', 'instructionAudit': 'isa-audit.json'}
    (output / 'native-build-manifest.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    if args.output:
        output = args.output.resolve()
    else:
        base = ROOT / 'out'
        base.mkdir(exist_ok=True)
        # Reserve a unique name; build requires a fresh leaf, never reused.
        output = Path(tempfile.mkdtemp(prefix='native-build-', dir=base)) / 'library'
    try:
        result = build(output, args.tool_root)
        print('Native library qualification PASS: ' + result['library'])
    except (ValueError, OSError, KeyError, subprocess.CalledProcessError) as error:
        parser.exit(1, str(error) + '\n')


if __name__ == '__main__':
    main()
