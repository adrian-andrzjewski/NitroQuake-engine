"""Exercise the native view-dispatch readiness preflight on the host.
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
FRAME_SOURCE = ROOT / 'src/renderer/r_native_frame.c'
MAIN_SOURCE = ROOT / 'src/renderer/r_main.c'
MISC_SOURCE = ROOT / 'src/renderer/r_misc.c'
LIFE_SOURCE = ROOT / 'src/renderer/r_native_lifecycle.c'
VIEW_SOURCE = ROOT / 'src/client/view.c'
SCREEN_SOURCE = ROOT / 'src/client/screen.c'
FIXTURE = ROOT / 'tools/tests/native/view-readiness.c'
FUNCTION_MARKER = '/* PRODUCTION_FUNCTIONS_INSERTED_HERE */'
GATE_MARKER = '/* PRODUCTION_DISPATCH_GATE_INSERTED_HERE */'
PASS_LINE = re.compile(r'NATIVE_VIEW_READINESS_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def extract_function(source, name, return_type, is_static=False):
    prefix = r'^static\s+' if is_static else r'^(?:static\s+)?'
    pattern = re.compile(
        r'(?ms)' + prefix + re.escape(return_type) + r'\s+'
        + re.escape(name) + r'\s*\([^;]*?\)\s*\n\{.*?^\}')
    matches = pattern.findall(source)
    if len(matches) != 1:
        raise ValueError('expected one production definition for ' + name)
    return matches[0]


def main_dispatch_source(source):
    pattern = re.compile(
        r'(?ms)^void\s+R_RenderViewDispatch\s*\('
        r'\s*void\s+\(\*render_view\)\s*\(void\)\s*\)\s*\n\{.*?^\}')
    matches = pattern.findall(source)
    if len(matches) != 1:
        raise ValueError('expected one R_RenderViewDispatch definition')
    return matches[0]


def production_sources():
    frame_text = production_source(ROOT)
    main_text = MAIN_SOURCE.read_text(encoding='utf-8')
    misc_text = MISC_SOURCE.read_text(encoding='utf-8')
    life_text = LIFE_SOURCE.read_text(encoding='utf-8')
    functions = {
        'frame_span': extract_function(frame_text, 'frame_span', 'int'),
        'frame_model_tables_valid': extract_function(
            frame_text, 'frame_model_tables_valid', 'int', True),
        'R_NativeFrameCanDispatchView': extract_function(
            frame_text, 'R_NativeFrameCanDispatchView', 'int'),
        'R_TimeRefresh_f': extract_function(misc_text, 'R_TimeRefresh_f',
                                            'void'),
        'R_NativeLifeDispatchFrame': extract_function(
            life_text, 'R_NativeLifeDispatchFrame',
            'r_native_life_result_t'),
    }
    lifecycle = functions['R_NativeLifeDispatchFrame']
    gpu_mark = lifecycle.find('life->flags |= LIFE_GPU_ACTIVE;')
    callback = lifecycle.find('life->ops.render_frame(life->context)')
    quarantine = lifecycle.find('return R_NATIVE_LIFE_QUARANTINED;', callback)
    if not (0 <= gpu_mark < callback < quarantine):
        raise ValueError('lifecycle must mark possible GPU work before callback and quarantine failures')
    if 'fail(life, R_NATIVE_LIFE_BACKEND, 1);' not in lifecycle[callback:quarantine]:
        raise ValueError('failed render callback must enter lifecycle quarantine')
    dispatch = main_dispatch_source(main_text)
    gate = re.search(
        r'(?m)^\s*if\s*\(!R_NativeFrameCanDispatchView\s*\(\)\)\s*return\s*;',
        dispatch)
    dispatch_call = dispatch.find('R_NativeEngineDispatchFrame ()')
    if gate is None or dispatch_call < 0 or gate.start() >= dispatch_call:
        raise ValueError('native readiness gate must precede lifecycle dispatch')
    if dispatch.find('R_NativeEngineDispatchFrame ()', gate.end()) < 0:
        raise ValueError('native lifecycle dispatch is missing after readiness gate')

    time_guard = re.search(
        r'(?s)if\s*\(!R_NativeFrameCanDispatchView\s*\(\)\)\s*\{'
        r'(?P<body>.*?)\}', functions['R_TimeRefresh_f'])
    first_render = functions['R_TimeRefresh_f'].find('R_RenderView ()')
    if (time_guard is None or 'return;' not in time_guard.group('body') or
            time_guard.start() >= first_render):
        raise ValueError('timerefresh readiness guard must return before its render loop')

    view_text = VIEW_SOURCE.read_text(encoding='utf-8')
    view = extract_function(view_text, 'V_RenderView', 'void')
    if not (view.find('if (con_forcedup)') >= 0 and
            view.find('if (con_forcedup)') < view.find('R_RenderView ()')):
        raise ValueError('normal V_RenderView path must retain its console readiness gate')
    screen_text = SCREEN_SOURCE.read_text(encoding='utf-8')
    if 'con_forcedup = !cl.worldmodel || cls.signon != SIGNONS;' not in screen_text:
        raise ValueError('screen console gate no longer reflects world/sign-on readiness')

    render = extract_function(frame_text, 'frame_render', 'int', True)
    if ('static cvar_t r_native_test_fail_scene = '
            '{"r_native_test_fail_scene", "0"};') not in frame_text:
        raise ValueError('native scene failure probe cvar is missing')
    if not re.search(
            r'(?s)if\s*\(!r_native_test_fail_scene_registered\)\s*\{\s*'
            r'Cvar_RegisterVariable\(&r_native_test_fail_scene\);\s*'
            r'r_native_test_fail_scene_registered\s*=\s*1;',
            extract_function(frame_text, 'R_NativeFrameStart',
                             'r_native_life_result_t')):
        raise ValueError('native scene failure probe cvar must be registered once')
    failure_probe = re.search(
        r'(?ms)^\s*if\s*\(scene >= 0 && sink\.triangles &&\s*'
        r'r_native_test_fail_scene\.value\)\s*\{(?P<body>.*?)^\s*\}',
        render)
    if failure_probe is None:
        raise ValueError('native scene failure probe must follow a successful scene')
    failure_body = failure_probe.group('body')
    failure_actions = (
        'Cvar_SetValue("r_native_test_fail_scene", 0);',
        'NQFAIL_SCENE world=%s triangles=%lu\\n',
        'scene = -1;',
    )
    failure_positions = [failure_body.find(action)
                         for action in failure_actions]
    if (min(failure_positions) < 0 or
            failure_positions != sorted(failure_positions)):
        raise ValueError('native scene failure probe must reset, report, then fail once')
    validation = render.find('frame_model_tables_valid(world)')
    setup = render.find('R_SetupFrame();')
    view_leaf_check = render.find('r_viewleaf && frame_member_index')
    if not (0 <= validation < setup < view_leaf_check):
        raise ValueError('valid world must be checked before SetupFrame recalculates the view leaf')
    readiness_code = re.sub(r'/\*.*?\*/', '',
                            functions['R_NativeFrameCanDispatchView'],
                            flags=re.S)
    if 'r_viewleaf' in readiness_code:
        raise ValueError('dispatch readiness must allow SetupFrame to establish the first view leaf')

    return functions, dispatch[gate.start():gate.end()], {
        'frame': frame_text,
        'main': main_text,
        'misc': misc_text,
        'life': life_text,
        'view': view_text,
        'screen': screen_text,
    }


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

    functions, gate, sources = production_sources()
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(FUNCTION_MARKER) != 1:
        raise ValueError('expected one production-function insertion marker')
    if fixture_text.count(GATE_MARKER) != 1:
        raise ValueError('expected one dispatch-gate insertion marker')
    generated = fixture_text.replace(
        FUNCTION_MARKER, '\n\n'.join(functions[name] for name in
                                     ('frame_span', 'frame_model_tables_valid',
                                      'R_NativeFrameCanDispatchView',
                                      'R_TimeRefresh_f')))
    generated = generated.replace(GATE_MARKER, gate)

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-view-readiness-', dir=out))
    generated_source = work / 'view-readiness.c'
    executable = work / 'view-readiness-test.exe'
    generated_source.write_text(generated, encoding='utf-8')
    command = [*compiler_command, '-std=gnu89', '-O2', '-Wall', '-Wextra',
               '-Werror', str(generated_source), '-o', str(executable)]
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
    if checks < 22:
        raise ValueError('fixture check count regressed: %d' % checks)

    source_hashes = {
        'r_native_frame.c': sha(FRAME_SOURCE.read_bytes()),
        'r_main.c': sha(MAIN_SOURCE.read_bytes()),
        'r_misc.c': sha(MISC_SOURCE.read_bytes()),
        'r_native_lifecycle.c': sha(LIFE_SOURCE.read_bytes()),
        'view.c': sha(VIEW_SOURCE.read_bytes()),
        'screen.c': sha(SCREEN_SOURCE.read_bytes()),
    }
    report = {
        'passed': True,
        'scope': ('actual world-table validator, native dispatch-readiness '
                  'helper, and R_TimeRefresh_f compiled as host C, with the '
                  'exact pre-dispatch guard extracted from R_RenderViewDispatch; '
                  'tests verify no lifecycle dispatch/BeginFrame/GPU mark for '
                  'pre-signon or invalid worlds, valid first-view acceptance, '
                  'and unchanged inactive software selection; lifecycle source '
        'is checked for pre-callback GPU marking and failure quarantine; '
        'the one-shot native scene failure probe registration and reset '
        'are source-checked'),
        'limits': ('R_NativeEngineDispatchFrame and R_RenderView are stubbed. '
                   'R_NativeLifeDispatchFrame ordering/quarantine is source-checked '
                   'but not executed; R_SetupFrame, frame_render, Glide, and video '
                   'presentation are not executed. The fixture does not prove '
                   'runtime view-leaf calculation, rendered pixels, DOS execution, '
                   'or physical hardware behavior.'),
        'checks': checks,
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': source_hashes,
        'productionFunctionsSha256': {
            name: sha(functions[name].encode('utf-8')) for name in functions},
        'productionDispatchGateSha256': sha(gate.encode('utf-8')),
        'command': command,
    }
    target = work / 'view-readiness-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native view-readiness fixture PASS: checks=%d report=%s' %
          (checks, target))


if __name__ == '__main__':
    main()
