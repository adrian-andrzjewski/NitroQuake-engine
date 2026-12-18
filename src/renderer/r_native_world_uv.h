/* SPDX-License-Identifier: GPL-2.0-or-later
 * Quake texel coordinates and Glide's long-axis-normalized world UV domain.
 */
#ifndef R_NATIVE_WORLD_UV_H
#define R_NATIVE_WORLD_UV_H

#include <stdint.h>

#define R_NATIVE_WORLD_TEXTURE_CROP_MAX 256U

typedef struct {
    uint32_t source_x, source_y;
    uint32_t width, height;
    int cropped;
} r_native_world_texture_view_t;

static int r_native_world_texture_power_of_two(uint32_t value)
{
    return value && !(value & (value - 1U));
}

static int r_native_world_texture_crop_extent(int32_t extent,
        uint32_t source_dimension, uint32_t source_origin,
        uint32_t *dimension)
{
    uint32_t needed, value;
    /* A face spanning 256 texels needs the following source texel as a
     * bilinear border, which cannot fit in an SST-1 texture. */
    if (!dimension || extent < 0 || extent >= (int32_t)R_NATIVE_WORLD_TEXTURE_CROP_MAX)
        return 0;
    needed = (uint32_t)extent + 1U;
    if ((uint32_t)extent == source_dimension && source_origin == 0U)
        needed = (uint32_t)extent;
    value = 16U;
    while (value < needed && value < R_NATIVE_WORLD_TEXTURE_CROP_MAX)
        value <<= 1;
    if (value < needed) return 0;
    *dimension = value;
    return 1;
}

/* SST-1 samples power-of-two textures up to 256 texels per axis. For a
 * larger/non-power-of-two BSP texture, expose the face-local source window
 * as a legal repeating crop. Quake's texturemins are multiples of 16, so
 * all four source mip levels have integral crop origins. */
static int r_native_world_texture_view(uint32_t source_width,
        uint32_t source_height, int32_t min_s, int32_t min_t,
        int32_t extent_s, int32_t extent_t,
        r_native_world_texture_view_t *view)
{
    uint32_t larger, smaller, width, height;
    int32_t remainder;
    if (!view || source_width < 16U || source_height < 16U ||
        source_width > 4096U || source_height > 4096U)
        return 0;
    if (source_width <= R_NATIVE_WORLD_TEXTURE_CROP_MAX &&
        source_height <= R_NATIVE_WORLD_TEXTURE_CROP_MAX &&
        r_native_world_texture_power_of_two(source_width) &&
        r_native_world_texture_power_of_two(source_height)) {
        larger = source_width > source_height ? source_width : source_height;
        smaller = source_width > source_height ? source_height : source_width;
        if (larger <= smaller * 8U) {
            view->source_x = 0U;
            view->source_y = 0U;
            view->width = source_width;
            view->height = source_height;
            view->cropped = 0;
            return 1;
        }
    }
    if (source_width % 8U || source_height % 8U ||
        min_s % 8 != 0 || min_t % 8 != 0)
        return 0;
    remainder = min_s % (int32_t)source_width;
    if (remainder < 0) remainder += (int32_t)source_width;
    view->source_x = (uint32_t)remainder;
    remainder = min_t % (int32_t)source_height;
    if (remainder < 0) remainder += (int32_t)source_height;
    view->source_y = (uint32_t)remainder;
    if (!r_native_world_texture_crop_extent(extent_s, source_width,
            view->source_x, &width) ||
        !r_native_world_texture_crop_extent(extent_t, source_height,
            view->source_y, &height))
        return 0;
    larger = width > height ? width : height;
    smaller = width > height ? height : width;
    if (larger > smaller * 8U) return 0;
    /* A complete power-of-two source axis can use the TMU's wrap.
     * Share its unrotated upload and restore the face phase at draw time. */
    if (width == source_width) view->source_x = 0U;
    if (height == source_height) view->source_y = 0U;
    view->width = width;
    view->height = height;
    view->cropped = 1;
    return 1;
}

/* SST-1's long texture axis spans 256 Glide units at LOD0. The short axis
 * spans proportionally fewer units according to the texture aspect ratio.
 * Return the reciprocal factors together so producer and inverse consumers
 * use the same aspect convention. Either output may be omitted. */
static int r_native_world_uv_scale(uint32_t width, uint32_t height,
        double *texel_to_glide, double *glide_to_texel)
{
    uint32_t long_axis;
    if (!width || !height || (!texel_to_glide && !glide_to_texel)) return 0;
    long_axis = width > height ? width : height;
    if (texel_to_glide) *texel_to_glide = 256.0 / (double)long_axis;
    if (glide_to_texel) *glide_to_texel = (double)long_axis / 256.0;
    return 1;
}

#endif
