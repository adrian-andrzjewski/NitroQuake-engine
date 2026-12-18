/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party bounded host mip-payload arithmetic. No imported tables/code.
 */
#include "nq_texture.h"
#include <string.h>

nq_tex_result_t NQ_TexturePlan(uint32_t width, uint32_t height, uint32_t levels,
    nq_tex_format_t format, nq_tex_plan_t *output)
{
    uint32_t n, maximum, available = 1, bytes_per_pixel;
    if (!output) return NQ_TEX_INVALID;
    output->count = 0; output->bytes = 0;
    if (!width || !height || width > NQ_TEX_MAX_DIMENSION || height > NQ_TEX_MAX_DIMENSION ||
        (width & (width - 1U)) || (height & (height - 1U)) ||
        width > height * 8U || height > width * 8U ||
        (format != NQ_TEX_INDEX8 && format != NQ_TEX_RGB565 &&
         format != NQ_TEX_ARGB1555 && format != NQ_TEX_I8))
        return NQ_TEX_INVALID;
    maximum = width > height ? width : height;
    while (maximum > 1U) { maximum >>= 1; ++available; }
    if (!levels || levels > available) return NQ_TEX_INVALID;
    bytes_per_pixel = (format == NQ_TEX_INDEX8 || format == NQ_TEX_I8) ? 1U : 2U;
    output->format = format;
    for (n = 0; n < levels; ++n) {
        nq_tex_level_t *level = &output->levels[n];
        level->width = width; level->height = height;
        level->offset = output->bytes; level->bytes = width * height * bytes_per_pixel;
        output->bytes += level->bytes;
        if (width > 1U) width >>= 1;
        if (height > 1U) height >>= 1;
    }
    output->count = levels;
    return NQ_TEX_OK;
}

static int valid_span(const void *p, uint32_t bytes)
{
    return p && bytes && (uintptr_t)(bytes - 1U) <= UINTPTR_MAX - (uintptr_t)p;
}
/* Called only after both spans have passed valid_span. */
static int overlaps(const void *a, uint32_t an, const void *b, uint32_t bn)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y + bn - 1U && y <= x + an - 1U;
}

nq_tex_result_t NQ_TextureBuildTable(nq_tex_format_t format,
    const nq_tex_palette_t *palette, const nq_tex_translation_t *translation,
    int transparent_index, nq_tex_table_t *output)
{
    uint32_t i;
    if (!valid_span(output, sizeof(*output)) ||
        (format != NQ_TEX_INDEX8 && format != NQ_TEX_RGB565 &&
         format != NQ_TEX_ARGB1555 && format != NQ_TEX_I8) ||
        transparent_index < -1 || transparent_index > 255 ||
        (format != NQ_TEX_ARGB1555 && transparent_index != -1) ||
        (format == NQ_TEX_I8 && (palette || translation)) ||
        (format != NQ_TEX_INDEX8 && format != NQ_TEX_I8 &&
         !valid_span(palette, sizeof(*palette))) ||
        (translation && !valid_span(translation, sizeof(*translation)))) return NQ_TEX_INVALID;
    if ((format != NQ_TEX_INDEX8 && format != NQ_TEX_I8 &&
         overlaps(output, sizeof(*output), palette, sizeof(*palette))) ||
        (translation && overlaps(output, sizeof(*output), translation, sizeof(*translation)))) return NQ_TEX_OVERLAP;
    for (i = 0; i < 256; ++i) {
        uint32_t index = translation ? translation->index[i] : i;
        uint16_t texel;
        if (format == NQ_TEX_INDEX8 || format == NQ_TEX_I8) texel = (uint16_t)index;
        else if (format == NQ_TEX_RGB565)
            texel = (uint16_t)(((uint32_t)(palette->rgb[index][0] >> 3) << 11) |
                ((uint32_t)(palette->rgb[index][1] >> 2) << 5) | (palette->rgb[index][2] >> 3));
        else if ((int)i == transparent_index) texel = 0;
        else texel = (uint16_t)(0x8000U | ((uint32_t)(palette->rgb[index][0] >> 3) << 10) |
                ((uint32_t)(palette->rgb[index][1] >> 3) << 5) | (palette->rgb[index][2] >> 3));
        output->texel[i] = texel;
    }
    output->format = format; output->transparent_index = transparent_index;
    return NQ_TEX_OK;
}

nq_tex_result_t NQ_TextureBuildFullbrightTable(
    nq_tex_format_t format, const nq_tex_palette_t *palette,
    const nq_tex_translation_t *translation,
    int transparent_index, nq_tex_table_t *output)
{
    uint32_t i;
    if ((format != NQ_TEX_INDEX8 && format != NQ_TEX_ARGB1555) ||
        (format == NQ_TEX_ARGB1555 && !valid_span(palette, sizeof(*palette))) ||
        !valid_span(output, sizeof(*output)) ||
        transparent_index < -1 || transparent_index > 255 ||
        (translation && !valid_span(translation, sizeof(*translation))))
        return NQ_TEX_INVALID;
    if ((palette && overlaps(output, sizeof(*output), palette, sizeof(*palette))) ||
        (translation && overlaps(output, sizeof(*output), translation,
            sizeof(*translation))))
        return NQ_TEX_OVERLAP;
    for (i = 0; i < 256U; ++i) {
        uint16_t texel = 0U;
        if ((int)i >= 224 && (int)i != transparent_index) {
            if (format == NQ_TEX_INDEX8) {
                texel = (uint16_t)i;
            } else {
                uint32_t mapped = translation ? translation->index[i] : i;
                texel = (uint16_t)(0x8000U |
                    ((uint16_t)(palette->rgb[mapped][0] >> 3) << 10) |
                    ((uint16_t)(palette->rgb[mapped][1] >> 3) << 5) |
                    (uint16_t)(palette->rgb[mapped][2] >> 3));
            }
        }
        output->texel[i] = texel;
    }
    output->format = format;
    output->transparent_index = format == NQ_TEX_INDEX8 ? -1 :
            transparent_index;
    return NQ_TEX_OK;
}

nq_tex_result_t NQ_TextureConvert(const nq_tex_plan_t *plan,
    const nq_tex_source_t *sources, const nq_tex_table_t *table,
    uint8_t *output, uint32_t capacity)
{
    nq_tex_plan_t checked;
    uint32_t i, row, x, descriptor_bytes;
    if (!valid_span(plan, sizeof(*plan)) || !valid_span(table, sizeof(*table))) return NQ_TEX_INVALID;
    if (!plan->count || plan->count > NQ_TEX_MAX_LEVELS || !plan->bytes) return NQ_TEX_INVALID;
    if (NQ_TexturePlan(plan->levels[0].width, plan->levels[0].height, plan->count, plan->format, &checked) ||
        plan->bytes != checked.bytes || table->format != plan->format ||
        table->transparent_index < -1 || table->transparent_index > 255 ||
        (table->format != NQ_TEX_ARGB1555 && table->transparent_index != -1)) return NQ_TEX_INVALID;
    descriptor_bytes = plan->count * (uint32_t)sizeof(*sources);
    if (!valid_span(sources, descriptor_bytes) || !valid_span(output, plan->bytes)) return NQ_TEX_INVALID;
    if (capacity < plan->bytes) return NQ_TEX_CAPACITY;
    if (overlaps(output, plan->bytes, plan, sizeof(*plan)) ||
        overlaps(output, plan->bytes, table, sizeof(*table)) ||
        overlaps(output, plan->bytes, sources, descriptor_bytes)) return NQ_TEX_OVERLAP;
    if (plan->format == NQ_TEX_INDEX8 || plan->format == NQ_TEX_I8)
        for (i = 0; i < 256; ++i)
            if (table->texel[i] > 255 ||
                (plan->format == NQ_TEX_I8 && table->texel[i] != i))
                return NQ_TEX_INVALID;
    for (i = 0; i < plan->count; ++i) {
        const nq_tex_level_t *level = &plan->levels[i], *canonical = &checked.levels[i];
        const nq_tex_source_t *source = &sources[i];
        uint32_t span;
        if (level->width != canonical->width || level->height != canonical->height ||
            level->offset != canonical->offset || level->bytes != canonical->bytes ||
            source->stride < level->width ||
            level->height - 1U > (UINT32_MAX - level->width) / source->stride) return NQ_TEX_INVALID;
        span = (level->height - 1U) * source->stride + level->width;
        if (source->capacity < span) return NQ_TEX_CAPACITY;
        if (!valid_span(source->pixels, span)) return NQ_TEX_INVALID;
        if (overlaps(output, plan->bytes, source->pixels, span)) return NQ_TEX_OVERLAP;
    }
    for (i = 0; i < plan->count; ++i) {
        const nq_tex_level_t *level = &plan->levels[i];
        uint8_t *destination = output + level->offset;
        if (plan->format == NQ_TEX_RGB565 || plan->format == NQ_TEX_ARGB1555) {
            /* NB-10: one word store per texel instead of two byte stores
             * (memcpy keeps it correct at any output alignment; level
             * offsets are even, so the packed layout is unchanged). */
            uint16_t *dst16 = (uint16_t *)(void *)destination;
            for (row = 0; row < level->height; ++row) {
                const uint8_t *source = sources[i].pixels + row * sources[i].stride;
                for (x = 0; x < level->width; ++x) {
                    uint16_t texel = table->texel[source[x]];
                    memcpy(dst16++, &texel, sizeof(texel));
                }
            }
            continue;
        }
        for (row = 0; row < level->height; ++row) {
            const uint8_t *source = sources[i].pixels + row * sources[i].stride;
            for (x = 0; x < level->width; ++x) {
                uint16_t texel = table->texel[source[x]];
                *destination++ = (uint8_t)texel;
            }
        }
    }
    return NQ_TEX_OK;
}
