/* SPDX-License-Identifier: GPL-2.0-or-later
 * Checked Quake mip conversion, SST1 packing, arena reservation and TMU upload.
 */
#include "r_native_sst_texture.h"
#include <stddef.h>
#include <stdint.h>

#define R_NATIVE_SST_ALIGNOF(type) \
    offsetof(struct { char byte; type value; }, value)

typedef struct {
    const void *pointer;
    uint32_t bytes;
} r_native_sst_texture_span_t;

static int r_native_sst_texture_span(const void *pointer, uint32_t bytes,
        uint32_t alignment)
{
    return pointer && bytes && alignment &&
        (uintptr_t)pointer % alignment == 0U &&
        (uintptr_t)bytes <= UINTPTR_MAX - (uintptr_t)pointer;
}

static int r_native_sst_texture_overlap(const void *a, uint32_t a_bytes,
        const void *b, uint32_t b_bytes)
{
    return (uintptr_t)a < (uintptr_t)b + b_bytes &&
        (uintptr_t)b < (uintptr_t)a + a_bytes;
}

static int r_native_sst_texture_spans_disjoint(
        const r_native_sst_texture_span_t *spans, uint32_t count)
{
    uint32_t i, j;
    for (i = 0U; i < count; ++i)
        for (j = 0U; j < i; ++j)
            if (r_native_sst_texture_overlap(spans[i].pointer, spans[i].bytes,
                        spans[j].pointer, spans[j].bytes))
                return 0;
    return 1;
}

nq_sst_result_t R_NativeSSTTextureUpload(const texture_t *texture,
    uint32_t storage_bytes, const nq_tex_palette_t *palette, int bilinear,
    nq_sst_device_t *device, const nq_sst_upload_io_t *upload_io,
    nq_sst_arena_t *arena, uint32_t qualified_bank_bytes,
    r_native_sst_texture_workspace_t *workspace,
    uint8_t *payload, uint32_t payload_capacity,
    uint32_t *words, uint32_t word_capacity,
    nq_sst_handle_t *handle, nq_sst_sampling_t *sampling)
{
    nq_sst_handle_t reserved;
    nq_sst_allocation_t allocation;
    nq_sst_sampling_t prepared_sampling;
    r_native_sst_texture_span_t spans[11];
    nq_tex_result_t texture_result;
    nq_sst_result_t status;
    uint32_t word_bytes, slot_bytes;

    if (!device || !upload_io || !arena || !workspace || !handle || !sampling ||
        (bilinear != 0 && bilinear != 1) ||
        word_capacity > UINT32_MAX / (uint32_t)sizeof(*words))
        return NQ_SST_INVALID;
    if (qualified_bank_bytes != 0x100000U && qualified_bank_bytes != 0x200000U)
        return NQ_SST_UNSUPPORTED;
    word_bytes = word_capacity * (uint32_t)sizeof(*words);
    if (!r_native_sst_texture_span(texture, storage_bytes,
                R_NATIVE_SST_ALIGNOF(texture_t)) ||
        !r_native_sst_texture_span(palette, sizeof(*palette),
                R_NATIVE_SST_ALIGNOF(nq_tex_palette_t)) ||
        !r_native_sst_texture_span(device, sizeof(*device),
                R_NATIVE_SST_ALIGNOF(nq_sst_device_t)) ||
        !r_native_sst_texture_span(upload_io, sizeof(*upload_io),
                R_NATIVE_SST_ALIGNOF(nq_sst_upload_io_t)) ||
        !r_native_sst_texture_span(arena, sizeof(*arena),
                R_NATIVE_SST_ALIGNOF(nq_sst_arena_t)) ||
        arena->capacity != qualified_bank_bytes || !arena->slot_capacity ||
        arena->slot_capacity > arena->capacity / 8U ||
        arena->slot_capacity > UINT32_MAX / (uint32_t)sizeof(*arena->slots))
        return NQ_SST_INVALID;
    slot_bytes = arena->slot_capacity * (uint32_t)sizeof(*arena->slots);
    if (!r_native_sst_texture_span(arena->slots, slot_bytes,
                R_NATIVE_SST_ALIGNOF(nq_sst_allocation_t)) ||
        !r_native_sst_texture_span(handle, sizeof(*handle),
                R_NATIVE_SST_ALIGNOF(nq_sst_handle_t)) ||
        !r_native_sst_texture_span(sampling, sizeof(*sampling),
                R_NATIVE_SST_ALIGNOF(nq_sst_sampling_t)) ||
        !r_native_sst_texture_span(workspace, sizeof(*workspace),
                R_NATIVE_SST_ALIGNOF(r_native_sst_texture_workspace_t)) ||
        !r_native_sst_texture_span(payload, payload_capacity, 1U) ||
        !r_native_sst_texture_span(words, word_bytes,
                R_NATIVE_SST_ALIGNOF(uint32_t)))
        return NQ_SST_INVALID;

    spans[0].pointer = texture; spans[0].bytes = storage_bytes;
    spans[1].pointer = palette; spans[1].bytes = sizeof(*palette);
    spans[2].pointer = device; spans[2].bytes = sizeof(*device);
    spans[3].pointer = upload_io; spans[3].bytes = sizeof(*upload_io);
    spans[4].pointer = arena; spans[4].bytes = sizeof(*arena);
    spans[5].pointer = arena->slots; spans[5].bytes = slot_bytes;
    spans[6].pointer = workspace; spans[6].bytes = sizeof(*workspace);
    spans[7].pointer = payload; spans[7].bytes = payload_capacity;
    spans[8].pointer = words; spans[8].bytes = word_bytes;
    spans[9].pointer = handle; spans[9].bytes = sizeof(*handle);
    spans[10].pointer = sampling; spans[10].bytes = sizeof(*sampling);
    if (!r_native_sst_texture_spans_disjoint(spans,
                sizeof(spans) / sizeof(spans[0])))
        return NQ_SST_INVALID;
    if (!device->owns_control || !device->tmu_link_owned ||
        (device->state != NQ_SST_CONTROL_READY &&
         device->state != NQ_SST_MODE_READY))
        return NQ_SST_STATE_ERROR;
    if (!upload_io->mmio_read || !upload_io->mmio_write ||
        !upload_io->tmu_span || !upload_io->drain)
        return NQ_SST_INVALID;

    texture_result = R_NativeTexturePrepare(texture, storage_bytes, palette,
            &workspace->conversion, payload, payload_capacity);
    if (texture_result != NQ_TEX_OK) return NQ_SST_INVALID;
    texture_result = NQ_SST_DownloadPack16(&workspace->conversion.plan,
            payload, workspace->conversion.plan.bytes, words, word_capacity,
            &workspace->download);
    if (texture_result != NQ_TEX_OK) return NQ_SST_INVALID;

    status = NQ_SST_SamplingDefault(&prepared_sampling, 0U,
            workspace->download.first_lod, bilinear);
    if (status != NQ_SST_OK) return status;
    status = NQ_SST_SamplingSetGeometry(&prepared_sampling,
            workspace->conversion.plan.levels[0].width,
            workspace->conversion.plan.levels[0].height);
    if (status != NQ_SST_OK) return status;
    status = NQ_SST_SamplingSetFormat(&prepared_sampling,
            workspace->conversion.plan.format);
    if (status != NQ_SST_OK) return status;
    status = NQ_SST_SamplingSetPerspective(&prepared_sampling, 1);
    if (status != NQ_SST_OK) return status;

    texture_result = NQ_SST_ArenaReserve(arena, &workspace->conversion.plan,
            &reserved);
    if (texture_result == NQ_TEX_CAPACITY) return NQ_SST_UNSUPPORTED;
    if (texture_result != NQ_TEX_OK) return NQ_SST_INVALID;
    texture_result = NQ_SST_ArenaResolve(arena, &reserved, &allocation);
    if (texture_result != NQ_TEX_OK) return NQ_SST_STATE_ERROR;
    prepared_sampling.base_word = allocation.base_word;

    status = NQ_SST_UploadTexture(device, upload_io, arena, &reserved,
            &workspace->download, words, word_capacity,
            qualified_bank_bytes);
    if (status != NQ_SST_OK) return status;

    *handle = reserved;
    *sampling = prepared_sampling;
    return NQ_SST_OK;
}
