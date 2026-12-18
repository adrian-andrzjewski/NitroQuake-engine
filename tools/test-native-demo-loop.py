"""Exercise the production demo-loop dispatcher with guarded host memory.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import importlib.util
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def module(name):
    spec = importlib.util.spec_from_file_location(name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def extract_function(source):
    match = re.search(r'void\s+CL_NextDemo\s*\(void\)', source)
    if not match:
        raise ValueError('CL_NextDemo definition was not found')
    opening = source.index('{', match.start())
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[match.start():end]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    host_tools = module('djgpp-assembler-tool')
    compiler = host_tools.host_compiler(args.host_compiler)
    source_path = ROOT / 'src/client/cl_main.c'
    source = source_path.read_text(encoding='utf-8')
    header = (ROOT / 'src/client.h').read_text(encoding='utf-8')
    max_demos = int(re.search(r'#define\s+MAX_DEMOS\s+(\d+)', header)[1])
    max_name = int(re.search(r'#define\s+MAX_DEMONAME\s+(\d+)', header)[1])
    function = extract_function(source)

    harness = f'''#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#define MAX_DEMOS {max_demos}
#define MAX_DEMONAME {max_name}
typedef struct {{ int demonum; char demos[MAX_DEMOS][MAX_DEMONAME]; }} demo_client_t;
static demo_client_t *client;
#define cls (*client)
static int playback;
static int loading, disconnects, wrong_disconnect_state;
static char command[1024], message[1024];
void SCR_BeginLoadingPlaque(void);
void CL_Disconnect(void);
void Con_Printf(char *format, ...);
void Cbuf_InsertText(char *text);
void SCR_BeginLoadingPlaque(void) {{ loading++; }}
void CL_Disconnect(void) {{
    disconnects++;
    if (cls.demonum != -1) wrong_disconnect_state++;
    playback = 0;
}}
void Con_Printf(char *format, ...) {{
    va_list args;
    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
}}
void Cbuf_InsertText(char *text) {{ snprintf(command, sizeof(command), "%s", text); }}
{function}
int main(int argc, char **argv) {{
    int test = argc > 1 ? atoi(argv[1]) : -1;
    int empty = 0, want_num = 1, want_loading = 1, want_disconnect = 0;
    const char *want_command = "playdemo first\\n";
    SYSTEM_INFO system;
    DWORD old_protection;
    unsigned char *region;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    GetSystemInfo(&system);
    region = (unsigned char *)VirtualAlloc(NULL, system.dwPageSize * 2,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!region || sizeof(*client) > system.dwPageSize ||
        !VirtualProtect(region + system.dwPageSize, system.dwPageSize,
            PAGE_NOACCESS, &old_protection)) return 3;
    client = (demo_client_t *)(region + system.dwPageSize - sizeof(*client));
    playback = 1;
    switch (test) {{
    case 0: cls.demonum = -1; want_num = -1; want_loading = 0; want_command = ""; break;
    case 1: empty = 1; break;
    case 2: strcpy(cls.demos[0], "first"); break;
    case 3:
        strcpy(cls.demos[0], "first"); strcpy(cls.demos[1], "second");
        cls.demonum = 1; want_num = 2; want_command = "playdemo second\\n"; break;
    case 4:
        strcpy(cls.demos[0], "first"); strcpy(cls.demos[1], "second");
        cls.demonum = 2; break;
    case 5:
        for (int i = 0; i < MAX_DEMOS; ++i) snprintf(cls.demos[i], MAX_DEMONAME, "demo%d", i);
        cls.demonum = MAX_DEMOS; want_command = "playdemo demo0\\n"; break;
    case 6: cls.demonum = MAX_DEMOS; empty = 1; break;
    case 7: cls.demonum = MAX_DEMOS + 1; empty = 1; break;
    case 8: cls.demonum = -2; empty = 1; break;
    case 9: playback = 0; empty = 1; break;
    default: return 2;
    }}
    if (empty) {{
        want_num = -1; want_loading = 0; want_disconnect = 1; want_command = "";
    }}
    CL_NextDemo();
    if (cls.demonum != want_num || loading != want_loading ||
        disconnects != want_disconnect || wrong_disconnect_state ||
        strcmp(command, want_command) ||
        (empty && (playback || strcmp(message, "No demos listed with startdemos\\n")))) {{
        printf("case=%d demonum=%d loading=%d disconnects=%d playback=%d command=%s\\n",
            test, cls.demonum, loading, disconnects, playback, command);
        return 1;
    }}
    printf("DEMO_LOOP_CASE_PASS %d\\n", test);
    return 0;
}}
'''
    with tempfile.TemporaryDirectory(prefix='native-demo-loop-') as directory:
        work = Path(directory)
        c_path = work / 'demo-loop.c'
        executable = work / 'demo-loop.exe'
        c_path.write_text(harness, encoding='utf-8')
        build = subprocess.run([*host_tools.host_compiler_command(compiler), '-std=c99', '-O2', '-Wall', '-Wextra',
            '-Werror', str(c_path), '-o', str(executable)], capture_output=True, text=True)
        if build.returncode:
            raise RuntimeError(build.stdout + build.stderr)
        for case in range(10):
            result = subprocess.run([str(executable), str(case)], capture_output=True,
                text=True, timeout=10)
            expected = f'DEMO_LOOP_CASE_PASS {case}\n'
            if result.returncode or result.stdout != expected or result.stderr:
                raise RuntimeError(f'case {case} failed: exit={result.returncode} '
                    f'stdout={result.stdout!r} stderr={result.stderr!r}')
    print(f'Native demo-loop contract PASS: 10/10 cases; source={source_path}')


if __name__ == '__main__':
    main()
