"""Compile the production Glide map-release callbacks on the host.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from native_production_source import production_source

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
OVERLAY_SOURCE = ROOT / 'src/renderer/r_native_overlay.c'
FIXTURE = ROOT / 'tools/tests/native/map-release.c'
MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
FUNCTIONS = (
    'frame_overlay_cache_clear',
    'frame_texture_cache_clear_cpu',
    'frame_world_grade_invalidate',
    'frame_release_borrows',
    'frame_release_map_references',
)
PASS_LINE = re.compile(r'NATIVE_MAP_RELEASE_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def production_functions():
    # NB-16: cache-clear moved to the overlay TU (now exported); the
    # aggregate source covers every frame-frontend TU.
    texts = [production_source(ROOT)]
    text = texts[0]
    functions = {}
    for name in FUNCTIONS:
        pattern = re.compile(
            r'(?ms)^(?:static\s+)?void\s+' + re.escape(name)
            + r'\s*\([^)]*\)\s*\n\{.*?^\}')
        matches = []
        for body in texts:
            matches += pattern.findall(body)
        if len(matches) != 1:
            raise ValueError('Expected one production definition for ' + name)
        functions[name] = matches[0]
    binding = re.search(
        r'(?ms)^static\s+const\s+r_native_life_ops_t\s+frame_life_ops\s*='
        r'\s*\{([^}]+)\}', text)
    if binding is None:
        raise ValueError('Expected one frame_life_ops initializer')
    callbacks = [item.strip() for item in binding.group(1).split(',')
                 if item.strip()]
    expected = [
        'frame_render', 'frame_stop_submissions', 'frame_drain',
        'frame_release_borrows', 'frame_release_map_references',
        'frame_reset_arena', 'frame_stop_device', 'frame_release_transport',
    ]
    if callbacks != expected:
        raise ValueError('Unexpected lifecycle callback binding: ' +
                         repr(callbacks))
    return text, functions


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()

    tool_spec = importlib.util.spec_from_file_location(
        'host_tools', ROOT / 'tools/djgpp-assembler-tool.py')
    host_tools = importlib.util.module_from_spec(tool_spec)
    tool_spec.loader.exec_module(host_tools)
    if args.host_compiler:
        compiler_command = host_tools.host_compiler_command(host_tools.host_compiler(args.host_compiler))
    else:
        try:
            compiler_command = host_tools.host_compiler_command(host_tools.host_compiler())
        except ValueError:
            zig = shutil.which('zig')
            if not zig:
                raise
            compiler_command = [zig, 'cc']

    _, functions = production_functions()
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(MARKER) != 1:
        raise ValueError('Expected one production-function insertion marker')
    generated = fixture_text.replace(
        MARKER, '\n\n'.join(functions[name] for name in FUNCTIONS))

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-map-release-', dir=out))
    generated_source = work / 'map-release.c'
    executable = work / 'map-release-test.exe'
    generated_source.write_text(generated, encoding='utf-8')
    # Zig's optimized cc mode defines NDEBUG by default. Keep assert-backed
    # fixture checks active even when the available host compiler does that.
    command = [*compiler_command, '-std=gnu89', '-O2', '-UNDEBUG', '-Wall',
               '-Wextra', '-Werror', str(generated_source), '-o', str(executable)]
    compiled = subprocess.run(command, capture_output=True, text=True,
                              timeout=90)
    (work / 'compile.txt').write_text(compiled.stdout + compiled.stderr,
                                      encoding='utf-8')
    if compiled.returncode:
        raise RuntimeError('host compile failed:\n' + compiled.stdout +
                           compiled.stderr)
    ran = subprocess.run([str(executable)], capture_output=True, text=True,
                         timeout=30)
    if ran.returncode:
        raise RuntimeError('host fixture failed:\n' + ran.stdout + ran.stderr)
    match = PASS_LINE.fullmatch(ran.stdout.strip())
    if match is None:
        raise ValueError('unexpected fixture output: ' + repr(ran.stdout))
    checks = int(match.group(1))
    if checks < 25:
        raise ValueError('fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('actual map-release production definitions extracted from '
                  'r_native_frame.c and compiled as C89 host code; checks that '
                  'CPU pointer tables are detached without Glide device I/O'),
        'checks': checks,
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'overlaySourceSha256': sha(OVERLAY_SOURCE.read_bytes()),
        'productionFunctionsSha256': {
            name: sha(functions[name].encode('utf-8')) for name in FUNCTIONS},
        'frameLifeCallbacks': [
            'frame_render', 'frame_stop_submissions', 'frame_drain',
            'frame_release_borrows', 'frame_release_map_references',
            'frame_reset_arena', 'frame_stop_device', 'frame_release_transport',
        ],
        'command': command,
    }
    target = work / 'map-release-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native map-release fixture PASS: checks=%d report=%s' %
          (checks, target))


if __name__ == '__main__':
    main()
