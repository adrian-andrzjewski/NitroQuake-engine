"""Exercise the production BSP lightmap-span range check."""
import argparse
import importlib.util
import json
from pathlib import Path
import re
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/assets/model.c'
MODEL_HEADER = ROOT / 'src/bspfile.h'
HELPER = re.compile(
    r'(?ms)^static int Mod_LightmapSpanFits\s*\([^)]*\)\s*\n\{.*?^\}')


def load_module(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()

    source = SOURCE.read_text(encoding='utf-8')
    matches = HELPER.findall(source)
    if len(matches) != 1:
        raise SystemExit('expected one production Mod_LightmapSpanFits helper')
    model_header = MODEL_HEADER.read_text(encoding='utf-8')
    max_lightmaps = re.search(r'^#define\s+MAXLIGHTMAPS\s+(\d+)\s*$',
                              model_header, re.M)
    if not max_lightmaps:
        raise SystemExit('could not read MAXLIGHTMAPS from bspfile.h')

    assembler = load_module('djgpp_assembler_tool',
                            ROOT / 'tools/djgpp-assembler-tool.py')
    selector = load_module('native_host_test_compiler',
                           ROOT / 'tools/native_host_test_compiler.py')
    compiler_command, compiler = selector.select_host_compiler(
        assembler, args.host_compiler)

    checks = r'''
static int checks;
static void check(const char *name, int actual, int expected)
{
    if (actual != expected) {
        fprintf(stderr, "FAIL %s actual=%d expected=%d\n", name, actual, expected);
        exit(1);
    }
    ++checks;
}
int main(void)
{
    check("one-style-exact-end", Mod_LightmapSpanFits(0, 100, 10, 10, 1), 1);
    check("four-style-exact-end", Mod_LightmapSpanFits(600, 1000, 10, 10, 4), 1);
    check("one-byte-truncated", Mod_LightmapSpanFits(1, 100, 10, 10, 1), 0);
    check("four-style-truncated", Mod_LightmapSpanFits(601, 1000, 10, 10, 4), 0);
    check("negative-offset", Mod_LightmapSpanFits(-2, 100, 1, 1, 1), 0);
    check("offset-at-end", Mod_LightmapSpanFits(100, 100, 1, 1, 1), 0);
    check("empty-lump", Mod_LightmapSpanFits(0, 0, 1, 1, 1), 0);
    check("zero-width", Mod_LightmapSpanFits(0, 100, 0, 1, 1), 0);
    check("negative-height", Mod_LightmapSpanFits(0, 100, 1, -1, 1), 0);
    check("negative-style-count", Mod_LightmapSpanFits(0, 100, 1, 1, -1), 0);
    check("too-many-style-planes",
          Mod_LightmapSpanFits(0, 100, 1, 1, MAXLIGHTMAPS + 1), 0);
    check("multiplication-overflow",
          Mod_LightmapSpanFits(0, 0x7fffffff, 0x7fffffff, 2, 1), 0);
    check("zero-style-pointer-in-range",
          Mod_LightmapSpanFits(99, 100, 1, 1, 0), 1);
    printf("PASS bsp-lightmap-span checks=%d\n", checks);
    return 0;
}
'''
    generated = ('#include <stdio.h>\n#include <stdlib.h>\n'
                 '#define MAXLIGHTMAPS ' + max_lightmaps.group(1) + '\n' +
                 matches[0] + '\n' + checks)

    output = ROOT / 'out'
    output.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='bsp-lightmap-span-', dir=output) as temp:
        work = Path(temp)
        c_source = work / 'bsp-lightmap-span.c'
        executable = work / 'bsp-lightmap-span.exe'
        c_source.write_text(generated, encoding='utf-8')
        command = [*compiler_command, '-std=c99', '-O2', '-Wall', '-Wextra',
                   '-Werror', str(c_source), '-o', str(executable)]
        subprocess.run(command, check=True, capture_output=True, text=True)
        result = subprocess.run([str(executable)], check=True, timeout=30,
                                 capture_output=True, text=True)
        print(json.dumps({
            'pass': True,
            'checks': 13,
            'result': result.stdout.strip(),
            'source': str(SOURCE),
            'productionHelper': 'Mod_LightmapSpanFits',
            'compiler': str(compiler),
            'compileCommand': command,
        }, indent=2))


if __name__ == '__main__':
    main()
