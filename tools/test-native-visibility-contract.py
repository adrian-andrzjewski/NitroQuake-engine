"""Characterize existing R_MarkLeaves with real engine types and a set oracle.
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
SOURCE = ROOT / 'src/renderer/r_main.c'
SHARED = ROOT / 'src/renderer/r_visibility_mark.inc'
FIXTURE = ROOT / 'tools/tests/native/visibility.c'


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def production():
    text = SOURCE.read_text(encoding='utf-8')
    if text.count('#include "r_visibility_mark.inc"') != 1:
        raise ValueError('Expected one direct shared leaf marking include')
    definitions = re.findall(r'(?ms)^void R_MarkLeaves\s*\(void\)\s*\n\{.*?^\}',
                             SHARED.read_text(encoding='utf-8'))
    if len(definitions) != 1:
        raise ValueError('Expected one reviewed R_MarkLeaves definition')
    return definitions[0]


def cases():
    # An explicit forest: shared roots, detached branch/root and orphan leaves.
    node_parents = [-1] + [0]*8 + list(range(1,9)) + [-1]
    node_parents[16] = -1
    leaf_parents = [-1] + [-1 if i % 13 == 0 else 9+(i-1)%8 for i in range(1,67)]
    paths = []
    for parent in leaf_parents:
        path = []
        while parent >= 0:
            assert parent not in path
            path.append(parent)
            parent = node_parents[parent]
        paths.append(path)
    result = []
    for count in (0,1,7,8,9,31,32,33,63,64,65):
        for pattern in range(6):
            visible = {i+1 for i in range(count) if (
                False, True, i % 2 == 0, i in (0,7,8,31,32,63,64),
                i == count-1, ((i*17+count*11) % 23) < 9)[pattern]}
            # Nonzero padding bits must not stamp leaf zero or the tail.
            bits = [0xa5]*17
            for i in range((count+7)//8):
                bits[i] = sum(1 << bit for bit in range(8)
                              if i*8+bit >= count or i*8+bit+1 in visible)
            for premarked in range(4):
                for frame in (-17,0,2147483646):
                    stamp = frame+1
                    blocked_nodes = [set(), {0}, {9,12}, set(range(18))][premarked]
                    blocked_leaves = [set(), set(), {1,8,33,65}, set(range(67))][premarked]
                    node_frames = [stamp if i in blocked_nodes else 73+i for i in range(18)]
                    leaf_frames = [stamp if i in blocked_leaves else 131+i for i in range(67)]
                    # Set/ancestor oracle, independent of production's ordered
                    # bitmap scan and do/while walk. Earlier visible leaves can
                    # stop later walks but do not change their union of stamps.
                    affected = set()
                    for node in range(18):
                        if any(leaf not in blocked_leaves and node in paths[leaf] and
                               not (set(paths[leaf][:paths[leaf].index(node)]) & blocked_nodes)
                               for leaf in visible):
                            affected.add(node)
                    result.append(dict(count=count,frame=frame,bits=bits,node_frames=node_frames,
                        leaf_frames=leaf_frames,expected_nodes=[stamp if i in affected else v
                            for i,v in enumerate(node_frames)],
                        expected_leaves=[stamp if i in visible else v for i,v in enumerate(leaf_frames)]))
    return node_parents, leaf_parents, result


def generated_cases():
    nodes, leaves, fixtures = cases()
    array = lambda values: '{'+','.join(map(str,values))+'}'
    rows = [array([c['count'],c['frame']])[:-1] + ',' + ','.join(array(c[k]) for k in
        ('node_frames','leaf_frames','expected_nodes','expected_leaves','bits'))+'}' for c in fixtures]
    return ('static const int visibility_node_parents[] = '+array(nodes)+';\n'+
        'static const int visibility_leaf_parents[] = '+array(leaves)+';\n'+
        'static const visibility_case_t visibility_cases[] = {\n'+',\n'.join(rows)+'\n};\n'), len(fixtures)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler',type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tools',ROOT/'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(spec); spec.loader.exec_module(host_tools)
    compiler = host_tools.host_compiler(args.host_compiler)
    (ROOT/'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-visibility-contract-',dir=ROOT/'out'))
    text = production()
    header, count = generated_cases()
    (work/'visibility-cases.h').write_text(header)
    source = work/'visibility.c'
    source.write_text(FIXTURE.read_text(encoding='utf-8')+'\n'+text+'\n')
    commands, variants, headers = [], {}, {}
    common = ['-ffreestanding','-fno-strict-aliasing','-Wall','-Wextra','-Werror',
              '-DNQ_VISIBILITY_HOST_MAIN','-I'+str(ROOT/'src'),'-I'+str(work)]
    for language in ('gnu89','gnu99'):
        for level in ('0','2','3'):
            name = language+'-O'+level
            executable = work/(name+'.exe')
            command = [*host_tools.host_compiler_command(compiler),'-std='+language,'-O'+level,*common,'-H',str(source),'-o',str(executable)]
            compiled = subprocess.run(command,capture_output=True,text=True,timeout=90)
            (work/(name+'.compile.txt')).write_text(compiled.stderr)
            if compiled.returncode: raise RuntimeError(name+': '+compiled.stderr)
            for line in compiled.stderr.splitlines():
                match = re.match(r'^\.+ (.+)$',line)
                if match:
                    path = Path(match[1]).resolve(); headers[str(path)] = sha(path)
            ran = subprocess.run([str(executable)],capture_output=True,text=True,timeout=30)
            if ran.returncode or ran.stdout.strip() != f'VISIBILITY_PASS CASES={count} CALLS={count*3}':
                raise RuntimeError(name+': '+ran.stdout+ran.stderr)
            commands.append(command)
            variants[name] = dict(executableSha256=sha(executable),cases=count,calls=count*3)
    mutations = {
        'leaf-zero-offset': ('leafs[i+1]','leafs[i]'),
        'overrun-count': ('i<cl.worldmodel->numleafs','i<=cl.worldmodel->numleafs'),
        'wrong-bit-order': ('1<<(i&7)','128>>(i&7)'),
        'ignored-stop-stamp': ('node->visframe == r_visframecount','0'),
        'ignored-leaf-cache': ('r_oldviewleaf == r_viewleaf','0'),
        'wrong-stamp': ('r_visframecount++;','r_visframecount += 2;'),
        'late-leaf-cache': ('r_oldviewleaf = r_viewleaf;','/* missing cache update */'),
    }
    rejected = {}
    for name,(old,new) in mutations.items():
        if text.count(old) != 1: raise ValueError('Review mutation anchor: '+name)
        mutated = work/(name+'.c')
        mutated.write_text(FIXTURE.read_text(encoding='utf-8')+'\n'+text.replace(old,new)+'\n')
        executable = work/(name+'.exe')
        command = [*host_tools.host_compiler_command(compiler),'-std=gnu99','-O2',*common,str(mutated),'-o',str(executable)]
        subprocess.run(command,check=True,capture_output=True,timeout=90)
        ran = subprocess.run([str(executable)],capture_output=True,text=True,timeout=30)
        if ran.returncode == 0 or 'VISIBILITY_FAIL' not in ran.stderr:
            raise RuntimeError('Fault control was not rejected by fixture: '+name)
        rejected[name] = ran.stderr.strip()
    report = dict(passed=True,scope='actual C PVS marking with actual host engine types; no target ABI, decompressor, DOS/GPU/game or physical acceptance',
        compilerSha256=sha(compiler),runnerSha256=sha(Path(__file__)),fixtureSha256=sha(FIXTURE),
        sourceSha256=sha(SOURCE),productionFunctionSha256=hashlib.sha256(text.encode()).hexdigest(),
        sharedSourceSha256=sha(SHARED),
        generatedCasesSha256=sha(work/'visibility-cases.h'),compilerHeaderSha256=headers,
        variants=variants,commands=commands,faultControls=rejected)
    path = work/'report.json'; path.write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(dict(passed=True,casesPerVariant=count,variants=len(variants),faultControls=len(rejected),report=str(path))))


if __name__ == '__main__': main()
