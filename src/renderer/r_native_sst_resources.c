/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party owned-provider resources over checked SST storage/upload APIs.
 * SST-1 rev1.61 sections 5.50/5.51 supply format/filter/LOD field facts.
 * No vendor ABI, allocator implementation or texture table is imported.
 */
#include "r_native_sst_backend.h"
#include "r_native_sst_device.h"
#include "r_native_sst_resources.h"
#include "r_native_sst_raster.h"
#include "native/nq_sst_sampling.h"
#include "tests/bench486/bench486_profile.h"
#include <string.h>

#define BANK_BYTES 0x200000U
#define CELLS (BANK_BYTES / 8U)

/* Operating bank: detected capacity clamped to the TMU0 window (see
 * RNB_OpenWindow), falling back to the declared 2 MiB before observation. */
static uint32_t bank_bytes(void)
{
    uint32_t bank = RNB_DeviceContext()->bank_bytes;
    return bank ? bank : BANK_BYTES;
}
#define RAW_SLOTS 8192U
#define NO_SLOT UINT32_MAX
#define ID_BITS 10U
#define MAX_GENERATION ((RNB_RAW_HANDLE_BASE >> ID_BITS) - 1U)
/* All supported formats/LODs may be borrowed inside managed reservations.
 * Keep their begins above the largest nonnegative virtual-base prefix. The
 * initial gap is counted in the cursor; it is not reported as usable memory. */
#define BORROW_PREFIX 174752U
#define PACK_WORDS 65536U
#define TEXTURE_FORMAT_MASK (15U << 8)

typedef struct { int small, large, aspect, format; } descriptor_t;
typedef struct {
    descriptor_t desc;
    nq_sst_allocation_t allocation;
    uint32_t loaded;
} payload_t;
typedef struct {
    payload_t payload;
    rnb_managed_texture_info_t info;
    int mip_mode, bias, lod_blend;
} managed_t;
typedef struct { payload_t payload; unsigned state; } raw_t;
typedef struct { int clamp_s, clamp_t, minimum, maximum, mip_mode, bias, lod_blend; } sampler_t;

static struct {
    uint32_t generation, cursor, count, retired_count;
    int live, bound, bound_raw, allow_mipmap_dither;
    uint32_t bound_slot, bound_mask;
    descriptor_t bound_desc;
    sampler_t sampler;
    rnb_texture_binding_t binding;
    managed_t managed[RNB_MAX_TEXTURES];
    /* Versions survive arena resets and device reopen, so any retired ID
     * stays invalid even after its slot is filled again. */
    uint32_t versions[RNB_MAX_TEXTURES];
    uint16_t retired_slots[RNB_MAX_TEXTURES];
    raw_t raw[RAW_SLOTS];
    /* Reservation ownership is independent of the currently uploaded raw
     * children. Cell maps make overlap retirement proportional to footprint,
     * rather than scanning thousands of lightmaps on each update. */
    uint16_t reservations[CELLS], contents[CELLS];
    /* Freed managed ranges, sorted by begin and non-overlapping. */
    struct { uint32_t begin, end; } free_ranges[64];
    uint32_t free_count;
    uint32_t words[PACK_WORDS];
} resources;

int RNB_TestArmTMUUploadFailure(uint32_t after_spans)
{
    rnb_device_t *device = RNB_DeviceContext();
    if (!device || !device->window_open || device->error) return 0;
    return NQ_SST_DOS_TestArmUploadFailureAfterSpans(&device->transport,
            after_spans);
}

int RNB_TestTMUUploadFailureInfo(uint32_t *spans_effected,
                                uint32_t *offset, uint32_t *words)
{
    rnb_device_t *device = RNB_DeviceContext();
    nq_sst_dos_upload_fault_t fault;
    if (!device || !spans_effected || !offset || !words ||
        device->error != NQ_SST_IO_ERROR ||
        device->gpu.state != NQ_SST_FAULT ||
        device->gpu.last_error != NQ_SST_IO_ERROR ||
        !NQ_SST_DOS_TestUploadFailureInfo(&device->transport, &fault))
        return 0;
    *spans_effected = fault.spans_effected;
    *offset = fault.offset;
    *words = fault.words;
    return 1;
}

static uint32_t mask(const descriptor_t *d)
{
    return ((1U << (d->small - d->large + 1)) - 1U) << d->large;
}

static int same(const descriptor_t *a, const descriptor_t *b)
{
    return a->small == b->small && a->large == b->large &&
           a->aspect == b->aspect && a->format == b->format;
}

static descriptor_t descriptor(const rnb_texture_info_t *info)
{
    descriptor_t d;
    d.small = info->smallLod; d.large = info->largeLod;
    d.aspect = info->aspectRatio; d.format = info->format;
    return d;
}

static int plan(const descriptor_t *d, nq_tex_plan_t *out)
{
    uint32_t width, height, shift;
    nq_tex_format_t format;
    if (d->large < 0 || d->small < d->large || d->small > 8 ||
        d->aspect < RNB_ASPECT_8x1 || d->aspect > RNB_ASPECT_1x8) return 0;
    if (d->format == RNB_TEXFMT_INTENSITY_8) format = NQ_TEX_I8;
    else if (d->format == RNB_TEXFMT_RGB_565) format = NQ_TEX_RGB565;
    else if (d->format == RNB_TEXFMT_ARGB_1555) format = NQ_TEX_ARGB1555;
    else return 0;
    width = height = 256U >> d->large;
    if (d->aspect < RNB_ASPECT_1x1) {
        shift = (uint32_t)(RNB_ASPECT_1x1 - d->aspect);
        height >>= shift; if (!height) height = 1U;
    } else {
        shift = (uint32_t)(d->aspect - RNB_ASPECT_1x1);
        width >>= shift; if (!width) width = 1U;
    }
    /* A standalone descriptor must have the stated aspect at its largest
     * level. Partial tails keep their full parent's descriptor instead. */
    if ((d->aspect < RNB_ASPECT_1x1 && width != (height << (RNB_ASPECT_1x1 - d->aspect))) ||
        (d->aspect > RNB_ASPECT_1x1 && height != (width << (d->aspect - RNB_ASPECT_1x1)))) return 0;
    return NQ_TexturePlan(width, height, (uint32_t)(d->small - d->large + 1), format, out) == NQ_TEX_OK;
}

static int placement(const nq_tex_plan_t *p, uint32_t address, nq_sst_allocation_t *out)
{
    nq_sst_storage_t storage;
    if (NQ_SST_StoragePlan(p, &storage) ||
        NQ_SST_TextureBase(p, address, bank_bytes(), &out->base_word)) return 0;
    out->begin = address; out->end = address + storage.bytes;
    return 1;
}

static void free_range_add(uint32_t begin, uint32_t end)
{
    uint32_t i, j;
    if (begin >= end) return;
    i = 0;
    while (i < resources.free_count && resources.free_ranges[i].end < begin) ++i;
    if (i < resources.free_count && resources.free_ranges[i].begin <= end) {
        if (begin < resources.free_ranges[i].begin)
            resources.free_ranges[i].begin = begin;
        if (end > resources.free_ranges[i].end)
            resources.free_ranges[i].end = end;
        ++i;
        while (i < resources.free_count &&
               resources.free_ranges[i].begin <= resources.free_ranges[i - 1].end) {
            if (resources.free_ranges[i].end > resources.free_ranges[i - 1].end)
                resources.free_ranges[i - 1].end = resources.free_ranges[i].end;
            for (j = i + 1; j < resources.free_count; ++j)
                resources.free_ranges[j - 1] = resources.free_ranges[j];
            --resources.free_count;
        }
        return;
    }
    if (resources.free_count == 64U) return; /* Cap: range leaks until reset. */
    for (j = resources.free_count; j > i; --j)
        resources.free_ranges[j] = resources.free_ranges[j - 1];
    resources.free_ranges[i].begin = begin;
    resources.free_ranges[i].end = end;
    ++resources.free_count;
}

static int free_range_take(const nq_tex_plan_t *p, const nq_sst_storage_t *storage,
                           nq_sst_allocation_t *out)
{
    uint32_t i, best = NO_SLOT, best_size = UINT32_MAX;
    nq_sst_allocation_t candidate;
    for (i = 0; i < resources.free_count; ++i) {
        uint32_t begin = resources.free_ranges[i].begin, size, c;
        if (begin < BORROW_PREFIX) begin = BORROW_PREFIX;
        if (begin < storage->prefix_bytes) begin = storage->prefix_bytes;
        if (!placement(p, begin, &candidate) ||
            candidate.end > resources.free_ranges[i].end)
            continue;
        if (candidate.begin > resources.free_ranges[i].begin &&
            candidate.end < resources.free_ranges[i].end &&
            resources.free_count == sizeof(resources.free_ranges) /
                                    sizeof(resources.free_ranges[0]))
            continue;
        for (c = candidate.begin / 8U; c < candidate.end / 8U; ++c)
            if (resources.contents[c]) break;
        if (c < candidate.end / 8U) continue;
        size = resources.free_ranges[i].end - resources.free_ranges[i].begin;
        if (size < best_size) { best = i; best_size = size; *out = candidate; }
    }
    if (best == NO_SLOT) return 0;
    {
        uint32_t range_begin = resources.free_ranges[best].begin;
        uint32_t range_end = resources.free_ranges[best].end;
        uint32_t fragments[2][2];
        uint32_t nfrag = 0, k;
        if (out->begin > range_begin) {
            fragments[nfrag][0] = range_begin; fragments[nfrag][1] = out->begin; ++nfrag;
        }
        if (out->end < range_end) {
            fragments[nfrag][0] = out->end; fragments[nfrag][1] = range_end; ++nfrag;
        }
        if (nfrag == 0U) {
            for (k = best; k + 1U < resources.free_count; ++k)
                resources.free_ranges[k] = resources.free_ranges[k + 1U];
            --resources.free_count;
        } else if (nfrag == 2U) {
            for (k = resources.free_count; k > best + 1U; --k)
                resources.free_ranges[k] = resources.free_ranges[k - 1U];
            ++resources.free_count;
        }
        for (k = 0; k < nfrag; ++k) {
            resources.free_ranges[best + k].begin = fragments[k][0];
            resources.free_ranges[best + k].end = fragments[k][1];
        }
    }
    return 1;
}

static int active(void)
{
    if (!RNB_DeviceRequireMode()) return 0;
    return resources.live ? 1 : RNB_DeviceFail(NQ_SST_STATE_ERROR);
}

static int unit(int tmu) { return tmu == RNB_TMU0; }
static int flag(int value) { return value == 0 || value == 1; }
static int mipmap_mode(int value)
{
    return value == RNB_MIPMAP_DISABLE || value == RNB_MIPMAP_NEAREST ||
           value == RNB_MIPMAP_NEAREST_DITHER;
}

static int bias(float value, int *out)
{
    if (!(value >= -8.0f && value <= 7.75f)) return 0;
    *out = (int)(value * 4.0f); /* Signed 4.2, truncation toward zero. */
    return 1;
}

static uint32_t managed_index(rnb_id_t id)
{
    uint32_t index = id & (RNB_MAX_TEXTURES - 1U);
    if (!resources.live || id >= RNB_RAW_HANDLE_BASE ||
        index >= resources.count || !resources.managed[index].info.valid ||
        (id >> ID_BITS) != resources.versions[index]) return NO_SLOT;
    return index;
}

static uint32_t raw_slot(uint32_t address, int insert)
{
    uint32_t i, dead = NO_SLOT, start = ((address >> 3) * 0x9e3779b9U) & (RAW_SLOTS - 1U);
    for (i = 0; i < RAW_SLOTS; ++i) {
        uint32_t slot = (start + i) & (RAW_SLOTS - 1U);
        raw_t *r = &resources.raw[slot];
        if (!r->state) return insert ? (dead == NO_SLOT ? slot : dead) : NO_SLOT;
        if (r->state == 1U && r->payload.allocation.begin == address) return slot;
        if (r->state == 2U && dead == NO_SLOT) dead = slot;
    }
    return insert ? dead : NO_SLOT;
}

static void retire_raw(uint32_t slot)
{
    raw_t *r = &resources.raw[slot];
    uint32_t i;
    if (r->state != 1U) return;
    for (i = r->payload.allocation.begin / 8U; i < r->payload.allocation.end / 8U; ++i)
        if (resources.contents[i] == slot + 1U) resources.contents[i] = 0;
    r->state = 2U; r->payload.loaded = 0;
    if (resources.bound && resources.bound_raw && resources.bound_slot == slot) resources.bound = 0;
}

static void retire_children(const nq_sst_allocation_t *a, uint32_t keep)
{
    uint32_t i;
    for (i = a->begin / 8U; i < a->end / 8U; ++i) {
        uint32_t owner = resources.contents[i];
        if (owner && owner - 1U != keep) retire_raw(owner - 1U);
    }
}

static int raw_parent(const nq_sst_allocation_t *a, uint32_t *parent)
{
    uint32_t i;
    *parent = NO_SLOT;
    for (i = a->begin / 8U; i < a->end / 8U; ++i) {
        uint32_t owner = resources.reservations[i];
        if (owner) {
            const nq_sst_allocation_t *p = &resources.managed[owner - 1U].payload.allocation;
            if (a->begin < p->begin || a->end > p->end) return 0;
            if (*parent != NO_SLOT && *parent != owner - 1U) return 0;
            *parent = owner - 1U;
        }
    }
    return 1;
}

static int reset(void)
{
    if (resources.generation == MAX_GENERATION) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    if (!RNB_Drain()) return 0;
    ++resources.generation;
    resources.cursor = resources.count = resources.retired_count = 0;
    resources.free_count = 0;
    resources.bound = 0;
    memset(resources.managed, 0, sizeof(resources.managed));
    memset(resources.raw, 0, sizeof(resources.raw));
    memset(resources.reservations, 0, sizeof(resources.reservations));
    memset(resources.contents, 0, sizeof(resources.contents));
    return 1;
}

int RNB_ResourcesBegin(void)
{
    if (!reset()) return 0;
    resources.sampler = (sampler_t){0};
    resources.allow_mipmap_dither = 0;
    resources.live = 1;
    return 1;
}

void RNB_ResourcesRetire(void)
{
    uint32_t i;
    resources.bound = resources.live = 0;
    for (i = 0; i < resources.count; ++i) resources.managed[i].info.valid = 0;
}

void RNB_Hint(int hint, uint32_t value)
{
    if (!active()) return;
    if (hint == RNB_HINT_STWHINT) {
        if (value) RNB_DeviceFail(NQ_SST_UNSUPPORTED); /* No independent second TMU. */
        return;
    }
    if (hint == RNB_HINT_ALLOW_MIPMAP_DITHER) {
        if (value > 1U) { RNB_DeviceFail(NQ_SST_INVALID); return; }
        resources.allow_mipmap_dither = (int)value;
        return;
    }
    RNB_DeviceFail(NQ_SST_UNSUPPORTED);
}

rnb_bool_t RNB_TextureResetChecked(void)
{
    return !resources.live || reset();
}
void RNB_TextureReset(void) { (void)RNB_TextureResetChecked(); }
uint32_t RNB_TextureMinimum(int tmu) { (void)tmu; return 0U; }
uint32_t RNB_TextureMaximum(int tmu) { return unit(tmu) ? bank_bytes() - 8U : 0U; }
uint32_t RNB_TextureAvailable(int tmu)
{
    uint32_t freed = 0, i;
    if (!unit(tmu)) return 0;
    if (!resources.live) return bank_bytes();
    for (i = 0; i < resources.free_count; ++i)
        freed += resources.free_ranges[i].end - resources.free_ranges[i].begin;
    return bank_bytes() - resources.cursor + freed;
}

uint32_t RNB_TextureManagedCount(void)
{
    return resources.live ? resources.count - resources.retired_count : 0U;
}

uint32_t RNB_TextureBytes(uint32_t lod_mask, const rnb_texture_info_t *info)
{
    nq_tex_plan_t p;
    nq_sst_storage_t storage;
    descriptor_t d;
    if (!info || lod_mask != RNB_MIPMAPLEVELMASK_BOTH) return 0;
    d = descriptor(info);
    return plan(&d, &p) && !NQ_SST_StoragePlan(&p, &storage) ? storage.bytes : 0U;
}

rnb_id_t RNB_TextureAllocate(int tmu, uint32_t lod_mask, int width, int height,
    int format, int mip_mode, int smallest, int largest, int aspect,
    int clamp_s, int clamp_t, int minimum, int maximum, float lod_bias, int lod_blend)
{
    nq_tex_plan_t p;
    nq_sst_storage_t storage;
    nq_sst_allocation_t a;
    descriptor_t d = {smallest, largest, aspect, format};
    managed_t *m;
    uint32_t begin, i, index, version;
    int q;
    if (!active()) return RNB_NO_TEXTURE;
    if (!unit(tmu) || lod_mask != RNB_MIPMAPLEVELMASK_BOTH || !plan(&d, &p) ||
        width != (int)p.levels[0].width || height != (int)p.levels[0].height ||
        !mipmap_mode(mip_mode) ||
        (mip_mode == RNB_MIPMAP_NEAREST_DITHER && !resources.allow_mipmap_dither) ||
        !flag(clamp_s) || !flag(clamp_t) ||
        !flag(minimum) || !flag(maximum) || !flag(lod_blend) ||
        (lod_blend && (mip_mode != RNB_MIPMAP_NEAREST || smallest == largest)) ||
        !bias(lod_bias, &q)) {
        RNB_DeviceFail(NQ_SST_INVALID); return RNB_NO_TEXTURE;
    }
    if (resources.retired_count)
        index = resources.retired_slots[resources.retired_count - 1U];
    else {
        if (resources.count == RNB_MAX_TEXTURES) return RNB_NO_TEXTURE;
        index = resources.count;
    }
    version = resources.versions[index];
    if (version == MAX_GENERATION) {
        RNB_DeviceFail(NQ_SST_STATE_ERROR);
        return RNB_NO_TEXTURE;
    }
    version = version < resources.generation ? resources.generation : version + 1U;
    if (NQ_SST_StoragePlan(&p, &storage)) { RNB_DeviceFail(NQ_SST_INVALID); return RNB_NO_TEXTURE; }
    if (!free_range_take(&p, &storage, &a)) {
        begin = resources.cursor > BORROW_PREFIX ? resources.cursor : BORROW_PREFIX;
        if (begin < storage.prefix_bytes) begin = storage.prefix_bytes;
        if (begin > bank_bytes() || storage.bytes > bank_bytes() - begin) return RNB_NO_TEXTURE;
        if (!placement(&p, begin, &a)) { RNB_DeviceFail(NQ_SST_INVALID); return RNB_NO_TEXTURE; }
        for (i = a.begin / 8U; i < a.end / 8U; ++i)
            if (resources.contents[i]) return RNB_NO_TEXTURE;
        resources.cursor = a.end;
    }
    if (resources.retired_count)
        --resources.retired_count;
    else
        ++resources.count;
    resources.versions[index] = version;
    m = &resources.managed[index];
    m->payload.desc = d; m->payload.allocation = a; m->payload.loaded = 0;
    m->info.valid = 1; m->info.tmu = tmu; m->info.format = format;
    m->info.lod_min = smallest; m->info.lod_max = largest; m->info.aspect_ratio = aspect;
    m->mip_mode = mip_mode; m->bias = q; m->lod_blend = lod_blend;
    for (i = a.begin / 8U; i < a.end / 8U; ++i) resources.reservations[i] = (uint16_t)(index + 1U);
    return (version << ID_BITS) | index;
}

const rnb_managed_texture_info_t *RNB_TextureInfo(rnb_id_t id)
{
    uint32_t i = managed_index(id);
    return i == NO_SLOT ? 0 : &resources.managed[i].info;
}

rnb_bool_t RNB_TextureAddress(rnb_id_t id, uint32_t *address)
{
    uint32_t i = managed_index(id);
    if (i == NO_SLOT || !address) return 0;
    *address = resources.managed[i].payload.allocation.begin;
    return 1;
}

/* The caller must have drained GPU work referencing the texture first. */
rnb_bool_t RNB_TextureFree(rnb_id_t id)
{
    uint32_t i, index;
    managed_t *m;
    if (!active()) return 0;
    index = managed_index(id);
    if (index == NO_SLOT) { RNB_DeviceFail(NQ_SST_INVALID); return 0; }
    m = &resources.managed[index];
    retire_children(&m->payload.allocation, NO_SLOT);
    for (i = m->payload.allocation.begin / 8U; i < m->payload.allocation.end / 8U; ++i)
        resources.reservations[i] = 0;
    if (resources.bound && !resources.bound_raw && resources.bound_slot == index)
        resources.bound = 0;
    m->info.valid = 0;
    m->payload.loaded = 0;
    resources.retired_slots[resources.retired_count++] = (uint16_t)index;
    free_range_add(m->payload.allocation.begin, m->payload.allocation.end);
    return 1;
}

static int pack(const nq_tex_plan_t *p, const void *pixels, nq_sst_download_t *download)
{
    if (!pixels || NQ_SST_DownloadPack(p, pixels, p->bytes, resources.words, PACK_WORDS, download))
        return RNB_DeviceFail(NQ_SST_INVALID);
    return 1;
}

static int upload(const nq_sst_allocation_t *a, const nq_sst_download_t *download, int mip)
{
    rnb_device_t *device = RNB_DeviceContext();
    nq_sst_upload_io_t io;
    nq_sst_result_t result;
    RNB_RasterInvalidate();
    NQ_SST_DOS_UploadIO(&device->transport, &io);
    if (mip < 0)
        result = NQ_SST_UploadPlacedTexture(&device->gpu, &io, a, download,
                                           resources.words, PACK_WORDS, bank_bytes());
    else
        result = NQ_SST_UploadPlacedMip(&device->gpu, &io, a, download, (uint32_t)mip,
                                      resources.words, PACK_WORDS, bank_bytes());
    return result == NQ_SST_OK ? 1 : RNB_DeviceFail(result);
}

void RNB_ManagedTextureUpload(rnb_id_t id, const void *pixels, const void *ncc_table)
{
    uint32_t i;
    nq_tex_plan_t p;
    nq_sst_download_t download;
    managed_t *m;
    int success;
    if (!active()) return;
    i = managed_index(id);
    if (i == NO_SLOT || ncc_table) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    m = &resources.managed[i];
    if (!plan(&m->payload.desc, &p)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TMU_PACK);
    success = pack(&p, pixels, &download);
    BENCH486_PROFILE_LEAVE ();
    if (!success) return;
    retire_children(&m->payload.allocation, NO_SLOT);
    m->payload.loaded = 0;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TMU_TRANSFER);
    success = upload(&m->payload.allocation, &download, -1);
    BENCH486_PROFILE_LEAVE ();
    if (success) m->payload.loaded = mask(&m->payload.desc);
}

static void raw_upload(uint32_t address, descriptor_t d, int level, const void *pixels)
{
    nq_tex_plan_t p, transferred;
    nq_sst_download_t download;
    nq_sst_allocation_t a;
    uint32_t slot, parent, loaded = 0U, i;
    raw_t *r;
    if (!active()) return;
    slot = raw_slot(address, 1);
    if (slot == NO_SLOT) { RNB_DeviceFail(NQ_SST_STATE_ERROR); return; }
    r = &resources.raw[slot];
    if (level >= 0 && r->state == 1U && r->payload.desc.large == d.large &&
        r->payload.desc.aspect == d.aspect && r->payload.desc.format == d.format) {
        if (d.small < r->payload.desc.small) d.small = r->payload.desc.small;
        loaded = r->payload.loaded;
    }
    if (!plan(&d, &p) || !placement(&p, address, &a) || !raw_parent(&a, &parent)) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    transferred = p;
    if (level >= 0) {
        uint32_t index = (uint32_t)(level - d.large);
        if (NQ_TexturePlan(p.levels[index].width, p.levels[index].height, 1U, p.format, &transferred)) {
            RNB_DeviceFail(NQ_SST_INVALID); return;
        }
    }
    if (!pack(&transferred, pixels, &download)) return;
    if (level >= 0 && NQ_SST_DownloadPlan(&p, &download)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    if (r->state == 1U && !same(&r->payload.desc, &d)) retire_raw(slot);
    retire_children(&a, slot);
    if (parent != NO_SLOT) resources.managed[parent].payload.loaded = 0;
    r->state = 1U; r->payload.desc = d; r->payload.allocation = a;
    r->payload.loaded = level < 0 ? 0U : loaded & ~(1U << level);
    for (i = a.begin / 8U; i < a.end / 8U; ++i) resources.contents[i] = (uint16_t)(slot + 1U);
    if (upload(&a, &download, level < 0 ? -1 : level - d.large))
        r->payload.loaded |= level < 0 ? mask(&d) : 1U << level;
}

void RNB_TextureUpload(int tmu, uint32_t address, uint32_t lod_mask, const rnb_texture_info_t *info)
{
    if (!active()) return;
    if (!unit(tmu) || !info || lod_mask != RNB_MIPMAPLEVELMASK_BOTH) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    raw_upload(address, descriptor(info), -1, info->data);
}

void RNB_TextureUploadLevel(int tmu, uint32_t address, int lod, int largest,
    int aspect, int format, uint32_t lod_mask, const void *pixels)
{
    descriptor_t d = {lod, largest, aspect, format};
    if (!active()) return;
    if (!unit(tmu) || lod_mask != RNB_MIPMAPLEVELMASK_BOTH || largest < 0 || lod < largest || lod > 8) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    raw_upload(address, d, lod, pixels);
}

static void sampling(void)
{
    rnb_texture_binding_t *b = &resources.binding;
    const sampler_t *s = &resources.sampler;
    uint32_t minimum = b->first_lod == 8U ? 31U : b->first_lod * 4U;
    uint32_t maximum = (s->mip_mode ? b->last_lod : b->first_lod) * 4U;
    b->t_lod = (b->t_lod & ~0x3ffffU) | minimum | (maximum << 6) |
               (((uint32_t)s->bias & 63U) << 12);
    b->texture_mode &= ~(6U | NQ_SST_TEXTURE_LOD_DITHER |
                         NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T |
                         NQ_SST_TEXTURE_TRILINEAR);
    if (s->minimum) b->texture_mode |= 2U;
    if (s->maximum) b->texture_mode |= 4U;
    if (s->clamp_s) b->texture_mode |= NQ_SST_TEXTURE_CLAMP_S;
    if (s->clamp_t) b->texture_mode |= NQ_SST_TEXTURE_CLAMP_T;
    if (s->mip_mode == RNB_MIPMAP_NEAREST_DITHER)
        b->texture_mode |= NQ_SST_TEXTURE_LOD_DITHER;
    if (s->lod_blend) b->texture_mode |= NQ_SST_TEXTURE_TRILINEAR;
}

static void bind(payload_t *r, descriptor_t d, uint32_t slot, int raw)
{
    nq_sst_sampling_t sample;
    uint32_t required, geometry;
    int aspect;

    /* A live payload already has a checked shape and format. A source may
     * select a shorter mip prefix, which cannot change either field. */
    if (r->desc.large != d.large || r->desc.aspect != d.aspect || r->desc.format != d.format ||
        d.small < d.large || d.small > r->desc.small) {
        RNB_DeviceFail(NQ_SST_STATE_ERROR); return;
    }
    required = mask(&d);
    if ((r->loaded & required) != required) {
        RNB_DeviceFail(NQ_SST_STATE_ERROR); return;
    }
    if (NQ_SST_SamplingDefault(&sample, r->allocation.base_word, (uint32_t)d.large, 0)) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    /* The admitted aspect is a power-of-two ratio. tLOD encodes its
     * logarithm and a separate S-wider bit. RNB formats are SST-1 codes. */
    aspect = d.aspect - RNB_ASPECT_1x1;
    geometry = aspect < 0 ? (1U << 20) | ((uint32_t)(-aspect) << 21) : (uint32_t)aspect << 21;
    resources.bound = 1; resources.bound_raw = raw; resources.bound_slot = slot;
    resources.bound_mask = required; resources.bound_desc = d;
    resources.binding.base_word = sample.base_word;
    resources.binding.texture_mode = (sample.textureMode & ~TEXTURE_FORMAT_MASK) |
            ((uint32_t)d.format << 8) | NQ_SST_TEXTURE_PERSPECTIVE;
    resources.binding.t_lod = sample.tLOD | geometry;
    resources.binding.first_lod = (uint32_t)d.large;
    resources.binding.last_lod = (uint32_t)d.small;
    resources.binding.uniform_lod8 = d.large == 8;
    sampling();
}

void RNB_TextureSource(int tmu, uint32_t address, uint32_t lod_mask, const rnb_texture_info_t *info)
{
    uint32_t slot;
    descriptor_t d;
    if (!active()) return;
    if (!unit(tmu) || !info || lod_mask != RNB_MIPMAPLEVELMASK_BOTH) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    d = descriptor(info);
    slot = raw_slot(address, 0);
    if (slot == NO_SLOT) { RNB_DeviceFail(NQ_SST_STATE_ERROR); return; }
    if (resources.sampler.mip_mode == RNB_MIPMAP_NEAREST_DITHER &&
            !resources.allow_mipmap_dither) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    if (d.small == d.large || resources.sampler.mip_mode != RNB_MIPMAP_NEAREST)
        resources.sampler.lod_blend = 0;
    bind(&resources.raw[slot].payload, d, slot, 1);
}

void RNB_ManagedTextureSource(rnb_id_t id)
{
    uint32_t i;
    managed_t *m;
    if (!active()) return;
    i = managed_index(id);
    if (i == NO_SLOT) { RNB_DeviceFail(NQ_SST_STATE_ERROR); return; }
    m = &resources.managed[i];
    if (m->mip_mode == RNB_MIPMAP_NEAREST_DITHER &&
            !resources.allow_mipmap_dither) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    resources.sampler.mip_mode = m->mip_mode;
    resources.sampler.bias = m->bias;
    resources.sampler.lod_blend = m->lod_blend;
    bind(&m->payload, m->payload.desc, i, 0);
}

int RNB_TextureBinding(rnb_texture_binding_t *out)
{
    const payload_t *p;
    if (!active()) return 0;
    if (!out || !resources.bound) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    if (resources.bound_raw) {
        if (resources.raw[resources.bound_slot].state != 1U) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
        p = &resources.raw[resources.bound_slot].payload;
    } else p = &resources.managed[resources.bound_slot].payload;
    if ((p->loaded & resources.bound_mask) != resources.bound_mask ||
        p->desc.large != resources.bound_desc.large || p->desc.aspect != resources.bound_desc.aspect ||
        p->desc.format != resources.bound_desc.format) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    *out = resources.binding;
    return 1;
}

void RNB_TextureClamp(int tmu, int s, int t)
{
    if (!active()) return;
    if (!unit(tmu) || !flag(s) || !flag(t)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    resources.sampler.clamp_s = s; resources.sampler.clamp_t = t; sampling();
}
void RNB_TextureFilter(int tmu, int minimum, int maximum)
{
    if (!active()) return;
    if (!unit(tmu) || !flag(minimum) || !flag(maximum)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    resources.sampler.minimum = minimum; resources.sampler.maximum = maximum; sampling();
}
void RNB_TextureLodBias(int tmu, float value)
{
    int q;
    if (!active()) return;
    if (!unit(tmu) || !bias(value, &q)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    resources.sampler.bias = q; sampling();
}
void RNB_TextureMipMode(int tmu, int mode, int blend)
{
    if (!active()) return;
    if (!unit(tmu) || !mipmap_mode(mode) || !flag(blend) ||
        (mode == RNB_MIPMAP_NEAREST_DITHER && !resources.allow_mipmap_dither) ||
        (blend && mode != RNB_MIPMAP_NEAREST)) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    resources.sampler.mip_mode = mode;
    resources.sampler.lod_blend = blend;
    sampling();
}
void RNB_TextureCombinePreset(int tmu, int preset)
{
    if (!active()) return;
    if (!unit(tmu) || preset != RNB_TEXTURECOMBINE_DECAL) RNB_DeviceFail(NQ_SST_UNSUPPORTED);
}
void RNB_TextureCombine(int tmu, int rgb, int rgb_factor, int alpha, int alpha_factor,
    int invert_rgb, int invert_alpha)
{
    (void)tmu; (void)rgb; (void)rgb_factor; (void)alpha; (void)alpha_factor;
    (void)invert_rgb; (void)invert_alpha;
    if (active()) RNB_DeviceFail(NQ_SST_UNSUPPORTED); /* No second TMU in this profile. */
}
void RNB_PaletteUpload(int tmu, int table, const void *palette)
{
    (void)tmu; (void)table; (void)palette;
    if (active()) RNB_DeviceFail(NQ_SST_UNSUPPORTED);
}
void RNB_PaletteUploadPartial(int tmu, int table, const void *palette, int first, int last)
{
    (void)first; (void)last; RNB_PaletteUpload(tmu, table, palette);
}
