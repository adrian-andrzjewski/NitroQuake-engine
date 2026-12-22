"""Exercise production animated-material grouping and lightmap transfer selection."""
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
FRAME = ROOT / 'src/renderer/r_native_frame.c'
LAYOUT = ROOT / 'src/renderer/r_native_lightmap_layout.c'
LAYOUT_HEADER = ROOT / 'src/renderer/r_native_lightmap_layout.h'
MODEL_HEADER = ROOT / 'src/model.h'
FIXTURE = ROOT / 'tools/tests/native/lightmap-animation.c'
MARKER = '/* PRODUCTION_LIGHTMAP_ANIMATION_INSERTED_HERE */'
FUNCTIONS = (
    'frame_span',
    'frame_world_grade_texture_mip0',
    'frame_world_grade_texture_slot',
    'frame_world_grade_animation_root',
    'frame_world_grade_material_group',
    'frame_world_grade_animation_collect',
    'frame_world_grade_material_fit',
    'frame_world_grade_material_transfer',
)


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def extract_function(source, name):
    match = re.search(r'(?m)^(?:static\s+)?[A-Za-z_][A-Za-z0-9_ \t\*]*\b'
                      + re.escape(name) + r'\s*\(', source)
    if not match:
        raise ValueError('production function not found: ' + name)
    opening = source.find('{', match.end())
    if opening < 0:
        raise ValueError('production function body not found: ' + name)

    depth = 0
    state = 'code'
    escaped = False
    index = opening
    while index < len(source):
        char = source[index]
        following = source[index + 1] if index + 1 < len(source) else ''
        if state == 'code':
            if char == '/' and following == '*':
                state = 'block-comment'
                index += 2
                continue
            if char == '/' and following == '/':
                state = 'line-comment'
                index += 2
                continue
            if char == '"':
                state = 'string'
            elif char == "'":
                state = 'character'
            elif char == '{':
                depth += 1
            elif char == '}':
                depth -= 1
                if depth == 0:
                    return source[match.start():index + 1]
        elif state == 'block-comment':
            if char == '*' and following == '/':
                state = 'code'
                index += 2
                continue
        elif state == 'line-comment':
            if char == '\n':
                state = 'code'
        else:
            if escaped:
                escaped = False
            elif char == '\\':
                escaped = True
            elif state == 'string' and char == '"':
                state = 'code'
            elif state == 'character' and char == "'":
                state = 'code'
        index += 1
    raise ValueError('unterminated production function: ' + name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--output', type=Path)
    args = parser.parse_args()

    frame = production_source(ROOT)
    fixture = FIXTURE.read_text(encoding='utf-8')
    model_header = MODEL_HEADER.read_text(encoding='utf-8')
    layout_header = LAYOUT_HEADER.read_text(encoding='utf-8')
    if fixture.count(MARKER) != 1:
        raise ValueError('production animation insertion marker missing or duplicated')
    if not all(token in model_header for token in (
            'unsigned\twidth, height;', 'int\t\t\tanim_total;',
            'int\t\t\tanim_min, anim_max;', 'struct texture_s *anim_next;',
            'struct texture_s *alternate_anims;', 'unsigned\toffsets[MIPLEVELS];')):
        raise ValueError('fixture texture layout no longer matches model.h')
    if not all(token in frame for token in (
            'frame_world_grade_animation_collect(group->primary,',
            'frame_world_grade_animation_collect(group->alternate,',
            'texture->alternate_anims != root->alternate_anims')):
        raise ValueError('production material fit must collect both validated animation cycles')
    if ('#define R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT 128U' not in layout_header or
            '#define R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT (4U * 1024U * 1024U)' not in layout_header):
        raise ValueError('fixture bounds must remain matched to the production lightmap API')

    functions = '\n\n'.join(extract_function(frame, name) for name in FUNCTIONS)
    generated = fixture.replace(MARKER, functions)
    assembler = module('djgpp-assembler-tool')
    selector = module('native_host_test_compiler')
    compiler_command, compiler = selector.select_host_compiler(
        assembler, args.host_compiler)
    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    if args.output:
        work = args.output.resolve()
        if work.exists():
            raise ValueError('Choose a fresh lightmap animation output directory.')
        work.mkdir(parents=True)
    else:
        work = Path(tempfile.mkdtemp(prefix='native-lightmap-animation-', dir=out))
    source = work / 'lightmap-animation-test.c'
    executable = work / 'lightmap-animation-test.exe'
    source.write_text(generated, encoding='utf-8')
    command = [*compiler_command, '-std=c99', '-O2', '-UNDEBUG', '-Wall',
               '-Wextra', '-Werror', '-I', str(ROOT / 'src'), str(source),
               str(LAYOUT), '-o', str(executable)]
    build = subprocess.run(command, capture_output=True, text=True, timeout=60)
    (work / 'compile.txt').write_text(build.stdout + build.stderr,
                                      encoding='utf-8')
    if build.returncode:
        raise RuntimeError('lightmap animation fixture compile failed: ' + build.stderr)
    result = subprocess.run([str(executable)], capture_output=True, text=True,
                            timeout=30)
    (work / 'run.txt').write_text(result.stdout + result.stderr,
                                  encoding='utf-8')
    if result.returncode or 'NATIVE_LIGHTMAP_ANIMATION_PASS:' not in result.stdout:
        raise RuntimeError('lightmap animation fixture failed: ' + result.stderr)

    # Ensure the contract catches a regression that keys the cache by the
    # current frame instead of the primary/alternate animation group.
    before = ('group->key = (uintptr_t)root < (uintptr_t)alternate_root ?\n'
              '                root : alternate_root;')
    if generated.count(before) != 1:
        raise ValueError('missing or ambiguous primary/alternate cache-key contract')
    mutated_source = work / 'lightmap-animation-frame-key-fault.c'
    mutated_executable = work / 'lightmap-animation-frame-key-fault.exe'
    mutated_source.write_text(generated.replace(before, 'group->key = texture;'),
                              encoding='utf-8')
    mutated_command = [*compiler_command, '-std=c99', '-O2', '-UNDEBUG',
                       '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'src'),
                       str(mutated_source), str(LAYOUT), '-o', str(mutated_executable)]
    mutated_build = subprocess.run(mutated_command, capture_output=True,
                                   text=True, timeout=60)
    if mutated_build.returncode:
        raise RuntimeError('animation fault fixture compile failed: ' + mutated_build.stderr)
    mutated_run = subprocess.run([str(mutated_executable)], capture_output=True,
                                 text=True, timeout=30)
    (work / 'frame-key-fault.txt').write_text(
        mutated_run.stdout + mutated_run.stderr, encoding='utf-8')
    if (mutated_run.returncode == 0 or
            not any(assertion in mutated_run.stderr for assertion in (
                'group.key ==', 'r_native_frame_grade_material_count == 1U'))):
        raise ValueError('animation fixture did not detect per-frame cache-key mutation')

    report = {
        'pass': True,
        'scope': 'production animation grouping, cycle validation, mip-0 collection, material transfer cache, and exact union histogram; host only',
        'primaryFrames': 4,
        'alternateFrames': 4,
        'expectedUnionTransfer': 'PASS',
        'malformedCases': 6,
        'cacheEntriesForPair': 1,
        'faultInjection': 'per-frame cache key rejected by canonical-group assertion',
        'rendererSourceSha256': hashlib.sha256(FRAME.read_bytes()).hexdigest(),
        'layoutSourceSha256': hashlib.sha256(LAYOUT.read_bytes()).hexdigest(),
        'layoutHeaderSha256': hashlib.sha256(LAYOUT_HEADER.read_bytes()).hexdigest(),
        'modelHeaderSha256': hashlib.sha256(MODEL_HEADER.read_bytes()).hexdigest(),
        'fixtureSha256': hashlib.sha256(FIXTURE.read_bytes()).hexdigest(),
        'toolSha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'generatedSourceSha256': hashlib.sha256(source.read_bytes()).hexdigest(),
        'hostCompiler': str(compiler),
        'hostCompilerSha256': hashlib.sha256(compiler.read_bytes()).hexdigest(),
        'compileCommand': command,
        'faultCompileCommand': mutated_command,
        'hostExecution': 'PASS',
        'receipt': str(work / 'report.json'),
    }
    (work / 'report.json').write_text(json.dumps(report, indent=2) + '\n',
                                      encoding='utf-8')
    print('Native lightmap animation PASS: primary=4 alternate=4 exact_union=1 malformed=6 cache_entries=1')
    print('Receipt: ' + str(work / 'report.json'))


if __name__ == '__main__':
    main()
