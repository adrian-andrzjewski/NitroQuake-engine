"""Compile the shared native frame against owned and optional Glide contracts.

This checks call-site coverage and unchanged development-provider code generation;
it does not link an owned provider or establish runtime/rendering acceptance.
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
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--glide-root', type=Path)
    parser.add_argument('--tool-root', type=Path)
    args = parser.parse_args()
    spec = importlib.util.spec_from_file_location('isa_source', ROOT / 'tools/isa-audit-source.py')
    isa = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(isa)
    env, compiler = isa.toolchain_env(str(args.tool_root) if args.tool_root else None)
    out = Path(tempfile.mkdtemp(prefix='native-backend-boundary-', dir=ROOT / 'out'))
    flags = ['-std=gnu89', '-O3', '-march=i486', '-mtune=i486', '-mfpmath=387',
             '-mno-mmx', '-mno-sse', '-mno-sse2', '-fno-fast-math',
             '-fno-strict-aliasing', '-fcommon', '-DNQ_NATIVE_3DFX_ENGINE',
             '-DASM486_LIGHTMAP_BUILD',
             '-D__DOS__', '-D__DOS32__', '-I' + str(ROOT / 'src'),
             '-Werror=implicit-function-declaration', '-Werror=incompatible-pointer-types',
             '-Werror=int-conversion', '-Werror=discarded-qualifiers']
    sources = [ROOT / 'src/renderer/r_native_frame.c',
               ROOT / 'src/renderer/r_native_texture_cache.c']
    objects = []
    symbols = []
    nm = Path(compiler).with_name('i586-pc-msdosdjgpp-nm.exe')
    for source in sources:
        obj = out / (source.stem + '.obj')
        subprocess.run([compiler, *flags, '-DNQ_DOS_SST1', '-c', str(source), '-o', str(obj)],
                       env=env, check=True)
        objects.append(obj)
        undefined = subprocess.check_output([str(nm), '-u', str(obj)], env=env).decode()
        symbols += [line.split()[-1] for line in undefined.splitlines() if line.strip()]
    if any(re.match(r'_(?:gr[A-Z]|gu[A-Z]|sst1)', symbol) for symbol in symbols):
        raise ValueError('Owned frame retained an external Glide dependency')
    required = {'_RNB_DrawTriangle', '_RNB_TextureUpload', '_RNB_LfbLock', '_RNB_Swap'}
    if not required.issubset(symbols):
        raise ValueError('Owned frame did not compile the complete shared submission path')
    report = {'pass': True, 'scope': 'compile boundary; no linked provider or runtime acceptance',
              'ownedFrameObjectSha256': hash(tuple(sha(obj) for obj in objects)),
              'ownedProviderReferences': sorted(s for s in symbols if s.startswith('_RNB_')),
              'externalGlideReferences': [], 'glideAssemblyParity': None,
              'compilerSha256': sha(Path(compiler)), 'flags': flags,
              'inputSha256': {str(p.relative_to(ROOT)): sha(p) for p in
                  [*sources, ROOT / 'tools/test-native-backend-boundary.py',
                   *(ROOT / 'src/renderer').glob('r_native_*.h')]}}
    if args.glide_root:
        glide = args.glide_root.resolve()
        includes = [glide / p for p in ('glide2x/sst1/glide/src', 'swlibs/fxmisc',
                                       'glide2x/sst1/init', 'swlibs/newpci/pcilib')]
        sdk_flags = [*flags, '-DNQ_DOS_GLIDE', '-DGLIDE_HARDWARE', '-DGLIDE_LIB=1', '-DSST1',
                     *('-I' + str(p) for p in includes)]
        text = production_source(ROOT)
        selector = '#include "renderer/r_native_backend.h"'
        if text.count(selector) != 1:
            raise ValueError('Native frame has no unique provider selection boundary')
        selected = out / 'selected-includes' / 'native-frame.c'
        baseline = out / 'direct-includes' / 'native-frame.c'
        selected.parent.mkdir()
        baseline.parent.mkdir()
        selected.write_text(text, encoding='utf-8')
        baseline.write_text(text.replace(selector, '#include <glide.h>\n#include <sst1init.h>'),
                            encoding='utf-8')
        assemblies = [out / 'selected-glide.s', out / 'direct-glide.s']
        for src, assembly in zip((selected, baseline), assemblies):
            subprocess.run([compiler, *sdk_flags, '-S', str(src), '-o', str(assembly)],
                           env=env, check=True)
        # GCC annotates inline assembly with the input path and source line.
        # Exclude only those comments; retain every instruction/directive/data byte.
        def emitted(path):
            return '\n'.join(line for line in path.read_text().splitlines()
                             if not re.fullmatch(r'# \d+ "[^"]*" \d+', line))
        if emitted(assemblies[0]) != emitted(assemblies[1]):
            raise ValueError('Provider selection changed development Glide frame assembly')
        report['glideAssemblyParity'] = True
        report['glideAssemblySha256'] = [sha(p) for p in assemblies]
        report['glideAssemblyWithoutSourceCommentsSha256'] = hashlib.sha256(
            emitted(assemblies[0]).encode()).hexdigest()
    receipt = out / 'boundary-report.json'
    receipt.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native backend compile boundary PASS: ' + str(receipt))


if __name__ == '__main__':
    main()
