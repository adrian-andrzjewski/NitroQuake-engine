/* SPDX-License-Identifier: GPL-2.0-or-later
 * Deterministic host test of the bounded TMU0 upload transaction. No device.
 */
#include "nq_sst_upload.h"
#include "nq_sst_regs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, texture_mode, tlod, texbase, writes, span_calls, span_offset[64];
    uint32_t span_count[64], last_words[64], span_op[64];
    uint32_t expected_base;
    uint32_t effect_op[128], effect_count, drains, fail_after_effect;
    uint32_t expected_geometry, expected_format, next_word;
    const uint32_t *expected_words;
    nq_sst_allocation_t *mutate_placement;
    nq_sst_download_t *mutate_download;
} mock_t;

static nq_sst_device_t device;
static int expect_i8;

static int begin_op(mock_t *m)
{
    ++m->ops;
    return m->ops >= 10000U ||
        (m->ops == m->fail_at && !m->fail_after_effect);
}

static int fail_after(mock_t *m)
{
    assert(m->effect_count < sizeof(m->effect_op) / sizeof(m->effect_op[0]));
    m->effect_op[m->effect_count++] = m->ops;
    return m->ops == m->fail_at && m->fail_after_effect;
}

static int mmio_read(void *ctx, uint32_t reg, uint32_t *value)
{
    mock_t *m = ctx;
    if (begin_op(m)) return -1;
    if (reg == 0x300U) *value = m->texture_mode;
    else if (reg == 0x304U) *value = m->tlod;
    else if (reg == 0x30cU) *value = m->texbase;
    else return -1;
    return fail_after(m) ? -1 : 0;
}

static int mmio_write(void *ctx, uint32_t reg, uint32_t value)
{
    mock_t *m = ctx;
    if (begin_op(m)) return -1;
    if (reg == 0x300U) m->texture_mode = value;
    else if (reg == 0x304U) m->tlod = value;
    else if (reg == 0x30cU) m->texbase = value;
    else return -1;
    ++m->writes;
    return fail_after(m) ? -1 : 0;
}

static int span(void *ctx, uint32_t offset, const uint32_t *words, uint32_t count)
{
    mock_t *m = ctx;
    if (begin_op(m)) return -1;
    assert(!(offset & 3U) && offset < 0x200000U && count && count < 64U);
    assert(((m->texture_mode >> 8) & 15U) ==
           (m->expected_format ? m->expected_format : expect_i8 ? 3U : 10U));
    if (expect_i8) assert(!(m->texture_mode & (1UL << 31)) && count == 1U);
    assert((m->tlod & ((1U << 18) | (1U << 19) | (1U << 20) |
                       (3U << 21) | (1U << 24))) == m->expected_geometry);
    assert(m->texbase == m->expected_base);
    assert(m->span_calls < 64U);
    m->span_offset[m->span_calls] = offset;
    m->span_count[m->span_calls] = count;
    m->last_words[m->span_calls] = words[0];
    m->span_op[m->span_calls] = m->ops;
    if (m->expected_words) {
        assert(!memcmp(words, m->expected_words + m->next_word,
                       count * sizeof(*words)));
        m->next_word += count;
    }
    ++m->span_calls;
    return fail_after(m) ? -1 : 0;
}

static int drain(void *ctx)
{
    mock_t *m = ctx;
    if (begin_op(m)) return -1;
    ++m->drains;
    if (m->drains == 1U) {
        if (m->mutate_placement) memset(m->mutate_placement, 0xff, sizeof(*m->mutate_placement));
        if (m->mutate_download) memset(m->mutate_download, 0xff, sizeof(*m->mutate_download));
    }
    return fail_after(m) ? -1 : 0;
}

static nq_sst_upload_io_t bus(mock_t *m)
{
    nq_sst_upload_io_t io;
    io.context = m;
    io.mmio_read = mmio_read;
    io.mmio_write = mmio_write;
    io.tmu_span = span;
    io.drain = drain;
    return io;
}

static nq_tex_palette_t palette;
static nq_tex_table_t table;
static nq_tex_plan_t plan;
static nq_tex_source_t sources[NQ_TEX_MAX_LEVELS];
static uint8_t pixels[20000], payload[20000];
static uint32_t words[20000];
static nq_sst_download_t download;
static nq_sst_arena_t arena;
static nq_sst_allocation_t slots[512];
static nq_sst_handle_t handle;

static void prepare(void)
{
    uint32_t i, level, offset = 0, x, y;
    expect_i8 = 0;
    memset(&arena, 0, sizeof(arena));
    memset(&palette, 0, sizeof(palette));
    for (i = 0; i < 256U; ++i) {
        palette.rgb[i][0] = (uint8_t)i;
        palette.rgb[i][1] = (uint8_t)(255U - i);
        palette.rgb[i][2] = (uint8_t)(73U * i);
    }
    assert(NQ_TexturePlan(16U, 16U, 4U, NQ_TEX_RGB565, &plan) == NQ_TEX_OK);
    assert(NQ_TextureBuildTable(NQ_TEX_RGB565, &palette, 0, -1, &table) == NQ_TEX_OK);
    for (level = 0; level < plan.count; ++level) {
        const nq_tex_level_t *p = &plan.levels[level];
        sources[level].pixels = pixels + offset;
        sources[level].stride = p->width + 3U;
        sources[level].capacity = (p->height - 1U) * sources[level].stride + p->width;
        for (y = 0; y < p->height; ++y) for (x = 0; x < p->width; ++x)
            pixels[offset + y * sources[level].stride + x] =
                (uint8_t)(17U * x + 7U * y + 13U * level);
        offset += sources[level].capacity + 8U;
    }
    assert(NQ_TextureConvert(&plan, sources, &table, payload, sizeof(payload)) == NQ_TEX_OK);
    assert(NQ_SST_DownloadPack16(&plan, payload, sizeof(payload), words,
                                 20000U, &download) == NQ_TEX_OK);
    assert(NQ_SST_ArenaInit(&arena, slots, 512U, 0x200000U) == NQ_TEX_OK);
    assert(NQ_SST_ArenaReserve(&arena, &plan, &handle) == NQ_TEX_OK);
    memset(&device, 0, sizeof(device));
    device.state = NQ_SST_CONTROL_READY;
    device.owns_control = 1;
    device.tmu_link_owned = 1;
    device.depth_ready = 1;
    device.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
}

static void success(void)
{
    mock_t m;
    nq_sst_upload_io_t io;
    nq_sst_allocation_t allocation;
    uint32_t expected_base, i, expected_offset;
    memset(&m, 0, sizeof(m));
    m.texture_mode = 0x13572468U;
    m.tlod = 0x00000f3fU;
    m.texbase = 0x12345U;
    io = bus(&m);
    assert(NQ_SST_ArenaResolve(&arena, &handle, &allocation) == NQ_TEX_OK);
    expected_base = allocation.base_word;
    assert(NQ_SST_UploadTexture(&device, &io, &arena, &handle, &download, words,
                                 20000U, 0x200000U) == NQ_SST_OK);
    assert(device.state == NQ_SST_CONTROL_READY && device.depth_ready &&
           device.depth_encoding == NQ_SST_DEPTH_ENCODING_Z);
    assert(expected_base == 0U);
    assert(m.texbase == 0x12345U);
    assert(m.tlod == 0x00000f3fU);
    assert(m.texture_mode == 0x13572468U);
    assert(m.span_calls == download.levels[0].rows + download.levels[1].rows +
                           download.levels[2].rows + download.levels[3].rows);
    expected_offset = 0;
    for (i = 0; i < m.span_calls; ++i) {
        uint32_t level = 0, seen = 0, base;
        while (level < download.count && seen + download.levels[level].rows <= i) {
            seen += download.levels[level].rows;
            ++level;
        }
        assert(level < download.count);
        base = download.levels[level].download_offset +
               (i - seen) * NQ_SST_DOWNLOAD_ROW_STRIDE;
        (void)expected_offset;
        assert(m.span_offset[i] == base);
    }
}

static void success_high_base(void)
{
    mock_t m;
    nq_sst_upload_io_t io;
    nq_sst_arena_t high_arena;
    nq_sst_allocation_t high_slots[16], allocation;
    nq_sst_handle_t filler_handle, upload_handle;
    nq_tex_plan_t filler;
    uint32_t i;
    memset(&high_arena, 0, sizeof(high_arena));
    assert(NQ_SST_ArenaInit(&high_arena, high_slots, 16U, 0x200000U) == NQ_TEX_OK);
    assert(NQ_TexturePlan(256U, 256U, 1U, NQ_TEX_RGB565, &filler) == NQ_TEX_OK);
    for (i = 0; i < 10U; ++i)
        assert(NQ_SST_ArenaReserve(&high_arena, &filler, &filler_handle) == NQ_TEX_OK);
    assert(high_arena.cursor > 0x100000U);
    memset(&m, 0, sizeof(m));
    m.texture_mode = 0x13572468U;
    m.tlod = 0x00000f3fU;
    m.texbase = 0x12345U;
    io = bus(&m);
    assert(NQ_SST_ArenaReserve(&high_arena, &plan, &upload_handle) == NQ_TEX_OK);
    assert(NQ_SST_ArenaResolve(&high_arena, &upload_handle, &allocation) == NQ_TEX_OK);
    m.expected_base = allocation.base_word;
    assert(m.expected_base > 0x1ffffU && m.expected_base <= NQ_SST_TEXBASE_MAX_2MIB_WORD);
    assert(NQ_SST_UploadTexture(&device, &io, &high_arena, &upload_handle,
            &download, words, 20000U, 0x200000U) == NQ_SST_OK);
    assert(m.texbase == 0x12345U && m.span_calls > 0U);
}

static void rejection(void)
{
    mock_t m;
    nq_sst_upload_io_t io;
    memset(&m, 0, sizeof(m));
    m.texture_mode = 0x13572468U;
    m.tlod = 0x0f3fU;
    m.texbase = 0x12345U;
    io = bus(&m);
    assert(NQ_SST_UploadTexture(&device, &io, &arena, &handle, &download, words,
                                 20000U, 0x400000U) == NQ_SST_UNSUPPORTED);
    assert(m.ops == 0 && m.writes == 0);
    assert(NQ_SST_UploadTexture(&device, &io, &arena, 0, &download, words,
                                 20000U, 0x200000U) == NQ_SST_STATE_ERROR);
    assert(m.ops == 0);
}

static void intensity(void)
{
    mock_t m;
    nq_sst_upload_io_t io;
    uint32_t i, level, y, x, n = 0U;
    expect_i8 = 1;
    memset(&arena, 0, sizeof(arena));
    assert(NQ_TexturePlan(8, 8, 4, NQ_TEX_I8, &plan) == NQ_TEX_OK);
    for (i = 0U; i < plan.bytes; ++i) payload[i] = (uint8_t)(i * 13U);
    assert(NQ_SST_DownloadPack(&plan, payload, plan.bytes, words, 20000U,
                                &download) == NQ_TEX_OK);
    assert(NQ_SST_ArenaInit(&arena, slots, 512U, 0x200000U) == NQ_TEX_OK);
    assert(NQ_SST_ArenaReserve(&arena, &plan, &handle) == NQ_TEX_OK);
    memset(&device, 0, sizeof(device));
    device.state = NQ_SST_CONTROL_READY;
    device.owns_control = device.tmu_link_owned = device.depth_ready = 1;
    device.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    memset(&m, 0, sizeof(m));
    m.texture_mode = 0x93572468U; /* Inherited fast eight-bit mode must be cleared. */
    m.tlod = 0x0f3fU; m.texbase = 0x12345U;
    io = bus(&m);
    assert(NQ_SST_UploadTexture(&device, &io, &arena, &handle, &download,
               words, 20000U, 0x200000U) == NQ_SST_OK);
    for (level = 0U; level < download.count; ++level)
        for (y = 0U; y < download.levels[level].rows; ++y)
            for (x = 0U; x < download.levels[level].row_words; ++x) {
                assert(m.span_offset[n] == ((download.first_lod + level) << 17) + y * 512U + x * 8U);
                assert(m.span_count[n] == 1U && m.last_words[n] == words[n]);
                ++n;
            }
    assert(m.span_calls == n && n == 23U);
    assert(m.texture_mode == 0x93572468U && m.tlod == 0x0f3fU && m.texbase == 0x12345U);
}

static nq_sst_result_t upload_current(const nq_sst_upload_io_t *io, int placed_api)
{
    nq_sst_allocation_t allocation;
    if (!placed_api)
        return NQ_SST_UploadTexture(&device, io, &arena, &handle, &download,
                                    words, 20000U, 0x200000U);
    assert(NQ_SST_ArenaResolve(&arena, &handle, &allocation) == NQ_TEX_OK);
    return NQ_SST_UploadPlacedTexture(&device, io, &allocation, &download,
                                      words, 20000U, 0x200000U);
}

static void placed_success(void)
{
    static const nq_tex_format_t formats[] = {NQ_TEX_RGB565, NQ_TEX_ARGB1555, NQ_TEX_I8};
    static const uint32_t shapes[][3] = {{8,8,4}, {1,1,1}, {8,1,4}, {1,8,4}};
    uint32_t f, s, bank, mutate;
    for (f = 0; f < 3U; ++f) for (s = 0; s < 4U; ++s)
        for (bank = 0x100000U; bank <= 0x200000U; bank *= 2U)
            for (mutate = 0; mutate < 2U; ++mutate) {
                mock_t m;
                nq_sst_upload_io_t io;
                nq_sst_storage_t storage;
                nq_sst_placement_t range;
                nq_sst_allocation_t allocation;
                nq_sst_download_t submitted, snapshot;
                uint32_t i, level, y, x, n = 0U;
                expect_i8 = formats[f] == NQ_TEX_I8;
                assert(NQ_TexturePlan(shapes[s][0], shapes[s][1], shapes[s][2],
                                      formats[f], &plan) == NQ_TEX_OK);
                for (i = 0; i < plan.bytes; ++i) payload[i] = (uint8_t)(i * 13U + f);
                assert(NQ_SST_DownloadPack(&plan, payload, plan.bytes, words,
                                           20000U, &submitted) == NQ_TEX_OK);
                snapshot = submitted;
                assert(NQ_SST_StoragePlan(&plan, &storage) == NQ_TEX_OK);
                allocation.begin = bank - storage.bytes;
                assert(NQ_SST_PlaceTexture(&plan, allocation.begin, bank, &range) == NQ_TEX_OK);
                allocation.end = range.end;
                assert(allocation.end == bank);
                assert(NQ_SST_TextureBase(&plan, allocation.begin, bank,
                                          &allocation.base_word) == NQ_TEX_OK);
                memset(&device, 0, sizeof(device));
                device.state = mutate ? NQ_SST_MODE_READY : NQ_SST_CONTROL_READY;
                device.owns_control = device.tmu_link_owned = device.depth_ready = 1;
                device.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
                memset(&m, 0, sizeof(m));
                m.texture_mode = 0x93572468U; m.tlod = 0x0f3fU; m.texbase = 0x12345U;
                m.expected_base = allocation.base_word;
                m.expected_format = expect_i8 ? 3U : formats[f] == NQ_TEX_RGB565 ? 10U : 11U;
                m.expected_words = words;
                assert(NQ_SST_TextureGeometryBits16(snapshot.width, snapshot.height,
                                                    &m.expected_geometry) == NQ_TEX_OK);
                if (mutate) { m.mutate_placement = &allocation; m.mutate_download = &submitted; }
                io = bus(&m);
                assert(NQ_SST_UploadPlacedTexture(&device, &io, &allocation, &submitted,
                    words, 20000U, bank) == NQ_SST_OK);
                assert(m.next_word == snapshot.words && m.drains == 3U);
                assert(m.texture_mode == 0x93572468U && m.tlod == 0x0f3fU && m.texbase == 0x12345U);
                assert(device.state == (mutate ? NQ_SST_MODE_READY : NQ_SST_CONTROL_READY) &&
                       device.depth_ready && device.depth_encoding == NQ_SST_DEPTH_ENCODING_Z);
                for (level = 0; level < snapshot.count; ++level)
                    for (y = 0; y < snapshot.levels[level].rows; ++y) {
                        uint32_t steps = expect_i8 ? snapshot.levels[level].row_words : 1U;
                        for (x = 0; x < steps; ++x) {
                            assert(n < m.span_calls);
                            assert(m.span_offset[n] == snapshot.levels[level].download_offset +
                                   y * NQ_SST_DOWNLOAD_ROW_STRIDE + x * 8U);
                            assert(m.span_count[n] == (expect_i8 ? 1U : snapshot.levels[level].row_words));
                            ++n;
                        }
                    }
                assert(n == m.span_calls);
                if (mutate) assert(allocation.begin == 0xffffffffU && submitted.count == 0xffffffffU);
            }
}

static void placed_rejection(void)
{
    uint32_t c;
    prepare();
    for (c = 0; c < 16U; ++c) {
        mock_t m;
        nq_sst_upload_io_t io;
        nq_sst_allocation_t allocation;
        nq_sst_download_t bad = download;
        nq_sst_device_t before = device;
        uint32_t capacity = 20000U;
        assert(NQ_SST_ArenaResolve(&arena, &handle, &allocation) == NQ_TEX_OK);
        switch (c) {
        case 0: allocation.begin |= 1U; break;
        case 1: allocation.end = allocation.begin; break;
        case 2: allocation.end = 0x200008U; break;
        case 3: allocation.end -= 8U; break;
        case 4: ++allocation.base_word; break;
        case 5: allocation.begin = 0xfffffff8U; allocation.end = 8U; break;
        case 6: bad.count = NQ_TEX_MAX_LEVELS + 1U; break;
        case 7: ++bad.width; break;
        case 8: ++bad.first_lod; break;
        case 9: ++bad.words; break;
        case 10: ++bad.levels[0].row_words; break;
        case 11: ++bad.levels[0].rows; break;
        case 12: ++bad.levels[0].word_offset; break;
        case 13: bad.levels[NQ_TEX_MAX_LEVELS - 1U].download_offset = 4U; break;
        case 14: capacity = download.words - 1U; break;
        default: break; /* null placement */
        }
        memset(&m, 0, sizeof(m)); io = bus(&m);
        assert(NQ_SST_UploadPlacedTexture(&device, &io, c == 15U ? 0 : &allocation,
                &bad, words, capacity, 0x200000U) == NQ_SST_INVALID);
        assert(m.ops == 0U && !memcmp(&device, &before, sizeof(device)));
    }
}

static void faults(int placed_api)
{
    mock_t m;
    nq_sst_upload_io_t io;
    static const nq_sst_point_t triangle[3] = {{16,16},{32,16},{16,32}};
    uint32_t total, fault, first_span_op, mid_span_op, mid_span_count;
    uint32_t mid_span_checked = 0U, after_effect;
    memset(&m, 0, sizeof(m));
    m.texture_mode = 0x13572468U;
    m.tlod = 0x0f3fU;
    m.texbase = 0x12345U;
    io = bus(&m);
    memset(&device, 0, sizeof(device));
    device.state = NQ_SST_CONTROL_READY;
    device.owns_control = 1;
    device.tmu_link_owned = 1;
    device.depth_ready = 1;
    device.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    assert(upload_current(&io, placed_api) == NQ_SST_OK);
    total = m.ops;
    first_span_op = m.span_op[0];
    assert(m.span_calls >= 3U);
    mid_span_count = m.span_calls / 2U + 1U;
    mid_span_op = m.span_op[mid_span_count - 1U];
    for (after_effect = 0; after_effect < 2U; ++after_effect) {
        for (fault = 1; fault <= total; ++fault) {
            uint32_t calls_after_failure, i, fault_effected = 0U;
            memset(&m, 0, sizeof(m));
            m.texture_mode = 0x13572468U;
            m.tlod = 0x0f3fU;
            m.texbase = 0x12345U;
            m.fail_at = fault;
            m.fail_after_effect = after_effect;
            io = bus(&m);
            memset(&device, 0, sizeof(device));
            device.state = NQ_SST_CONTROL_READY;
            device.owns_control = 1;
            device.tmu_link_owned = 1;
            device.depth_ready = 1;
            device.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
            assert(upload_current(&io, placed_api) == NQ_SST_IO_ERROR);
            assert(m.ops == fault);
            for (i = 0; i < m.effect_count; ++i)
                if (m.effect_op[i] == fault) fault_effected = 1U;
            assert(fault_effected == after_effect);
            assert(device.state == NQ_SST_FAULT &&
                   device.last_error == NQ_SST_IO_ERROR &&
                   !device.depth_ready &&
                   device.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
            calls_after_failure = m.ops;
            assert(upload_current(&io, placed_api) == NQ_SST_STATE_ERROR);
            assert(m.ops == calls_after_failure);
            assert(NQ_SST_TriangleFlat(&device, triangle, 0U, 0U,
                NQ_SST_DEPTH_OFF) == NQ_SST_STATE_ERROR);
            assert(m.ops == calls_after_failure);
            if (after_effect && fault == first_span_op) {
                assert(m.span_calls == 1U && m.writes == 3U);
                assert(m.last_words[0] == words[download.levels[0].word_offset]);
                assert(m.texbase == 0U);
            }
            if (after_effect && fault == mid_span_op) {
                assert(fault_effected && m.span_calls == mid_span_count);
                assert(m.texbase == 0U);
                mid_span_checked = 1U;
            }
        }
    }
    assert(mid_span_checked);
}

int main(void)
{
    prepare();
    success();
    success_high_base();
    rejection();
    faults(0);
    faults(1);
    intensity();
    faults(0);
    faults(1);
    placed_success();
    placed_rejection();
    printf("Texture upload host PASS: arena/placed RGB565/ARGB1555/I8, 48 placed bank-end/snapshot cases, 16 no-IO rejections, before/after-effect fault quarantine\n");
    return 0;
}
