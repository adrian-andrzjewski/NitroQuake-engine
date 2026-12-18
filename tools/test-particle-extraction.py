"""Verify the extracted walk reconstructs its baseline and emits exact i486 COFF.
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

ROOT=Path(__file__).resolve().parents[1]
BINDING='#define R_PARTICLE_PRESENT(particle) D_DrawParticle (particle)\n#include "r_particle_walk.inc"\n#undef R_PARTICLE_PRESENT\n'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tool-root',type=Path)
    args=parser.parse_args()
    golden=ROOT/'tools/golden/particle-extraction-i486.json'
    baseline=json.loads(golden.read_text(encoding='utf-8'))
    assert baseline['schemaVersion']==1 and len(baseline['cases'])==16
    assert {(c['configuration'],c['bench'],c['profile'],c['zeroXY']) for c in baseline['cases']}=={
        (configuration,bench,profile,zero) for configuration in ('i486-release','c-reference')
        for bench in (False,True) for profile in (False,True) for zero in (False,True)}
    source=ROOT/'src/renderer/r_part.c'; include=source.with_name('r_particle_walk.inc')
    text=source.read_text(encoding='utf-8'); template=include.read_text(encoding='utf-8')
    assert text.count(BINDING)==1 and template.count('R_PARTICLE_PRESENT (p);')==1
    walk=template[template.index('\tlink = &active_particles;'):].rstrip('\n')
    reconstructed=text.replace(BINDING,walk.replace('R_PARTICLE_PRESENT (p);','D_DrawParticle (p);')+'\n')
    canonical='\n'.join(line.rstrip(' \t') for line in reconstructed.splitlines())+'\n'
    assert hashlib.sha256(canonical.encode('utf-8')).hexdigest()==baseline['baselineCanonicalSourceSha256'], 'Traversal/wrapper source reconstruction changed'
    spec=importlib.util.spec_from_file_location('isa_source',ROOT/'tools/isa-audit-source.py')
    isa=importlib.util.module_from_spec(spec); spec.loader.exec_module(isa)
    env,compiler=isa.toolchain_env(str(args.tool_root) if args.tool_root else None)
    assert sha(Path(compiler))==baseline['compilerSha256'], 'Target compiler differs from qualified baseline'
    (ROOT/'out').mkdir(exist_ok=True)
    output=Path(tempfile.mkdtemp(prefix='particle-extraction-check-',dir=ROOT/'out'))
    resolved={name:dump_flags('-Configuration',name) for name in ('i486-release','c-reference')}
    results=[]
    for case in baseline['cases']:
        configuration=case['configuration']; flags=resolved[configuration]
        extra=[('-D' if value else '-U')+name for name,value in
            [('BENCH486',case['bench']),('PROFILE486',case['profile']),('ASM486_GIB_TRAIL_SKIP_ZERO_XY',case['zeroXY'])]]
        key=f"{configuration}-b{int(case['bench'])}-p{int(case['profile'])}-z{int(case['zeroXY'])}"
        directory=output/key; directory.mkdir()
        obj=directory/'r_part.obj'
        subprocess.run([compiler,*flags['cFlags'],*flags['cSourceExtraFlags'].get('r_part.c',[]),
            *extra,'-c',str(source),'-o',str(obj)],env=env,check=True,capture_output=True)
        digest=sha(obj)
        assert digest==case['objectSha256'], 'Target particle object changed: '+key
        results.append(dict(case,object=str(obj),actualObjectSha256=digest))
    missing=output/'unbound.c'; missing.write_text('#include "r_particle_walk.inc"\n',encoding='utf-8')
    reject=subprocess.run([compiler,'-E','-I'+str(source.parent),str(missing)],env=env,capture_output=True,text=True)
    assert reject.returncode!=0 and 'R_PARTICLE_PRESENT must be bound' in reject.stderr
    inputs=[source,include,golden,Path(__file__)]
    report={'pass':True,'scope':'baseline-source reconstruction modulo trailing horizontal whitespace and exact i486 COFF identity; no game/GPU/physical acceptance',
        'baselineCommit':baseline['baselineCommit'],'compilerSha256':sha(Path(compiler)),
        'inputSha256':{p.relative_to(ROOT).as_posix():sha(p) for p in inputs},
        'resolvedFlags':resolved,'unboundPresentationRejected':True,'cases':results}
    (output/'result.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'pass':True,'exactObjects':len(results),'sourceReconstructed':True,'report':str(output/'result.json')}))


if __name__=='__main__': main()
