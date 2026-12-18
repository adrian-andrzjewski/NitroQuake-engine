/* SPDX-License-Identifier: GPL-2.0-or-later
 * Checked bridge from loaded Quake mip textures to owned native payloads.
 */
#ifndef R_NATIVE_TEXTURE_H
#define R_NATIVE_TEXTURE_H
#include "r_native_bsp.h"
#include "native/nq_texture.h"

typedef struct {
    nq_tex_plan_t plan;
    nq_tex_table_t table;
    nq_tex_source_t levels[MIPLEVELS];
} r_native_texture_workspace_t;

/* Convert one stable, loader-produced Quake texture_t allocation. storage_bytes
 * must be the exact allocation extent; the loader stores four contiguous
 * indexed mip levels immediately after texture_t. Opaque names become RGB565;
 * '{' textures use palette index 255 as transparent ARGB1555. Palette data is
 * the unshifted 256xRGB Quake base palette. Output is a canonical host mip
 * payload, not a TMU address/layout and not an upload. No allocation or cache
 * retention occurs. On failure output bytes are unchanged. The caller keeps
 * the texture, palette, workspace and output live and disjoint for the call.
 */
nq_tex_result_t R_NativeTexturePrepare(const texture_t *texture,
    uint32_t storage_bytes, const nq_tex_palette_t *palette,
    r_native_texture_workspace_t *workspace, uint8_t *output,
    uint32_t output_capacity);

/* Fill a prepared four-level power-of-two mip payload with one diagnostic
 * label per level. bytes_per_texel is 1 for P8 labels or 2 for little-endian
 * RGB565 labels. Capacity is checked before any output byte is changed. */
int R_NativeTextureFillMipLabels(uint8_t *output, uint32_t output_capacity,
    uint32_t width, uint32_t height, uint32_t bytes_per_texel,
    const uint16_t labels[MIPLEVELS]);

/* Prepare a four-level fullbright mask for a power-of-two region of a loaded
 * Quake texture, nearest-scaled to the requested target. Source mip dimensions
 * may be non-power-of-two; each crop origin wraps at that mip's exact extent.
 * INDEX8 emits source palette indices for P8/chromakey use; ARGB1555 is the
 * color-alpha fallback. Classification uses original indices, and a masked
 * texture's transparent index is omitted. On failure, output and has_texels
 * are unchanged. */
nq_tex_result_t R_NativeTexturePrepareFullbright(
    const texture_t *texture, uint32_t storage_bytes,
    const nq_tex_palette_t *palette,
    const nq_tex_translation_t *translation, nq_tex_format_t output_format,
    int transparent_index,
    uint32_t source_x, uint32_t source_y,
    uint32_t source_region_width, uint32_t source_region_height,
    uint32_t target_width, uint32_t target_height,
    r_native_texture_workspace_t *workspace, uint8_t *output,
    uint32_t output_capacity, int *has_texels);

#endif
