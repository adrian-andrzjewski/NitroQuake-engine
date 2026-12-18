"""Characterize the actual C particle traversal before presentation extraction.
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

ROOT=Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fixture_source():
    """Use production declarations, ramps, C walk and assembly adapter verbatim."""
    source=ROOT/'src/renderer/r_part.c'; text=source.read_text(encoding='utf-8')
    start=text.index('void R_DrawParticles_C (void)\n{')
    end=text.index('\n}\n',start)+3
    body=text[start:end]
    interface=ROOT/'src/d_iface.h'; declarations=interface.read_text(encoding='utf-8')
    types=declarations[declarations.index('typedef enum {\n\tpt_static'):declarations.index('} particle_t;')+13]
    ramps='\n'.join(re.findall(r'(?m)^int\s+ramp[123]\[8\][^\n]+',text))
    assert len(ramps.splitlines())==3 and 'R_DrawParticles_C' in body
    fixture=ROOT/'tools/tests/renderer/particle-order.c'
    generated=fixture.read_text(encoding='utf-8').replace('/* ACTUAL_PARTICLE_TYPES */',types)
    generated=generated.replace('/* ACTUAL_PARTICLE_RAMPS */',ramps)
    generated=generated.replace('/* ACTUAL_PARTICLE_FUNCTION */',body)
    start=text.index('void R_DrawParticles_asm486 (float time, double oldtime, float gravity')
    declaration=text[start:text.index(');',start)+2]
    start=text.index('void R_DrawParticles (void)\n{',start)
    adapter=text[start:text.index('\n}\n',start)+3]
    adapter=adapter.replace('void R_DrawParticles (void)','void R_DrawParticles_ASMObserver (void)',1)
    generated=generated.replace('/* ACTUAL_PARTICLE_ASM_ADAPTER */',declaration+'\n'+adapter)
    inputs=[source,interface,fixture,Path(__file__)]
    for name in re.findall(r'#include "([^"\n]+)"',body):
        p=(source.parent/name).resolve()
        if not p.is_relative_to(source.parent.resolve()): raise ValueError('Traversal include escapes its directory')
        inputs.append(p)
    return generated,inputs


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler',type=Path)
    args=parser.parse_args()
    spec=importlib.util.spec_from_file_location('assembler_tool',ROOT/'tools/djgpp-assembler-tool.py')
    tool=importlib.util.module_from_spec(spec); spec.loader.exec_module(tool)
    compiler=tool.host_compiler(args.host_compiler)
    generated,inputs=fixture_source()
    (ROOT/'out').mkdir(exist_ok=True)
    output=Path(tempfile.mkdtemp(prefix='particle-order-',dir=ROOT/'out'))
    c=output/'fixture.c'; c.write_text(generated,encoding='utf-8')
    results=[]
    for profile,active in ((False,False),(True,False),(True,True)):
        for zero_xy in (False,True):
            exe=output/f'order-{int(profile)}-{int(active)}-{int(zero_xy)}.exe'
            flags=[f'-DPROFILE_ACTIVE={int(active)}']+(['-DPROFILE486'] if profile else [])+(['-DASM486_GIB_TRAIL_SKIP_ZERO_XY'] if zero_xy else [])
            subprocess.run([*tool.host_compiler_command(compiler),'-std=c99','-O2','-Wall','-Wextra','-Werror','-UNDEBUG',
                '-I'+str(ROOT/'src/renderer'),*flags,str(c),'-o',str(exe)],check=True)
            run=subprocess.run([str(exe)],capture_output=True,text=True,timeout=10)
            passed=run.returncode==0 and run.stdout.startswith('Particle order PASS:') and not run.stderr
            results.append(dict(profile=profile,active=active,zeroXY=zero_xy,passed=passed,exit=run.returncode,
                                stdout=run.stdout,stderr=run.stderr))
    report={'pass':all(r['passed'] for r in results),'scope':'actual C traversal with host draw stubs; no DOS/ABI/GPU acceptance',
        'compilerSha256':sha(compiler),'inputSha256':{p.relative_to(ROOT).as_posix():sha(p) for p in inputs},
        'cases':results}
    (output/'result.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'pass':report['pass'],'configurations':len(results),'report':str(output/'result.json')}))
    if not report['pass']:
        print(json.dumps(results,indent=2)); raise SystemExit(1)


if __name__=='__main__': main()
