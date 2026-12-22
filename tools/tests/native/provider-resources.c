/* SPDX-License-Identifier: GPL-2.0-or-later
 * Real provider packing/upload logic with a bounded SST IO trace. White-box
 * ownership assertions supplement public API tests without production hooks.
 */
#include "renderer/r_native_sst_backend.h"
#include "renderer/r_native_sst_device.h"
#include "renderer/r_native_sst_resources.h"
#include <assert.h>
void RNB_RasterInvalidate(void) { }
#include <stdio.h>
#include <string.h>

static rnb_device_t device;
static uint32_t ops, fail_at, after_effect, busy, trace_count;
static uint32_t texture_mode, t_lod, texbase;
static struct { uint32_t offset, word, base, mode, lod; } trace[65536];

static int before(void) { ++ops; assert(ops < 100000U); return ops == fail_at && !after_effect; }
static int after(void) { return ops == fail_at && after_effect; }
static int read32(void *ctx, uint32_t offset, uint32_t *value)
{
    (void)ctx;
    if (before()) return -1;
    if (!offset) *value = 63U | (busy ? 0x380U : 0U);
    else if (offset == 0x300U) *value = texture_mode;
    else if (offset == 0x304U) *value = t_lod;
    else if (offset == 0x30cU) *value = texbase;
    else assert(0);
    return after() ? -1 : 0;
}
static int write32(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx;
    if (before()) return -1;
    if (offset == 0x300U) texture_mode = value;
    else if (offset == 0x304U) t_lod = value;
    else if (offset == 0x30cU) texbase = value;
    else assert(offset == 0x120U && value == 0U);
    return after() ? -1 : 0;
}
static int span(void *ctx, uint32_t offset, const uint32_t *words, uint32_t count)
{
    uint32_t i;
    (void)ctx;
    if (before()) return -1;
    for (i = 0; i < count; ++i) {
        assert(trace_count < 65536U);
        trace[trace_count].offset = offset + i * 4U;
        trace[trace_count].word = words[i];
        trace[trace_count].base = texbase;
        trace[trace_count].mode = texture_mode;
        trace[trace_count].lod = t_lod;
        ++trace_count;
    }
    return after() ? -1 : 0;
}
static int drain_io(void *ctx)
{
    (void)ctx;
    return NQ_SST_Drain(&device.gpu.io, NQ_SST_DEFAULT_READ_BUDGET, 0) ? -1 : 0;
}
void NQ_SST_DOS_UploadIO(nq_sst_dos_t *dos, nq_sst_upload_io_t *io)
{
    assert(dos == &device.transport);
    *io = (nq_sst_upload_io_t){dos, read32, write32, span, drain_io};
}
int NQ_SST_DOS_TestArmUploadFailureAfterSpans(nq_sst_dos_t *dos,
                                              uint32_t after_spans)
{
    (void)dos;
    (void)after_spans;
    return 0;
}
int NQ_SST_DOS_TestUploadFailureInfo(const nq_sst_dos_t *dos,
                                     nq_sst_dos_upload_fault_t *output)
{
    (void)dos;
    (void)output;
    return 0;
}
rnb_device_t *RNB_DeviceContext(void) { return &device; }
int RNB_LastError(void) { return device.error; }
int RNB_DeviceFail(int error)
{
    if (!device.error) device.error = error;
    device.gpu.state = NQ_SST_FAULT; device.gpu.depth_ready = 0;
    device.gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    return 0;
}
int RNB_DeviceRequireMode(void)
{
    if (device.error) return 0;
    return device.gpu.state == NQ_SST_MODE_READY ? 1 : RNB_DeviceFail(NQ_SST_STATE_ERROR);
}
rnb_bool_t RNB_Drain(void)
{
    nq_sst_result_t result;
    if (!device.gpu.owns_control && !device.tmu.owns_tmu) return 1;
    result = NQ_SST_Drain(&device.gpu.io, NQ_SST_DEFAULT_READ_BUDGET, 0);
    return result ? RNB_DeviceFail(result) : 1;
}

#include "renderer/r_native_sst_resources.c"

static uint8_t pixels[180000];

static void clear_trace(void)
{
    ops = fail_at = after_effect = busy = trace_count = 0;
    texture_mode = 0x93572468U; t_lod = 0x0e000f3fU; texbase = 0x12345U;
}

static void start_device(void)
{
    device.gpu.owns_control = device.tmu.owns_tmu = 0;
    RNB_ResourcesRetire();
    memset(&device, 0, sizeof(device));
    device.initialized = device.window_open = 1;
    device.transport.state = NQ_SST_DOS_OPEN;
    device.gpu.state = NQ_SST_MODE_READY;
    device.gpu.owns_control = device.gpu.tmu_link_owned = device.tmu.owns_tmu = device.tmu.ready = 1;
    device.gpu.depth_ready = 1; device.gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    device.gpu.read_budget = NQ_SST_DEFAULT_READ_BUDGET;
    device.gpu.io = (nq_sst_io_t){&device, read32, write32, 0, 0, 0};
    clear_trace(); assert(RNB_ResourcesBegin()); clear_trace();
}

static rnb_texture_info_t info(int large, int small, int aspect, int format)
{
    rnb_texture_info_t result = {small, large, aspect, format, pixels};
    return result;
}

static rnb_id_t allocate_with_lod_blend(const rnb_texture_info_t *description,
    int mode, float lod_bias, int lod_blend)
{
    descriptor_t d = descriptor(description);
    nq_tex_plan_t p;
    uint32_t before_ops = ops;
    rnb_id_t id;
    assert(plan(&d, &p));
    id = RNB_TextureAllocate(0, 3U, p.levels[0].width, p.levels[0].height,
        d.format, mode, d.small, d.large, d.aspect, 0, 0, 0, 0,
        lod_bias, lod_blend);
    assert(ops == before_ops);
    return id;
}

static rnb_id_t allocate(const rnb_texture_info_t *description, int mode, float lod_bias)
{
    return allocate_with_lod_blend(description, mode, lod_bias, 0);
}

static uint32_t payload(const rnb_texture_info_t *description, unsigned seed)
{
    descriptor_t d = descriptor(description);
    nq_tex_plan_t p;
    uint32_t i;
    assert(plan(&d, &p) && p.bytes <= sizeof(pixels));
    for (i = 0; i < p.bytes; ++i) pixels[i] = (uint8_t)(i * 13U + seed);
    return p.bytes;
}

/* Independent row/address/word oracle. Native geometry is supplied explicitly
 * from the API aspect, including narrow parent tails whose dimensions shrink. */
static void check_trace(uint32_t width, uint32_t height, uint32_t first_lod,
    uint32_t count, uint32_t format, uint32_t geometry, uint32_t base)
{
    uint32_t level, x, y, b, offset = 0, seen = 0;
    uint32_t bpp = format == 3U ? 1U : 2U;
    for (level = 0; level < count; ++level) {
        uint32_t row_words = (width * bpp + 3U) / 4U;
        for (y = 0; y < height; ++y) for (x = 0; x < row_words; ++x) {
            uint32_t expected = 0;
            for (b = 0; b < 4U && x * 4U + b < width * bpp; ++b)
                expected |= (uint32_t)pixels[offset + y * width * bpp + x * 4U + b] << (8U * b);
            assert(seen < trace_count && trace[seen].word == expected);
            assert(trace[seen].offset == ((first_lod + level) << 17) + y * 512U + x * (format == 3U ? 8U : 4U));
            assert(trace[seen].base == base && ((trace[seen].mode >> 8) & 15U) == format);
            assert((trace[seen].lod & ((1U << 20) | (3U << 21))) == geometry);
            ++seen;
        }
        offset += width * height * bpp;
        if (width > 1U) width >>= 1;
        if (height > 1U) height >>= 1;
    }
    assert(seen == trace_count && texture_mode == 0x93572468U &&
           t_lod == 0x0e000f3fU && texbase == 0x12345U);
}

static void managed_cases(void)
{
    static const int formats[] = {RNB_TEXFMT_RGB_565, RNB_TEXFMT_ARGB_1555, RNB_TEXFMT_INTENSITY_8};
    unsigned f;
    for (f = 0; f < 3; ++f) {
        rnb_texture_info_t d = info(5, 8, RNB_ASPECT_1x1, formats[f]);
        rnb_texture_binding_t bound;
        rnb_id_t id, next;
        uint32_t index, generation, before_ops;
        start_device(); payload(&d, f + 1U); id = allocate(&d, RNB_MIPMAP_NEAREST, -0.5f);
        assert(id != RNB_NO_TEXTURE && id < RNB_RAW_HANDLE_BASE);
        assert(RNB_TextureInfo(id)->valid && RNB_TextureInfo(id)->lod_min == 8);
        index = id & 1023U;
        assert(resources.managed[index].payload.allocation.begin == 174752U);
        RNB_ManagedTextureUpload(id, pixels, 0); assert(!device.error);
        check_trace(8, 8, 5, 4, (uint32_t)formats[f], 0,
                    resources.managed[index].payload.allocation.base_word);
        before_ops = ops;
        RNB_TextureClamp(0, 1, 0); RNB_TextureFilter(0, 1, 0); RNB_ManagedTextureSource(id);
        assert(RNB_TextureBinding(&bound) && ops == before_ops);
        assert((bound.texture_mode & 0xc6U) == 0x42U && ((bound.t_lod >> 12) & 63U) == 62U);
        assert((bound.t_lod & 0xfffU) == (20U | (32U << 6)));
        RNB_TextureLodBias(0, 0.75f); assert(RNB_TextureBinding(&bound));
        assert(((bound.t_lod >> 12) & 63U) == 3U);
        generation = resources.generation;
        assert(RNB_TextureResetChecked() && resources.generation == generation + 1U);
        assert(!RNB_TextureInfo(id)); next = allocate(&d, 1, 0.0f);
        assert(next != id && !RNB_TextureInfo(id));
        before_ops = ops; RNB_ManagedTextureSource(id);
        assert(device.error == NQ_SST_STATE_ERROR && ops == before_ops);
        assert(RNB_TextureResetChecked() && device.error == NQ_SST_STATE_ERROR);
    }

    {
        rnb_texture_info_t d = info(4, 8, RNB_ASPECT_1x1,
                RNB_TEXFMT_RGB_565);
        rnb_texture_binding_t bound;
        rnb_id_t id;
        start_device(); payload(&d, 17U);
        id = allocate_with_lod_blend(&d, RNB_MIPMAP_NEAREST, 0.0f, 1);
        assert(id != RNB_NO_TEXTURE && !device.error);
        RNB_ManagedTextureUpload(id, pixels, 0); assert(!device.error);
        RNB_ManagedTextureSource(id);
        assert(RNB_TextureBinding(&bound) &&
               (bound.texture_mode & NQ_SST_TEXTURE_TRILINEAR));
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST, 0);
        assert(RNB_TextureBinding(&bound) &&
               !(bound.texture_mode & NQ_SST_TEXTURE_TRILINEAR));
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST, 1);
        assert(RNB_TextureBinding(&bound) &&
               (bound.texture_mode & NQ_SST_TEXTURE_TRILINEAR));
    }

    {
        rnb_texture_info_t d = info(4, 4, RNB_ASPECT_1x1,
                RNB_TEXFMT_RGB_565);
        start_device();
        assert(allocate_with_lod_blend(&d, RNB_MIPMAP_NEAREST, 0.0f, 1) ==
                RNB_NO_TEXTURE);
        assert(device.error == NQ_SST_INVALID && !resources.cursor);
    }

    {
        rnb_texture_info_t d = info(4, 8, RNB_ASPECT_1x1,
                RNB_TEXFMT_RGB_565);
        rnb_texture_binding_t bound;
        rnb_id_t id;
        start_device(); payload(&d, 29U);
        assert(allocate(&d, RNB_MIPMAP_NEAREST_DITHER, 0.0f) ==
                RNB_NO_TEXTURE);
        assert(device.error == NQ_SST_INVALID && !resources.cursor);

        start_device();
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST_DITHER, 0);
        assert(device.error == NQ_SST_INVALID);

        start_device(); payload(&d, 29U);
        RNB_Hint(RNB_HINT_ALLOW_MIPMAP_DITHER, RNB_TRUE);
        assert(!device.error);
        id = allocate(&d, RNB_MIPMAP_NEAREST_DITHER, 0.0f);
        assert(id != RNB_NO_TEXTURE && !device.error);
        RNB_ManagedTextureUpload(id, pixels, 0); assert(!device.error);
        RNB_ManagedTextureSource(id);
        assert(RNB_TextureBinding(&bound) &&
               (bound.texture_mode & NQ_SST_TEXTURE_LOD_DITHER) &&
               !(bound.texture_mode & NQ_SST_TEXTURE_TRILINEAR));
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST, 0);
        assert(RNB_TextureBinding(&bound) &&
               !(bound.texture_mode & (NQ_SST_TEXTURE_LOD_DITHER |
                                       NQ_SST_TEXTURE_TRILINEAR)));
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST_DITHER, 0);
        assert(RNB_TextureBinding(&bound) &&
               (bound.texture_mode & NQ_SST_TEXTURE_LOD_DITHER) &&
               !(bound.texture_mode & NQ_SST_TEXTURE_TRILINEAR));
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST_DITHER, 1);
        assert(device.error == NQ_SST_INVALID);
    }

    {
        start_device();
        RNB_Hint(RNB_HINT_ALLOW_MIPMAP_DITHER, 2U);
        assert(device.error == NQ_SST_INVALID);
    }

    {
        start_device();
        RNB_Hint(RNB_HINT_STWHINT, RNB_STWHINT_ST_DIFF_TMU1);
        assert(device.error == NQ_SST_UNSUPPORTED);
    }

    {
        rnb_texture_info_t d = info(4, 8, RNB_ASPECT_1x1,
                RNB_TEXFMT_RGB_565);
        start_device(); payload(&d, 31U);
        assert(allocate_with_lod_blend(&d, RNB_MIPMAP_NEAREST_DITHER,
                    0.0f, 1) == RNB_NO_TEXTURE);
        assert(device.error == NQ_SST_INVALID && !resources.cursor);
    }
}

static void borrowed_cases(void)
{
    rnb_texture_info_t parent = info(1, 1, RNB_ASPECT_1x1, 3);
    rnb_texture_info_t child = info(5, 5, RNB_ASPECT_1x1, 3);
    rnb_texture_info_t combined = info(4, 4, RNB_ASPECT_2x1, 3);
    rnb_texture_binding_t bound;
    rnb_id_t id;
    uint32_t address, a, b, before_ops;
    start_device(); id = allocate(&parent, 0, 0.0f); assert(id != RNB_NO_TEXTURE);
    address = BANK_BYTES - RNB_TextureAvailable(0) - RNB_TextureBytes(3U, &parent);
    payload(&parent, 7); RNB_ManagedTextureUpload(id, pixels, 0); assert(!device.error);
    clear_trace(); payload(&child, 11);
    RNB_TextureUploadLevel(0, address, 5, 5, RNB_ASPECT_1x1, 3, 3U, pixels);
    assert(!device.error); a = raw_slot(address, 0); assert(a != NO_SLOT);
    assert(!resources.managed[id & 1023U].payload.loaded);
    RNB_TextureSource(0, address, 3U, &child); assert(RNB_TextureBinding(&bound));
    clear_trace(); payload(&child, 19); RNB_TextureUpload(0, address + 64U, 3U, &child);
    b = raw_slot(address + 64U, 0); assert(b != NO_SLOT && b != a);
    assert(RNB_TextureBinding(&bound)); /* Nonoverlapping upload preserves A. */
    clear_trace(); payload(&child, 23); RNB_TextureUpload(0, address, 3U, &child);
    assert(RNB_TextureBinding(&bound)); /* Updating the same descriptor needs no rebind. */
    clear_trace(); payload(&combined, 31); RNB_TextureUpload(0, address, 3U, &combined);
    assert(!device.error && raw_slot(address + 64U, 0) == NO_SLOT && !resources.bound);
    RNB_TextureSource(0, address, 3U, &combined); assert(RNB_TextureBinding(&bound));
    before_ops = ops; RNB_ManagedTextureSource(id);
    assert(device.error == NQ_SST_STATE_ERROR && ops == before_ops);

    {
        rnb_texture_info_t mip = info(5, 8, RNB_ASPECT_1x1,
                RNB_TEXFMT_RGB_565);
        uint32_t mip_address = BORROW_PREFIX + 64U;
        start_device(); payload(&mip, 37U);
        RNB_Hint(RNB_HINT_ALLOW_MIPMAP_DITHER, RNB_TRUE);
        RNB_TextureUpload(0, mip_address, 3U, &mip);
        assert(!device.error);
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST_DITHER, 0);
        assert(!device.error);
        RNB_TextureSource(0, mip_address, 3U, &mip);
        assert(RNB_TextureBinding(&bound) &&
               (bound.texture_mode & NQ_SST_TEXTURE_LOD_DITHER) &&
               !(bound.texture_mode & NQ_SST_TEXTURE_TRILINEAR));
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST, 0);
        assert(RNB_TextureBinding(&bound) &&
               !(bound.texture_mode & (NQ_SST_TEXTURE_LOD_DITHER |
                                       NQ_SST_TEXTURE_TRILINEAR)));
    }

    start_device(); id = allocate(&parent, 0, 0.0f);
    address = BANK_BYTES - RNB_TextureAvailable(0) - RNB_TextureBytes(3U, &parent);
    payload(&child, 1); before_ops = ops;
    RNB_TextureUpload(0, address + RNB_TextureBytes(3U, &parent) - 32U, 3U, &child);
    assert(device.error == NQ_SST_INVALID && ops == before_ops);

    start_device(); payload(&child, 41);
    RNB_TextureUpload(0, BORROW_PREFIX + 64U, 3U, &child);
    assert(!device.error);
    { rnb_texture_info_t big = info(0, 0, RNB_ASPECT_1x1, 10);
      before_ops = ops; assert(allocate(&big, 0, 0.0f) == RNB_NO_TEXTURE);
      assert(!device.error && !resources.cursor && ops == before_ops); }
}

static void partial_cases(void)
{
    static const int formats[] = {10, 11, 3};
    static const unsigned order[] = {6, 8, 5, 7};
    unsigned f, n;
    for (f = 0; f < 3; ++f) {
        rnb_texture_info_t d = info(5, 8, RNB_ASPECT_8x1, formats[f]);
        rnb_texture_binding_t bound;
        rnb_id_t id;
        uint32_t address, accumulated = 0U;
        start_device(); id = allocate(&d, 1, 0.0f);
        address = BANK_BYTES - RNB_TextureAvailable(0) - RNB_TextureBytes(3U, &d);
        for (n = 0; n < 4; ++n) {
            uint32_t level = order[n], width = 256U >> level, i;
            clear_trace();
            for (i = 0; i < width * (formats[f] == 3 ? 1U : 2U); ++i) pixels[i] = (uint8_t)(i + level * 17U);
            RNB_TextureUploadLevel(0, address, (int)level, 5, RNB_ASPECT_8x1, formats[f], 3U, pixels);
            assert(!device.error);
            check_trace(width, 1, level, 1, (uint32_t)formats[f], 0x700000U,
                        resources.managed[id & 1023U].payload.allocation.base_word);
            accumulated |= 1U << level;
            assert(resources.raw[raw_slot(address, 0)].payload.loaded == accumulated);
        }
        RNB_TextureSource(0, address, 3U, &d); assert(RNB_TextureBinding(&bound));
        assert(bound.first_lod == 5 && bound.last_lod == 8);
    }
}

static void check_source_binding(uint32_t address, const rnb_texture_info_t *source)
{
    descriptor_t d = descriptor(source);
    nq_tex_plan_t p;
    nq_sst_sampling_t reference;
    rnb_texture_binding_t bound;
    uint32_t slot = raw_slot(address, 0), before_ops = ops;

    assert(slot != NO_SLOT && plan(&d, &p));
    assert(!NQ_SST_SamplingDefault(&reference, resources.raw[slot].payload.allocation.base_word,
                (uint32_t)d.large, 0));
    assert(!NQ_SST_SamplingSetGeometry(&reference, p.levels[0].width, p.levels[0].height));
    assert(!NQ_SST_SamplingSetFormat(&reference, p.format));
    assert(!NQ_SST_SamplingSetPerspective(&reference, 1));
    RNB_TextureSource(RNB_TMU0, address, RNB_MIPMAPLEVELMASK_BOTH, source);
    assert(RNB_TextureBinding(&bound) && ops == before_ops);
    assert(bound.texture_mode == reference.textureMode && bound.t_lod == reference.tLOD);
    assert(bound.base_word == reference.base_word && bound.first_lod == (uint32_t)d.large &&
            bound.last_lod == (uint32_t)d.small && bound.uniform_lod8 == (d.large == 8));
}

static void source_binding_cases(void)
{
    static const int formats[] = {RNB_TEXFMT_INTENSITY_8, RNB_TEXFMT_RGB_565, RNB_TEXFMT_ARGB_1555};
    unsigned f;
    int aspect;

    for (f = 0; f < sizeof(formats) / sizeof(formats[0]); ++f) {
        for (aspect = RNB_ASPECT_8x1; aspect <= RNB_ASPECT_1x8; ++aspect) {
            rnb_texture_info_t full = info(5, 8, aspect, formats[f]);
            rnb_texture_info_t top = info(5, 5, aspect, formats[f]);
            uint32_t before_ops;

            start_device();
            payload(&full, f + 1U);
            RNB_TextureUploadLevel(0, BORROW_PREFIX, 6, 5, aspect, formats[f], 3U, pixels);
            assert(!device.error);
            RNB_TextureUploadLevel(0, BORROW_PREFIX, 8, 5, aspect, formats[f], 3U, pixels);
            assert(!device.error);
            RNB_TextureUploadLevel(0, BORROW_PREFIX, 5, 5, aspect, formats[f], 3U, pixels);
            assert(!device.error);
            check_source_binding(BORROW_PREFIX, &top);
            before_ops = ops;
            RNB_TextureSource(0, BORROW_PREFIX, 3U, &full);
            assert(device.error == NQ_SST_STATE_ERROR && ops == before_ops);
        }
        {
            rnb_texture_info_t uniform = info(8, 8, RNB_ASPECT_1x1, formats[f]);
            uint32_t address = 0x30000U; /* Leave room for the LOD8 virtual base prefix. */
            start_device();
            payload(&uniform, f + 1U);
            RNB_TextureUpload(0, address, 3U, &uniform);
            assert(!device.error);
            check_source_binding(address, &uniform);
        }
    }
}

static void capacity_and_failure_cases(void)
{
    rnb_texture_info_t d = info(5, 8, RNB_ASPECT_1x1, 10);
    rnb_id_t id;
    unsigned total, fault, after_fail, i;
    start_device(); payload(&d, 53); id = allocate(&d, 1, 0.0f);
    RNB_ManagedTextureUpload(id, pixels, 0); assert(!device.error); total = ops;
    for (after_fail = 0; after_fail < 2; ++after_fail) for (fault = 1; fault <= total; ++fault) {
        uint32_t generation;
        start_device(); payload(&d, 53); id = allocate(&d, 1, 0.0f);
        fail_at = fault; after_effect = after_fail;
        RNB_ManagedTextureUpload(id, pixels, 0);
        assert(device.error == NQ_SST_IO_ERROR && ops == fault && !device.gpu.depth_ready);
        RNB_ManagedTextureSource(id); RNB_TextureFilter(0, 1, 1);
        assert(ops == fault);
        fail_at = 0; generation = resources.generation;
        assert(RNB_TextureResetChecked() && resources.generation == generation + 1U &&
               device.error == NQ_SST_IO_ERROR && !RNB_TextureInfo(id));
    }
    start_device(); id = allocate(&d, 1, 0.0f);
    { uint32_t generation = resources.generation, cursor = resources.cursor;
      busy = 1; assert(!RNB_TextureResetChecked() && device.error == NQ_SST_TIMEOUT);
      assert(resources.generation == generation && resources.cursor == cursor);
      busy = 0; assert(RNB_TextureResetChecked() && device.error == NQ_SST_TIMEOUT); }
    start_device();
    { rnb_texture_info_t tiny = info(8, 8, RNB_ASPECT_1x1, 3);
      for (i = 0; i < RNB_MAX_TEXTURES; ++i) assert(allocate(&tiny, 0, 0.0f) != RNB_NO_TEXTURE);
      assert(allocate(&tiny, 0, 0.0f) == RNB_NO_TEXTURE && !device.error && !ops); }
    start_device();
    resources.generation = MAX_GENERATION;
    assert(!RNB_TextureResetChecked() && device.error == NQ_SST_STATE_ERROR && !ops);
    assert(resources.generation == MAX_GENERATION);
}

static void byte_capacity_and_reset(void)
{
    rnb_texture_info_t largest = info(0, 8, RNB_ASPECT_1x1,
            RNB_TEXFMT_RGB_565);
    uint32_t bytes, generation, cursor, available;
    rnb_id_t first = RNB_NO_TEXTURE, id;
    unsigned count = 0U;

    start_device();
    bytes = RNB_TextureBytes(RNB_MIPMAPLEVELMASK_BOTH, &largest);
    assert(bytes > 0U && RNB_TextureAvailable(RNB_TMU0) == BANK_BYTES);
    while ((id = allocate(&largest, RNB_MIPMAP_NEAREST, 0.0f)) !=
            RNB_NO_TEXTURE) {
        if (!count) first = id;
        ++count;
        assert(RNB_TextureInfo(id) && RNB_TextureInfo(id)->valid);
        assert(resources.cursor <= BANK_BYTES && !device.error && !ops);
    }

    cursor = resources.cursor;
    available = RNB_TextureAvailable(RNB_TMU0);
    assert(count > 1U && cursor <= BANK_BYTES);
    assert(available == BANK_BYTES - cursor && available < bytes);
    assert(allocate(&largest, RNB_MIPMAP_NEAREST, 0.0f) == RNB_NO_TEXTURE);
    assert(resources.cursor == cursor && RNB_TextureAvailable(RNB_TMU0) == available);
    assert(!device.error && !ops);

    generation = resources.generation;
    assert(RNB_TextureResetChecked());
    assert(resources.generation == generation + 1U);
    assert(RNB_TextureAvailable(RNB_TMU0) == BANK_BYTES);
    assert(!RNB_TextureInfo(first));
    id = allocate(&largest, RNB_MIPMAP_NEAREST, 0.0f);
    assert(id != RNB_NO_TEXTURE && id != first && RNB_TextureInfo(id));
    assert(!device.error);
    printf("Owned provider 2 MiB arena PASS: allocations=%u cursor=%lu remaining=%lu reset=PASS\n",
            count, (unsigned long)cursor, (unsigned long)available);
}

static void compact_mip_failures(void)
{
    rnb_texture_info_t d = info(5, 5, RNB_ASPECT_1x1, 3);
    uint32_t total, fault, after_fail;
    start_device(); payload(&d, 71);
    RNB_TextureUploadLevel(0, BORROW_PREFIX, 5, 5, RNB_ASPECT_1x1, 3, 3U, pixels);
    assert(!device.error); total = ops;
    for (after_fail = 0; after_fail < 2; ++after_fail) for (fault = 1; fault <= total; ++fault) {
        start_device(); payload(&d, 71); fail_at = fault; after_effect = after_fail;
        RNB_TextureUploadLevel(0, BORROW_PREFIX, 5, 5, RNB_ASPECT_1x1, 3, 3U, pixels);
        assert(device.error == NQ_SST_IO_ERROR && ops == fault);
        RNB_TextureSource(0, BORROW_PREFIX, 3U, &d); assert(ops == fault);
        fail_at = 0; assert(RNB_TextureResetChecked() && device.error == NQ_SST_IO_ERROR);
    }
    start_device();
    { rnb_texture_info_t chain = info(5, 8, RNB_ASPECT_8x1, 10);
      descriptor_t desc = descriptor(&chain);
      nq_tex_plan_t p;
      nq_sst_download_t download;
      nq_sst_upload_io_t io;
      nq_sst_allocation_t a;
      uint32_t level, before_ops, required;
      assert(plan(&desc, &p)); payload(&chain, 79);
      assert(!NQ_SST_DownloadPack(&p, pixels, p.bytes, resources.words, PACK_WORDS, &download));
      assert(placement(&p, BORROW_PREFIX, &a)); NQ_SST_DOS_UploadIO(&device.transport, &io);
      for (level = 0; level < 4U; ++level) {
          required = download.levels[level].row_words * download.levels[level].rows;
          assert(!NQ_SST_UploadPlacedMip(&device.gpu, &io, &a, &download, level,
              resources.words + download.levels[level].word_offset, required, BANK_BYTES));
          before_ops = ops;
          assert(NQ_SST_UploadPlacedMip(&device.gpu, &io, &a, &download, level,
              resources.words + download.levels[level].word_offset, required - 1U,
              BANK_BYTES) == NQ_SST_INVALID && ops == before_ops);
      }
      before_ops = ops;
      assert(NQ_SST_UploadPlacedMip(&device.gpu, &io, &a, &download, 4U,
          resources.words, PACK_WORDS, BANK_BYTES) == NQ_SST_INVALID && ops == before_ops);
    }
}

static void free_cases(void)
{
    rnb_texture_info_t d = info(5, 8, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    rnb_id_t a, b, c;
    uint32_t index_a, begin_a, avail;
    busy = 0; /* Capacity cases leave the mock drain busy; start idle. */
    resources.generation = 0; /* Capacity cases leave generation at its max. */
    start_device(); payload(&d, 31U);
    a = allocate(&d, RNB_MIPMAP_NEAREST, 0.0f);
    assert(a != RNB_NO_TEXTURE);
    RNB_ManagedTextureUpload(a, pixels, 0); assert(!device.error);
    b = allocate(&d, RNB_MIPMAP_NEAREST, 0.0f);
    assert(b != RNB_NO_TEXTURE);
    RNB_ManagedTextureUpload(b, pixels, 0); assert(!device.error);
    index_a = a & 1023U;
    begin_a = resources.managed[index_a].payload.allocation.begin;
    avail = RNB_TextureAvailable(0);
    assert(RNB_TextureFree(a));
    assert(!RNB_TextureInfo(a) && resources.free_count == 1U);
    assert(RNB_TextureAvailable(0) ==
           avail + (resources.managed[b & 1023U].payload.allocation.begin - begin_a));
    /* Both the address and slot can be reused with a new ID. */
    c = allocate(&d, RNB_MIPMAP_NEAREST, 0.0f);
    assert(c != RNB_NO_TEXTURE && c != a);
    assert((c & 1023U) == index_a && !RNB_TextureInfo(a));
    assert(resources.managed[c & 1023U].payload.allocation.begin == begin_a);
    assert(RNB_TextureInfo(b) && RNB_TextureInfo(c));
    RNB_ManagedTextureUpload(c, pixels, 0); assert(!device.error);
    assert(!RNB_TextureFree(a));
    assert(device.error == NQ_SST_INVALID);
    /* A larger request that cannot fit the freed range bumps the cursor. */
    start_device(); payload(&d, 47U);
    a = allocate(&d, RNB_MIPMAP_NEAREST, 0.0f);
    begin_a = resources.managed[a & 1023U].payload.allocation.begin;
    assert(a != RNB_NO_TEXTURE && RNB_TextureFree(a));
    {
        rnb_texture_info_t large_info = info(3, 8, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
        b = allocate(&large_info, RNB_MIPMAP_NEAREST, 0.0f);
    }
    assert(b != RNB_NO_TEXTURE);
    assert(resources.managed[b & 1023U].payload.allocation.begin > begin_a);
    /* Freeing everything then allocating again reuses the merged range. */
    assert(RNB_TextureFree(b));
    c = allocate(&d, RNB_MIPMAP_NEAREST, 0.0f);
    assert(c != RNB_NO_TEXTURE &&
           resources.managed[c & 1023U].payload.allocation.begin == begin_a);
    RNB_ManagedTextureUpload(c, pixels, 0); assert(!device.error);
}

static void fragmented_free_cases(uint32_t capacity)
{
    rnb_texture_info_t small = info(2, 2, RNB_ASPECT_2x1, RNB_TEXFMT_RGB_565);
    rnb_texture_info_t square = info(2, 2, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    rnb_texture_info_t chain = info(2, 5, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    rnb_texture_info_t child = info(5, 5, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    rnb_id_t first, live, second, neighbor, recovered;
    uint32_t address, reused_address, generation;

    start_device();
    /* Exercise a supported bank size with the prefix already occupied. */
    device.bank_bytes = capacity;
    resources.cursor = bank_bytes() - 3U * 4096U - 8192U;
    first = allocate(&small, RNB_MIPMAP_DISABLE, 0.0f);
    live = allocate(&small, RNB_MIPMAP_DISABLE, 0.0f);
    second = allocate(&square, RNB_MIPMAP_DISABLE, 0.0f);
    neighbor = allocate(&small, RNB_MIPMAP_DISABLE, 0.0f);
    assert(first != RNB_NO_TEXTURE && live != RNB_NO_TEXTURE &&
           second != RNB_NO_TEXTURE && neighbor != RNB_NO_TEXTURE);
    assert(!RNB_TextureAvailable(0) && RNB_TextureAddress(second, &address));
    generation = resources.generation;
    assert(RNB_TextureFree(first) && RNB_TextureFree(second));
    assert(RNB_TextureAvailable(0) == 12288U);
    assert(RNB_TextureBytes(3U, &chain) == 10880U);
    assert(allocate(&chain, RNB_MIPMAP_NEAREST, 0.0f) == RNB_NO_TEXTURE);
    assert(!device.error && RNB_TextureAvailable(0) == 12288U);
    assert(RNB_TextureFree(neighbor));
    recovered = allocate(&chain, RNB_MIPMAP_NEAREST, 0.0f);
    assert(RNB_TextureAddress(recovered, &reused_address) && reused_address == address);
    assert(resources.generation == generation && RNB_TextureInfo(live));
    assert(!RNB_TextureInfo(first) && !RNB_TextureInfo(second) &&
           !RNB_TextureInfo(neighbor));
    assert(reused_address != bank_bytes() - RNB_TextureAvailable(0) -
           RNB_TextureBytes(3U, &chain));
    payload(&child, 71U);
    RNB_TextureUpload(0, reused_address, 3U, &child);
    assert(!device.error && raw_slot(reused_address, 0) != NO_SLOT);
}

static void partial_free_range_cases(void)
{
    const rnb_texture_info_t small = info(2, 2, RNB_ASPECT_2x1, RNB_TEXFMT_RGB_565);
    const rnb_texture_info_t first = info(2, 2, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    const rnb_texture_info_t middle = info(1, 1, RNB_ASPECT_2x1, RNB_TEXFMT_RGB_565);
    const rnb_texture_info_t last = info(1, 1, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    rnb_id_t a, b, c, used;
    uint32_t first_address, middle_address, last_address, reused, available;

    start_device();
    a = allocate(&first, RNB_MIPMAP_DISABLE, 0.0f);
    assert(allocate(&small, RNB_MIPMAP_DISABLE, 0.0f) != RNB_NO_TEXTURE);
    b = allocate(&middle, RNB_MIPMAP_DISABLE, 0.0f);
    assert(allocate(&small, RNB_MIPMAP_DISABLE, 0.0f) != RNB_NO_TEXTURE);
    c = allocate(&last, RNB_MIPMAP_DISABLE, 0.0f);
    assert(RNB_TextureAddress(a, &first_address) &&
           RNB_TextureAddress(b, &middle_address) &&
           RNB_TextureAddress(c, &last_address));
    assert(RNB_TextureFree(a) && RNB_TextureFree(b) && RNB_TextureFree(c));
    available = RNB_TextureAvailable(0);
    used = allocate(&small, RNB_MIPMAP_DISABLE, 0.0f);
    assert(RNB_TextureAddress(used, &reused) && reused == first_address);
    assert(RNB_TextureAvailable(0) == available - 4096U);
    used = allocate(&middle, RNB_MIPMAP_DISABLE, 0.0f);
    assert(RNB_TextureAddress(used, &reused) && reused == middle_address);
    used = allocate(&last, RNB_MIPMAP_DISABLE, 0.0f);
    assert(RNB_TextureAddress(used, &reused) && reused == last_address);
    assert(RNB_TextureAvailable(0) == available - 4096U - 16384U - 32768U);
}

static void reused_slot_lifetime(void)
{
    const rnb_texture_info_t tiny = info(8, 8, RNB_ASPECT_1x1, RNB_TEXFMT_RGB_565);
    rnb_id_t first, previous, next;
    uint32_t i;

    start_device();
    first = previous = allocate(&tiny, RNB_MIPMAP_DISABLE, 0.0f);
    for (i = 0; i < 2U * RNB_MAX_TEXTURES; ++i) {
        assert(RNB_TextureManagedCount() == 1U && RNB_TextureFree(previous));
        assert(!RNB_TextureManagedCount());
        next = allocate(&tiny, RNB_MIPMAP_DISABLE, 0.0f);
        assert(next != RNB_NO_TEXTURE && next != previous && next != first);
        assert(!RNB_TextureInfo(first) && !RNB_TextureInfo(previous));
        previous = next;
    }
    assert(RNB_TextureResetChecked() && !RNB_TextureManagedCount());
    next = allocate(&tiny, RNB_MIPMAP_DISABLE, 0.0f);
    assert(next != RNB_NO_TEXTURE && !RNB_TextureInfo(previous));
}

int main(void)
{
    managed_cases(); borrowed_cases(); partial_cases(); source_binding_cases(); compact_mip_failures();
    byte_capacity_and_reset(); capacity_and_failure_cases(); free_cases();
    fragmented_free_cases(1U << 20);
    fragmented_free_cases(2U << 20);
    partial_free_range_cases();
    reused_slot_lifetime();
    puts("Owned resource provider host PASS: generation IDs, all formats, compact narrow mip tails, borrowed ranges, binding state, capacity, texture free/reuse and IO/cleanup faults");
    return 0;
}
