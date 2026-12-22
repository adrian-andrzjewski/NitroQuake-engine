/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned entity sinks: alias/sprite/particle draws over the skin
 * cache, plus alias pose-selection records.
 * Moved verbatim from r_native_frame.c (NB-16 entity-sink seam);
 * shared submit/allocate/idle/pipeline helpers remain in the
 * frame TU and are declared in the headers.
 */
#include "quakedef.h"
#include "renderer/r_native_entity.h"
#include "renderer/r_native_overlay.h"
#include "renderer/r_native_frame.h"
#include "renderer/r_native_texture_cache.h"
#include "renderer/r_native_tmu0_sampler.h"
#include "renderer/r_native_sst_raster.h"
#include "renderer/r_local.h"
#include <float.h>
#include <stddef.h>

r_native_alias_skin_t
    r_native_frame_alias_skins[R_NATIVE_ALIAS_SKIN_CACHE_ENTRIES];
r_native_alias_grade_map_t
    r_native_frame_alias_grade_maps[R_NATIVE_ALIAS_GRADE_MAP_CACHE_ENTRIES];
uint32_t r_native_frame_alias_skin_count;
uint32_t r_native_frame_alias_draw_calls;
uint32_t r_native_frame_alias_triangles;
uint32_t r_native_frame_alias_skin_uploads;
uint32_t r_native_frame_alias_fullbright_reuses;
uint32_t r_native_frame_alias_fullbright_passes;
uint32_t r_native_frame_alias_fullbright_fallbacks;
uint32_t r_native_frame_alias_skipped_triangles;
uint32_t r_native_frame_viewmodel_draw_calls;
uint32_t r_native_frame_viewmodel_triangles;
unsigned int r_native_frame_alias_last_load_id;
uintptr_t r_native_frame_alias_last_skin_offset;
const void *r_native_frame_alias_last_colormap;
const byte *r_native_frame_alias_last_palette;
uint32_t r_native_frame_alias_last_slot;
uint32_t r_native_frame_alias_last_generation;
int r_native_frame_alias_last_frame;
int r_native_frame_alias_last_width;
int r_native_frame_alias_last_height;
uint32_t r_native_frame_alias_last_texture_width;
uint32_t r_native_frame_alias_last_texture_height;
int r_native_frame_alias_last_failed;
int r_native_frame_alias_last_fullbright_fallback;
int r_native_frame_alias_last_fullbright_paletted;
GrMipMapId_t r_native_frame_alias_last_mipmap = GR_NULL_MIPMAP_HANDLE;
int r_native_frame_alias_retry_failed;
nq_tex_palette_t r_native_frame_alias_palette;
GuTexPalette r_native_frame_fullbright_palette;
uint16_t r_native_frame_alias_palette_slots[256];
nq_tex_translation_t r_native_frame_alias_translation;
nq_tex_table_t r_native_frame_alias_fullbright_table;
int r_native_frame_alias_reported;
cvar_t r_native_test_fail_alias = {"r_native_test_fail_alias", "0"};
int r_native_test_fail_alias_registered;
int r_native_frame_test_alias_failure_consumed;

model_t *r_native_frame_viewmodel_model;
uint32_t r_native_frame_viewmodel_skipped_triangles;
uint32_t r_native_frame_viewmodel_texture_width;
uint32_t r_native_frame_viewmodel_texture_height;
uint32_t r_native_frame_sprite_draw_calls;
uint32_t r_native_frame_sprite_triangles;
uint32_t r_native_frame_sprite_skipped_triangles;
uint32_t r_native_frame_sprite_frame_draw_calls;
uint32_t r_native_frame_sprite_frame_triangles;
uint32_t r_native_frame_sprite_frame_skipped_triangles;
int r_native_frame_viewmodel_frame = -1;
uint32_t r_native_frame_particle_count;
uint32_t r_native_frame_particle_quads;
uint32_t r_native_frame_particle_skipped;
int r_native_frame_particle_trace_frame = -1;
uint32_t r_native_frame_particle_trace_sequence;
uint8_t r_native_frame_grade_intensity[VID_GRADES];
int r_native_frame_grade_intensity_valid;
GrMipMapId_t r_native_frame_alias_last_fullbright_mipmap =
        GR_NULL_MIPMAP_HANDLE;
r_native_frame_sprite_selection_t
        r_native_frame_sprite_selections[R_NATIVE_FRAME_MAX_SPRITE_SELECTIONS];
uint32_t r_native_frame_sprite_selection_count;
uint32_t r_native_frame_sprite_selection_overflow;
r_native_frame_alias_pose_selection_t
        r_native_frame_alias_pose_selections[R_NATIVE_FRAME_MAX_ALIAS_POSE_SELECTIONS];
uint32_t r_native_frame_alias_pose_selection_count;
uint32_t r_native_frame_alias_pose_selection_overflow;
uint32_t frame_sprite_pixel_hash(const mspriteframe_t *frame)
{
    uint32_t hash = 2166136261U;
    uint32_t index, count;
    count = (uint32_t)frame->width * (uint32_t)frame->height;
    for (index = 0; index < count; ++index) {
        hash ^= frame->pixels[index];
        hash *= 16777619U;
    }
    return hash;
}

void frame_record_sprite_selection(const mspriteframe_t *frame,
        int entity_frame)
{
    uint32_t index;
    uint32_t pixel_hash;
    r_native_frame_sprite_selection_t *selection;
    if (developer.value == 0.0f || r_native_lfb_capture.value == 0.0f ||
            r_native_lfb_capture_attempted || !frame)
        return;
    pixel_hash = frame_sprite_pixel_hash(frame);
    for (index = 0; index < r_native_frame_sprite_selection_count; ++index) {
        selection = &r_native_frame_sprite_selections[index];
        if (selection->entity_frame == entity_frame &&
                selection->width == frame->width &&
                selection->height == frame->height &&
                selection->pixel_hash == pixel_hash) {
            ++selection->draws;
            return;
        }
    }
    if (r_native_frame_sprite_selection_count >=
            R_NATIVE_FRAME_MAX_SPRITE_SELECTIONS) {
        ++r_native_frame_sprite_selection_overflow;
        return;
    }
    selection = &r_native_frame_sprite_selections[
            r_native_frame_sprite_selection_count++];
    selection->entity_frame = entity_frame;
    selection->width = frame->width;
    selection->height = frame->height;
    selection->draws = 1U;
    selection->pixel_hash = pixel_hash;
}

uint32_t frame_alias_recycle_slot(uint32_t bytes, uint32_t total,
        int last_request_frame);
r_native_alias_skin_t *frame_alias_tail_find(uint32_t bytes)
{
    uint32_t i, total = r_native_frame_tmu_bytes[GR_TMU0];
    r_native_alias_skin_t *selected = NULL;
    for (i = 0; i < r_native_frame_alias_skin_count; ++i) {
        r_native_alias_skin_t *owner = &r_native_frame_alias_skins[i];
        uint32_t end, available;
        if (!owner->raw_source ||
            owner->generation != r_native_frame_arena_generation ||
            owner->span_bytes <= owner->live_bytes ||
            owner->span_address >= total ||
            owner->span_bytes >= total - owner->span_address)
            continue;
        end = owner->span_address + owner->span_bytes;
        if ((end & 7U) ||
            (owner->span_address >> 21) != ((end - 1U) >> 21))
            continue;
        available = owner->span_bytes - owner->live_bytes;
        if (available < bytes ||
            (selected && available >= selected->span_bytes - selected->live_bytes))
            continue;
        selected = owner;
    }

    return selected;
}

r_native_alias_skin_t *frame_alias_tail_evict(uint32_t bytes)
{
    uint32_t total = r_native_frame_tmu_bytes[GR_TMU0];
    uint32_t slot, end;
    r_native_alias_skin_t *owner;
    if (total > 1024U * 1024U)
        return NULL;
    slot = frame_alias_recycle_slot(bytes, total, r_framecount - 8);
    if (slot == r_native_frame_alias_skin_count)
        return NULL;
    owner = &r_native_frame_alias_skins[slot];
    if (owner->span_bytes >= total - owner->span_address)
        return NULL;
    end = owner->span_address + owner->span_bytes;
    if (((end | owner->span_address) & 7U) ||
        (owner->span_address >> 21) != ((end - 1U) >> 21))
        return NULL;

    /* The Gu handle still reserves the original span. Drain its last
     * readers before invalidating the cached skin and lending its bytes. */
    if (!frame_wait_idle("alias-tail-recycle")) return NULL;
    Con_DPrintf("Glide: alias tail eviction frame=%d last_use=%d offset=%lu live=%lu reserved=%lu request=%lu\n",
            r_framecount, owner->last_request_frame,
            (unsigned long)owner->span_address, (unsigned long)owner->live_bytes,
            (unsigned long)owner->span_bytes, (unsigned long)bytes);
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    owner->load_id = 0;
    owner->fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    owner->live_bytes = 0;
    owner->raw_source = 1;
    return owner;
}

uint32_t frame_alias_tail_claim(r_native_alias_skin_t *owner,
        uint32_t bytes)
{
    uint32_t address;
    /* Shrink only the alias slice. Existing loans remain outside it
     * even when a later skin replaces the current owner. */
    owner->span_bytes -= bytes;
    address = owner->span_address + owner->span_bytes;
    Con_DPrintf("Glide: shared alias tail frame=%d address=%lu bytes=%lu\n",
            r_framecount, (unsigned long)address, (unsigned long)bytes);
    return address;
}

uint32_t frame_alias_fullbright_rgb(uint16_t texel)
{
    unsigned red = (texel >> 10) & 31U;
    unsigned green = (texel >> 5) & 31U;
    unsigned blue = texel & 31U;
    return (((red << 3) | (red >> 2)) << 16) |
            (((green << 3) | (green >> 2)) << 8) |
            ((blue << 3) | (blue >> 2));
}

void frame_alias_build_palette_map(const byte *palette)
{
    unsigned index, next = 1U;
    for (index = 0; index < 256U; ++index) {
        unsigned slot;
        uint16_t rgb555 = (uint16_t)(((palette[index * 3U] >> 3) << 10) |
                ((palette[index * 3U + 1U] >> 3) << 5) |
                (palette[index * 3U + 2U] >> 3));
        uint32_t rgb = frame_alias_fullbright_rgb(rgb555);
        for (slot = 0; slot < next; ++slot) {
            if (r_native_frame_fullbright_palette.data[slot] == rgb) break;
        }
        if (slot == next) {
            for (slot = 224U; slot < 256U; ++slot) {
                if (r_native_frame_fullbright_palette.data[slot] == rgb) break;
            }
            if (slot == R_NATIVE_ALIAS_P8_UNMAPPED && next < 224U) {
                slot = next++;
                r_native_frame_fullbright_palette.data[slot] = rgb;
            }
        }
        r_native_frame_alias_palette_slots[index] = (uint16_t)slot;
    }
}

void frame_use_sprite_pipeline(void)
{
    if (r_native_frame_texture_pipeline == R_NATIVE_SPRITE_PIPELINE) return;
    frame_use_textured_pipeline(0);
    /* Match the software sprite span's inclusive depth comparison. */
    grDepthBufferFunction(GR_CMP_GEQUAL);
    r_native_frame_texture_pipeline = R_NATIVE_SPRITE_PIPELINE;
}

int frame_alias_dimension(uint32_t source, uint32_t *destination,
        GrLOD_t *lod)
{
    uint32_t size = 1U;
    if (!source || source > 4096U || !destination || !lod) return 0;
    while (size < source && size < R_NATIVE_OVERLAY_TEXTURE_SIDE)
        size <<= 1;
    if (size > R_NATIVE_OVERLAY_TEXTURE_SIDE)
        size = R_NATIVE_OVERLAY_TEXTURE_SIDE;
    if (!frame_overlay_lod(size, lod)) return 0;
    *destination = size;
    return 1;
}

int frame_alias_shape(uint32_t source_width, uint32_t source_height,
        uint32_t *width, uint32_t *height, GrLOD_t *width_lod,
        GrLOD_t *height_lod, GrAspectRatio_t *aspect)
{
    uint32_t candidate_width, candidate_height, best_width, best_height;
    uint32_t best_area, best_error_numerator;
    if (!frame_alias_dimension(source_width, width, width_lod) ||
        !frame_alias_dimension(source_height, height, height_lod))
        return 0;
    /* Pick the closest SST-1 power-of-two aspect to the source skin, while
     * keeping each axis no larger than its independently rounded source size.
     * Rounding 312x160 directly to 256x256 needlessly stretches this common
     * 2:1 weapon skin into a square. */
    best_width = 0U;
    best_height = 1U;
    best_area = 0U;
    best_error_numerator = 0xffffffffU;
    for (candidate_width = 1U; candidate_width <= *width;
            candidate_width <<= 1) {
        for (candidate_height = 1U; candidate_height <= *height;
                candidate_height <<= 1) {
            int32_t delta;
            uint32_t error_numerator, area;
            if (candidate_width > candidate_height * 8U ||
                candidate_height > candidate_width * 8U)
                continue;
            delta = (int32_t)(candidate_width * source_height) -
                    (int32_t)(candidate_height * source_width);
            error_numerator = delta < 0 ? (uint32_t)(-delta) :
                    (uint32_t)delta;
            area = candidate_width * candidate_height;
            if (!best_width ||
                error_numerator * best_height <
                        best_error_numerator * candidate_height ||
                (error_numerator * best_height ==
                        best_error_numerator * candidate_height &&
                 area > best_area)) {
                best_width = candidate_width;
                best_height = candidate_height;
                best_area = area;
                best_error_numerator = error_numerator;
            }
        }
    }
    *width = best_width;
    *height = best_height;
    if (!frame_overlay_lod(*width, width_lod) ||
        !frame_overlay_lod(*height, height_lod))
        return 0;
    if (*width == *height) {
        *aspect = GR_ASPECT_1x1;
    } else if (*width > *height) {
        uint32_t ratio = *width / *height;
        if (ratio == 2U) *aspect = GR_ASPECT_2x1;
        else if (ratio == 4U) *aspect = GR_ASPECT_4x1;
        else if (ratio == 8U) *aspect = GR_ASPECT_8x1;
        else return 0;
    } else {
        uint32_t ratio = *height / *width;
        if (ratio == 2U) *aspect = GR_ASPECT_1x2;
        else if (ratio == 4U) *aspect = GR_ASPECT_1x4;
        else if (ratio == 8U) *aspect = GR_ASPECT_1x8;
        else return 0;
    }
    return 1;
}

int frame_alias_grade_fit(const uint8_t *translation,
        const uint8_t *palette, const uint32_t *histogram,
        uint8_t output[VID_GRADES])
{
    uint32_t weights[224];
    uint32_t total = 0U, scale, source;
    unsigned grade, channel;
    if (!translation || !palette || !histogram || !output)
        return 0;
    for (source = 0U; source < 224U; ++source) {
        if (histogram[source] > UINT32_MAX - total)
            return 0;
        total += histogram[source];
    }
    if (!total)
        return 0;
    scale = total / 512U + (total % 512U != 0U);
    for (source = 0U; source < 224U; ++source) {
        weights[source] = histogram[source] / scale;
        if (histogram[source] && !weights[source])
            weights[source] = 1U;
    }

    for (grade = 0U; grade < VID_GRADES; ++grade) {
        uint32_t dot = 0U, magnitude = 0U, remainder, fraction = 0U;
        for (source = 0U; source < 224U; ++source) {
            unsigned base_index, target_index, weight = weights[source];
            if (!weight) continue;
            base_index = translation[source];
            target_index = translation[grade * 256U + source];
            for (channel = 0U; channel < 3U; ++channel) {
                unsigned base = palette[base_index * 3U + channel];
                unsigned target = palette[target_index * 3U + channel];
                dot += weight * base * target;
                magnitude += weight * base * base;
            }
        }
        if (!magnitude || dot >= magnitude) {
            output[grade] = 255U;
        } else {
            remainder = dot;
            for (channel = 0U; channel < 8U; ++channel) {
                remainder <<= 1;
                fraction <<= 1;
                if (remainder >= magnitude) {
                    remainder -= magnitude;
                    fraction |= 1U;
                }
            }
            output[grade] =
                    (uint8_t)((fraction * 255U + 128U) >> 8);
        }
    }
    return 1;
}

int frame_alias_grade_prepare(const uint8_t *translation,
        const uint8_t *palette, const uint8_t *skin,
        uint32_t source_width, uint32_t source_height,
        uint32_t width, uint32_t height, const uint16_t *source_columns,
        uint8_t output[VID_GRADES])
{
    uint32_t histogram[256], x, y;
    if (!translation || !palette || !skin || !source_width ||
        !source_height || !width || !height || !source_columns || !output ||
        width > R_NATIVE_OVERLAY_TEXTURE_SIDE ||
        height > R_NATIVE_OVERLAY_TEXTURE_SIDE)
        return 0;
    memset(histogram, 0, sizeof(histogram));
    for (y = 0U; y < height; ++y) {
        uint32_t source_y = ((y * 2U + 1U) * source_height) / (height * 2U);
        const uint8_t *source_row = skin + source_y * source_width;
        for (x = 0U; x < width; ++x) {
            uint32_t source_x = source_columns[x];
            unsigned index;
            if (source_x >= source_width)
                return 0;
            index = source_row[source_x];
            if (index < 224U)
                ++histogram[index];
        }
    }
    return frame_alias_grade_fit(translation, palette, histogram, output);
}

uint32_t frame_alias_grade_map_hash(const byte *translation)
{
    r_native_alias_grade_map_t *selected = NULL;
    uint32_t i, hash = 2166136261U;
    if (!translation) return 0U;
    for (i = 0U; i < R_NATIVE_ALIAS_GRADE_MAP_CACHE_ENTRIES; ++i) {
        r_native_alias_grade_map_t *entry =
                &r_native_frame_alias_grade_maps[i];
        if (entry->translation == translation && entry->frame == r_framecount)
            return entry->hash;
        if (!selected && (!entry->translation || entry->frame != r_framecount))
            selected = entry;
    }
    if (!selected)
        selected = &r_native_frame_alias_grade_maps[0];
    for (i = 0U; i < VID_GRADES * 256U; ++i) {
        hash ^= translation[i];
        hash *= 16777619U;
    }
    selected->translation = translation;
    selected->frame = r_framecount;
    selected->hash = hash;
    return hash;
}

GrMipMapId_t frame_alias_skin_allocate(uint32_t width,
        uint32_t height, GrLOD_t mipmap_lod, GrAspectRatio_t aspect,
        GrTextureFormat_t format)
{
    return frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN,
            GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)width, (int)height,
            format,
            GR_MIPMAP_DISABLE, mipmap_lod, mipmap_lod, aspect,
            GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP,
            GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR,
            0.0f, FXFALSE);
}

GrMipMapId_t frame_alias_fullbright_cache_find(unsigned int load_id,
        uintptr_t skin_offset, int width, int height,
        const uint16_t *fullbright_colors, int *paletted)
{
    uint32_t slot;
    if (!load_id || !fullbright_colors || !paletted)
        return GR_NULL_MIPMAP_HANDLE;
    for (slot = 0; slot < r_native_frame_alias_skin_count; ++slot) {
        const r_native_alias_skin_t *entry =
                &r_native_frame_alias_skins[slot];
        if (entry->load_id == load_id && entry->skin_offset == skin_offset &&
            entry->generation == r_native_frame_arena_generation &&
            entry->width == width && entry->height == height &&
            entry->mipmap != GR_NULL_MIPMAP_HANDLE &&
            entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE &&
            entry->fullbright_mipmap != entry->mipmap &&
            memcmp(entry->fullbright_colors, fullbright_colors,
                    sizeof(entry->fullbright_colors)) == 0) {
            *paletted = entry->fullbright_paletted;
            return entry->fullbright_mipmap;
        }
    }
    return GR_NULL_MIPMAP_HANDLE;
}

int frame_alias_can_use_paletted_mask(const uint16_t *colors)
{
    unsigned i;
    if (!r_native_frame_world_fullbright_p8) return 0;
    for (i = 0; i < 32U; ++i) {
        unsigned slot = r_native_frame_alias_palette_slots[i + 224U];
        uint32_t rgb = frame_alias_fullbright_rgb(colors[i]);
        if (!slot || slot == R_NATIVE_ALIAS_P8_UNMAPPED ||
            r_native_frame_fullbright_palette.data[slot] != rgb)
            return 0;
    }
    return 1;
}

uint32_t frame_alias_color_hash(const byte *translation, const byte *palette)
{
    static const byte *last_translation, *last_palette;
    static uint32_t last_generation, hash;
    static int last_frame;
    uint32_t i;

    /* Player translations and the source palette are fixed during a draw
     * frame. Different skins commonly use the same colormap row. */
    if (last_frame == r_framecount &&
        last_generation == r_native_frame_arena_generation &&
        last_translation == translation && last_palette == palette)
        return hash;

    hash = 2166136261U;
    for (i = 0; i < 256U; ++i)
        hash = (hash ^ translation[i]) * 16777619U;
    for (i = 0; i < 768U; ++i)
        hash = (hash ^ palette[i]) * 16777619U;
    last_frame = r_framecount;
    last_generation = r_native_frame_arena_generation;
    last_translation = translation;
    last_palette = palette;
    return hash;
}

uint32_t frame_alias_recycle_slot(uint32_t bytes, uint32_t total,
        int last_request_frame)
{
    uint32_t selected = r_native_frame_alias_skin_count, i;
    const r_native_alias_skin_t *best = NULL;
    for (i = 0; i < r_native_frame_alias_skin_count; ++i) {
        const r_native_alias_skin_t *entry = &r_native_frame_alias_skins[i];
        if (entry->generation != r_native_frame_arena_generation ||
            entry->last_request_frame > last_request_frame ||
            entry->span_bytes < bytes ||
            entry->span_address >= total ||
            bytes >= total - entry->span_address ||
            (entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE &&
             entry->fullbright_mipmap != entry->mipmap))
            continue;
        if (!best || entry->span_bytes < best->span_bytes ||
            (entry->span_bytes == best->span_bytes &&
             entry->last_request_frame < best->last_request_frame)) {
            best = entry;
            selected = i;
        }
    }
    return selected;
}

int frame_alias_pair_member(const r_native_alias_skin_t *entry,
        uint32_t half)
{
    return entry->generation == r_native_frame_arena_generation &&
            entry->span_bytes == half && entry->live_bytes <= half &&
            entry->mipmap != GR_NULL_MIPMAP_HANDLE &&
            (entry->fullbright_mipmap == GR_NULL_MIPMAP_HANDLE ||
             entry->fullbright_mipmap == entry->mipmap);
}

uint32_t frame_alias_viewmodel_pair(uint32_t bytes, uint32_t total,
        uint32_t *upper_slot)
{
    uint32_t count = r_native_frame_alias_skin_count, lower, upper;
    uint32_t half = bytes / 2U;
    uint32_t selected = count;
    int newest_use = 0;
    for (lower = 0; lower < count; ++lower) {
        const r_native_alias_skin_t *first = &r_native_frame_alias_skins[lower];
        uint32_t address = first->span_address;
        if (!frame_alias_pair_member(first, half) || (address & 7U) ||
                address >= total || bytes >= total - address)
            continue;
        for (upper = 0; upper < count; ++upper) {
            const r_native_alias_skin_t *second =
                    &r_native_frame_alias_skins[upper];
            if (second->span_address == address + half &&
                    frame_alias_pair_member(second, half)) {
                int last_use = first->last_request_frame > second->last_request_frame ?
                        first->last_request_frame : second->last_request_frame;
                if (selected == count || last_use < newest_use) {
                    newest_use = last_use;
                    selected = lower;
                    *upper_slot = upper;
                }
                break;
            }
        }
    }
    return selected;
}

void frame_alias_source(GrMipMapId_t handle)
{
    const r_native_alias_skin_t *entry =
            &r_native_frame_alias_skins[r_native_frame_alias_last_slot];
    if (entry->raw_source && entry->mipmap == handle) {
        GrTexInfo info;
        info.smallLod = info.largeLod = (GrLOD_t)entry->lod;
        info.aspectRatio = (GrAspectRatio_t)entry->aspect;
        info.format = (GrTextureFormat_t)entry->format;
        info.data = NULL;
        grTexSource(GR_TMU0, entry->span_address, GR_MIPMAPLEVELMASK_BOTH, &info);
    } else {
        frame_gu_texture_source(handle);
    }
}

int frame_alias_skin_texture(const affinetridesc_t *descriptor, int viewmodel,
        GrMipMapId_t *mipmap, GrMipMapId_t *fullbright_mipmap,
        int *fullbright_fallback, int *fullbright_paletted, uint32_t *texture_width,
        uint32_t *texture_height, const uint8_t **grade_intensity)
{
    const byte *skin, *translation, *palette;
    const model_t *model;
    r_native_alias_skin_t *entry;
    unsigned int load_id;
    uintptr_t skin_offset;
    uint32_t color_hash, grade_hash, i, width, height, source_width, source_height;
    uint32_t bytes, available, slot, new_slot, total, alias_bytes;
    uint32_t span_address = 0, span_bytes = 0;
    GrTexInfo info;
    uint16_t source_columns[R_NATIVE_OVERLAY_TEXTURE_SIDE];
    uint16_t base_colors[256];
    uint8_t alias_grade_intensity[VID_GRADES];
    GrLOD_t width_lod, height_lod, mipmap_lod;
    GrAspectRatio_t aspect;
    GrTextureFormat_t base_format = GR_TEXFMT_ARGB_1555;
    GrMipMapId_t handle, fullbright_handle = GR_NULL_MIPMAP_HANDLE;
    int has_fullbright = 0, mask_fallback = 0, mask_paletted = 0;
    int arena_reset = 0, recycled = 0, suballocated = 0;
    nq_tex_result_t table_result;

    if (r_native_frame_idle_failed || !descriptor || !mipmap || !fullbright_mipmap ||
        !fullbright_fallback || !fullbright_paletted || !texture_width ||
        !texture_height || !grade_intensity ||
        !host_basepal || !descriptor->pskin || descriptor->skinwidth <= 0 ||
        descriptor->skinheight <= 0)
        return 0;
    *fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    *fullbright_fallback = 0;
    *fullbright_paletted = 0;
    skin = (const byte *)descriptor->pskin;
    translation = (const byte *)acolormap;
    palette = (const byte *)host_basepal;
    source_width = (uint32_t)descriptor->skinwidth;
    source_height = (uint32_t)descriptor->skinheight;
    model = currententity ? currententity->model : NULL;
    if (!translation || !model || model->type != mod_alias || !paliashdr ||
        model->cache.data != (const void *)paliashdr ||
        (uintptr_t)skin < (uintptr_t)paliashdr)
        return 0;
    load_id = Mod_AliasLoadId(model);
    if (!load_id) return 0;
    skin_offset = (uintptr_t)skin - (uintptr_t)paliashdr;

    if (r_native_frame_alias_last_load_id == load_id &&
        r_native_frame_alias_last_skin_offset == skin_offset &&
        r_native_frame_alias_last_colormap == (const void *)translation &&
        r_native_frame_alias_last_palette == palette &&
        r_native_frame_alias_last_generation == r_native_frame_arena_generation &&
        r_native_frame_alias_last_frame == r_framecount &&
        r_native_frame_alias_last_width == descriptor->skinwidth &&
        r_native_frame_alias_last_height == descriptor->skinheight &&
        r_native_frame_alias_last_slot < r_native_frame_alias_skin_count) {
        if (r_native_frame_alias_last_failed) return 0;
        *mipmap = r_native_frame_alias_last_mipmap;
        *fullbright_mipmap = r_native_frame_alias_last_fullbright_mipmap;
        *fullbright_fallback = r_native_frame_alias_last_fullbright_fallback;
        *fullbright_paletted = r_native_frame_alias_last_fullbright_paletted;
        *texture_width = r_native_frame_alias_last_texture_width;
        *texture_height = r_native_frame_alias_last_texture_height;
        *grade_intensity = viewmodel ? NULL :
                r_native_frame_alias_skins[
                r_native_frame_alias_last_slot].grade_intensity;
        return *mipmap != GR_NULL_MIPMAP_HANDLE;
    }
    if (!frame_alias_shape(source_width, source_height,
                &width, &height, &width_lod, &height_lod, &aspect))
        return 0;
    /* Glide's allocation API takes a smallest/largest LOD interval. For a
     * single-level aspect texture, use the longest axis for both endpoints. */
    mipmap_lod = width >= height ? width_lod : height_lod;
    for (i = 0U; i < width; ++i)
        source_columns[i] = (uint16_t)(((i * 2U + 1U) * source_width) /
                (width * 2U));

    /* Quake stores the player top/bottom-color translation in every
     * colormap grade. The bright row is sufficient to make an RGB skin that
     * Glide then shades with interpolated vertex color. */
    color_hash = frame_alias_color_hash(translation, palette);
    grade_hash = viewmodel ? 0U : frame_alias_grade_map_hash(translation);

    new_slot = r_native_frame_alias_skin_count;
    for (slot = 0; slot < r_native_frame_alias_skin_count; ++slot) {
        r_native_alias_skin_t *entry = &r_native_frame_alias_skins[slot];
        if (entry->generation != r_native_frame_arena_generation) {
            if (new_slot == r_native_frame_alias_skin_count) new_slot = slot;
            continue;
        }
        if (entry->load_id == load_id && entry->skin_offset == skin_offset &&
            entry->color_hash == color_hash &&
            entry->width == descriptor->skinwidth &&
            entry->height == descriptor->skinheight) {
            if (!viewmodel && (!entry->grade_fit_valid ||
                        entry->grade_hash != grade_hash)) {
                if (!frame_alias_grade_prepare(translation, palette, skin,
                            source_width, source_height, width, height,
                            source_columns, entry->grade_intensity))
                    memcpy(entry->grade_intensity,
                            r_native_frame_grade_intensity,
                            sizeof(entry->grade_intensity));
                entry->grade_hash = grade_hash;
                entry->grade_fit_valid = 1U;
            }
            handle = entry->mipmap;
            fullbright_handle = entry->fullbright_mipmap;
            mask_fallback = entry->fullbright_fallback;
            mask_paletted = entry->fullbright_paletted;
            goto cache_hit;
        }
    }
    memcpy(r_native_frame_alias_palette.rgb, palette,
            sizeof(r_native_frame_alias_palette.rgb));
    memcpy(r_native_frame_alias_translation.index, translation,
            sizeof(r_native_frame_alias_translation.index));
    table_result = NQ_TextureBuildFullbrightTable(
            NQ_TEX_ARGB1555,
            &r_native_frame_alias_palette,
            &r_native_frame_alias_translation, -1,
            &r_native_frame_alias_fullbright_table);
    if (table_result != NQ_TEX_OK) goto cache_miss;
    if (new_slot >= R_NATIVE_ALIAS_SKIN_CACHE_ENTRIES) {
        /* Entity color maps create distinct RGB skins for the same model.
         * Glide's allocator cannot free one texture, so retire the texture
         * arena after its queued users finish instead of permanently dropping
         * every new skin until the next world change. */
        if (!frame_texture_cache_reset(1, "alias-skin-entry-cap"))
            goto cache_miss;
        arena_reset = 1;
        new_slot = 0;
    }

    /* Center sampling never reaches source_width. Reuse these columns for
     * the diffuse texture, grade histogram, and fullbright mask. */
    if (r_native_frame_world_fullbright_p8) {
        unsigned used_slots = 0;
        for (i = 0; i < 256U; ++i)
            base_colors[i] = r_native_frame_alias_palette_slots[translation[i]];
        for (i = 0; i < height; ++i) {
            uint32_t source_y = ((i * 2U + 1U) * source_height) / (height * 2U);
            const byte *source_row = skin + source_y * source_width;
            byte *dest_row = (byte *)r_native_frame_overlay_pixels + i * width;
            uint32_t x;
            for (x = 0; x < width; ++x) {
                unsigned index = source_row[source_columns[x]];
                unsigned slot = base_colors[index];
                if (index >= 224U) has_fullbright = 1;
                used_slots |= slot;
                dest_row[x] = (byte)slot;
            }
        }
        /* A sampled color with no exact palette slot uses 1555. */
        if (used_slots < R_NATIVE_ALIAS_P8_UNMAPPED)
            base_format = GR_TEXFMT_P_8;
    }
    if (base_format == GR_TEXFMT_ARGB_1555) {
        for (i = 0; i < 256U; ++i) {
            base_colors[i] = frame_overlay_palette_pixel(palette, translation[i]);
            /* The base pass is opaque. Its alpha bit selects the emissive
             * texels during the depth-equal overlay, even after translation. */
            if (i < 224U) base_colors[i] &= 0x7fffU;
        }
        for (i = 0; i < height; ++i) {
            uint32_t source_y = ((i * 2U + 1U) * source_height) / (height * 2U);
            const byte *source_row = skin + source_y * source_width;
            uint16_t *dest_row = r_native_frame_overlay_pixels + i * width;
            uint32_t x;
            for (x = 0; x < width; ++x) {
                unsigned index = source_row[source_columns[x]];
                if (index >= 224U) has_fullbright = 1;
                dest_row[x] = base_colors[index];
            }
        }
    }

    if (base_format == GR_TEXFMT_P_8 && has_fullbright &&
            frame_alias_can_use_paletted_mask(&r_native_frame_alias_fullbright_table.texel[224])) {
        /* AP88 keeps the exact palette index and adds a per-texel flag.
         * The overlay admits alpha 255 only.
         * Expand backwards because the byte indices share the word buffer. */
        for (i = height; i > 0; --i) {
            uint32_t y = i - 1U;
            uint32_t source_y = ((y * 2U + 1U) * source_height) / (height * 2U);
            const byte *source_row = skin + source_y * source_width;
            const byte *indexed_row = (const byte *)r_native_frame_overlay_pixels + y * width;
            uint16_t *dest_row = r_native_frame_overlay_pixels + y * width;
            uint32_t x;
            for (x = width; x > 0; --x)
                dest_row[x - 1U] = indexed_row[x - 1U] |
                        (source_row[source_columns[x - 1U]] >= 224U ? 0xff00U : 0x7f00U);
        }
        base_format = GR_TEXFMT_AP_88;
    }
    info.smallLod = info.largeLod = mipmap_lod;
    info.aspectRatio = aspect;
    info.format = base_format;
    info.data = r_native_frame_overlay_pixels;
    bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    alias_bytes = bytes;
    total = r_native_frame_tmu_bytes[GR_TMU0];
    for (;;) {
        uint32_t upper_slot = r_native_frame_alias_skin_count;
        const char *reset_cause = "alias-skin-memory-pressure";
        available = (uint32_t)guTexMemQueryAvail(GR_TMU0);
        slot = r_native_frame_alias_skin_count;
        if (!arena_reset && bytes &&
                (available < bytes || available - bytes < R_NATIVE_ALIAS_TEXTURE_RESERVE_BYTES) &&
                (!has_fullbright || base_format != GR_TEXFMT_P_8)) {
            slot = frame_alias_recycle_slot(bytes, total, r_framecount - 8);
            /* A weapon is drawn after the scene. Retire both readers before
             * merging adjacent reservations, even if an alias drew earlier
             * this frame. Existing tail loans are outside these spans. */
            if (slot == r_native_frame_alias_skin_count && viewmodel &&
                    available < bytes && total == 1024U * 1024U &&
                    bytes == 128U * 1024U)
                slot = frame_alias_viewmodel_pair(bytes, total, &upper_slot);
            /* If no idle single span or adjacent 64 KiB pair fits for the
             * viewmodel, drain queued readers and reclaim one recent
             * same-span skin before resetting every world/lightmap texture. */
            if (slot == r_native_frame_alias_skin_count && viewmodel &&
                    available < bytes && total == 1024U * 1024U)
                slot = frame_alias_recycle_slot(bytes, total, r_framecount);
        }
        if (slot == r_native_frame_alias_skin_count && (available >= bytes
#ifdef NQ_DOS_SST1
                || (!arena_reset && bytes)
#endif
                )) {
            handle = frame_alias_skin_allocate(width, height, mipmap_lod,
                    aspect, base_format);
            if (handle != GR_NULL_MIPMAP_HANDLE) {
#ifdef NQ_DOS_SST1
                if (!RNB_TextureAddress(handle, &span_address)) {
                    r_native_frame_idle_failed = 1;
                    goto cache_miss;
                }
                span_bytes = bytes;
#else
                uint32_t remaining = guTexMemQueryAvail(GR_TMU0);
                if (remaining <= total && bytes <= total - remaining) {
                    span_address = total - remaining - bytes;
                    span_bytes = bytes;
                }
#endif
                slot = new_slot;
                break;
            }
#ifdef NQ_DOS_SST1
            if (r_native_frame_idle_failed || RNB_LastError()) {
                r_native_frame_idle_failed = 1;
                goto cache_miss;
            }
#endif
            if (available >= bytes)
                reset_cause = "alias-skin-allocation-failed";
        }
#ifdef NQ_DOS_SST1
        /* Aggregate world space may still have no contiguous fit. Try an
         * existing alias reservation whose last draw was in an earlier view. */
        if (slot == r_native_frame_alias_skin_count && !arena_reset && bytes &&
                total == 2U * 1024U * 1024U && r_native_frame_world_pending_present &&
                !(r_native_frame_test_failed_allocation_class == R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN &&
                  r_native_frame_test_failed_allocation_tmu == GR_TMU0 &&
                  r_native_frame_test_failed_allocation_width == (int)width &&
                  r_native_frame_test_failed_allocation_height == (int)height))
            slot = frame_alias_recycle_slot(bytes, total, r_framecount - 1);
#endif
        if (slot < r_native_frame_alias_skin_count) {
            const r_native_alias_skin_t *entry = &r_native_frame_alias_skins[slot];
            if (!frame_wait_idle("alias-skin-span-reuse"))
                goto cache_miss;
            span_address = entry->span_address;
            span_bytes = entry->span_bytes;
            handle = entry->mipmap;
            if (upper_slot < r_native_frame_alias_skin_count) {
                r_native_alias_skin_t *upper = &r_native_frame_alias_skins[upper_slot];
                Con_DPrintf("Glide: viewmodel coalesced frame=%d model=%s range=%lu+%lu lower=%lu@%d upper=%lu@%d\n",
                        r_framecount, model->name, (unsigned long)span_address,
                        (unsigned long)bytes, (unsigned long)slot,
                        entry->last_request_frame, (unsigned long)upper_slot,
                        upper->last_request_frame);
                span_bytes += upper->span_bytes;
                memset(upper, 0, sizeof(*upper));
            }
            recycled = 1;
            r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
            Con_DPrintf("Glide: alias span recycled frame=%d owner_frame=%d model=%s offset=%lu bytes=%lu capacity=%lu\n",
                    r_framecount, entry->last_request_frame, model->name,
                    (unsigned long)span_address, (unsigned long)bytes,
                    (unsigned long)span_bytes);
            break;
        }
        if (!arena_reset && total <= 1024U * 1024U && bytes && !(bytes & 7U) &&
                (!has_fullbright || base_format != GR_TEXFMT_P_8)) {
            r_native_alias_skin_t *owner = frame_alias_tail_find(bytes);
            if (owner) {
                /* Recycled skins already retired readers of the original
                 * reservation. Its unused tail can hold an independent skin. */
                slot = new_slot;
                handle = MAX_MIPMAPS_PER_SST + R_NATIVE_WORLD_TAIL_SLOTS + slot;
                span_address = frame_alias_tail_claim(owner, bytes);
                span_bytes = bytes;
                suballocated = 1;
                Con_DPrintf("Glide: alias skin borrowed tail frame=%d model=%s offset=%lu bytes=%lu\n",
                        r_framecount, model->name, (unsigned long)span_address,
                        (unsigned long)bytes);
                break;
            }
        }
        /* Keep resident or smaller skins usable after an empty-arena
         * failure. Repeating the drain would discard those skins too. */
        if (arena_reset) r_native_frame_alias_retry_failed = 1;
        if (r_native_frame_alias_retry_failed) goto cache_miss;
        Con_DPrintf("Glide: alias pressure request frame=%d model=%s bytes=%lu free=%lu\n",
                r_framecount, model->name, (unsigned long)bytes, (unsigned long)available);
        frame_texture_pressure_report("alias-skin", model->name, bytes, available);
        if (!frame_texture_cache_reset(1, reset_cause)) goto cache_miss;
        arena_reset = 1;
        new_slot = 0;
    }

    if (viewmodel || !frame_alias_grade_prepare(translation, palette, skin,
                source_width, source_height, width, height, source_columns,
                alias_grade_intensity))
        memcpy(alias_grade_intensity, r_native_frame_grade_intensity,
                sizeof(alias_grade_intensity));
    if (recycled || suballocated)
        grTexDownloadMipMap(GR_TMU0, span_address, GR_MIPMAPLEVELMASK_BOTH, &info);
    else
        guTexDownloadMipMap(handle, r_native_frame_overlay_pixels, NULL);
    if (has_fullbright && base_format != GR_TEXFMT_P_8) {
        fullbright_handle = handle;
    } else if (has_fullbright) {
        fullbright_handle = frame_alias_fullbright_cache_find(load_id, skin_offset,
                descriptor->skinwidth, descriptor->skinheight,
                &r_native_frame_alias_fullbright_table.texel[224], &mask_paletted);
        if (fullbright_handle != GR_NULL_MIPMAP_HANDLE) {
            ++r_native_frame_alias_fullbright_reuses;
        } else {
            mask_paletted = frame_alias_can_use_paletted_mask(
                    &r_native_frame_alias_fullbright_table.texel[224]);
            bytes = width * height * (mask_paletted ? 1U : 2U);
            available = (uint32_t)guTexMemQueryAvail(GR_TMU0);
            if (available < bytes ||
                available - bytes < R_NATIVE_ALIAS_TEXTURE_RESERVE_BYTES) {
                mask_fallback = 1;
            } else {
                fullbright_handle = frame_alias_skin_allocate(width, height,
                        mipmap_lod, aspect, mask_paletted ? GR_TEXFMT_P_8 :
                        GR_TEXFMT_ARGB_1555);
                if (fullbright_handle == GR_NULL_MIPMAP_HANDLE) {
                    mask_fallback = 1;
                } else {
                    for (i = 0; i < height; ++i) {
                        uint32_t source_y = ((i * 2U + 1U) * source_height) /
                                (height * 2U);
                        const byte *source_row = skin + source_y * source_width;
                        uint16_t *dest_row = r_native_frame_overlay_pixels +
                                i * width;
                        uint32_t x;
                        if (mask_paletted) {
                            byte *dest_index = (byte *)r_native_frame_overlay_pixels +
                                    i * width;
                            for (x = 0; x < width; ++x) {
                                unsigned index = source_row[source_columns[x]];
                                dest_index[x] = index >= 224U ?
                                        (byte)r_native_frame_alias_palette_slots[index] : 0U;
                            }
                        } else {
                            for (x = 0; x < width; ++x) {
                                unsigned index = source_row[source_columns[x]];
                                dest_row[x] =
                                        r_native_frame_alias_fullbright_table.texel[index];
                            }
                        }
                    }
                    guTexDownloadMipMap(fullbright_handle,
                            r_native_frame_overlay_pixels, NULL);
                }
            }
        }
    }
    entry = &r_native_frame_alias_skins[slot];
    entry->load_id = load_id;
    entry->skin_offset = skin_offset;
    entry->color_hash = color_hash;
    entry->grade_hash = grade_hash;
    entry->grade_fit_valid = (uint8_t)!viewmodel;
    entry->generation = r_native_frame_arena_generation;
    entry->width = descriptor->skinwidth;
    entry->height = descriptor->skinheight;
    entry->mipmap = handle;
    entry->fullbright_mipmap = fullbright_handle;
    memcpy(entry->fullbright_colors,
            &r_native_frame_alias_fullbright_table.texel[224],
            sizeof(entry->fullbright_colors));
    entry->fullbright_fallback = (uint8_t)mask_fallback;
    entry->fullbright_paletted = (uint8_t)mask_paletted;
    memcpy(entry->grade_intensity, alias_grade_intensity,
            sizeof(entry->grade_intensity));
    entry->span_address = span_address;
    entry->span_bytes = span_bytes;
    entry->live_bytes = alias_bytes;
    entry->raw_source = (uint8_t)(recycled || suballocated);
    entry->lod = (uint8_t)mipmap_lod;
    entry->aspect = (uint8_t)aspect;
    entry->format = (uint8_t)base_format;
    if (slot == r_native_frame_alias_skin_count) ++r_native_frame_alias_skin_count;
    ++r_native_frame_alias_skin_uploads;

cache_hit:
    r_native_frame_alias_skins[slot].last_request_frame = r_framecount;
    r_native_frame_alias_last_slot = slot;
    r_native_frame_alias_last_load_id = load_id;
    r_native_frame_alias_last_skin_offset = skin_offset;
    r_native_frame_alias_last_colormap = (const void *)translation;
    r_native_frame_alias_last_palette = palette;
    r_native_frame_alias_last_generation = r_native_frame_arena_generation;
    r_native_frame_alias_last_frame = r_framecount;
    r_native_frame_alias_last_width = descriptor->skinwidth;
    r_native_frame_alias_last_height = descriptor->skinheight;
    r_native_frame_alias_last_texture_width = width;
    r_native_frame_alias_last_texture_height = height;
    r_native_frame_alias_last_failed = 0;
    r_native_frame_alias_last_mipmap = handle;
    r_native_frame_alias_last_fullbright_mipmap = fullbright_handle;
    r_native_frame_alias_last_fullbright_fallback = mask_fallback;
    r_native_frame_alias_last_fullbright_paletted = mask_paletted;
    *mipmap = handle;
    *fullbright_mipmap = fullbright_handle;
    *fullbright_fallback = mask_fallback;
    *fullbright_paletted = mask_paletted;
    *texture_width = width;
    *texture_height = height;
    *grade_intensity = viewmodel ? NULL :
            r_native_frame_alias_skins[slot].grade_intensity;
    return 1;

cache_miss:
    r_native_frame_alias_last_load_id = load_id;
    r_native_frame_alias_last_skin_offset = skin_offset;
    r_native_frame_alias_last_colormap = (const void *)translation;
    r_native_frame_alias_last_palette = palette;
    r_native_frame_alias_last_generation = r_native_frame_arena_generation;
    r_native_frame_alias_last_frame = r_framecount;
    r_native_frame_alias_last_width = descriptor->skinwidth;
    r_native_frame_alias_last_height = descriptor->skinheight;
    r_native_frame_alias_last_failed = 1;
    r_native_frame_alias_last_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_alias_last_fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_alias_last_fullbright_fallback = 0;
    r_native_frame_alias_last_fullbright_paletted = 0;
    return 0;
}

int frame_alias_vertex(GrVertex *out, const finalvert_t *in,
        int seam_corrected, int facesfront, int seamfixup, int viewmodel,
        uint32_t source_width, uint32_t source_height,
        uint32_t texture_width, uint32_t texture_height,
        const uint8_t *grade_intensity)
{
    double reciprocal_z, oow, ooz, s, t, x, y, uv_scale;
    uint32_t coordinate_side;
    int light_row;
    float shade;
    if (!out || !in || in->v[5] <= 0 || vid.width <= 0 || vid.height <= 0)
        return 0;
    reciprocal_z = (double)in->v[5] / 2147483648.0;
    /* Quake triples weapon depth while UV interpolation uses true distance. */
    oow = reciprocal_z / (viewmodel ? 3.0 : 1.0);
    ooz = reciprocal_z * 65535.0;
    if (!(oow > 0.0) || !(ooz > 0.0) || ooz > 65535.0 ||
        !frame_finite(oow) || !frame_finite(ooz))
        return 0;
    /* Alias stverts are stored as signed 16.16 skin texel coordinates. */
    s = (double)in->v[2];
    t = (double)in->v[3];
    if (!seam_corrected && !facesfront && (in->flags & ALIAS_ONSEAM))
        s += (double)seamfixup;
    s /= 65536.0;
    t /= 65536.0;
    s *= (double)texture_width / (double)source_width;
    t *= (double)texture_height / (double)source_height;
    /* Glide normalizes the longest axis to 0..256 and scales the shorter
     * axis by the texture aspect ratio. Scaling each axis to 0..256 stretches
     * 2:1 skins past the texture edge and collapses half the model to clamp. */
    coordinate_side = texture_width > texture_height ?
            texture_width : texture_height;
    uv_scale = (double)frame_glide_uv_scale(coordinate_side);
    s *= uv_scale;
    t *= uv_scale;
    x = (double)in->v[0] * 640.0 / (double)vid.width;
    y = (double)in->v[1] * 480.0 / (double)vid.height;
    if (!frame_finite(s) || !frame_finite(t) || !frame_finite(x) ||
        !frame_finite(y) || s > FLT_MAX || s < -FLT_MAX ||
        t > FLT_MAX || t < -FLT_MAX || x > FLT_MAX || x < -FLT_MAX ||
        y > FLT_MAX || y < -FLT_MAX)
        return 0;
    light_row = (in->v[4] & 0xff00) >> 8;
    if (light_row > 63) light_row = 63;
    shade = !viewmodel && grade_intensity ?
            (float)grade_intensity[light_row] :
            r_native_frame_grade_intensity_valid ?
            (float)r_native_frame_grade_intensity[light_row] :
            (float)(63 - light_row) * (255.0f / 63.0f);
    memset(out, 0, sizeof(*out));
    out->x = (float)x;
    out->y = (float)y;
    out->r = shade;
    out->g = shade;
    out->b = shade;
    out->a = 255.0f;
    out->oow = (float)oow;
    out->ooz = (float)ooz;
    out->tmuvtx[0].sow = (float)(s * oow);
    out->tmuvtx[0].tow = (float)(t * oow);
    out->tmuvtx[0].oow = (float)oow;
    return 1;
}

int R_NativeFrameDrawAliasTriangles(const void *affine_descriptor,
        uint32_t vertex_count, int seam_corrected, int reverse_order)
{
    enum { vertex_cache_size = 32 };
    static GrVertex cached_vertices[vertex_cache_size];
    const affinetridesc_t *descriptor =
            (const affinetridesc_t *)affine_descriptor;
    uint16_t vertex_keys[vertex_cache_size];
    GrMipMapId_t mipmap, fullbright_mipmap;
    const uint8_t *grade_intensity;
    uint32_t texture_width, texture_height;
    int triangle_index, triangle_end, triangle_step;
    int viewmodel, fullbright_fallback, fullbright_paletted, reuse_vertices;
    if (!R_NativeFrameIsActive()) return 0;
    if (r_native_frame_alias_failure_pending) return 1;
    /* Keep this draw owned by Glide so the caller does not rasterize it into
     * the frame that is already being quarantined. */
    if (r_native_frame_idle_failed) return 1;
    viewmodel = currententity == &cl.viewent;
    if (viewmodel) {
        r_native_frame_viewmodel_model = currententity->model;
        r_native_frame_viewmodel_frame = currententity->frame;
    }
    frame_world_palette_prepare();
    ++r_native_frame_alias_draw_calls;
    if (viewmodel) {
        ++r_native_frame_viewmodel_draw_calls;
    }
    if (!descriptor || !descriptor->ptriangles || !descriptor->pfinalverts ||
        !vertex_count || vertex_count > MAXALIASVERTS ||
        descriptor->numtriangles <= 0 ||
        descriptor->numtriangles > R_NATIVE_ALIAS_MAX_TRIANGLES ||
        !frame_span(descriptor->pfinalverts, vertex_count,
                sizeof(*descriptor->pfinalverts),
                offsetof(struct { char c; finalvert_t value; }, value)) ||
        !frame_span(descriptor->ptriangles,
                (uint32_t)descriptor->numtriangles,
                sizeof(*descriptor->ptriangles),
                offsetof(struct { char c; mtriangle_t value; }, value))) {
        ++r_native_frame_alias_skipped_triangles;
        if (viewmodel) ++r_native_frame_viewmodel_skipped_triangles;
        return 1;
    }
    if (!frame_alias_skin_texture(descriptor, viewmodel, &mipmap, &fullbright_mipmap,
                &fullbright_fallback, &fullbright_paletted,
                &texture_width, &texture_height, &grade_intensity)) {
        r_native_frame_alias_skipped_triangles +=
                (uint32_t)descriptor->numtriangles;
        if (viewmodel)
            r_native_frame_viewmodel_skipped_triangles +=
                    (uint32_t)descriptor->numtriangles;
        return 1;
    }
    if (viewmodel) {
        r_native_frame_viewmodel_texture_width = texture_width;
        r_native_frame_viewmodel_texture_height = texture_height;
    }

    frame_world_indexed_palette_select(0);
    frame_use_alias_pipeline();
    if (r_native_frame_bound_texture != mipmap) {
        frame_alias_source(mipmap);
        r_native_frame_bound_texture = mipmap;
    }
    /* Projected vertices, skin dimensions and lighting belong to this draw.
     * Only the back-seam adjustment varies between triangles in the batch. */
    reuse_vertices = descriptor->numtriangles > 1;
    if (reuse_vertices) memset(vertex_keys, 0xff, sizeof(vertex_keys));
    triangle_index = reverse_order ? descriptor->numtriangles - 1 : 0;
    triangle_end = reverse_order ? -1 : descriptor->numtriangles;
    triangle_step = reverse_order ? -1 : 1;
    for (; triangle_index != triangle_end; triangle_index += triangle_step) {
        const mtriangle_t *triangle =
                &descriptor->ptriangles[triangle_index];
        const finalvert_t *input[3];
        GrVertex output[3], fullbright_output[3];
        int64_t determinant;
        int i;
        for (i = 0; i < 3; ++i) {
            if (triangle->vertindex[i] < 0 ||
                (uint32_t)triangle->vertindex[i] >= vertex_count)
                break;
            input[i] = &descriptor->pfinalverts[triangle->vertindex[i]];
        }
        /* Validate signed reciprocal depths before culling so malformed
         * input still contributes to the skipped-geometry counters. */
        if (i != 3 || input[0]->v[5] <= 0 || input[1]->v[5] <= 0 ||
                input[2]->v[5] <= 0 || vid.width <= 0 || vid.height <= 0) {
            ++r_native_frame_alias_skipped_triangles;
            if (viewmodel) ++r_native_frame_viewmodel_skipped_triangles;
            continue;
        }
        determinant = ((int64_t)input[0]->v[1] - input[1]->v[1]) *
                    ((int64_t)input[0]->v[0] - input[2]->v[0]) -
                ((int64_t)input[0]->v[0] - input[1]->v[0]) *
                    ((int64_t)input[0]->v[1] - input[2]->v[1]);
        if (determinant >= 0) continue;
        for (i = 0; i < 3; ++i) {
            uint32_t key = (uint32_t)triangle->vertindex[i];
            unsigned slot = 0;
            if (reuse_vertices) {
                if (!seam_corrected && !triangle->facesfront &&
                        (input[i]->flags & ALIAS_ONSEAM))
                    key += MAXALIASVERTS;
                slot = (key ^ (key >> 5)) & (vertex_cache_size - 1U);
                if (vertex_keys[slot] == key) {
                    output[i] = cached_vertices[slot];
                    continue;
                }
            }
            if (!frame_alias_vertex(&output[i], input[i], seam_corrected,
                    triangle->facesfront, descriptor->seamfixupX16,
                    viewmodel, (uint32_t)descriptor->skinwidth,
                    (uint32_t)descriptor->skinheight,
                    texture_width, texture_height, grade_intensity))
                break;
            if (reuse_vertices) {
                vertex_keys[slot] = (uint16_t)key;
                cached_vertices[slot] = output[i];
            }
        }
        if (i != 3) {
            ++r_native_frame_alias_skipped_triangles;
            if (viewmodel) ++r_native_frame_viewmodel_skipped_triangles;
            continue;
        }
        /* Glide's triangle submit returns void. Inject only at this adapter
         * boundary, after a valid triangle has been prepared but before any
         * native command is issued, so recovery tests do not pretend Glide
         * reported a device-side raster error. */
        if (!r_native_frame_test_alias_failure_consumed &&
                r_native_test_fail_alias.value != 0.0f) {
            const char *model_name = currententity && currententity->model ?
                    currententity->model->name : "unknown";
            r_native_frame_test_alias_failure_consumed = 1;
            r_native_frame_alias_failure_pending = 1;
            Cvar_SetValue("r_native_test_fail_alias", 0.0f);
            Con_Printf("NQFAIL_ALIAS model=%s triangle=%d triangles=%d\n",
                    model_name, triangle_index, descriptor->numtriangles);
            return 1;
        }
        frame_submit_triangle(&output[0], &output[1], &output[2]);
        ++r_native_frame_alias_triangles;
        if (viewmodel) ++r_native_frame_viewmodel_triangles;
        if (fullbright_mipmap != GR_NULL_MIPMAP_HANDLE) {
            memcpy(fullbright_output, output, sizeof(output));
            for (i = 0; i < 3; ++i) {
                fullbright_output[i].r = 255.0f;
                fullbright_output[i].g = 255.0f;
                fullbright_output[i].b = 255.0f;
                fullbright_output[i].a = 255.0f;
            }
            frame_use_fullbright_pipeline(fullbright_paletted, fullbright_mipmap == mipmap);
            if (r_native_frame_bound_texture != fullbright_mipmap) {
                frame_alias_source(fullbright_mipmap);
                r_native_frame_bound_texture = fullbright_mipmap;
            }
            frame_submit_triangle(&fullbright_output[0], &fullbright_output[1],
                    &fullbright_output[2]);
            ++r_native_frame_alias_fullbright_passes;
            frame_use_alias_pipeline();
            if (r_native_frame_bound_texture != mipmap) {
                frame_alias_source(mipmap);
                r_native_frame_bound_texture = mipmap;
            }
        } else if (fullbright_fallback) {
            ++r_native_frame_alias_fullbright_fallbacks;
        }
    }
    return 1;
}

int frame_sprite_uv_scale(uint32_t width, uint32_t height,
        float *uv_scale)
{
    r_native_overlay_texture_plan_t plan;
    if (!uv_scale || !frame_overlay_texture_plan(width, height, &plan))
        return 0;
    *uv_scale = frame_glide_uv_scale(plan.long_side);
    return frame_finite((double)*uv_scale) && *uv_scale > 0.0f;
}

void frame_project_sprite_point(emitpoint_t *out, const float point[5])
{
    float scale;
    out->zi = 1.0 / point[2];
    scale = xscale * out->zi;
    out->u = xcenter + scale * point[0];
    scale = yscale * out->zi;
    out->v = ycenter - scale * point[1];
    out->s = point[3];
    out->t = point[4];
}

int frame_clip_sprite_near(const vec5_t *winding, uint32_t count,
        emitpoint_t output[MAXWORKINGVERTS + 1])
{
    vec5_t view[MAXWORKINGVERTS];
    uint32_t i, axis, written = 0;
    for (i = 0; i < count; ++i) {
        vec3_t relative;
        VectorSubtract(winding[i], r_origin, relative);
        TransformVector(relative, view[i]);
        view[i][3] = winding[i][3];
        view[i][4] = winding[i][4];
        for (axis = 0; axis < 5U; ++axis)
            if (!frame_finite(view[i][axis])) return -1;
    }
    for (i = 0; i < count; ++i) {
        const float *a = view[i];
        const float *b = view[i + 1U == count ? 0U : i + 1U];
        if (a[2] >= R_NATIVE_GLIDE_NEAR_Z) {
            if (written == MAXWORKINGVERTS + 1U) return -1;
            frame_project_sprite_point(&output[written++], a);
        }
        if ((a[2] < R_NATIVE_GLIDE_NEAR_Z && b[2] > R_NATIVE_GLIDE_NEAR_Z) ||
            (a[2] > R_NATIVE_GLIDE_NEAR_Z && b[2] < R_NATIVE_GLIDE_NEAR_Z)) {
            vec5_t clipped;
            double fraction = (R_NATIVE_GLIDE_NEAR_Z - (double)a[2]) /
                    ((double)b[2] - (double)a[2]);
            if (written == MAXWORKINGVERTS + 1U) return -1;
            for (axis = 0; axis < 5U; ++axis)
                clipped[axis] = (float)(a[axis] +
                        fraction * ((double)b[axis] - (double)a[axis]));
            clipped[2] = R_NATIVE_GLIDE_NEAR_Z;
            frame_project_sprite_point(&output[written++], clipped);
        }
    }
    return (int)written;
}

int frame_sprite_vertex(GrVertex *out, const emitpoint_t *in,
        float uv_scale)
{
    double oow, ooz, x, y, s, t;
    if (!out || !in || vid.width <= 0 || vid.height <= 0 ||
        !(uv_scale > 0.0f) || !frame_finite((double)uv_scale) ||
        !(in->zi > 0.0f) || !frame_finite(in->zi) ||
        !frame_finite(in->u) || !frame_finite(in->v) ||
        !frame_finite(in->s) || !frame_finite(in->t))
        return 0;
    oow = in->zi;
    ooz = oow * 65535.0;
    x = (double)in->u * 640.0 / (double)vid.width;
    y = (double)in->v * 480.0 / (double)vid.height;
    /* emitpoint UVs are source texels; Glide coordinates span 0..256 across
     * LOD0, so scale by the power-of-two side used by the uploaded sprite. */
    s = (double)in->s * (double)uv_scale;
    t = (double)in->t * (double)uv_scale;
    if (!(ooz > 0.0) || ooz > 65535.0 ||
        !frame_finite(ooz) || !frame_finite(x) || !frame_finite(y) ||
        !frame_finite(s) || !frame_finite(t) ||
        oow > FLT_MAX || oow < -FLT_MAX ||
        x > FLT_MAX || x < -FLT_MAX || y > FLT_MAX || y < -FLT_MAX ||
        s > FLT_MAX || s < -FLT_MAX || t > FLT_MAX || t < -FLT_MAX)
        return 0;
    memset(out, 0, sizeof(*out));
    out->x = (float)x;
    out->y = (float)y;
    out->r = 255.0f;
    out->g = 255.0f;
    out->b = 255.0f;
    out->a = 255.0f;
    out->oow = (float)oow;
    out->ooz = (float)ooz;
    out->tmuvtx[0].sow = (float)(s * oow);
    out->tmuvtx[0].tow = (float)(t * oow);
    out->tmuvtx[0].oow = (float)oow;
    return 1;
}

int R_NativeFrameDrawSprite(uint32_t vertex_count, const void *vertices,
        const void *sprite_frame, const void *near_winding, int entity_frame)
{
    const emitpoint_t *input = (const emitpoint_t *)vertices;
    const mspriteframe_t *frame = (const mspriteframe_t *)sprite_frame;
    emitpoint_t clipped[MAXWORKINGVERTS + 1];
    GrMipMapId_t mipmap;
    uint32_t triangle_index;
    float uv_scale;
    if (!R_NativeFrameIsActive()) return 0;
    if (r_native_frame_alias_failure_pending) return 1;
    if (r_native_frame_idle_failed) return 0;
    ++r_native_frame_sprite_draw_calls;
    ++r_native_frame_sprite_frame_draw_calls;
    if (!input || !frame || vertex_count < 3U ||
        vertex_count > MAXWORKINGVERTS || frame->width <= 0 ||
        frame->height <= 0 || frame->width > (int)R_NATIVE_OVERLAY_TEXTURE_SIDE ||
        frame->height > (int)R_NATIVE_OVERLAY_TEXTURE_SIDE || !frame->pixels ||
        !host_basepal || !frame_span(input, vertex_count, sizeof(*input),
                offsetof(struct { char c; emitpoint_t value; }, value))) {
        ++r_native_frame_sprite_skipped_triangles;
        return 1;
    }
    if (near_winding) {
        int count;
        if (!frame_span(near_winding, vertex_count, sizeof(vec5_t),
                    offsetof(struct { char c; vec5_t value; }, value))) {
            r_native_frame_sprite_skipped_triangles += vertex_count - 2U;
            return 1;
        }
        count = frame_clip_sprite_near((const vec5_t *)near_winding,
                vertex_count, clipped);
        if (count < 0) {
            r_native_frame_sprite_skipped_triangles += vertex_count - 2U;
            return 1;
        }
        if (count < 3) return 1;
        vertex_count = (uint32_t)count;
        input = clipped;
    }

    if (!frame_sprite_uv_scale((uint32_t)frame->width,
                (uint32_t)frame->height, &uv_scale)) {
        r_native_frame_sprite_skipped_triangles += vertex_count - 2U;
        return 1;
    }

    if (!frame_overlay_picture_texture((const byte *)frame->pixels,
            frame->width, 0U, 0U, (uint32_t)frame->width,
            (uint32_t)frame->height, host_basepal, TRANSPARENT_COLOR, NULL,
            frame, &mipmap)) {
        r_native_frame_sprite_skipped_triangles += vertex_count - 2U;
        return 1;
    }
    frame_record_sprite_selection(frame, entity_frame);
    frame_use_sprite_pipeline();
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
            GR_TEXTURECLAMP_CLAMP);
    /* Quake's software sprite sampler uses nearest indexed texels. */
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    if (r_native_frame_bound_texture != mipmap) {
        frame_gu_texture_source(mipmap);
        r_native_frame_bound_texture = mipmap;
    }

    for (triangle_index = 1U; triangle_index + 1U < vertex_count;
            ++triangle_index) {
        GrVertex output[3];
        if (!frame_sprite_vertex(&output[0], &input[0], uv_scale) ||
            !frame_sprite_vertex(&output[1], &input[triangle_index], uv_scale) ||
            !frame_sprite_vertex(&output[2], &input[triangle_index + 1U],
                    uv_scale)) {
            ++r_native_frame_sprite_skipped_triangles;
            ++r_native_frame_sprite_frame_skipped_triangles;
            continue;
        }
        frame_submit_triangle(&output[0], &output[1], &output[2]);
        ++r_native_frame_sprite_triangles;
        ++r_native_frame_sprite_frame_triangles;
    }
    return 1;
}

int R_NativeFrameDrawParticle(int x, int y, int width, int aspect_shift,
        float reciprocal_z, uint8_t palette_index)
{
    GrVertex vertices[4];
    double ooz = 0.0, x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    const byte *rgb;
    const char *trace_result = "submitted";
    int height = 0, i, trace, draw_failed = 0;
    uint32_t rgb24;
    uint32_t trace_sequence = 0;
    if (!R_NativeFrameIsActive()) return 0;
    if (r_native_frame_alias_failure_pending) return 1;
    if (r_native_frame_idle_failed) return 0;
    ++r_native_frame_particle_count;
    trace = developer.value != 0.0f &&
            r_native_lfb_capture.value != 0.0f &&
            (r_native_lfb_capture_frame.value <= 0.0f ||
             r_native_lfb_capture_frame.value == (float)r_framecount);
    if (trace) {
        if (r_native_frame_particle_trace_frame != r_framecount) {
            r_native_frame_particle_trace_frame = r_framecount;
            r_native_frame_particle_trace_sequence = 0;
        }
        trace_sequence = ++r_native_frame_particle_trace_sequence;
    }
    rgb = NULL;
    if (!host_basepal || vid.width <= 0 || vid.height <= 0 || width <= 0 ||
        width > 16 || aspect_shift < 0 || aspect_shift > 2 ||
        !(reciprocal_z > 0.0f) || !frame_finite(reciprocal_z)) {
        ++r_native_frame_particle_skipped;
        trace_result = "invalid-input";
        goto trace_particle;
    }
    height = width << aspect_shift;
    if (x < r_refdef.vrect.x || y < r_refdef.vrect.y ||
        x + width > r_refdef.vrectright ||
        y + height > r_refdef.vrectbottom) {
        ++r_native_frame_particle_skipped;
        trace_result = "outside-view";
        goto trace_particle;
    }
    ooz = (double)reciprocal_z * 65535.0;
    if (!(ooz > 0.0) || ooz > 65535.0 || !frame_finite(ooz)) {
        ++r_native_frame_particle_skipped;
        trace_result = "invalid-depth";
        goto trace_particle;
    }
    x0 = (double)x * 640.0 / (double)vid.width;
    y0 = (double)y * 480.0 / (double)vid.height;
    x1 = (double)(x + width) * 640.0 / (double)vid.width;
    y1 = (double)(y + height) * 480.0 / (double)vid.height;
    if (!frame_finite(x0) || !frame_finite(y0) ||
        !frame_finite(x1) || !frame_finite(y1) ||
        x0 > FLT_MAX || x0 < -FLT_MAX || y0 > FLT_MAX || y0 < -FLT_MAX ||
        x1 > FLT_MAX || x1 < -FLT_MAX || y1 > FLT_MAX || y1 < -FLT_MAX) {
        ++r_native_frame_particle_skipped;
        trace_result = "invalid-screen-coordinates";
        goto trace_particle;
    }
    rgb = host_basepal + (uint32_t)palette_index * 3U;
#ifdef NQ_DOS_SST1
    /* The owned FBI rectangle path consumes the particle's normalized
     * reciprocal-Z value as raw Z16 and uses the same GEQUAL test as the
     * triangle pipeline. Its coordinates are integer-exact only at the native
     * 640x480 logical size; scaled modes keep the triangle path. */
    if (vid.width == 640 && vid.height == 480 &&
        x0 == (double)x && y0 == (double)y &&
        x1 == (double)(x + width) && y1 == (double)(y + height)) {
        rgb24 = ((uint32_t)rgb[0] << 16) |
                ((uint32_t)rgb[1] << 8) | (uint32_t)rgb[2];
        frame_use_flat_pipeline(1);
        if (!RNB_DrawParticleRect((uint32_t)x, (uint32_t)y,
                (uint32_t)(x + width), (uint32_t)(y + height), rgb24,
                (uint32_t)ooz)) {
            ++r_native_frame_particle_skipped;
            trace_result = "rect-submit-failed";
            draw_failed = 1;
            goto trace_particle;
        }
        ++r_native_frame_particle_quads;
        goto trace_particle;
    }
#endif
    memset(vertices, 0, sizeof(vertices));
    for (i = 0; i < 4; ++i) {
        vertices[i].r = (float)rgb[0];
        vertices[i].g = (float)rgb[1];
        vertices[i].b = (float)rgb[2];
        vertices[i].a = 255.0f;
        vertices[i].oow = reciprocal_z;
        vertices[i].ooz = (float)ooz;
        if (i == 0 || i == 3) vertices[i].x = (float)x0;
        else vertices[i].x = (float)x1;
        if (i < 2) vertices[i].y = (float)y0;
        else vertices[i].y = (float)y1;
    }
    frame_use_flat_pipeline(1);
    frame_submit_triangle(&vertices[0], &vertices[1], &vertices[2]);
    frame_submit_triangle(&vertices[0], &vertices[2], &vertices[3]);
    ++r_native_frame_particle_quads;
trace_particle:
    if (trace) {
        unsigned long red = rgb ? (unsigned long)rgb[0] : 0UL;
        unsigned long green = rgb ? (unsigned long)rgb[1] : 0UL;
        unsigned long blue = rgb ? (unsigned long)rgb[2] : 0UL;
        Con_DPrintf("NQPARTICLE_JSON:{\"frame\":%d,\"index\":%lu,\"result\":\"%s\",\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"aspectShift\":%d,\"palette\":%u,\"rgb\":[%lu,%lu,%lu],\"reciprocalZ\":%.9g,\"depthCode\":%.9g,\"screenRect\":[%.9g,%.9g,%.9g,%.9g]}\n",
                r_framecount, (unsigned long)trace_sequence, trace_result,
                x, y, width, height, aspect_shift,
                (unsigned int)palette_index, red, green, blue,
                (double)reciprocal_z, ooz, x0, y0, x1, y1);
    }
    return draw_failed ? 0 : 1;
}

void R_NativeFrameRecordAliasPose(const char *model_name, int entity_frame,
        int pose_index, int pose_count, double client_time, float syncbase)
{
    r_native_frame_alias_pose_selection_t *selection;
    if (!R_NativeFrameAliasTraceEnabled() || !model_name ||
            entity_frame < 0 || pose_count < 2 || pose_index < 0 ||
            pose_index >= pose_count)
        return;
    if (r_native_frame_alias_pose_selection_count >=
            R_NATIVE_FRAME_MAX_ALIAS_POSE_SELECTIONS) {
        ++r_native_frame_alias_pose_selection_overflow;
        return;
    }
    selection = &r_native_frame_alias_pose_selections[
            r_native_frame_alias_pose_selection_count++];
    selection->model_name = model_name;
    selection->entity_frame = entity_frame;
    selection->pose_index = pose_index;
    selection->pose_count = pose_count;
    selection->client_time = client_time;
    selection->syncbase = syncbase;
}

