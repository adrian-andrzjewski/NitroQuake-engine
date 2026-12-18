/* SPDX-License-Identifier: GPL-2.0-or-later
 * TMU0 texture upload transaction. Uses the existing plan/pack/arena results;
 * no allocation, no capacity probe and no sampling is performed here.
 */
#ifndef NQ_SST_UPLOAD_H
#define NQ_SST_UPLOAD_H

#include "nq_sst.h"
#include "nq_sst_texture.h"
#include "nq_sst_arena.h"

typedef struct {
    void *context;
    int (*mmio_read)(void *context, uint32_t offset, uint32_t *value);
    int (*mmio_write)(void *context, uint32_t offset, uint32_t value);
    int (*tmu_span)(void *context, uint32_t byte_offset,
                    const uint32_t *words, uint32_t count);
    int (*drain)(void *context);
} nq_sst_upload_io_t;

/* Upload one prepared payload into a live arena reservation. Requires an owned
 * CONTROL_READY or MODE_READY device with the TMU link installed. A caller may
 * qualify a 1 MiB or 2 MiB bank profile; size is never detected here. Any IO
 * error quarantines the device and invalidates depth state. No further callback
 * is issued after the first reported error, because it may have followed an
 * effect. The reservation remains logical only; retry only after successful
 * device/TMU shutdown and complete reinitialization.
 * Download metadata is snapshotted before callbacks. The payload words and IO
 * interface remain borrowed and must stay valid and unchanged until return.
 */
nq_sst_result_t NQ_SST_UploadTexture(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io,
    const nq_sst_arena_t *arena, const nq_sst_handle_t *handle,
    const nq_sst_download_t *download, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes);

/* Same transaction for an engine-owned placement outside the logical arena.
 * Validates the complete range, footprint and encoded base against the plan
 * and qualified bank before IO. Caller owns nonoverlap, live generation and
 * drain-before-reuse; success does not establish those lifetime properties.
 * The placement is snapshotted before callbacks. Invalid metadata issues no
 * IO; upload errors have the same quarantine semantics as UploadTexture.
 */
nq_sst_result_t NQ_SST_UploadPlacedTexture(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io, const nq_sst_allocation_t *placement,
    const nq_sst_download_t *download, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes);

/* Upload only parent level mip, preserving the parent's aspect/base geometry
 * even where narrow tails become 1x1. Parent describes the complete canonical
 * chain and placement; words contains ONLY that mip's tightly packed download
 * DWORD rows, starting at index zero. Full metadata/range validation precedes
 * IO; restore/quarantine and borrowed-payload contracts are unchanged. */
nq_sst_result_t NQ_SST_UploadPlacedMip(nq_sst_device_t *device,
    const nq_sst_upload_io_t *io, const nq_sst_allocation_t *placement,
    const nq_sst_download_t *parent, uint32_t mip, const uint32_t *words,
    uint32_t word_capacity, uint32_t qualified_bank_bytes);

#endif
