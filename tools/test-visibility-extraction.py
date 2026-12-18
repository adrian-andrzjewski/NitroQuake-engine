"""Reconstruct original leaf marking owners and require exact target objects.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile

from _nq import dump_flags

ROOT = Path(__file__).resolve().parents[1]
C_BINDING = '#include "r_visibility_mark.inc"'
ASM_BINDING = '#include "renderer/r_visibility_mark_asm.inc"\n\n'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def canonical(text):
    return '\n'.join(line.rstrip(' \t') for line in text.splitlines())+'\n'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tool-root',type=Path)
    args = parser.parse_args()
    golden = ROOT/'tools/golden/visibility-extraction-i486.json'
    baseline = json.loads(golden.read_text())
    assert baseline['schemaVersion'] == 1 and len(baseline['cases']) == 16
    assert set(baseline['canonicalSourceSha256']) == {'src/renderer/r_main.c',
        'src/renderer/r_framecontrol_release.inc','src/renderer/r_framecontrol_profile.inc'}
    assert {(c['configuration'],c['bench'],c['profile'],c['source']) for c in baseline['cases']} == {
        (configuration,bench,profile,source) for configuration in ('i486-release','c-reference')
        for bench in (False,True) for profile in (False,True)
        for source in ('r_main.c','r_framecontrolasm.s')}
    renderer = ROOT/'src/renderer'
    c_include = renderer/'r_visibility_mark.inc'
    asm_include = renderer/'r_visibility_mark_asm.inc'
    body = c_include.read_text(); body = body[body.index('void R_MarkLeaves (void)'):].rstrip('\n')
    assembly = asm_include.read_text(); assembly = assembly[assembly.index('.text\n.p2align 3\n/* R_MarkLeaves:'):].rstrip('\n')+'\n\n'
    for name,expected in baseline['canonicalSourceSha256'].items():
        text = (ROOT/name).read_text()
        binding,original = (C_BINDING,body) if name.endswith('.c') else (ASM_BINDING,assembly)
        assert text.count(binding) == 1, 'Unexpected leaf marking owner: '+name
        reconstructed = text.replace(binding,original)
        assert hashlib.sha256(canonical(reconstructed).encode()).hexdigest() == expected, 'Original owner changed: '+name
    spec = importlib.util.spec_from_file_location('isa',ROOT/'tools/isa-audit-source.py')
    isa = importlib.util.module_from_spec(spec); spec.loader.exec_module(isa)
    env,compiler = isa.toolchain_env(str(args.tool_root) if args.tool_root else None)
    assert sha(Path(compiler)) == baseline['compilerSha256'], 'Compiler differs from qualified baseline'
    (ROOT/'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='visibility-extraction-',dir=ROOT/'out'))
    resolved = {name:dump_flags('-Configuration',name) for name in ('i486-release','c-reference')}
    results = []
    for case in baseline['cases']:
        flags = resolved[case['configuration']]
        source = case['source']; assembly_case = source.endswith('.s')
        selected = flags['asmFlags' if assembly_case else 'cFlags']+flags.get('cSourceExtraFlags',{}).get(source,[])
        # C-reference does not select the ASM owner; force its existing gate
        # only for this component test, without changing any product profile.
        extra = ['-DASM486_FRAME_CONTROL'] if assembly_case else []
        extra += [('-D' if value else '-U')+name for name,value in
                  [('BENCH486',case['bench']),('PROFILE486',case['profile'])]]
        key = f"{case['configuration']}-b{int(case['bench'])}-p{int(case['profile'])}-{source}"
        obj = work/(key+'.obj')
        subprocess.run([compiler,*selected,*extra,'-c',str(renderer/source),'-o',str(obj)],
                       env=env,check=True,capture_output=True)
        assert sha(obj) == case['objectSha256'], 'Target owner object changed: '+key
        results.append(dict(case,object=str(obj),actualObjectSha256=sha(obj)))
    inputs = [ROOT/p for p in baseline['canonicalSourceSha256']]+[c_include,asm_include,
        renderer/'r_framecontrolasm.s',golden,Path(__file__)]
    report = dict(passed=True,scope='original owner source reconstruction modulo trailing whitespace and exact i486 component objects; no game/GPU/physical acceptance',
        baselineCommit=baseline['baselineCommit'],compilerSha256=sha(Path(compiler)),
        inputSha256={p.relative_to(ROOT).as_posix():sha(p) for p in inputs},resolvedFlags=resolved,cases=results)
    path = work/'report.json'; path.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(dict(passed=True,sourceOwnersReconstructed=3,exactObjects=16,report=str(path))))


if __name__ == '__main__': main()
