/* SPDX-License-Identifier: GPL-2.0-or-later
 * Independently written packing from SST1 rev1.61 sections 8/5.53 numeric facts.
 * No vendor SDK, header, table or implementation imported. Vendor initializer
 * source exposure during earlier research is disclosed in port-origins.json;
 * this is not a clean-room claim. No device initialization is implemented.
 */
#include "nq_sst_texture.h"

static int span(const void *p, uint32_t bytes)
{
    return p && bytes && (uintptr_t)bytes <= UINTPTR_MAX - (uintptr_t)p;
}
/* Only after both exclusive ends have passed span(). */
static int overlap(const void *a, uint32_t an, const void *b, uint32_t bn)
{
    return (uintptr_t)a < (uintptr_t)b + bn && (uintptr_t)b < (uintptr_t)a + an;
}

nq_tex_result_t NQ_SST_TextureGeometryBits16(uint32_t width, uint32_t height,
    uint32_t *output)
{
    nq_tex_plan_t plan;
    uint32_t wider, narrower, ratio, aspect = 0U, bits;
    if (!span(output, sizeof(*output)) || ((uintptr_t)output & 3U))
        return NQ_TEX_INVALID;
    if (NQ_TexturePlan(width, height, 1U, NQ_TEX_RGB565, &plan) != NQ_TEX_OK)
        return NQ_TEX_INVALID;
    wider = width > height ? width : height;
    narrower = width > height ? height : width;
    ratio = wider / narrower;
    while (ratio > 1U) {
        if (ratio & 1U) return NQ_TEX_INVALID;
        ratio >>= 1;
        ++aspect;
    }
    if (aspect > 3U) return NQ_TEX_INVALID;
    bits = ((width > height) ? (1U << 20) : 0U) | (aspect << 21);
    *output = bits;
    return NQ_TEX_OK;
}

nq_tex_result_t NQ_SST_DownloadPlan(const nq_tex_plan_t *host, nq_sst_download_t *output)
{
    nq_tex_plan_t checked;
    nq_sst_download_t result = {0};
    uint32_t i, maximum, lod = 0;
    if (!span(host, sizeof(*host)) || !span(output, sizeof(*output))) return NQ_TEX_INVALID;
    if (overlap(host, sizeof(*host), output, sizeof(*output))) return NQ_TEX_OVERLAP;
    if ((host->format != NQ_TEX_RGB565 && host->format != NQ_TEX_ARGB1555 &&
         host->format != NQ_TEX_I8) ||
        NQ_TexturePlan(host->levels[0].width, host->levels[0].height,
            host->count, host->format, &checked) != NQ_TEX_OK ||
        host->bytes != checked.bytes) return NQ_TEX_INVALID;
    maximum = checked.levels[0].width > checked.levels[0].height ?
        checked.levels[0].width : checked.levels[0].height;
    for (i = 256; i > maximum; i >>= 1) ++lod;
    result.width = checked.levels[0].width;
    result.height = checked.levels[0].height;
    result.first_lod = lod;
    result.format = checked.format;
    for (i = 0; i < checked.count; ++i) {
        const nq_tex_level_t *a = &host->levels[i], *b = &checked.levels[i];
        nq_sst_download_level_t *level = &result.levels[i];
        if (a->width != b->width || a->height != b->height ||
            a->offset != b->offset || a->bytes != b->bytes) return NQ_TEX_INVALID;
        level->word_offset = result.words;
        level->row_words = (b->width * (host->format == NQ_TEX_I8 ? 1U : 2U) + 3U) / 4U;
        level->rows = b->height;
        level->download_offset = (lod + i) << 17;
        result.words += level->row_words * level->rows;
    }
    result.count = checked.count;
    *output = result;
    return NQ_TEX_OK;
}

nq_tex_result_t NQ_SST_DownloadPack(const nq_tex_plan_t *host,
    const uint8_t *payload, uint32_t payload_bytes, uint32_t *words,
    uint32_t word_capacity, nq_sst_download_t *output)
{
    nq_sst_download_t checked;
    uint32_t bytes, i, y, x, n = 0;
    nq_tex_result_t status = NQ_SST_DownloadPlan(host, &checked);
    if (status != NQ_TEX_OK) return status;
    bytes = checked.words * 4U; /* Canonical shape bounds this below 175 KiB. */
    if (!span(output, sizeof(*output)) || !span(payload, host->bytes) ||
        !span(words, bytes) || ((uintptr_t)words & 3U)) return NQ_TEX_INVALID;
    if (payload_bytes < host->bytes || word_capacity < checked.words) return NQ_TEX_CAPACITY;
    if (overlap(words, bytes, output, sizeof(*output)) ||
        overlap(words, bytes, host, sizeof(*host)) ||
        overlap(words, bytes, payload, host->bytes) ||
        overlap(output, sizeof(*output), host, sizeof(*host)) ||
        overlap(output, sizeof(*output), payload, host->bytes)) return NQ_TEX_OVERLAP;
    for (i = 0; i < host->count; ++i) {
        const uint8_t *source = payload + host->levels[i].offset;
        for (y = 0; y < checked.levels[i].rows; ++y)
            for (x = 0; x < checked.levels[i].row_words; ++x) {
                uint32_t value;
                if (host->format == NQ_TEX_I8) {
                    uint32_t remaining = host->levels[i].width - x * 4U;
                    uint32_t byte, count = remaining < 4U ? remaining : 4U;
                    value = 0U;
                    for (byte = 0U; byte < count; ++byte)
                        value |= (uint32_t)*source++ << (byte * 8U);
                } else {
                    value = (uint32_t)source[0] | ((uint32_t)source[1] << 8);
                    source += 2;
                    if (host->levels[i].width > 1U) {
                        value |= (uint32_t)source[0] << 16 | (uint32_t)source[1] << 24;
                        source += 2;
                    }
                }
                words[n++] = value;
            }
    }
    *output = checked;
    return NQ_TEX_OK;
}

/* SST-1 rev1.61 section 8, 16-bit texture-size table, in 8-byte units.
 * Rows are LOD 0..8; columns are aspect 1:1, 2:1, 4:1, 8:1. The final
 * narrow levels intentionally exceed their logical texel byte count for the
 * 4:1 and 8:1 profiles. Keep these reserved footprints distinct from the
 * tightly packed CPU payload and the per-LOD download aperture.
 */
static const uint8_t sst1_mip_size_log2_units[4][9] = {
    {14U, 12U, 10U, 8U, 6U, 4U, 2U, 0U, 0U},
    {13U, 11U, 9U, 7U, 5U, 3U, 1U, 0U, 0U},
    {12U, 10U, 8U, 6U, 4U, 2U, 1U, 0U, 0U},
    {11U, 9U, 7U, 5U, 3U, 2U, 1U, 0U, 0U}
};

static uint32_t sst1_mip_storage_bytes(uint32_t aspect, uint32_t lod)
{
    return 8U << sst1_mip_size_log2_units[aspect][lod];
}

nq_tex_result_t NQ_SST_StoragePlan(const nq_tex_plan_t *host, nq_sst_storage_t *output)
{
    nq_sst_download_t checked;
    nq_sst_storage_t result = {0};
    nq_tex_result_t status;
    uint32_t i, width, height, wider, narrower, ratio, aspect = 0U, lod;
    if (!span(output, sizeof(*output))) return NQ_TEX_INVALID;
    status = NQ_SST_DownloadPlan(host, &checked);
    if (status != NQ_TEX_OK) return status;
    if (overlap(host, sizeof(*host), output, sizeof(*output))) return NQ_TEX_OVERLAP;
    width = host->levels[0].width; height = host->levels[0].height;
    wider = width > height ? width : height;
    narrower = width > height ? height : width;
    ratio = wider / narrower;
    while (ratio > 1U) {
        if (ratio & 1U) return NQ_TEX_INVALID;
        ratio >>= 1;
        ++aspect;
    }
    if (aspect > 3U) return NQ_TEX_INVALID;
    result.count = checked.count;
    result.first_lod = checked.first_lod;
    result.last_lod = result.first_lod + result.count - 1U;
    if (result.last_lod > 8U) return NQ_TEX_INVALID;
    for (lod = 0U; lod < result.first_lod; ++lod)
        result.prefix_bytes += sst1_mip_storage_bytes(aspect, lod);
    if (host->format == NQ_TEX_I8) {
        result.prefix_bytes /= 2U;
        /* A lone LOD8 starts in the upper half of its eight-byte unit.
         * Reserve that leading half so the encoded base stays aligned. */
        result.bytes = result.prefix_bytes & 7U;
        result.prefix_bytes &= ~7U;
    }
    for (i = 0; i < result.count; ++i) {
        result.levels[i].offset = result.bytes;
        result.levels[i].bytes = sst1_mip_storage_bytes(aspect, result.first_lod + i);
        if (host->format == NQ_TEX_I8) result.levels[i].bytes /= 2U;
        result.bytes += result.levels[i].bytes;
    }
    result.bytes = (result.bytes + 7U) & ~7U;
    *output = result;
    return NQ_TEX_OK;
}

nq_tex_result_t NQ_SST_PlaceTexture(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, nq_sst_placement_t *output)
{
    nq_sst_storage_t storage;
    nq_sst_placement_t result;
    nq_tex_result_t status;
    if (!span(host, sizeof(*host)) || !span(output, sizeof(*output))) return NQ_TEX_INVALID;
    if (overlap(host, sizeof(*host), output, sizeof(*output))) return NQ_TEX_OVERLAP;
    if ((begin & 7U) || (capacity != 0x100000UL && capacity != 0x200000UL)) return NQ_TEX_INVALID;
    status = NQ_SST_StoragePlan(host, &storage);
    if (status != NQ_TEX_OK) return status;
    if (begin > capacity || storage.bytes > capacity - begin) return NQ_TEX_CAPACITY;
    result.begin = begin; result.end = begin + storage.bytes;
    /* Both operands fit int32_t under the validated single-bank profile. */
    result.virtual_base_bytes = (int32_t)begin - (int32_t)storage.prefix_bytes;
    *output = result;
    return NQ_TEX_OK;
}

nq_tex_result_t NQ_SST_TextureBase(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, uint32_t *output)
{
    nq_sst_placement_t placed;
    nq_tex_result_t status;
    if (!span(host, sizeof(*host)) || !span(output, sizeof(*output)) ||
        ((uintptr_t)output & 3U)) return NQ_TEX_INVALID;
    if (overlap(host, sizeof(*host), output, sizeof(*output))) return NQ_TEX_OVERLAP;
    status = NQ_SST_PlaceTexture(host, begin, capacity, &placed);
    if (status != NQ_TEX_OK) return status;
    if (placed.virtual_base_bytes < 0) return NQ_TEX_INVALID;
    /* No truncating mask: validated placement bounds this below 2 MiB. */
    *output = (uint32_t)placed.virtual_base_bytes / 8U;
    return NQ_TEX_OK;
}

/* Preserve the original 16-bit API and its rejection of byte formats. */
static int host_is_16(const nq_tex_plan_t *host)
{
    return span(host, sizeof(*host)) &&
        (host->format == NQ_TEX_RGB565 || host->format == NQ_TEX_ARGB1555);
}
nq_tex_result_t NQ_SST_DownloadPlan16(const nq_tex_plan_t *host, nq_sst_download_t *output)
{
    return host_is_16(host) ? NQ_SST_DownloadPlan(host, output) : NQ_TEX_INVALID;
}
nq_tex_result_t NQ_SST_DownloadPack16(const nq_tex_plan_t *host,
    const uint8_t *payload, uint32_t payload_bytes, uint32_t *words,
    uint32_t word_capacity, nq_sst_download_t *output)
{
    return host_is_16(host) ? NQ_SST_DownloadPack(host, payload, payload_bytes,
            words, word_capacity, output) : NQ_TEX_INVALID;
}
nq_tex_result_t NQ_SST_StoragePlan16(const nq_tex_plan_t *host, nq_sst_storage_t *output)
{
    return host_is_16(host) ? NQ_SST_StoragePlan(host, output) : NQ_TEX_INVALID;
}
nq_tex_result_t NQ_SST_PlaceTexture16(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, nq_sst_placement_t *output)
{
    return host_is_16(host) ? NQ_SST_PlaceTexture(host, begin, capacity, output) : NQ_TEX_INVALID;
}
nq_tex_result_t NQ_SST_TextureBase16(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, uint32_t *output)
{
    return host_is_16(host) ? NQ_SST_TextureBase(host, begin, capacity, output) : NQ_TEX_INVALID;
}
