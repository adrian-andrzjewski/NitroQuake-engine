"""Test actual early software-product renderer policy and initialization order.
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


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler',type=Path)
    args=parser.parse_args()
    spec=importlib.util.spec_from_file_location('assembler_tool',ROOT/'tools/djgpp-assembler-tool.py')
    tool=importlib.util.module_from_spec(spec); spec.loader.exec_module(tool)
    compiler=tool.host_compiler(args.host_compiler)
    source=ROOT/'src/core/host.c'; text=source.read_text(encoding='utf-8')
    enum_match=re.search(r'\btypedef\s+enum\s*\{\s*HOST_RENDERER_DEFAULT\b',text)
    assert enum_match, 'Renderer request enum not found'
    start=enum_match.start()
    end=text.index('\nvoid Host_Init (quakeparms_t *parms)',start)
    body=text[start:end]
    init=text[end:]
    assert init.index('Host_InitVCR (parms);') < init.index('Host_CheckRendererRequest ();') < init.index('COM_Init (parms->basedir);')
    assert init.index('Con_Init ();') < init.index('Renderer: software (requested)') < init.index('Mod_Init ();') < init.index('VID_Init (host_basepal);')
    assert text.count('Host_CheckRendererRequest (')==2
    prefix=r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
static int com_argc;
static char **com_argv;
static void Sys_Error(const char *fmt,...) {
    va_list args; va_start(args,fmt); fputs("Error: ",stderr);
    vfprintf(stderr,fmt,args); fputc('\n',stderr); va_end(args); exit(1);
}
'''
    common=(ROOT/'src/common.h').read_text(encoding='utf-8')
    declarations='\n'.join(re.findall(r'(?m)^int Q_strn?casecmp\s*\([^;]+;',common))
    assert declarations.count(';')==2
    prefix+=declarations+'\n'+r'''
int Q_strcasecmp(char *a,char *b) { return _stricmp(a,b); }
int Q_strncasecmp(char *a,char *b,int count) { return _strnicmp(a,b,(size_t)count); }
'''
    fixture=r'''
int main(int argc,char **argv) {
    host_renderer_request_t request;
    const char *name;
    com_argc=argc; com_argv=argv;
    request=Host_CheckRendererRequest();
    switch(request) {
    case HOST_RENDERER_DEFAULT: name="default"; break;
    case HOST_RENDERER_AUTO: name="auto"; break;
    case HOST_RENDERER_SOFTWARE: name="software"; break;
    default: return 3;
    }
    printf("REQUEST=%s\n",name); return 0;
}
'''
    cases=[([],0,'REQUEST=default'),(['-stdvid','+map','start'],0,'REQUEST=default'),
        (['-renderer','auto'],0,'REQUEST=auto'),(['-renderer','software'],0,'REQUEST=software'),
        (['-ReNdErEr','SoFtWaRe'],0,'REQUEST=software'),(['-renderer','AUTO'],0,'REQUEST=auto'),
        (['-renderer','glide'],1,'unavailable'),(['-ReNdErEr','GLIDE'],1,'unavailable'),
        (['-renderer'],1,'Missing'),(['-renderer',''],1,'Missing'),
        (['-renderer','-stdvid'],1,'Missing'),(['-renderer','+map'],1,'Missing'),
        (['-renderer','unknown'],1,'Unknown'),(['-renderer','soft'],1,'Unknown'),
        (['-renderer','auto','-renderer','software'],1,'only once'),
        (['-renderer','software','-ReNdErEr','software'],1,'only once'),
        (['-renderer','glide','-renderer','auto'],1,'only once'),
        (['-renderer=glide'],1,'followed by'),(['-RENDERER=auto'],1,'followed by'),
        (['-renderer','software','-dedicated'],0,'REQUEST=software')]
    (ROOT/'out').mkdir(exist_ok=True)
    output=Path(tempfile.mkdtemp(prefix='renderer-startup-',dir=ROOT/'out'))
    c=output/'fixture.c'; exe=output/'fixture.exe'; c.write_text(prefix+body+fixture,encoding='utf-8')
    subprocess.run([*tool.host_compiler_command(compiler),'-std=c99','-O2','-Wall','-Wextra','-Werror',str(c),'-o',str(exe)],check=True)
    results=[]
    for argv,status,expected in cases:
        run=subprocess.run([str(exe),*argv],capture_output=True,text=True,timeout=5)
        passed=run.returncode==status and (run.stdout.splitlines()==[expected] if status==0 else expected in run.stderr)
        passed=passed and (not run.stderr if status==0 else not run.stdout)
        results.append(dict(argv=argv,expectedExit=status,actualExit=run.returncode,
            stdout=run.stdout,stderr=run.stderr,passed=passed))
    report={'pass':all(r['passed'] for r in results),'scope':'actual startup parser with host error shim; source-checked ordering',
        'sourceSha256':hashlib.sha256(source.read_bytes()).hexdigest(),
        'interfaceSha256':hashlib.sha256((ROOT/'src/common.h').read_bytes()).hexdigest(),
        'compilerSha256':hashlib.sha256(compiler.read_bytes()).hexdigest(),'cases':results}
    (output/'result.json').write_text(json.dumps(report,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'pass':report['pass'],'cases':len(results),'report':str(output/'result.json')}))
    raise SystemExit(0 if report['pass'] else 1)


if __name__=='__main__': main()
