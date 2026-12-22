"""Check actual frame opaque-base classification, including unlit/null paths.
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
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('host_tool', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    compiler = module.host_compiler(args.host_compiler)
    frame = ROOT / 'src/renderer/r_native_frame.c'
    statements = re.findall(r'(?ms)^    opaque_lightmap_base =.*?;', production_source(ROOT))
    if len(statements) != 1:
        raise ValueError('Expected exactly one actual frame opaque-base assignment')
    work = Path(tempfile.mkdtemp(prefix='native-opaque-depth-policy-', dir=ROOT / 'out'))
    source = work / 'policy.c'
    source.write_text(r'''
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
static int policy(int textured, int multipass, int lightmapped, int unlit,
                  int sky, int turbulent, int missing, const char *name)
{
    struct { const char *name; } value = {name}, *texture = missing ? NULL : &value;
    struct { int unlit_world; } owner = {unlit}, *sink = &owner;
    int opaque_lightmap_base;
''' + statements[0] + r'''
    return opaque_lightmap_base;
}
int main(void)
{
    unsigned failed = 0;
#define CHECK(name, value, expected) do { if ((value) != (expected)) { \
    fprintf(stderr, "OPAQUE_DEPTH_POLICY_FAIL %s\n", name); ++failed; } } while (0)
    CHECK("one-TMU opaque", policy(1,1,0,0,0,0,0,"solid"), 1);
    CHECK("two-TMU opaque", policy(1,0,1,0,0,0,0,"solid"), 1);
    CHECK("unlit opaque", policy(1,0,0,1,0,0,0,"solid"), 1);
    CHECK("lit cutout", policy(1,1,0,0,0,0,0,"{cutout"), 0);
    CHECK("unlit cutout", policy(1,0,0,1,0,0,0,"{cutout"), 0);
    CHECK("unlit sky", policy(1,0,0,1,1,0,0,"sky"), 0);
    CHECK("unlit liquid", policy(1,0,0,1,0,1,0,"*water"), 0);
    CHECK("null texture", policy(0,0,0,1,0,0,1,NULL), 0);
    CHECK("failed upload", policy(0,0,0,1,0,0,0,"solid"), 0);
    CHECK("vertex-light fallback", policy(1,0,0,0,0,0,0,"solid"), 0);
    if (!failed) puts("OPAQUE_DEPTH_POLICY_PASS 10 classifications including unlit, cutout and null guards");
    return failed != 0;
}
''', encoding='utf-8')
    executable = work / 'policy.exe'
    subprocess.run([*module.host_compiler_command(compiler), '-std=c99', '-O2', '-Wall', '-Wextra', '-Werror',
                    str(source), '-o', str(executable)], check=True)
    result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
    (work / 'stdout.txt').write_text(result.stdout, encoding='utf-8')
    (work / 'stderr.txt').write_text(result.stderr, encoding='utf-8')
    receipt = {'pass': result.returncode == 0, 'exitCode': result.returncode,
        'scope': 'Actual frame opaque-base assignment with modeled owners; not GPU state or full-game acceptance',
        'sourceFileSha256': sha(frame), 'statementSha256': hashlib.sha256(statements[0].encode()).hexdigest(),
        'testRunnerSha256': sha(__file__), 'hostCompilerSha256': sha(compiler),
        'generatedSourceSha256': sha(source), 'executableSha256': sha(executable)}
    path = work / 'report.json'
    path.write_text(json.dumps(receipt, indent=2) + '\n')
    if result.returncode:
        raise RuntimeError(result.stderr + '\nFailed receipt: ' + str(path))
    print(result.stdout.strip())
    print('Native opaque depth policy host PASS: ' + str(path))


if __name__ == '__main__':
    main()
