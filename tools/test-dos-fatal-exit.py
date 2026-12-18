"""Execute the actual DOS fatal-exit function with controlled shutdown callbacks.

Host process evidence, not DOS/hardware acceptance; build/run the engine too.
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


def function(text, name):
    match = re.search(r'(?m)^void\s+'+re.escape(name)+r'\s*\(',text)
    if not match:
        raise ValueError('Missing actual DOS function: '+name)
    start = text.index('{',match.end())
    level, end = 1, start+1
    while level and end < len(text):
        level += (text[end]=='{') - (text[end]=='}')
        end += 1
    if level:
        raise ValueError('Unterminated DOS function: '+name)
    return text[match.start():end]


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler',type=Path)
    args=parser.parse_args()
    spec=importlib.util.spec_from_file_location('assembler_tool',ROOT/'tools/djgpp-assembler-tool.py')
    tool=importlib.util.module_from_spec(spec); spec.loader.exec_module(tool)
    compiler=tool.host_compiler(args.host_compiler)
    source=ROOT/'src/platform/dos/sys_dos.c'
    actual=source.read_text(encoding='utf-8')
    body=function(actual,'Sys_AtExit')+'\n'+function(actual,'Sys_Error')
    prefix=r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
static int initialized;
static void Host_Shutdown(void) { fprintf(stderr,"HOST_SHUTDOWN=%d\n",initialized); }
static void Sys_Shutdown(void) { fputs("SYS_SHUTDOWN\n",stderr); }
'''
    fixture=r'''
int main(int argc,char **argv) {
    initialized=argc>1 && argv[1][0]=='l';
    if(atexit(Sys_AtExit)) return 3;
    if(argc>1 && argv[1][0]=='n') return 0;
    Sys_Error("fixture fatal %d",17);
    return 2;
}
'''
    (ROOT/'out').mkdir(exist_ok=True)
    output=Path(tempfile.mkdtemp(prefix='dos-fatal-exit-',dir=ROOT/'out'))
    c=output/'fixture.c'; exe=output/'fixture.exe'
    c.write_text(prefix+body+fixture,encoding='utf-8')
    subprocess.run([*tool.host_compiler_command(compiler),'-std=c99','-O2','-Wall','-Wextra','-Werror',str(c),'-o',str(exe)],check=True)
    cases=[]
    for name,expected,trace in (
        ('early',1,['Error: fixture fatal 17','HOST_SHUTDOWN=0','SYS_SHUTDOWN']),
        ('late',1,['Error: fixture fatal 17','HOST_SHUTDOWN=1','SYS_SHUTDOWN']),
        ('normal',0,['SYS_SHUTDOWN'])):
        run=subprocess.run([str(exe),name],capture_output=True,text=True,timeout=5)
        passed=run.returncode==expected and run.stderr.splitlines()==trace and not run.stdout
        cases.append(dict(name=name,expectedExit=expected,actualExit=run.returncode,
            stderr=run.stderr,passed=passed))
    report={'pass':all(c['passed'] for c in cases),'scope':'actual DOS function in host processes with mocked shutdown',
        'sourceSha256':hashlib.sha256(source.read_bytes()).hexdigest(),
        'extractedSha256':hashlib.sha256(body.encode()).hexdigest(),
        'compilerSha256':hashlib.sha256(compiler.read_bytes()).hexdigest(),'cases':cases}
    (output/'result.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'pass':report['pass'],'cases':cases,'report':str(output/'result.json')}))
    raise SystemExit(0 if report['pass'] else 1)


if __name__=='__main__': main()
