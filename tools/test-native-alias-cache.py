"""Compile production alias-cache and indexed-palette helpers as host C.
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
ENTITY_SOURCE = ROOT / 'src/renderer/r_native_entity.c'
ENTITY_HEADER = ROOT / 'src/renderer/r_native_entity.h'
FIXTURE = ROOT / 'tools/tests/native/alias-cache.c'
TYPE_MARKER = '/* PRODUCTION_ALIAS_SKIN_TYPE_INSERTED_HERE */'
FUNCTION_MARKER = '/* PRODUCTION_FUNCTION_INSERTED_HERE */'
RESERVATION_MARKER = '/* PRODUCTION_ALIAS_RESERVATION_INSERTED_HERE */'
PASS_LINE = re.compile(r'ALIAS_CACHE_PASS CHECKS=(\d+)')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def braced_block(text, brace):
    """Return the C block beginning at brace, respecting comments/strings."""
    if text[brace] != '{':
        raise ValueError('expected opening brace')
    depth = 0
    state = 'code'
    escaped = False
    index = brace
    while index < len(text):
        char = text[index]
        following = text[index + 1] if index + 1 < len(text) else ''
        if state == 'line-comment':
            if char == '\n':
                state = 'code'
        elif state == 'block-comment':
            if char == '*' and following == '/':
                state = 'code'
                index += 1
        elif state in ('string', 'character'):
            if escaped:
                escaped = False
            elif char == '\\':
                escaped = True
            elif (state == 'string' and char == '"') or (
                    state == 'character' and char == "'"):
                state = 'code'
        else:
            if char == '/' and following == '/':
                state = 'line-comment'
                index += 1
            elif char == '/' and following == '*':
                state = 'block-comment'
                index += 1
            elif char == '"':
                state = 'string'
            elif char == "'":
                state = 'character'
            elif char == '{':
                depth += 1
            elif char == '}':
                depth -= 1
                if depth == 0:
                    return text[brace:index + 1], index + 1
        index += 1
    raise ValueError('unterminated C block')


def extract_alias_type(text):
    signature = re.compile(r'(?m)^typedef\s+struct\s*\{')
    matches = []
    for match in signature.finditer(text):
        brace = text.find('{', match.start(), match.end())
        _, end = braced_block(text, brace)
        if re.match(r'\s*r_native_alias_skin_t\s*;', text[end:]):
            matches.append((match.start(), end + re.match(
                r'\s*r_native_alias_skin_t\s*;', text[end:]).end()))
    if len(matches) != 1:
        raise ValueError('expected one production alias-skin type')
    start, end = matches[0]
    return text[start:end]


def extract_function(texts):
    # NB-16: alias helpers moved to the entity TU (now exported); the
    # palette/pressure/lightmap-tail helpers stay in the frame TU.
    signature = re.compile(
        r'(?m)^(?:static\s+)?(?:GrMipMapId_t|uint32_t|unsigned|int|void)\s+'
        r'(?:frame_alias_fullbright_cache_find|frame_alias_fullbright_rgb|'
        r'frame_alias_build_palette_map|frame_alias_can_use_paletted_mask|'
        r'frame_world_indexed_palette_select|frame_world_indexed_palette_prepare|'
        r'frame_alias_color_hash|frame_alias_recycle_slot|frame_alias_tail_claim|'
        r'frame_alias_pair_member|frame_alias_viewmodel_pair|'
        r'frame_texture_pressure_report|frame_lightmap_tail_block|'
        r'frame_world_tail_recycle|frame_world_texture_evict|frame_world_texture_retry|'
        r'frame_texture_pressure_evict_world|frame_world_crop_evict|frame_crop_victim)'
        r'\s*\([^;]*?\)\s*\{')
    matches = []
    for text in texts:
        matches.extend((text, m) for m in signature.finditer(text))
    if len(matches) != 19:
        raise ValueError('expected the production alias, palette, pressure and texture eviction helpers')
    tail = []
    for text in texts:
        tail.extend((text, m) for m in re.finditer(
            r'(?m)^(?:static\s+)?r_native_alias_skin_t '
            r'\*frame_alias_tail_(?:find|evict)\([^;]*?\)\s*\{', text))
    if len(tail) != 2:
        raise ValueError('expected the production alias tail selector and eviction')
    matches.extend(tail)
    functions = []
    for text, match in matches:
        brace = text.find('{', match.start(), match.end())
        _, end = braced_block(text, brace)
        functions.append(text[match.start():end])
    return '\n\n'.join(functions)


def extract_reservation(text, frame_text):
    upload = text.index('int frame_alias_skin_texture(')
    start = text.index('    for (;;) {', upload)
    brace = text.index('{', start)
    _, end = braced_block(text, brace)
    if 'if (recycled || suballocated)\n        grTexDownloadMipMap' not in text[end:]:
        raise ValueError('expected recycled alias spans to use a raw texture download')
    frame = frame_text.index('static int frame_render(void *context)')
    if not (frame < frame_text.index('r_native_frame_alias_retry_failed = 0;', frame) <
            frame_text.index('frame_render_scene_with_fp(&sink)', frame)):
        raise ValueError('alias retry must reopen before each rendered scene')
    return text[start:end]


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

    source_text = production_source(ROOT)
    entity_text = ENTITY_SOURCE.read_text(encoding='utf-8')
    alias_type = extract_alias_type(
        ENTITY_HEADER.read_text(encoding='utf-8'))
    function = extract_function([source_text])
    reservation = extract_reservation(entity_text, source_text)
    fixture_text = FIXTURE.read_text(encoding='utf-8')
    if fixture_text.count(TYPE_MARKER) != 1:
        raise ValueError('expected one production-type insertion marker')
    if fixture_text.count(FUNCTION_MARKER) != 1:
        raise ValueError('expected one production-function insertion marker')
    if fixture_text.count(RESERVATION_MARKER) != 2:
        raise ValueError('expected legacy and owned alias reservation insertion markers')
    generated = fixture_text.replace(TYPE_MARKER, alias_type)
    generated = generated.replace(FUNCTION_MARKER, function)
    generated = generated.replace(RESERVATION_MARKER, reservation)

    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-alias-cache-', dir=out))
    generated_source = work / 'alias-cache.c'
    executable = work / 'alias-cache-test.exe'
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
    if checks < 16:
        raise ValueError('fixture check count regressed: %d' % checks)

    report = {
        'passed': True,
        'scope': ('production alias cache lookup, palette, reservation, alias '
                  'and world-tail eviction checks compiled '
                  'as host C; tests load identity, arena generation, base/mask '
                  'handle validity, cached mask format, exact RGB expansion, '
                  'exact palette allocation, adjacent viewmodel span recovery, and bounded '
                  'drain/retry without GPU rasterization; stale alias spans are '
                  'reused for a lightmap block only on the 1 MiB TMU path; world-tail '
                  'replacement requires a cold compatible P8 descriptor and drains draws'),
        'checks': checks,
        'compilerSha256': sha(Path(compiler_command[0]).read_bytes()),
        'compilerCommand': compiler_command,
        'runnerSha256': sha(Path(__file__).read_bytes()),
        'fixtureSha256': sha(FIXTURE.read_bytes()),
        'productionSourceSha256': sha(SOURCE.read_bytes()),
        'entitySourceSha256': sha(ENTITY_SOURCE.read_bytes()),
        'entityHeaderSha256': sha(ENTITY_HEADER.read_bytes()),
        'productionTypeSha256': sha(alias_type.encode('utf-8')),
        'productionFunctionSha256': sha(function.encode('utf-8')),
        'productionReservationSha256': sha(reservation.encode('utf-8')),
        'command': command,
    }
    target = work / 'alias-cache-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native alias-cache fixture PASS: checks=%d report=%s' %
          (checks, target))


if __name__ == '__main__':
    main()
