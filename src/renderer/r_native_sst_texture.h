/* SPDX-License-Identifier: GPL-2.0-or-later
 * Engine bridge from a loaded Quake texture to owned SST-1 TMU0 residency.
 */
#ifndef R_NATIVE_SST_TEXTURE_H
#define R_NATIVE_SST_TEXTURE_H

#include "r_native_texture.h"
#include "native/nq_sst_sampling.h"
#include "native/nq_sst_upload.h"

typedef struct {
    r_native_texture_workspace_t conversion;
    nq_sst_download_t download;
} r_native_sst_texture_workspace_t;

/* Prepare and upload one stable loader-owned Quake texture. The caller owns a
 * live control/mode/TMU session, an initialized 1 or 2 MiB arena and the
 * matching qualified texture-bank profile. Inputs,
 * state, workspace, outputs, payload and packed-DWORD buffers are disjoint;
 * those spans are checked.
 * word_capacity is measured in DWORDs. This function reserves exactly one
 * arena entry; it does not cache, evict, reset or drain texture references.
 * Cache the returned handle by map/load identity and discard it only after a
 * successful GPU drain and arena reset. Outputs remain unchanged on failure.
 * Once reserved, the slot cannot be individually rolled back; any later error
 * requires abandoning the session and resetting only after a successful drain.
 * Reported upload IO errors fault the device.
 */
nq_sst_result_t R_NativeSSTTextureUpload(const texture_t *texture,
    uint32_t storage_bytes, const nq_tex_palette_t *palette, int bilinear,
    nq_sst_device_t *device, const nq_sst_upload_io_t *upload_io,
    nq_sst_arena_t *arena, uint32_t qualified_bank_bytes,
    r_native_sst_texture_workspace_t *workspace,
    uint8_t *payload, uint32_t payload_capacity,
    uint32_t *words, uint32_t word_capacity,
    nq_sst_handle_t *handle, nq_sst_sampling_t *sampling);

#endif
