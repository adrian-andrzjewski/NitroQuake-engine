"""Reconstruct the maintained assembly and require exact baseline i486 COFF.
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
BINDING = '#define R_PARTICLE_PRESENT_ASM call C(D_DrawParticle)\n#include "r_particle_walk_asm.inc"\n#undef R_PARTICLE_PRESENT_ASM\n\n'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    golden = ROOT/'tools/golden/particle-asm-extraction-i486.json'
    baseline = json.loads(golden.read_text(encoding='utf-8'))
    assert baseline['schemaVersion'] == 1 and len(baseline['cases']) == 16
    assert {(c['configuration'], c['bench'], c['profile'], c['zeroXY']) for c in baseline['cases']} == {
        (configuration, bench, profile, zero) for configuration in ('i486-release', 'c-reference')
        for bench in (False, True) for profile in (False, True) for zero in (False, True)}
    source = ROOT/'src/renderer/asm486_particles.s'
    include = source.with_name('r_particle_walk_asm.inc')
    text, template = source.read_text(encoding='utf-8'), include.read_text(encoding='utf-8')
    assert text.count(BINDING) == 1 and template.count('\tR_PARTICLE_PRESENT_ASM\n') == 1
    start = template.index('\tleal\tC(active_particles),%esi\t// link = &active_particles\n')
    walk = template[start:].rstrip('\n').replace('\tR_PARTICLE_PRESENT_ASM\n', '\tcall\tC(D_DrawParticle)\n')
    reconstructed = text.replace(BINDING, walk+'\n\n')
    canonical = '\n'.join(line.rstrip(' \t') for line in reconstructed.splitlines())+'\n'
    assert hashlib.sha256(canonical.encode()).hexdigest() == baseline['baselineCanonicalSourceSha256'], 'Original assembly reconstruction changed'
    spec = importlib.util.spec_from_file_location('isa_source', ROOT/'tools/isa-audit-source.py')
    isa = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(isa)
    env, compiler = isa.toolchain_env(str(args.tool_root) if args.tool_root else None)
    assert sha(Path(compiler)) == baseline['compilerSha256'], 'Target compiler differs from baseline'
    (ROOT/'out').mkdir(exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix='particle-asm-extraction-', dir=ROOT/'out'))
    resolved = {name: dump_flags('-Configuration', name) for name in ('i486-release', 'c-reference')}
    results = []
    for case in baseline['cases']:
        key = f"{case['configuration']}-b{int(case['bench'])}-p{int(case['profile'])}-z{int(case['zeroXY'])}"
        obj = output/(key+'.obj')
        extra = [('-D' if value else '-U')+name for name, value in
                 [('BENCH486', case['bench']), ('PROFILE486', case['profile']), ('ASM486_GIB_TRAIL_SKIP_ZERO_XY', case['zeroXY'])]]
        # Reference builds do not select this TU. Force only its existing gate
        # for this component test; neither public source set is changed.
        subprocess.run([compiler, *resolved[case['configuration']]['asmFlags'], '-DASM486_PARTICLE_UPDATE',
                        *extra, '-c', str(source), '-o', str(obj)], env=env, check=True)
        digest = sha(obj)
        assert obj.stat().st_size > 1000 and digest == case['objectSha256'], 'Particle assembly object changed: '+key
        results.append(dict(case, object=str(obj), actualObjectSha256=digest))
    unbound = output/'unbound.S'
    unbound.write_text('#include "r_particle_walk_asm.inc"\n')
    reject = subprocess.run([compiler, '-E', '-I'+str(source.parent), str(unbound)], env=env, capture_output=True, text=True)
    assert reject.returncode != 0 and 'R_PARTICLE_PRESENT_ASM must be bound' in reject.stderr
    inputs = [source, include, golden, Path(__file__)]
    report = {'pass': True, 'baselineCommit': baseline['baselineCommit'], 'compilerSha256': sha(Path(compiler)),
              'scope': 'original assembly reconstruction modulo trailing horizontal whitespace and exact target component objects; no GPU/game/physical acceptance',
              'inputSha256': {p.relative_to(ROOT).as_posix(): sha(p) for p in inputs}, 'resolvedFlags': resolved,
              'unboundPresentationRejected': True, 'cases': results}
    (output/'result.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps({'pass': True, 'exactObjects': 16, 'sourceReconstructed': True, 'report': str(output/'result.json')}))


if __name__ == '__main__':
    main()
