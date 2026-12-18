/* SPDX-License-Identifier: GPL-2.0-or-later
 * CPU-only compact lightmap sizing and I8 payload conversion.
 */
#ifndef R_NATIVE_LIGHTMAP_LAYOUT_H
#define R_NATIVE_LIGHTMAP_LAYOUT_H

#include <stdint.h>

/* Total fit weight is bounded so 8-bit RGB sums and the doubled/added
 * intermediates in the exact eight-step divider stay inside uint32_t on i486. */
#define R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT 8192U
#define R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT 128U
#define R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT (4U * 1024U * 1024U)

/* Convert Quake surface extents to the bounded 16-texel lightmap grid. */
int R_NativeLightmapDimensions(int extent_s, int extent_t,
        int *columns, int *rows);

/* Choose power-of-two storage satisfying Glide's 8:1 shape limit and the
 * dword-tail write bound used by the SST-1 I8 upload path. */
int R_NativeLightmapTextureSize(int columns, int rows,
        uint32_t *texture_width, uint32_t *texture_height);

/* Build Quake's scalar I8 approximation of its index-dependent colormap.
 * source_weights may be NULL for an unweighted fit. Weighted inputs are
 * bounded by R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT. The maximum RGB sum is
 * 1,598,054,400; doubled remainders and the post-subtraction remainder plus
 * dot stay below UINT32_MAX. grade_count is at most Quake's 64 lighting grades. */
int R_NativeLightmapBuildIntensityTransfer(const uint8_t *base_palette_rgb,
        const uint8_t *colormap, const uint32_t *source_weights,
        unsigned source_count, unsigned grade_count, uint8_t *transfer);

/* Fit one transfer to a bounded set of mip-0 indexed textures. Their shaded
 * index histograms are combined so animation frames can share one stable
 * lightmap curve. Indices >= source_count do not contribute. */
int R_NativeLightmapBuildTextureSetIntensityTransfer(
        const uint8_t *base_palette_rgb, const uint8_t *colormap,
        const uint8_t *const *texture_pixels,
        const uint32_t *texture_texel_counts, unsigned texture_count,
        unsigned source_count, unsigned grade_count, uint8_t *transfer);

/* Pack Quake's lightmap samples into the selected I8 grade transfer. The
 * caller supplies Quake's grade count and VID_CBITS to keep this CPU helper
 * independent of the renderer globals. */
void R_NativeLightmapPackI8(const unsigned *samples, const uint8_t *transfer,
        uint8_t *pixels, int columns, int rows, int width, int height,
        unsigned grade_count, unsigned colormap_bits);

#endif
