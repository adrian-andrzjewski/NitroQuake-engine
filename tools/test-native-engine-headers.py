"""Compile actual engine/native headers against the pinned DOS C type contract.

No production adapter, linking, execution, device access or host-layout model.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('isa_source', ROOT / 'tools/isa-audit-source.py')
    isa = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(isa)
    env, compiler = isa.toolchain_env(str(args.tool_root) if args.tool_root else None)
    config_path = ROOT / 'tools/native-build.json'
    config = json.loads(config_path.read_text(encoding='utf-8'))
    flags = config['cFlags']
    if flags.count('-ffreestanding') != 1 or flags.count('-std=c99') != 1:
        raise ValueError('Review native engine-header flags: expected qualified C99 freestanding contract')
    (ROOT / 'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-engine-headers-', dir=ROOT / 'out'))
    fixture = ROOT / 'tools/tests/native/engine-headers.c'
    cases = []
    for language in ('c99', 'gnu99'):
        for native_first in (False, True):
            cases.append((language + ('-native-first' if native_first else '-engine-first'),
                          language, native_first, False, False))
    for native_first in (False, True):
        cases.append(('hosted-' + ('native-first' if native_first else 'engine-first'),
                      'c99', native_first, True, False))
    cases.append(('hosted-pointer-cast', 'c99', False, True, True))
    reports = {}
    for name, language, native_first, hosted, cast in cases:
        selected = [('-std=' + language if f == '-std=c99' else
                     '-fhosted' if hosted and f == '-ffreestanding' else f) for f in flags]
        source = fixture
        if cast:
            source = work / (name + '.c')
            text = fixture.read_text(encoding='utf-8')
            old = 'result.surfedges = model->surfedges;'
            if text.count(old) != 1:
                raise ValueError('Review hosted cast control after fixture change')
            source.write_text(text.replace(old, 'result.surfedges = (const int32_t *)model->surfedges;'),
                              encoding='utf-8')
        command = [compiler, *selected, '-I' + str(ROOT / 'src'), '-fsyntax-only', '-H',
                   *(['-DNQ_NATIVE_FIRST=1'] if native_first else []), str(source)]
        result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=45)
        (work / (name + '.stderr.txt')).write_text(result.stderr, encoding='utf-8')
        if (result.returncode == 0) != (not hosted):
            raise RuntimeError(name + ': unexpected header result:\n' + result.stderr)
        if hosted and ('native_int32_matches_engine_int' not in result.stderr or
                       'native_uint32_matches_engine_uint' not in result.stderr):
            raise RuntimeError(name + ': rejected for a different reason:\n' + result.stderr)
        headers = {}
        for line in result.stderr.splitlines():
            match = re.match(r'^\.+ (.+)$', line)
            if match:
                path = Path(match[1]).resolve()
                if not path.is_file():
                    raise ValueError('Unresolved compiler include trace: ' + line)
                headers[str(path)] = sha(path)
        required = [ROOT / 'src/model.h', ROOT / 'src/renderer/native/nq_bsp.h']
        if any(str(p.resolve()) not in headers for p in required):
            raise ValueError('Compiler did not inspect actual engine/native headers')
        reports[name] = {'expectedPass': not hosted, 'exitCode': result.returncode,
                         'command': command, 'sourceSha256': sha(source),
                         'headerSha256': headers, 'diagnosticSha256': sha(work / (name + '.stderr.txt'))}
    report = {'pass': True, 'scope': 'Actual target headers, C type identity and fixed-layout syntax checks only',
              'targetExecutionValidated': False, 'linkedAbiValidated': False,
              'productionAdapterImplemented': False, 'compilerSha256': sha(Path(compiler)),
              'fixtureSha256': sha(fixture), 'runnerSha256': sha(Path(__file__)),
              'nativeBuildConfigSha256': sha(config_path),
              'toolchainManifestSha256': sha(ROOT / 'tools/dos-toolchain.json'),
              'environmentHelperSha256': sha(ROOT / 'tools/isa-audit-source.py'), 'cases': reports}
    target = work / 'report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native engine-header contract PASS: 4 freestanding accepts / 3 hosted rejects; ' + str(target))


if __name__ == '__main__':
    main()
