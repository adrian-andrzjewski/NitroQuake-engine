/* SPDX-License-Identifier: GPL-2.0-or-later
 * SW upload milestone: one deterministic TMU0 transaction with bounded spans.
 * Register facts: SST1 rev1.61 sections 4/5 and V1 field locations.
 */
#include "nq_sst_upload.h"
#include "nq_sst_regs.h"

#define NQ_UP_TLOD 0x304U
#define NQ_UP_TEXBASE 0x30cU
#define NQ_UP_TEXTUREMODE 0x300U
#define NQ_UP_FORMAT_MASK (15U << 8)
#define NQ_UP_SEQ8 (1UL << 31)
#define NQ_UP_TDATA_SWIZZLE (1U << 25)
#define NQ_UP_TDATA_SWAP (1U << 26)
#define NQ_UP_TDIRECT_WRITE (1U << 27)
#define NQ_UP_TRANSFER_MASK (NQ_UP_TDATA_SWIZZLE | NQ_UP_TDATA_SWAP | NQ_UP_TDIRECT_WRITE)
#define NQ_UP_LOD_ODD (1U << 18)
#define NQ_UP_LOD_TSPLIT (1U << 19)
#define NQ_UP_MULTIBASE (1U << 24)
#define NQ_UP_LAYOUT_MASK (NQ_UP_LOD_ODD | NQ_UP_LOD_TSPLIT | \
                           NQ_SST_TLOD_GEOMETRY_MASK | NQ_UP_MULTIBASE)
#define NQ_UP_WINDOW_BYTES 0x200000U

static int same_download(const nq_sst_download_t *actual,
                         const nq_sst_download_t *expected)
{
    uint32_t i;
    if (actual->count != expected->count || actual->words != expected->words ||
        actual->width != expected->width || actual->height != expected->height ||
        actual->first_lod != expected->first_lod || actual->format != expected->format)
        return 0;
    for (i = 0; i < NQ_TEX_MAX_LEVELS; ++i) {
        const nq_sst_download_level_t *a = &actual->levels[i];
        const nq_sst_download_level_t *e = &expected->levels[i];
        if (a->word_offset != e->word_offset || a->row_words != e->row_words ||
            a->rows != e->rows || a->download_offset != e->download_offset)
            return 0;
    }
    return 1;
}

static nq_sst_result_t quarantine(nq_sst_device_t *device)
{
    device->depth_ready = 0;
    device->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    device->state = NQ_SST_FAULT;
    device->last_error = NQ_SST_IO_ERROR;
    return NQ_SST_IO_ERROR;
}

static nq_sst_result_t upload_texture(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io,
    const nq_sst_arena_t *arena, const nq_sst_handle_t *handle,
    const nq_sst_allocation_t *placed, int explicit_placement,
    const nq_sst_download_t *download, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes,
    int single_mip, uint32_t mip)
{
    nq_sst_allocation_t allocation;
    nq_tex_plan_t plan;
    nq_sst_download_t expected;
    nq_sst_storage_t storage;
    nq_tex_result_t tex_status;
    uint32_t i, j, offset, word, required, tlod, saved_tlod, saved_base;
    uint32_t saved_texture_mode, texture_mode, base, base_check, geometry;
    uint32_t first, end, word_base, needed_words;
    if (!device) return NQ_SST_INVALID;
    if (!device->owns_control || !device->tmu_link_owned ||
        (device->state != NQ_SST_CONTROL_READY &&
         device->state != NQ_SST_MODE_READY)) return NQ_SST_STATE_ERROR;

    if (!io || !io->mmio_read || !io->mmio_write || !io->tmu_span || !io->drain)
        return NQ_SST_INVALID;
    if (!download || !words || !download->count || download->count > NQ_TEX_MAX_LEVELS)
        return NQ_SST_INVALID;
    if (qualified_bank_bytes != 0x100000U && qualified_bank_bytes != 0x200000U)
        return NQ_SST_UNSUPPORTED;
    tex_status = NQ_TexturePlan(download->width, download->height, download->count,
                                download->format, &plan);
    if (tex_status != NQ_TEX_OK ||
        NQ_SST_DownloadPlan(&plan, &expected) != NQ_TEX_OK ||
        !same_download(download, &expected)) return NQ_SST_INVALID;
    /* Submit the validated local description. Callbacks must not make later
     * reads depend on mutable caller-owned row counts, offsets or formats. */
    download = &expected;
    if (single_mip && mip >= download->count) return NQ_SST_INVALID;
    first = single_mip ? mip : 0U;
    end = single_mip ? mip + 1U : download->count;
    word_base = single_mip ? download->levels[mip].word_offset : 0U;
    needed_words = single_mip ? download->levels[mip].rows * download->levels[mip].row_words : download->words;
    if (NQ_SST_StoragePlan(&plan, &storage) != NQ_TEX_OK ||
        NQ_SST_TextureGeometryBits16(download->width, download->height,
                                     &geometry) != NQ_TEX_OK)
        return NQ_SST_UNSUPPORTED;
    if (explicit_placement) {
        if (!placed) return NQ_SST_INVALID;
        allocation = *placed;
    } else if (NQ_SST_ArenaResolve(arena, handle, &allocation) != NQ_TEX_OK)
        return NQ_SST_STATE_ERROR;
    if (allocation.begin & 7U || allocation.end <= allocation.begin ||
        allocation.end > qualified_bank_bytes || allocation.end > NQ_UP_WINDOW_BYTES)
        return NQ_SST_INVALID;
    if (allocation.end - allocation.begin != storage.bytes ||
        NQ_SST_TextureBase(&plan, allocation.begin, qualified_bank_bytes,
                             &base_check) != NQ_TEX_OK ||
        allocation.base_word != base_check)
        return NQ_SST_INVALID;
    base = allocation.base_word;
    if (base >= qualified_bank_bytes / 8U) return NQ_SST_INVALID;

    required = 0;
    for (i = 0; i < download->count; ++i) {
        const nq_sst_download_level_t *level = &download->levels[i];
        if (!level->rows || !level->row_words) return NQ_SST_INVALID;
        if ((level->download_offset & 3U) ||
            level->download_offset > NQ_UP_WINDOW_BYTES - 1U ||
            level->rows > (NQ_UP_WINDOW_BYTES - level->download_offset) /
                          NQ_SST_DOWNLOAD_ROW_STRIDE)
            return NQ_SST_INVALID;
        if (level->word_offset > download->words ||
            level->row_words > download->words - level->word_offset)
            return NQ_SST_INVALID;
        if (level->row_words > 0xffffffffU / level->rows) return NQ_SST_INVALID;
        if (level->row_words * level->rows > download->words - level->word_offset)
            return NQ_SST_INVALID;
        if (level->download_offset + level->rows * NQ_SST_DOWNLOAD_ROW_STRIDE >
            NQ_UP_WINDOW_BYTES) return NQ_SST_INVALID;
        if (level->download_offset + level->rows * NQ_SST_DOWNLOAD_ROW_STRIDE >
            required) required = level->download_offset +
                                 level->rows * NQ_SST_DOWNLOAD_ROW_STRIDE;
    }
    if (needed_words > word_capacity || required > NQ_UP_WINDOW_BYTES)
        return NQ_SST_INVALID;

    if (io->drain(io->context)) goto io_failed;
    if (io->mmio_read(io->context, NQ_UP_TEXTUREMODE, &saved_texture_mode) ||
        io->mmio_read(io->context, NQ_UP_TLOD, &saved_tlod) ||
        io->mmio_read(io->context, NQ_UP_TEXBASE, &saved_base)) goto io_failed;
    texture_mode = (saved_texture_mode & ~NQ_UP_FORMAT_MASK) |
                   ((download->format == NQ_TEX_I8 ? 3U :
                     download->format == NQ_TEX_RGB565 ? 10U : 11U) << 8);
    /* Legacy coordinate writes work on all TREX revisions. Do not inherit
     * sequential eight-bit download mode from the previous sampler. */
    if (download->format == NQ_TEX_I8) texture_mode &= ~NQ_UP_SEQ8;
    tlod = (saved_tlod & ~(NQ_UP_TRANSFER_MASK | NQ_UP_LAYOUT_MASK)) | geometry;
    if (io->mmio_write(io->context, NQ_UP_TEXTUREMODE, texture_mode)) goto io_failed;
    if (io->mmio_write(io->context, NQ_UP_TLOD, tlod)) goto io_failed;
    if (io->mmio_write(io->context, NQ_UP_TEXBASE, base)) goto io_failed;

    for (i = first; i < end; ++i) {
        const nq_sst_download_level_t *level = &download->levels[i];
        word = level->word_offset - word_base;
        for (j = 0; j < level->rows; ++j) {
            offset = level->download_offset + j * NQ_SST_DOWNLOAD_ROW_STRIDE;
            if (download->format == NQ_TEX_I8) {
                uint32_t x;
                for (x = 0U; x < level->row_words; ++x)
                    if (io->tmu_span(io->context, offset + x * 8U, words + word + x, 1U))
                        goto io_failed;
            } else if (io->tmu_span(io->context, offset, words + word, level->row_words))
                goto io_failed;
            word += level->row_words;
        }
    }
    if (io->drain(io->context)) goto io_failed;

    if (io->mmio_write(io->context, NQ_UP_TEXBASE, saved_base)) goto io_failed;
    if (io->mmio_write(io->context, NQ_UP_TLOD, saved_tlod)) goto io_failed;
    if (io->mmio_write(io->context, NQ_UP_TEXTUREMODE, saved_texture_mode)) goto io_failed;
    if (io->drain(io->context)) goto io_failed;
    return NQ_SST_OK;

io_failed:
    return quarantine(device);
}

nq_sst_result_t NQ_SST_UploadTexture(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io,
    const nq_sst_arena_t *arena, const nq_sst_handle_t *handle,
    const nq_sst_download_t *download, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes)
{
    return upload_texture(device, io, arena, handle, 0, 0, download, words,
                          word_capacity, qualified_bank_bytes, 0, 0U);
}

nq_sst_result_t NQ_SST_UploadPlacedTexture(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io, const nq_sst_allocation_t *placement,
    const nq_sst_download_t *download, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes)
{
    return upload_texture(device, io, 0, 0, placement, 1, download, words,
                          word_capacity, qualified_bank_bytes, 0, 0U);
}

nq_sst_result_t NQ_SST_UploadPlacedMip(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io, const nq_sst_allocation_t *placement,
    const nq_sst_download_t *parent, uint32_t mip, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes)
{
    return upload_texture(device, io, 0, 0, placement, 1, parent, words,
                          word_capacity, qualified_bank_bytes, 1, mip);
}
