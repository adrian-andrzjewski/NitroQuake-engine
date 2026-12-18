"""Characterize existing map-release order; no native backend hooks are installed.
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
FUNCTIONS = {
    'host': ('src/core/host.c', 'Host_ClearMemory'),
    'models': ('src/assets/model.c', 'Mod_ClearAll'),
    'surfaces': ('src/renderer/d_surf.c', 'D_FLUSH_CACHES_C_ENTRY'),
    'client': ('src/client/cl_main.c', 'CL_ClearState'),
}


def digest(data):
    return hashlib.sha256(data).hexdigest()


def extract(text, name):
    # These four reviewed definitions have a column-zero closing brace. Reject
    # layout/definition ambiguity rather than claiming to parse arbitrary C.
    matches = re.findall(r'(?ms)^void ' + re.escape(name) +
                         r'\s*\([^)]*\)\s*\n\{.*?^\}', text)
    if len(matches) != 1:
        raise ValueError('Expected one reviewed definition: ' + name)
    return matches[0]


PREFIX = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Deliberately modeled host layouts: not the DOS engine ABI. */
enum { MAX_EFRAGS=3, NL_UNREFERENCED=2, mod_brush=0, mod_sprite=1, mod_alias=2 };
typedef struct efrag_s { struct efrag_s *entnext; int marker; } efrag_t;
typedef struct { int marker; efrag_t *free_efrags; } client_state_t;
typedef struct { int active,marker; } server_t;
typedef struct { int signon; struct { int marker; } message; } client_static_t;
typedef struct { int needload,type; struct { void *data; } cache; } model_t;
typedef struct surfcache_s {
    struct surfcache_s *next;
    struct surfcache_s **owner;
    int size;
} surfcache_t;

client_state_t cl;
server_t sv;
client_static_t cls;
efrag_t cl_efrags[MAX_EFRAGS];
int cl_entities[3],cl_dlights[3],cl_lightstyle[3],cl_temp_entities[3],cl_beams[3];
model_t mod_known[3];
int mod_numknown,host_hunklevel;
surfcache_t a,b,*sc_base,*sc_rover;
int sc_size;
struct { surfcache_t *owners[2]; int alive; } map_storage;
static int alias_payload,sprite_payload,brush_payload;
static char events[32];
static unsigned event_count;

static void event(char c) { assert(event_count+1<sizeof(events)); events[event_count++]=c; events[event_count]=0; }
static void PF_ClearCheckClientLeafCache(void) { event('P'); }
static void Con_DPrintf(const char *unused,...) { (void)unused; event('D'); }
static void SZ_Clear(void *p) { memset(p,0,sizeof(cls.message)); }
static void Hunk_FreeToLowMark(int mark) {
    event('H');
    assert(mark==host_hunklevel && map_storage.alive);
    /* Owners point into modeled reclaimable map storage. Check before wiping it. */
    assert(!map_storage.owners[0] && !map_storage.owners[1]);
    assert(mod_known[0].needload==NL_UNREFERENCED);
    assert(mod_known[1].needload==NL_UNREFERENCED);
    assert(mod_known[2].needload==NL_UNREFERENCED);
    assert(mod_known[0].cache.data==&alias_payload);
    assert(!mod_known[1].cache.data);
    memset(&map_storage,0,sizeof(map_storage));
}
'''

SUFFIX = r'''
static void reset(void) {
    unsigned i;
    memset(&cl,0x55,sizeof(cl)); memset(&sv,0x55,sizeof(sv)); memset(&cls,0x55,sizeof(cls));
    memset(cl_efrags,0x55,sizeof(cl_efrags));
    memset(cl_entities,0x55,sizeof(cl_entities)); memset(cl_dlights,0x55,sizeof(cl_dlights));
    memset(cl_lightstyle,0x55,sizeof(cl_lightstyle)); memset(cl_temp_entities,0x55,sizeof(cl_temp_entities));
    memset(cl_beams,0x55,sizeof(cl_beams));
    event_count=0; events[0]=0; host_hunklevel=42; mod_numknown=3;
    for(i=0;i<3;i++) mod_known[i].needload=1;
    mod_known[0].type=mod_alias; mod_known[0].cache.data=&alias_payload;
    mod_known[1].type=mod_sprite; mod_known[1].cache.data=&sprite_payload;
    mod_known[2].type=mod_brush; mod_known[2].cache.data=&brush_payload;
    memset(&a,0,sizeof(a)); memset(&b,0,sizeof(b));
    a.next=&b; a.owner=&map_storage.owners[0]; b.owner=&map_storage.owners[1];
    map_storage.owners[0]=&a; map_storage.owners[1]=&b; map_storage.alive=1;
    sc_base=&a; sc_rover=&b; sc_size=384;
}
static void models_cleared(void) {
    unsigned i;
    for(i=0;i<3;i++) assert(mod_known[i].needload==NL_UNREFERENCED);
    assert(mod_known[0].cache.data==&alias_payload);
    assert(mod_known[1].cache.data==NULL);
    assert(mod_known[2].cache.data==&brush_payload);
}
static void client_cleared(void) {
    unsigned i;
    assert(cl.marker==0 && cls.message.marker==0);
    for(i=0;i<3;i++) assert(!cl_entities[i] && !cl_dlights[i] && !cl_lightstyle[i] && !cl_temp_entities[i] && !cl_beams[i]);
    assert(cl.free_efrags==cl_efrags);
    for(i=0;i<MAX_EFRAGS;i++) assert(cl_efrags[i].entnext==(i+1<MAX_EFRAGS ? cl_efrags+i+1 : NULL));
}
int main(void) {
    reset(); Host_ClearMemory();
    assert(!strcmp(events,"PDFMH")); assert(!map_storage.alive);
    assert(!cls.signon && !cl.marker && !cl.free_efrags && !sv.active && !sv.marker); models_cleared();
    /* Repeated clearing must not follow an old surface-owner chain. */
    map_storage.alive=1; Host_ClearMemory(); assert(!strcmp(events,"PDFMHPDFMH"));
    reset(); host_hunklevel=0; Host_ClearMemory();
    assert(!strcmp(events,"PDFM")); assert(map_storage.alive); models_cleared();
    reset(); Actual_Mod_ClearAll(); models_cleared(); assert(map_storage.alive);
    reset(); mod_numknown=0; Actual_Mod_ClearAll();
    assert(mod_known[0].needload==1 && mod_known[1].cache.data==&sprite_payload);
    reset(); Actual_D_FlushCaches();
    assert(!map_storage.owners[0] && !map_storage.owners[1]);
    assert(sc_rover==sc_base && !sc_base->next && !sc_base->owner && sc_base->size==sc_size);
    reset(); sc_base=NULL; Actual_D_FlushCaches(); assert(sc_rover==&b && map_storage.owners[0]==&a);
    reset(); sv.active=0; CL_ClearState(); client_cleared();
    assert(!strcmp(events,"PDFMH") && !map_storage.alive); models_cleared();
    reset(); sv.active=1; CL_ClearState(); client_cleared();
    assert(!events[0] && map_storage.alive && sv.active);
    assert(mod_known[0].needload==1 && mod_known[1].cache.data==&sprite_payload);
    puts("PASS: 9 existing C map/model/surface/client lifecycle cases");
    return 0;
}
'''


def harness(functions):
    return (PREFIX + '\n#define D_FLUSH_CACHES_C_ENTRY Actual_D_FlushCaches\n' +
            functions['surfaces'] + '\n#undef D_FLUSH_CACHES_C_ENTRY\n' +
            '#define Mod_ClearAll Actual_Mod_ClearAll\n' + functions['models'] +
            '\n#undef Mod_ClearAll\n' +
            "static void D_FlushCaches(void) { event('F'); Actual_D_FlushCaches(); }\n" +
            "static void Mod_ClearAll(void) { event('M'); Actual_Mod_ClearAll(); }\n" +
            functions['host'] + '\n' + functions['client'] + '\n' + SUFFIX)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('assembler', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    selector_spec = importlib.util.spec_from_file_location(
        'native_host_test_compiler', ROOT / 'tools/native_host_test_compiler.py')
    selector = importlib.util.module_from_spec(selector_spec)
    selector_spec.loader.exec_module(selector)
    compiler_command, compiler = selector.select_host_compiler(
        module, args.host_compiler)
    (ROOT / 'out').mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-resource-lifecycle-', dir=ROOT / 'out'))
    functions, hashes = {}, {}
    for key, (path, function) in FUNCTIONS.items():
        data = (ROOT / path).read_bytes()
        functions[key] = extract(data.decode('utf-8').replace('\r\n', '\n'), function)
        hashes[path] = digest(data)

    def run(name, selected, expected, failed_invariant=None):
        source = work / (name + '.c')
        source.write_text(harness(selected), encoding='utf-8')
        executable = work / (name + '.exe')
        compile_command = [*compiler_command, '-std=c99', '-O2', '-UNDEBUG',
                           '-Wall', '-Wextra', '-Werror', str(source), '-o',
                           str(executable)]
        subprocess.run(compile_command, check=True)
        result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=15)
        (work / (name + '.stdout.txt')).write_text(result.stdout, encoding='utf-8')
        (work / (name + '.stderr.txt')).write_text(result.stderr, encoding='utf-8')
        if (result.returncode == 0) != expected:
            raise RuntimeError(name + ': unexpected result: ' + result.stderr)
        if not expected and (not failed_invariant or failed_invariant not in result.stderr):
            raise RuntimeError(name + ': failed for a different reason: ' + result.stderr)
        return {'exitCode': result.returncode, 'expectedPass': expected,
                'failedInvariant': failed_invariant, 'stderrSha256': digest(result.stderr.encode('utf-8')),
                'harnessSha256': digest(source.read_bytes()),
                'executableSha256': digest(executable.read_bytes()),
                'compileCommand': compile_command}

    results = {'current': run('current', functions, True)}
    # Independent fault controls show the observations detect the ownership/order
    # defects they are intended to guard. Only generated fixtures are mutated.
    mutated = dict(functions)
    host = mutated['host']
    release = '\tif (host_hunklevel)\n\t\tHunk_FreeToLowMark (host_hunklevel);'
    if host.count(release) != 1:
        raise ValueError('Host release layout changed; review mutation control')
    mutated['host'] = host.replace(release, '').replace('\tD_FlushCaches ();', release + '\n\tD_FlushCaches ();')
    results['rewind-before-owners'] = run('rewind-before-owners', mutated, False,
                                        '!map_storage.owners[0] && !map_storage.owners[1]')
    mutated = dict(functions)
    mutated['models'] = mutated['models'].replace('if (mod->type == mod_sprite)', 'if (1)')
    if mutated['models'] == functions['models']:
        raise ValueError('Model clear condition changed; review mutation control')
    results['clear-alias-cache'] = run('clear-alias-cache', mutated, False,
                                     'mod_known[0].cache.data==&alias_payload')
    mutated = dict(functions)
    mutated['client'] = mutated['client'].replace('if (!sv.active)', 'if (1)')
    if mutated['client'] == functions['client']:
        raise ValueError('Local-server condition changed; review mutation control')
    results['clear-local-server'] = run('clear-local-server', mutated, False,
                                      '!events[0] && map_storage.alive && sv.active')
    report = {'pass': True, 'scope': '9 source-extracted existing C cases and 3 rejected generated mutants; modeled host layouts only',
              'productionHooksImplemented': False, 'dosAssemblyValidated': False, 'gpuValidated': False,
              'sourceSha256': hashes, 'testRunnerSha256': digest(Path(__file__).read_bytes()),
              'hostCompiler': str(compiler),
              'hostCompilerCommand': compiler_command,
              'hostCompilerSha256': digest(compiler.read_bytes()), 'cases': results}
    target = work / 'report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native resource lifecycle characterization PASS: ' + str(target))


if __name__ == '__main__':
    main()
