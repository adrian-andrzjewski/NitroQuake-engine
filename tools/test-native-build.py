"""Reject forbidden CPU code and unresolved direct calls in real COFF fixtures.

Synthetic fixtures are compiled/audited, never executed. Requires DJGPP/Pwsh.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    (ROOT / 'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-build-rejection-', dir=ROOT / 'out'))
    results = []
    for case, body, expected in (
        ('safe', 'void NQ_Fixture(void) {}', None),
        ('cpu', 'void NQ_Fixture(void) { __asm__ volatile("cpuid" : : : "eax", "ebx", "ecx", "edx"); }',
         'unqualified instruction cpuid'),
        ('unresolved', 'extern void nq_missing_fixture(void); void NQ_Fixture(void) { nq_missing_fixture(); }',
         'direct native-library dependencies')):
        fixture = work / case
        tools = fixture / 'tools'
        tools.mkdir(parents=True)
        for name in ('build-native.py', 'check-native-inputs.py', 'dos-toolchain.json', '_nq.py',
                     'isa-audit-source.py', 'project-source-proofs.py', 'coff-code-data.py',
                     'isa-audit.ps1', 'isa-disassemble.py'):
            shutil.copy2(ROOT / 'tools' / name, tools / name)
        shutil.copytree(ROOT / 'tools/native-reference', tools / 'native-reference')
        source = 'src/renderer/native/nq_fixture.c'
        path = fixture / source
        path.parent.mkdir(parents=True)
        path.write_text('/* SPDX-License-Identifier: GPL-2.0-or-later; synthetic test */\n' + body + '\n', encoding='utf-8')
        config = json.loads((ROOT / 'tools/native-build.json').read_text(encoding='utf-8'))
        config.update(sources=[source], headers=[], dosSources=[], dosHeaders=[],
            engineSources=[], engineHeaders=[], runtimeSources=[], runtimeHeaders=[],
            exports=['NQ_Fixture'])
        (tools / 'native-build.json').write_text(json.dumps(config), encoding='utf-8')
        origins = dict(schemaVersion=1, files=[dict(path=source, license='GPL-2.0-or-later',
            origin='First-party synthetic rejection fixture', evidence='Never executed or shipped')])
        (tools / 'native-reference/port-origins.json').write_text(json.dumps(origins), encoding='utf-8')
        spec = importlib.util.spec_from_file_location('native_' + case, tools / 'build-native.py')
        builder = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(builder)
        # Fixture ownership must succeed independently of the intended unsafe
        # code rejection. A stale schema/group must never count as ISA/ABI proof.
        assert builder.native_inputs(config) == [source]
        output = fixture / 'build'
        failure = None
        try:
            builder.build(output, args.tool_root)
        except ValueError as error:
            if expected is None or expected not in str(error):
                raise
            failure = str(error)
        else:
            if expected is not None:
                raise AssertionError('Unsafe fixture passed native qualification: ' + case)
        obj = output / 'obj/nq_fixture.obj'
        assert obj.is_file(), 'Fixture did not reach real target compilation: ' + case
        manifest = output / 'native-build-manifest.json'
        if expected is None:
            accepted = json.loads(manifest.read_text(encoding='utf-8'))
            assert accepted['pass'] is True and accepted['projectObjects'] == 1 and accepted['exports'] == ['NQ_Fixture']
        else:
            assert not manifest.exists(), 'Rejected build received a success manifest'
        if case == 'unresolved':
            assert '_nq_missing_fixture' in failure
            assert (output / 'proofs/proof-index.json').is_file() and (output / 'NQSST1.OBJ').is_file()
        results.append(dict(case=case,expectedFailure=expected,observedFailure=failure,
            ownershipAccepted=True,objectSha256=sha(obj),sourceSha256=sha(path),
            configSha256=sha(tools / 'native-build.json'),
            successManifestSha256=sha(manifest) if manifest.exists() else None))
        print('Native build control PASS: ' + case)
    report = dict(passed=True,scope='real target compilation and intended ISA/direct-link rejection; fixtures never executed',
        runnerSha256=sha(Path(__file__)),builderSha256=sha(ROOT / 'tools/build-native.py'),cases=results)
    (work / 'report.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print('Native rejection evidence: ' + str(work))


if __name__ == '__main__':
    main()
