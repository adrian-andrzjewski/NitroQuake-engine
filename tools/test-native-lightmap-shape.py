"""Exercise the production lightmap shape and block suballocation helpers."""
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
SOURCE = ROOT / 'src/renderer/r_native_frame.c'
LAYOUT_SOURCE = ROOT / 'src/renderer/r_native_lightmap_layout.c'
LAYOUT_HEADER = ROOT / 'src/renderer/r_native_lightmap_layout.h'
FIXTURE = ROOT / 'tools/tests/native/lightmap-shape.c'
MARKER = '/* PRODUCTION_LIGHTMAP_SHAPE_INSERTED_HERE */'
FRAME_RETRY_RESET_MARKER = '/* PRODUCTION_FRAME_RETRY_RESET_INSERTED_HERE */'
PASS_LINE = re.compile(r'\d+,\d+,\d+,\d+,\d+,\d+')


def module(name):
    spec = importlib.util.spec_from_file_location(
        name.replace('-', '_'), ROOT / 'tools' / (name + '.py'))
    value = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(value)
    return value


def expected_shape(columns, rows):
    width = height = 1
    while width < columns:
        width <<= 1
    while height < rows:
        height <<= 1
    if width > height * 8:
        height = width // 8
    elif height > width * 8:
        width = height // 8
    if (width, height) in ((1, 8), (2, 4), (2, 8), (2, 16)):
        width = 4
    side = max(width, height)
    lod = 8 - (side.bit_length() - 1)
    if width == height:
        aspect = 101
    elif width > height:
        aspect = {2: 102, 4: 104, 8: 108}[width // height]
    else:
        aspect = {2: 201, 4: 204, 8: 208}[height // width]
    return width, height, lod, aspect


def check_world_cache_contract(work, generated, command, source, exe):
    """Check retained tile inputs, then prove each omitted cache key is caught."""
    result = subprocess.run([str(exe), '--cache-contract'], check=True, timeout=30,
                            capture_output=True, text=True)
    (work / 'cache-contract.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    report = json.loads(result.stdout)
    expected = {'pass': True, 'requests': 654, 'hits': 371, 'rebuilds': 283,
                'selectedWordChanges': 160, 'slots': 32, 'idleFailures': 1, 'resets': 5}
    if any(report.get(key) != value for key, value in expected.items()):
        raise ValueError('unexpected cache-contract coverage: ' + repr(report))
    mutations = [
        ('ambient', 'entry->ambient != ambient', '0'),
        ('fullbright', 'entry->fullbright != fullbright', '0'),
        ('material', 'entry->grade_texture != grade_texture', '0'),
        ('dynamic-state', 'entry->dynamic != dynamic', '0'),
        ('styles', 'memcmp(entry->lightadj, lightadj, sizeof(lightadj)) != 0', '0'),
        ('active-mask', 'entry->light_bits == light_bits', '1'),
        ('dynamic-reuse', '(dynamic && !matching_light)', '0'),
        ('all-frame-reuse', 'entry->frame == r_framecount ||', '1 ||'),
        ('origin', 'memcmp(light->origin, previous[i].origin, sizeof(light->origin))', '0'),
        ('radius', 'memcmp(&light->radius, &previous[i].radius, sizeof(light->radius))', '0'),
        ('minimum', 'memcmp(&light->minlight, &previous[i].minlight, sizeof(light->minlight))', '0'),
        ('hit-frame', 'if (brush || world_marked) entry->frame = r_framecount;',
         'if (brush) entry->frame = r_framecount;'),
        ('idle-drain', 'if (!frame_wait_idle("lightmap-update")) return 0;',
         'if (0 && !frame_wait_idle("lightmap-update")) return 0;'),
        ('upload', 'grTexDownloadMipMapLevel(tmu, entry->address, lod, lod, aspect,',
         'if (!fixture_cache_contract_mode) grTexDownloadMipMapLevel(tmu, entry->address, lod, lod, aspect,'),
    ]
    faults = []
    for label, before, after in mutations:
        if generated.count(before) != 1:
            raise ValueError('missing or ambiguous cache fault seam: ' + label)
        variant_source = work / ('cache-fault-' + label + '.c')
        variant_exe = variant_source.with_suffix('.exe')
        variant_source.write_text(generated.replace(before, after), encoding='utf-8')
        variant_command = [str(variant_source) if part == str(source) else
                           str(variant_exe) if part == str(exe) else part for part in command]
        subprocess.run(variant_command, check=True, capture_output=True, text=True)
        failed = subprocess.run([str(variant_exe), '--cache-contract'], timeout=30,
                                capture_output=True, text=True)
        (work / ('cache-fault-' + label + '.log')).write_text(failed.stdout + failed.stderr, encoding='utf-8')
        if failed.returncode != 20 or 'CACHE_CONTRACT_MISMATCH stage=' not in failed.stderr:
            raise ValueError('cache semantic fault did not fail as intended: ' + label)
        faults.append({'fault': label, 'exitCode': failed.returncode, 'diagnostic': failed.stderr.strip(),
                       'sourceSha256': hashlib.sha256(variant_source.read_bytes()).hexdigest(),
                       'executableSha256': hashlib.sha256(variant_exe.read_bytes()).hexdigest(),
                       'compileCommand': variant_command})
    report.update(scope='Actual production upload/change-tracking helpers with semantic tile payloads and stubbed Glide; '
                        'not CPU I8 pixels, DOS ABI, GPU sampling or transformed-brush qualification',
                  cacheEntries=8, cacheLimit=6, forcedHashCollisions=True, semanticFaults=faults,
                  executableSha256=hashlib.sha256(exe.read_bytes()).hexdigest(),
                  generatedSourceSha256=hashlib.sha256(source.read_bytes()).hexdigest())
    return report


def check_brush_history_contract(work, generated, command, source, exe):
    """Prove the six transform axes and three history identities are observed."""
    first_line = generated[:generated.index('static void check_stationary_brush(void)')].count('\n') + 1
    last_line = generated[:generated.index('static void check_rejected_brush_light(void)')].count('\n') + 1
    mutations = [
        ('origin', 'memcmp(previous->origin, entity->origin, sizeof(previous->origin))', '0'),
        ('angles', 'memcmp(previous->angles, entity->angles, sizeof(previous->angles))', '0'),
        ('origin-x-only', 'memcmp(previous->origin, entity->origin, sizeof(previous->origin))',
         'memcmp(previous->origin, entity->origin, sizeof(float))'),
        ('yaw-only', 'memcmp(previous->angles, entity->angles, sizeof(previous->angles))',
         'memcmp(previous->angles + 1, entity->angles + 1, sizeof(float))'),
        ('frame-gap', 'previous->frame != r_framecount - 1', '0'),
        ('entity-owner', 'previous->entity != entity', '0'),
        ('model-owner', 'previous->model != entity->model', '0'),
    ]
    faults = []
    for label, before, after in mutations:
        if generated.count(before) != 1:
            raise ValueError('missing or ambiguous brush history seam: ' + label)
        variant_source = work / ('brush-history-fault-' + label + '.c')
        variant_exe = variant_source.with_suffix('.exe')
        variant_source.write_text(generated.replace(before, after), encoding='utf-8')
        variant_command = [str(variant_source) if part == str(source) else
                           str(variant_exe) if part == str(exe) else part for part in command]
        subprocess.run(variant_command, check=True, capture_output=True, text=True)
        result = subprocess.run([str(variant_exe)], timeout=30, capture_output=True, text=True)
        (work / ('brush-history-fault-' + label + '.log')).write_text(result.stdout + result.stderr, encoding='utf-8')
        assertion = re.search(r'Assertion failed: .+, file (.+), line (\d+)', result.stderr)
        unix_assertion = re.search(r':(\d+): check_stationary_brush: Assertion ', result.stderr)
        line = int(assertion[2]) if assertion else int(unix_assertion[1]) if unix_assertion else 0
        if (result.returncode == 0 or not first_line <= line < last_line or
                (assertion and Path(assertion[1]).name != variant_source.name)):
            raise ValueError('brush history fault did not fail its actual assertion: ' + label)
        faults.append({'fault': label, 'exitCode': result.returncode,
                       'diagnostic': result.stderr.strip(), 'assertionLine': line, 'compileCommand': variant_command,
                       'sourceSha256': hashlib.sha256(variant_source.read_bytes()).hexdigest(),
                       'executableSha256': hashlib.sha256(variant_exe.read_bytes()).hexdigest()})
    return {'pass': True, 'transformAxes': 6, 'identityControls': 3, 'semanticFaults': faults,
            'scope': 'Actual production brush change tracking and upload reuse with stubbed rotation/build/device; '
                     'not transformed CPU bytes, GPU pixels or DOS ABI'}


def check_world_phantom_contract(work, generated, command, source, exe):
    """Prove world cache reuse depends on the discrete-sample light predicate."""
    before = 'dynamic = R_DlightContributes(surface);'
    if generated.count(before) != 1:
        raise ValueError('missing or ambiguous world phantom-light predicate')
    variant_source = work / 'world-phantom-fault.c'
    variant_exe = variant_source.with_suffix('.exe')
    variant_source.write_text(generated.replace(before, 'dynamic = 1;'), encoding='utf-8')
    variant_command = [str(variant_source) if part == str(source) else
                       str(variant_exe) if part == str(exe) else part for part in command]
    subprocess.run(variant_command, check=True, capture_output=True, text=True)
    result = subprocess.run([str(variant_exe)], timeout=30, capture_output=True, text=True)
    (work / 'world-phantom-fault.log').write_text(
        result.stdout + result.stderr, encoding='utf-8')
    if result.returncode == 0 or not (
            'check_rejected_world_light' in result.stderr or
            'uploaded == (i == 0U) && !entry->dynamic' in result.stderr):
        raise ValueError('world phantom-light fault did not fail its focused assertion')
    return {'pass': True, 'fault': 'treat-every-bsp-mark-as-contributing',
            'exitCode': result.returncode,
            'diagnostic': result.stderr.strip(),
            'sourceSha256': hashlib.sha256(variant_source.read_bytes()).hexdigest(),
            'executableSha256': hashlib.sha256(variant_exe.read_bytes()).hexdigest()}


def check_frame_retry_reset_contract(work, generated, command, source, exe,
                                     injected_reset):
    """Prove both production frame resets affect recovery behavior."""
    if generated.count(injected_reset) != 1:
        raise ValueError('production frame reset fixture seam missing or ambiguous')
    function_start = generated.index('static void check_unrecoverable_pressure_blocks_frame(void)')
    function_end = generated.find('\nstatic void ', function_start + 1)
    mutations = [
        ('allocation-unblock', 'r_native_frame_lightmap_allocation_blocked = 0;',
         'assert(frame_lightmap_upload(&surface, NULL, &lightmap, &uploaded, NULL));'),
        ('idle-drain', 'r_native_frame_lightmap_update_idle_done = 0;',
         'assert(uploaded && fixture_idle_waits == idle_waits_before + 2U);'),
    ]
    semantic_faults = []
    for label, before, assertion_text in mutations:
        if injected_reset.count(before) != 1:
            raise ValueError('production frame reset must contain one ' + label + ' reset')
        faulty_reset = injected_reset.replace(
            before, 'if (!fixture_fail_frame_retry_reset) ' + before)
        variant_source = work / ('frame-retry-reset-fault-' + label + '.c')
        variant_exe = variant_source.with_suffix('.exe')
        variant_source.write_text(
            generated.replace(injected_reset, faulty_reset), encoding='utf-8')
        variant_command = [str(variant_source) if part == str(source) else
                           str(variant_exe) if part == str(exe) else part for part in command]
        subprocess.run(variant_command, check=True, capture_output=True, text=True)
        result = subprocess.run([str(variant_exe)], timeout=30, capture_output=True, text=True)
        (work / ('frame-retry-reset-fault-' + label + '.log')).write_text(
            result.stdout + result.stderr, encoding='utf-8')

        assertion_start = generated.find(assertion_text, function_start, function_end)
        if assertion_start < 0:
            raise ValueError('next-frame ' + label + ' recovery assertion is missing')
        expected_line = generated.count('\n', 0, assertion_start) + 1
        msvc_assertion = re.search(r'Assertion failed: .+, file (.+), line (\d+)', result.stderr)
        unix_assertion = re.search(
            r':(\d+): check_unrecoverable_pressure_blocks_frame: Assertion ', result.stderr)
        if msvc_assertion:
            observed_line = int(msvc_assertion[2])
            observed_source = Path(msvc_assertion[1]).name
        elif unix_assertion:
            observed_line = int(unix_assertion[1])
            observed_source = variant_source.name
        else:
            observed_line = 0
            observed_source = ''
        if (result.returncode == 0 or observed_line != expected_line or
                observed_source != variant_source.name):
            raise ValueError(label + ' reset fault missed its next-frame recovery assertion')
        semantic_faults.append({
            'fault': 'skip-' + label + '-reset-on-next-frame',
            'exitCode': result.returncode, 'expectedAssertionLine': expected_line,
            'observedAssertionLine': observed_line, 'diagnostic': result.stderr.strip(),
            'sourceSha256': hashlib.sha256(variant_source.read_bytes()).hexdigest(),
            'executableSha256': hashlib.sha256(variant_exe.read_bytes()).hexdigest(),
            'compileCommand': variant_command})
    return {'pass': True, 'semanticFaults': semantic_faults}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    args = parser.parse_args()
    production = production_source(ROOT)
    texture_oracle = module('test-native-texture-oracle')
    helper = texture_oracle.function(
        production, 'frame_lightmap_texture_shape', 'int')
    coordinates = texture_oracle.function(
        production, 'frame_lightmap_coordinates', 'int')
    projection = texture_oracle.function(
        production, 'frame_lightmap_projection', 'int')
    projection_type, = re.findall(
        r'typedef struct \{[^{}]+\} r_native_frame_lightmap_projection_t;', production)
    visit = texture_oracle.function(production, 'frame_flush_face_batch', 'int')
    dimensions = texture_oracle.function(
        production, 'frame_lightmap_dimensions', 'int')
    build = texture_oracle.function(production, 'frame_lightmap_build', 'void')
    pack = texture_oracle.function(production, 'frame_lightmap_pack_i8', 'void')
    upload = texture_oracle.function(production, 'frame_lightmap_upload', 'int')
    light_changes = texture_oracle.function(
        production, 'frame_lightmap_world_light_changes', 'uint32_t')
    brush_changes = texture_oracle.function(production, 'frame_brush_light_changes', 'uint32_t')
    brush_prepare = texture_oracle.function(production, 'frame_prepare_brush_lights', 'void')
    brush_history_type, = re.findall(
        r'typedef struct \{[^{}]+\} r_native_brush_light_history_t;', production)
    clear_cache = texture_oracle.function(production, 'frame_texture_cache_clear_cpu', 'void')
    if 'r_native_frame_world_light_frame = -1;' not in clear_cache:
        raise ValueError('lightmap cache reset must invalidate the world light snapshot')
    render = texture_oracle.function(production, 'frame_render', 'int')
    reserve_block = texture_oracle.function(production, 'frame_lightmap_gu_block', 'int')
    reserve_compact = texture_oracle.function(production, 'frame_lightmap_compact_block', 'int')
    reserve = texture_oracle.function(production, 'frame_lightmap_address', 'int')
    oracle = texture_oracle.function(production, 'frame_texture_oracle_draw', 'int')
    triangle = texture_oracle.function(production, 'frame_triangle', 'int')
    pair_start = triangle.index('lightmap_uploaded_any = 0;')
    pair_end = triangle.index('if (textured && lightmapped)', pair_start)
    integration_checks = (
        ('R_NativeLightmapDimensions((int)surface->extents[0],',
         dimensions, 'surface dimensions must use the lightmap layout module'),
        ('R_NativeLightmapTextureSize(columns, rows, &width, &height)',
         helper, 'Glide LOD/aspect mapping must use the shared storage shape'),
        ('R_NativeLightmapPackI8(samples, transfer, pixels, columns, rows, width,',
         pack, 'I8 conversion must delegate to the lightmap layout module'),
        ('frame_lightmap_texture_shape(columns, rows, &lightmap_width,',
         projection, 'projection must derive the compact shape'),
        ('projection->coordinate_scale = (1.0 / 1024.0) / (double)lightmap_side;',
         projection, 'lightmap coordinates must use the long-axis scale'),
        ('&draw->lightmap_projection', triangle, 'the projection must belong to the face'),
        ('light_scale = frame_glide_uv_scale(lightmap_side);',
         oracle, 'the pixel oracle must use the same long-axis scale'),
        ('frame_lightmap_pack_i8(blocklights, transfer, r_native_frame_lightmap_pixels,\n'
         '            columns, rows, width, height);',
         build, 'packing must use the dimensions passed from the upload'),
        ('columns, rows, (int)texture_width, (int)texture_height);',
         upload, 'the uploaded compact shape must match the packed shape'),
        ('entry->grade_texture != grade_texture', upload,
         'a changed material transfer must rebuild the cached lightmap'),
        ('dynamic = R_DlightContributes(surface);', upload,
         'owned world lightmaps must reject conservative marks with no contributing sample'),
        ('frame_lightmap_texture_shape(columns, rows, &texture_width,',
         upload, 'uploads must derive the compact shape'),
        ('frame_lightmap_address(tmu, lod, aspect, &address)', upload,
         'both allocation attempts must use the compact shape'),
        ('lod, lod, aspect', upload,
         'Glide download must use the matching LOD and aspect'),
        ('lightmap_pixels = lightmap_width * lightmap_height;', oracle,
         'the pixel oracle must inspect only valid compact texels'),
        ('best_light % lightmap_width', oracle,
         'the pixel oracle must address rows with the compact width'))
    for needle, text, message in integration_checks:
        if needle not in text:
            raise ValueError(message)
    hit = upload.find('if (!dirty)')
    shape = upload.find('!frame_lightmap_dimensions(')
    evict = upload.find('frame_texture_cache_reset(1, "lightmap-cache-limit")')
    if not 0 <= hit < shape < evict:
        raise ValueError('validate the upload shape after cache hits and before eviction')
    idle_reset = 'r_native_frame_lightmap_update_idle_done = 0;'
    allocation_reset = 'r_native_frame_lightmap_allocation_blocked = 0;'
    reset_start = render.find(idle_reset)
    reset_allocation = render.find(allocation_reset)
    draw = render.find('frame_render_scene_with_fp(&sink)')
    if not 0 <= reset_start < reset_allocation < draw:
        raise ValueError('reset lightmap retry state before each world render')
    reset_block = render[reset_start:reset_allocation + len(allocation_reset)]
    if reset_block.count(idle_reset) != 1 or reset_block.count(allocation_reset) != 1:
        raise ValueError('production frame retry reset block is ambiguous')
    if not 0 <= visit.find('draw.lightmap_projection.ready = 0;') < visit.find(
            'R_NativeBSP_VisitGlideFace('):
        raise ValueError('discard the previous projection before visiting each face')
    fixture = FIXTURE.read_text(encoding='utf-8')
    if fixture.count(MARKER) != 1:
        raise ValueError('production helper insertion marker missing or duplicated')
    fixture = re.sub(
        r'frame_lightmap_upload\((&(?:surface|invalid)),',
        r'frame_lightmap_upload(\1, NULL,', fixture)
    generated = fixture.replace(MARKER, '\n\n'.join(
        (dimensions, helper, projection_type, projection, coordinates, pack,
         reserve_block, reserve_compact, reserve,
         light_changes, brush_history_type, brush_changes, brush_prepare, upload)))
    if generated.count(FRAME_RETRY_RESET_MARKER) != 1:
        raise ValueError('production frame retry reset marker missing or duplicated')
    injected_reset = ('/* PRODUCTION_FRAME_RETRY_RESET_BEGIN */\n' + reset_block +
                      '\n/* PRODUCTION_FRAME_RETRY_RESET_END */')
    generated = generated.replace(FRAME_RETRY_RESET_MARKER, injected_reset)
    pair_marker = '/* PRODUCTION_LIGHTMAP_PAIR_INSERTED_HERE */'
    if generated.count(pair_marker) != 1:
        raise ValueError('production pair insertion marker missing or duplicated')
    generated = generated.replace(pair_marker, triangle[pair_start:pair_end])

    assembler_tools = module('djgpp-assembler-tool')
    compiler_selector = module('native_host_test_compiler')
    compiler, host = compiler_selector.select_host_compiler(
        assembler_tools, args.host_compiler)
    out = ROOT / 'out'
    out.mkdir(exist_ok=True)
    work = Path(tempfile.mkdtemp(prefix='native-lightmap-shape-', dir=out))
    source = work / 'lightmap-shape-test.c'
    exe = work / 'lightmap-shape-test.exe'
    source.write_text(generated, encoding='utf-8')
    command = [*compiler, '-std=c99', '-O2', '-UNDEBUG', '-Wall', '-Wextra',
               '-Werror', '-I', str(ROOT / 'src'), str(source),
               str(LAYOUT_SOURCE), '-o', str(exe)]
    subprocess.run(command, check=True)
    result = subprocess.run([str(exe)], check=True, timeout=30,
                            capture_output=True, text=True)
    (work / 'lightmap-shape-test.log').write_text(result.stdout + result.stderr, encoding='utf-8')
    history = re.findall(r'(?m)^BRUSH_HISTORY_JSON:(.+)$', result.stderr)
    if len(history) != 1 or json.loads(history[0]) != {'pass': True, 'transformAxes': 6, 'identityControls': 3}:
        raise ValueError('missing brush transform/history coverage')
    phantom = re.findall(r'(?m)^WORLD_PHANTOM_JSON:(.+)$', result.stderr)
    if len(phantom) != 1 or json.loads(phantom[0]) != {
            'pass': True, 'markedFrames': 64, 'uploads': 3, 'predicateProbes': 3}:
        raise ValueError('missing owned world phantom-light cache coverage')
    rows = [line.strip() for line in result.stdout.splitlines()]
    if len(rows) != 18 * 18 or not all(PASS_LINE.fullmatch(line) for line in rows):
        raise ValueError('unexpected production helper output')
    compact_texels = fixed_texels = 0
    for line in rows:
        columns, height_samples, width, height, lod, aspect = map(
            int, line.split(','))
        expected = expected_shape(columns, height_samples)
        if (width, height, lod, aspect) != expected:
            raise ValueError('shape mismatch for %dx%d: got %r expected %r' %
                             (columns, height_samples,
                              (width, height, lod, aspect), expected))
        if width < columns or height < height_samples or width > height * 8 or height > width * 8:
            raise ValueError('shape does not cover the input grid or Glide aspect limit')
        if max(width, height) > 32:
            raise ValueError('shape exceeds the SST-1 32x32 lightmap allocation cap')
        allocation_bytes = (width * height + 7) // 8 * 8
        final_write_end = (height - 1) * width + max(width, 4)
        if final_write_end > allocation_bytes:
            raise ValueError('final I8 row write crosses the texture allocation')
        compact_texels += width * height
        fixed_texels += 32 * 32
    if compact_texels >= fixed_texels:
        raise ValueError('variable lightmap shapes did not save any texture storage')
    cache_contract = check_world_cache_contract(work, generated, command, source, exe)
    brush_history = check_brush_history_contract(work, generated, command, source, exe)
    world_phantom = check_world_phantom_contract(work, generated, command, source, exe)
    frame_retry_reset = check_frame_retry_reset_contract(
        work, generated, command, source, exe, injected_reset)
    report = {
        'pass': True,
        'scope': 'host execution of I8 packing, shape, block bounds and upload recovery with stubbed Glide',
        'cases': len(rows),
        'packingChecks': 2 * len(rows),
        'scalarFallbackInputs': 16325,
        'invalidInputsRejected': 6,
        'pairedUploadRecoveryCases': 4,
        'cacheLimitRecoveryCases': 1,
        'memoryPressureRecoveryCases': 1,
        'unrecoverablePressureCases': 1,
        'productionIntegrationChecks': len(integration_checks),
        'worldCacheContract': cache_contract,
        'brushHistoryContract': brush_history,
        'worldPhantomLightContract': world_phantom,
        'frameRetryResetContract': frame_retry_reset,
        'fixedTexels': fixed_texels,
        'compactTexelsForFullGridMatrix': compact_texels,
        'testSourceSha256': hashlib.sha256(FIXTURE.read_bytes()).hexdigest(),
        'toolSha256': hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        'rendererSourceSha256': hashlib.sha256(SOURCE.read_bytes()).hexdigest(),
        'layoutSourceSha256': hashlib.sha256(LAYOUT_SOURCE.read_bytes()).hexdigest(),
        'layoutHeaderSha256': hashlib.sha256(LAYOUT_HEADER.read_bytes()).hexdigest(),
        'hostCompiler': str(host),
        'hostCompilerSha256': hashlib.sha256(host.read_bytes()).hexdigest(),
        'compileCommand': command,
    }
    target = work / 'lightmap-shape-report.json'
    target.write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    print('Native lightmap shape PASS: cases=%d fixed_texels=%d compact_texels=%d' %
          (len(rows), fixed_texels, compact_texels))
    print('Receipt: ' + str(target))


if __name__ == '__main__':
    main()
