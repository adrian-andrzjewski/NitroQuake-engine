/* SPDX-License-Identifier: GPL-2.0-or-later
 * CPU-side Quake lightmap grid and I8 payload preparation.
 */
#include "r_native_lightmap_layout.h"
#include <string.h>

int R_NativeLightmapBuildIntensityTransfer(const uint8_t *base_palette_rgb,
        const uint8_t *colormap, const uint32_t *source_weights,
        unsigned source_count, unsigned grade_count, uint8_t *transfer)
{
    uint32_t total_weight = 0U;
    unsigned source, grade;

    if (!base_palette_rgb || !colormap || !transfer || !source_count ||
        source_count > 256U || !grade_count || grade_count > 64U)
        return 0;
    for (source = 0U; source < source_count; ++source) {
        uint32_t weight = source_weights ? source_weights[source] : 1U;
        if (weight > R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT - total_weight)
            return 0;
        total_weight += weight;
    }

    for (grade = 0U; grade < grade_count; ++grade) {
        uint32_t dot = 0U, magnitude = 0U;
        uint32_t remainder, fitted = 0U;
        for (source = 0U; source < source_count; ++source) {
            unsigned base_index, target_index, channel;
            uint32_t weight = source_weights ? source_weights[source] : 1U;
            if (!weight) continue;
            base_index = colormap[source];
            target_index = colormap[grade * 256U + source];
            for (channel = 0U; channel < 3U; ++channel) {
                uint32_t base = base_palette_rgb[base_index * 3U + channel];
                uint32_t target = base_palette_rgb[target_index * 3U + channel];
                dot += weight * base * target;
                magnitude += weight * base * base;
            }
        }

        if (!magnitude || dot >= magnitude) {
            transfer[grade] = 255U;
            continue;
        }

        /* Divide dot*255 exactly by magnitude using the eight set bits of
         * 255. Subtract after doubling before adding dot so each intermediate
         * stays below twice the bounded magnitude on the i486. */
        remainder = 0U;
        {
            unsigned bit;
            for (bit = 0U; bit < 8U; ++bit) {
                remainder <<= 1;
                fitted <<= 1;
                if (remainder >= magnitude) {
                    remainder -= magnitude;
                    ++fitted;
                }
                remainder += dot;
                if (remainder >= magnitude) {
                    remainder -= magnitude;
                    ++fitted;
                }
            }
        }
        if (remainder >= (magnitude >> 1) + (magnitude & 1U))
            ++fitted;
        transfer[grade] = (uint8_t)fitted;
    }
    return 1;
}

int R_NativeLightmapBuildTextureSetIntensityTransfer(
        const uint8_t *base_palette_rgb, const uint8_t *colormap,
        const uint8_t *const *texture_pixels,
        const uint32_t *texture_texel_counts, unsigned texture_count,
        unsigned source_count, unsigned grade_count, uint8_t *transfer)
{
    uint32_t histogram[256], weights[256];
    uint8_t fitted[64];
    uint32_t total_texels = 0U, shaded_texels = 0U;
    uint32_t weighted_sources = 0U, weight_budget, scale;
    unsigned texture, source;

    if (!base_palette_rgb || !colormap || !texture_pixels ||
        !texture_texel_counts || !transfer || !texture_count ||
        texture_count > R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT ||
        !source_count || source_count > 256U || !grade_count ||
        grade_count > 64U)
        return 0;

    memset(histogram, 0, sizeof(histogram));
    for (texture = 0U; texture < texture_count; ++texture) {
        uint32_t texel, texels = texture_texel_counts[texture];
        const uint8_t *pixels = texture_pixels[texture];
        if (!pixels || !texels || texels >
                R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT - total_texels)
            return 0;
        total_texels += texels;
        for (texel = 0U; texel < texels; ++texel) {
            unsigned index = pixels[texel];
            if (index >= source_count) continue;
            ++histogram[index];
            ++shaded_texels;
        }
    }
    if (!shaded_texels) return 0;

    for (source = 0U; source < source_count; ++source) {
        weights[source] = histogram[source];
        if (histogram[source]) ++weighted_sources;
    }
    if (!weighted_sources || weighted_sources >=
            R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT)
        return 0;

    weight_budget = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT -
            weighted_sources;
    scale = shaded_texels / weight_budget +
            (shaded_texels % weight_budget != 0U);
    for (source = 0U; source < source_count; ++source) {
        uint32_t weight = histogram[source] / scale;
        if (histogram[source] && !weight) weight = 1U;
        weights[source] = weight;
    }
    if (!R_NativeLightmapBuildIntensityTransfer(base_palette_rgb, colormap,
                weights, source_count, grade_count, fitted))
        return 0;
    memcpy(transfer, fitted, grade_count);
    return 1;
}

int R_NativeLightmapDimensions(int extent_s, int extent_t,
        int *columns, int *rows)
{
    if (!columns || !rows || extent_s < 0 || extent_t < 0 ||
        extent_s > 256 || extent_t > 256)
        return 0;
    *columns = (extent_s >> 4) + 1;
    *rows = (extent_t >> 4) + 1;
    return *columns > 0 && *rows > 0 && *columns <= 18 && *rows <= 18;
}

int R_NativeLightmapTextureSize(int columns, int rows,
        uint32_t *texture_width, uint32_t *texture_height)
{
    uint32_t width = 1U, height = 1U;
    if (columns < 1 || rows < 1 || columns > 18 || rows > 18 ||
        !texture_width || !texture_height)
        return 0;
    while (width < (uint32_t)columns) width <<= 1;
    while (height < (uint32_t)rows) height <<= 1;

    /* Glide supports texture aspect ratios through 8:1. Pad the shorter
     * dimension when the lightmap sample grid is narrower than that limit. */
    if (width > height * 8U) height = width / 8U;
    else if (height > width * 8U) width = height / 8U;
    /* SST-1 Glide uploads even a one- or two-byte I8 row with a dword write.
     * Keep the final row write inside the eight-byte allocation rounding. */
    if ((height - 1U) * width + 4U > ((width * height + 7U) & ~7U))
        width = 4U;

    *texture_width = width;
    *texture_height = height;
    return 1;
}

void R_NativeLightmapPackI8(const unsigned *samples, const uint8_t *transfer,
        uint8_t *pixels, int columns, int rows, int width, int height,
        unsigned grade_count, unsigned colormap_bits)
{
    int y;
    for (y = 0; y < rows; ++y) {
        int x;
        if (transfer) {
            for (x = 0; x < columns; ++x) {
                unsigned grade = samples[x] >> 8;
                pixels[x] = transfer[grade < grade_count ? grade : grade_count - 1U];
            }
        } else {
            const unsigned limit = (255U * 256U) >> (8 - colormap_bits);
            for (x = 0; x < columns; ++x) {
                unsigned shade = samples[x] < limit ? samples[x] : limit;
                unsigned energy = 255U * 256U - (shade << (8 - colormap_bits));
                pixels[x] = (uint8_t)((energy + 128U) >> 8);
            }
        }
        if (columns < width)
            memset(pixels + columns, pixels[columns - 1], width - columns);
        samples += columns;
        pixels += width;
    }
    /* Extend with the already converted and right-padded last row. */
    for (; y < height; ++y) {
        memcpy(pixels, pixels - width, width);
        pixels += width;
    }
}
