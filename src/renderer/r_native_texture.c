/* SPDX-License-Identifier: GPL-2.0-or-later
 * Checked conversion of actual loaded Quake mip texture layouts.
 */
#include "r_native_texture.h"
#include "tests/bench486/bench486_profile.h"
#include <stddef.h>
#include <limits.h>
#include <string.h>

#define R_NATIVE_ALIGNOF(type) offsetof(struct { char byte; type value; }, value)
#define R_NATIVE_TEXTURE_LEVELS 4U

typedef char native_texture_has_four_mips[(MIPLEVELS == R_NATIVE_TEXTURE_LEVELS) ? 1 : -1];

static int native_texture_span(const void *pointer, uint32_t bytes)
{
    return pointer && bytes &&
        (uintptr_t)bytes <= UINTPTR_MAX - (uintptr_t)pointer;
}

static int native_texture_overlap(const void *a, uint32_t a_bytes,
    const void *b, uint32_t b_bytes)
{
    return (uintptr_t)a < (uintptr_t)b + b_bytes &&
        (uintptr_t)b < (uintptr_t)a + a_bytes;
}

nq_tex_result_t R_NativeTexturePrepare(const texture_t *texture,
    uint32_t storage_bytes, const nq_tex_palette_t *palette,
    r_native_texture_workspace_t *workspace, uint8_t *output,
    uint32_t output_capacity)
{
    uint32_t width, height, level, source_bytes, expected_bytes;
    nq_tex_format_t format;
    int transparent_index;
    nq_tex_result_t result;

    if (!native_texture_span(texture, sizeof(*texture)) ||
        !native_texture_span(texture, storage_bytes) ||
        !native_texture_span(palette, sizeof(*palette)) ||
        !native_texture_span(workspace, sizeof(*workspace)) ||
        !native_texture_span(output, output_capacity) ||
        (uintptr_t)texture % R_NATIVE_ALIGNOF(texture_t) != 0U ||
        (uintptr_t)palette % R_NATIVE_ALIGNOF(nq_tex_palette_t) != 0U ||
        (uintptr_t)workspace % R_NATIVE_ALIGNOF(r_native_texture_workspace_t) != 0U)
        return NQ_TEX_INVALID;
    if (native_texture_overlap(workspace, sizeof(*workspace), texture, storage_bytes) ||
        native_texture_overlap(workspace, sizeof(*workspace), palette, sizeof(*palette)) ||
        native_texture_overlap(output, output_capacity, texture, storage_bytes) ||
        native_texture_overlap(output, output_capacity, palette, sizeof(*palette)) ||
        native_texture_overlap(output, output_capacity, workspace, sizeof(*workspace)))
        return NQ_TEX_OVERLAP;
    if (storage_bytes < sizeof(*texture)) return NQ_TEX_CAPACITY;

    width = texture->width;
    height = texture->height;
    if (width < 16U || height < 16U || width > NQ_TEX_MAX_DIMENSION ||
        height > NQ_TEX_MAX_DIMENSION || (width & 15U) || (height & 15U))
        return NQ_TEX_INVALID;
    format = texture->name[0] == '{' ? NQ_TEX_ARGB1555 : NQ_TEX_RGB565;
    transparent_index = format == NQ_TEX_ARGB1555 ? 255 : -1;
    result = NQ_TexturePlan(width, height, R_NATIVE_TEXTURE_LEVELS, format,
        &workspace->plan);
    if (result != NQ_TEX_OK) return result;
    if (output_capacity < workspace->plan.bytes) return NQ_TEX_CAPACITY;

    expected_bytes = (uint32_t)sizeof(*texture);
    for (level = 0U; level < R_NATIVE_TEXTURE_LEVELS; ++level) {
        const nq_tex_level_t *plan = &workspace->plan.levels[level];
        if (texture->offsets[level] != expected_bytes ||
            plan->width > UINT32_MAX / plan->height)
            return NQ_TEX_INVALID;
        source_bytes = plan->width * plan->height;
        if (expected_bytes > UINT32_MAX - source_bytes)
            return NQ_TEX_INVALID;
        if (expected_bytes > storage_bytes ||
            source_bytes > storage_bytes - expected_bytes)
            return NQ_TEX_CAPACITY;
        workspace->levels[level].pixels = (const uint8_t *)texture + expected_bytes;
        workspace->levels[level].stride = plan->width;
        workspace->levels[level].capacity = source_bytes;
        expected_bytes += source_bytes;
    }
    if (storage_bytes < expected_bytes) return NQ_TEX_CAPACITY;
    if (storage_bytes != expected_bytes) return NQ_TEX_INVALID;

    result = NQ_TextureBuildTable(format, palette, 0, transparent_index,
        &workspace->table);
    if (result != NQ_TEX_OK) return result;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TEXTURE_CONVERT);
    result = NQ_TextureConvert(&workspace->plan, workspace->levels,
        &workspace->table, output, output_capacity);
    BENCH486_PROFILE_LEAVE ();
    return result;
}

int R_NativeTextureFillMipLabels(uint8_t *output, uint32_t output_capacity,
    uint32_t width, uint32_t height, uint32_t bytes_per_texel,
    const uint16_t labels[MIPLEVELS])
{
    uint16_t values[R_NATIVE_TEXTURE_LEVELS];
    uint32_t widths[R_NATIVE_TEXTURE_LEVELS];
    uint32_t heights[R_NATIVE_TEXTURE_LEVELS];
    uint32_t offsets[R_NATIVE_TEXTURE_LEVELS];
    uint32_t level, total = 0U;

    if (!output || !labels || !output_capacity || !width || !height ||
        (bytes_per_texel != 1U && bytes_per_texel != 2U))
        return 0;
    for (level = 0U; level < R_NATIVE_TEXTURE_LEVELS; ++level) {
        uint32_t texels, bytes;
        if (width > UINT32_MAX / height) return 0;
        texels = width * height;
        if (texels > UINT32_MAX / bytes_per_texel) return 0;
        bytes = texels * bytes_per_texel;
        if (bytes > output_capacity - total) return 0;
        widths[level] = width;
        heights[level] = height;
        offsets[level] = total;
        values[level] = labels[level];
        if (bytes_per_texel == 1U && values[level] > 255U) return 0;
        total += bytes;
        width = width > 1U ? width >> 1 : 1U;
        height = height > 1U ? height >> 1 : 1U;
    }

    for (level = 0U; level < R_NATIVE_TEXTURE_LEVELS; ++level) {
        uint32_t texel, count = widths[level] * heights[level];
        uint32_t offset = offsets[level];
        for (texel = 0U; texel < count; ++texel) {
            uint32_t target = offset + texel * bytes_per_texel;
            output[target] = (uint8_t)values[level];
            if (bytes_per_texel == 2U)
                output[target + 1U] = (uint8_t)(values[level] >> 8);
        }
    }
    return 1;
}

nq_tex_result_t R_NativeTexturePrepareFullbright(
    const texture_t *texture, uint32_t storage_bytes,
    const nq_tex_palette_t *palette,
    const nq_tex_translation_t *translation, nq_tex_format_t output_format,
    int transparent_index,
    uint32_t source_x, uint32_t source_y,
    uint32_t source_region_width, uint32_t source_region_height,
    uint32_t target_width, uint32_t target_height,
    r_native_texture_workspace_t *workspace, uint8_t *output,
    uint32_t output_capacity, int *has_texels)
{
    uint32_t source_width, source_height, expected_bytes, level;
    uint32_t scale_shift_x = 0U, scale_shift_y = 0U;
    uint32_t emitted_bits = 0U;
    uint32_t bytes_per_texel = output_format == NQ_TEX_INDEX8 ? 1U : 2U;
    int upscale_x, upscale_y;
    nq_tex_result_t result;

    if (!native_texture_span(texture, sizeof(*texture)) ||
        !native_texture_span(texture, storage_bytes) ||
        !native_texture_span(palette, sizeof(*palette)) ||
        !native_texture_span(workspace, sizeof(*workspace)) ||
        !native_texture_span(output, output_capacity) ||
        !native_texture_span(has_texels, sizeof(*has_texels)) ||
        (uintptr_t)texture % R_NATIVE_ALIGNOF(texture_t) != 0U ||
        (uintptr_t)palette % R_NATIVE_ALIGNOF(nq_tex_palette_t) != 0U ||
        (uintptr_t)workspace % R_NATIVE_ALIGNOF(r_native_texture_workspace_t) != 0U ||
        (uintptr_t)has_texels % R_NATIVE_ALIGNOF(int) != 0U ||
        (translation && !native_texture_span(translation, sizeof(*translation))) ||
        (output_format != NQ_TEX_INDEX8 &&
            output_format != NQ_TEX_ARGB1555) ||
        transparent_index < -1 || transparent_index > 255)
        return NQ_TEX_INVALID;
    if (native_texture_overlap(workspace, sizeof(*workspace), texture, storage_bytes) ||
        native_texture_overlap(workspace, sizeof(*workspace), palette, sizeof(*palette)) ||
        native_texture_overlap(output, output_capacity, texture, storage_bytes) ||
        native_texture_overlap(output, output_capacity, palette, sizeof(*palette)) ||
        native_texture_overlap(output, output_capacity, workspace, sizeof(*workspace)) ||
        native_texture_overlap(has_texels, sizeof(*has_texels), texture, storage_bytes) ||
        native_texture_overlap(has_texels, sizeof(*has_texels), palette, sizeof(*palette)) ||
        native_texture_overlap(output, output_capacity, has_texels, sizeof(*has_texels)) ||
        native_texture_overlap(workspace, sizeof(*workspace), has_texels, sizeof(*has_texels)) ||
        (translation &&
            (native_texture_overlap(workspace, sizeof(*workspace), translation,
                sizeof(*translation)) ||
             native_texture_overlap(output, output_capacity, translation,
                sizeof(*translation)) ||
             native_texture_overlap(has_texels, sizeof(*has_texels), translation,
                sizeof(*translation)))))
        return NQ_TEX_OVERLAP;
    if (storage_bytes < sizeof(*texture)) return NQ_TEX_CAPACITY;

    source_width = texture->width;
    source_height = texture->height;
    upscale_x = target_width >= source_region_width;
    upscale_y = target_height >= source_region_height;
    if (source_width < 16U || source_height < 16U ||
        source_width > 4096U || source_height > 4096U ||
        (source_width & 15U) || (source_height & 15U) ||
        source_region_width < 16U || source_region_height < 16U ||
        (source_region_width & (source_region_width - 1U)) ||
        (source_region_height & (source_region_height - 1U)) ||
        source_region_width > 4096U || source_region_height > 4096U ||
        (source_region_width & 15U) || (source_region_height & 15U) ||
        target_width < 16U || target_height < 16U ||
        target_width > NQ_TEX_MAX_DIMENSION ||
        target_height > NQ_TEX_MAX_DIMENSION ||
        (target_width & 15U) || (target_height & 15U) ||
        source_x >= source_width || source_y >= source_height ||
        (transparent_index >= 0 && texture->name[0] != '{'))
        return NQ_TEX_INVALID;
    {
        uint32_t ratio_x = upscale_x ?
                target_width / source_region_width :
                source_region_width / target_width;
        uint32_t ratio_y = upscale_y ?
                target_height / source_region_height :
                source_region_height / target_height;
        while (ratio_x > 1U) { ratio_x >>= 1; ++scale_shift_x; }
        while (ratio_y > 1U) { ratio_y >>= 1; ++scale_shift_y; }
    }
    result = NQ_TexturePlan(target_width, target_height,
        R_NATIVE_TEXTURE_LEVELS, output_format, &workspace->plan);
    if (result != NQ_TEX_OK) return result;
    if (output_capacity < workspace->plan.bytes) return NQ_TEX_CAPACITY;

    expected_bytes = (uint32_t)sizeof(*texture);
    for (level = 0U; level < R_NATIVE_TEXTURE_LEVELS; ++level) {
        uint32_t level_width = source_width >> level;
        uint32_t level_height = source_height >> level;
        uint32_t source_bytes;
        if (texture->offsets[level] != expected_bytes ||
            level_width > UINT32_MAX / level_height)
            return NQ_TEX_INVALID;
        source_bytes = level_width * level_height;
        if (expected_bytes > UINT32_MAX - source_bytes)
            return NQ_TEX_INVALID;
        if (expected_bytes > storage_bytes ||
            source_bytes > storage_bytes - expected_bytes)
            return NQ_TEX_CAPACITY;
        expected_bytes += source_bytes;
    }
    if (storage_bytes < expected_bytes) return NQ_TEX_CAPACITY;
    if (storage_bytes != expected_bytes) return NQ_TEX_INVALID;

    result = NQ_TextureBuildFullbrightTable(output_format, palette,
        translation, transparent_index, &workspace->table);
    if (result != NQ_TEX_OK) return result;

    /* A scan of the packed input is cheaper than expanding a larger empty
     * mask. A hit anywhere still goes through the exact crop and sampling. */
    if (expected_bytes - sizeof(*texture) < workspace->plan.bytes / bytes_per_texel) {
        const uint8_t *source = (const uint8_t *)texture + sizeof(*texture);
        const uint8_t *end = (const uint8_t *)texture + expected_bytes;
        while (source < end && workspace->table.texel[*source] == 0U)
            ++source;
        if (source == end) {
            memset(output, 0, workspace->plan.bytes);
            *has_texels = 0;
            return NQ_TEX_OK;
        }
    }

    for (level = 0U; level < R_NATIVE_TEXTURE_LEVELS; ++level) {
        const nq_tex_level_t *output_level = &workspace->plan.levels[level];
        const uint8_t *source = (const uint8_t *)texture +
            texture->offsets[level];
        uint32_t level_source_width = source_width >> level;
        uint32_t level_source_height = source_height >> level;
        uint16_t source_x_lut[NQ_TEX_MAX_DIMENSION];
        uint16_t source_y_lut[NQ_TEX_MAX_DIMENSION];
        uint32_t source_level_x = source_x >> level;
        uint32_t source_level_y = source_y >> level;
        uint32_t row_bytes = output_level->width * bytes_per_texel;
        uint8_t *destination = output + output_level->offset;
        uint32_t y;
        for (y = 0U; y < output_level->height; ++y) {
            uint32_t region_y = upscale_y ? y >> scale_shift_y :
                    y << scale_shift_y;
            uint32_t sy = source_level_y + region_y;
            if ((level_source_height & (level_source_height - 1U)) != 0U)
                sy %= level_source_height;
            else
                sy &= level_source_height - 1U;
            source_y_lut[y] = (uint16_t)sy;
        }
        {
            uint32_t x;
            for (x = 0U; x < output_level->width; ++x) {
                uint32_t region_x = upscale_x ? x >> scale_shift_x :
                        x << scale_shift_x;
                uint32_t sx = source_level_x + region_x;
                if ((level_source_width & (level_source_width - 1U)) != 0U)
                    sx %= level_source_width;
                else
                    sx &= level_source_width - 1U;
                source_x_lut[x] = (uint16_t)sx;
            }
        }
        for (y = 0U; y < output_level->height; ++y) {
            const uint8_t *source_row = source +
                (uint32_t)source_y_lut[y] * level_source_width;
            uint32_t x;
            if (y && source_y_lut[y] == source_y_lut[y - 1U]) {
                memcpy(destination, destination - row_bytes, row_bytes);
            } else if (output_format == NQ_TEX_INDEX8) {
                for (x = 0U; x < output_level->width; ++x) {
                    uint16_t texel = workspace->table.texel[source_row[source_x_lut[x]]];
                    destination[x] = (uint8_t)texel;
                    emitted_bits |= texel;
                }
            } else {
                for (x = 0U; x < output_level->width; ++x) {
                    uint16_t texel = workspace->table.texel[source_row[source_x_lut[x]]];
                    destination[x * 2U] = (uint8_t)texel;
                    destination[x * 2U + 1U] = (uint8_t)(texel >> 8);
                    emitted_bits |= texel;
                }
            }
            destination += row_bytes;
        }
    }
    /* The mask table emits zero for every fully transparent texel. */
    *has_texels = emitted_bits != 0U;
    return NQ_TEX_OK;
}
