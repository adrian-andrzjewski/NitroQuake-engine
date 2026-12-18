/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned CPU preparation of SST1 TMU0 download transactions. No device IO.
 */
#ifndef NQ_SST_TEXTURE_H
#define NQ_SST_TEXTURE_H
#include "nq_texture.h"

#define NQ_SST_DOWNLOAD_ROW_STRIDE 512U
#define NQ_SST_TLOD_GEOMETRY_MASK ((1U << 20) | (3U << 21))
/* SST-1 texBaseAddr stores 8-byte units in a 19-bit field. The supported
 * 2 MiB single-bank profile therefore ends at word address 0x3ffff. */
#define NQ_SST_TEXBASE_MAX_2MIB_WORD 0x3ffffU
typedef struct {
    uint32_t word_offset, row_words, rows, download_offset;
} nq_sst_download_level_t;
typedef struct {
    uint32_t count, words;
    uint32_t width, height, first_lod;
    nq_tex_format_t format;
    nq_sst_download_level_t levels[NQ_TEX_MAX_LEVELS];
} nq_sst_download_t;

/* Validate a canonical host plan and describe packed DWORD download rows.
 * RGB565/ARGB1555 only. TMU0, unsplit LODs, ordinary coordinate downloads;
 * direct writes and byte/word swapping must be disabled by the future caller.
 * download_offset + row*ROW_STRIDE is relative to the TMU0 download window,
 * not linear VRAM. Row sources are words + word_offset + row*row_words.
 * This does not determine VRAM allocation, texBaseAddr, timing or readiness.
 * Unused descriptors are zero. Output is unchanged on failure and must not
 * overlap the input plan. All declared objects must have valid backing storage.
 */
nq_tex_result_t NQ_SST_DownloadPlan16(const nq_tex_plan_t *host, nq_sst_download_t *output);

/* Pack a complete supplied canonical host payload once, before submission.
 * Input bytes may be unaligned; DWORD output must be aligned. Little-endian
 * texel pairs become numeric DWORDs. A one-texel-wide row has zero upper half;
 * no neighboring row/tail bytes are read. Output layout matches Plan16.
 * All plan/spans/capacities/aliases are checked before either output is changed.
 * Outputs must be disjoint from each other, metadata and payload. Capacities
 * are bytes for payload and DWORDS for words; unused output tail is unchanged.
 * No heap, MMIO, missing mip generation, native allocation or texture capability.
 */
nq_tex_result_t NQ_SST_DownloadPack16(const nq_tex_plan_t *host,
    const uint8_t *payload, uint32_t payload_bytes, uint32_t *words,
    uint32_t word_capacity, nq_sst_download_t *output);

typedef struct { uint32_t offset, bytes; } nq_sst_storage_level_t;
typedef struct {
    uint32_t count, bytes, prefix_bytes, first_lod, last_lod;
    nq_sst_storage_level_t levels[NQ_TEX_MAX_LEVELS];
} nq_sst_storage_t;
typedef struct {
    uint32_t begin, end;
    int32_t virtual_base_bytes;
} nq_sst_placement_t;

/* Return the SST-1 tLOD s-wider/aspect bits for canonical power-of-two
 * dimensions accepted by NQ_TexturePlan. Output is unchanged on failure. */
nq_tex_result_t NQ_SST_TextureGeometryBits16(uint32_t width, uint32_t height,
    uint32_t *output);

/* SST-1 rev1.61 single-bank storage profile for RGB565/ARGB1555, aspect ratios
 * through 8:1 in either orientation, unsplit LODs. Per-level native footprints
 * follow the section 8 16-bit texture-size table, including the padded narrow
 * 4:1/8:1 tails; they are distinct from CPU payload and download addresses.
 * prefix_bytes counts skipped virtual LODs; these are not allocated.
 * Unused descriptors are zero. No base register is encoded. The table's
 * 4x1/8x1 footprints disagree with MAME's implementation and remain physically
 * unqualified. All supplied levels must be canonical. Output is unchanged on
 * failure and may not overlap host. Caller owns valid backing objects/inputs.
 */
nq_tex_result_t NQ_SST_StoragePlan16(const nq_tex_plan_t *host, nq_sst_storage_t *output);

/* Validate a caller-chosen [begin,end) within ONE qualified 1 or 2 MiB bank
 * starting at zero. begin must be eight-byte aligned. Capacity is supplied,
 * not probed, and must describe the caller's established hardware profile.
 * virtual_base_bytes + prefix_bytes == begin; it may be negative and is NOT
 * an encoded texBaseAddr value. Output unchanged on failure; no host overlap.
 * This reserves nothing: allocator ownership, in-flight lifetime, device setup,
 * register encoding and sampling require separate integration/qualification.
 */
nq_tex_result_t NQ_SST_PlaceTexture16(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, nq_sst_placement_t *output);

/* CPU-only single-base encoding for the same restricted storage profile.
 * Validates placement, then returns its NONNEGATIVE virtual base in eight-byte
 * units. A negative virtual base rejects INVALID: no wrapping mask is chosen.
 * The entire allocation must fit a caller-qualified 1/2 MiB bank at zero;
 * the encoded word fits the 19-bit texBaseAddr field. Unsplit LODs and
 * single-base addressing only. No register write, allocation or TMU readiness.
 * Output must be DWORD aligned, disjoint from host, and remains unchanged on
 * every failure. Caller owns valid backing objects and stable inputs.
 */
nq_tex_result_t NQ_SST_TextureBase16(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, uint32_t *output);

/* Format-aware counterparts admit RGB565, ARGB1555 and raw I8, never INDEX8.
 * Download rows pack four I8 bytes per DWORD, zero-padding only the final
 * partial word without reading beyond that row. The legacy coordinate
 * download aperture advances by EIGHT bytes per I8 DWORD (seq_8_downld=0),
 * versus four bytes for 16-bit formats. Row and LOD strides are unchanged.
 * Storage uses half of each documented 16-bit native footprint for I8.
 * Four-byte tail levels share an eight-byte unit. A leading partial unit
 * appears in levels[0].offset, prefix_bytes is the aligned base displacement,
 * and bytes includes final eight-byte allocation rounding. In particular a
 * standalone 1x1 I8 level reserves eight bytes and resides at offset four.
 * Existing validation, overlap, capacity and unchanged-on-failure contracts
 * apply. The 16-suffixed entry points retain their 16-bit-only contract. */
nq_tex_result_t NQ_SST_DownloadPlan(const nq_tex_plan_t *host, nq_sst_download_t *output);
nq_tex_result_t NQ_SST_DownloadPack(const nq_tex_plan_t *host,
    const uint8_t *payload, uint32_t payload_bytes, uint32_t *words,
    uint32_t word_capacity, nq_sst_download_t *output);
nq_tex_result_t NQ_SST_StoragePlan(const nq_tex_plan_t *host, nq_sst_storage_t *output);
nq_tex_result_t NQ_SST_PlaceTexture(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, nq_sst_placement_t *output);
nq_tex_result_t NQ_SST_TextureBase(const nq_tex_plan_t *host, uint32_t begin,
    uint32_t capacity, uint32_t *output);
#endif
