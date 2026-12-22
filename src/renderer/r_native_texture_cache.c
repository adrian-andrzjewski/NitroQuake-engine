/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned world texture cache: arena lifecycle, BSP texture upload, crop
 * stream, tail/recycle/eviction, world palettes, fullbright scratch and
 * material grade. Moved verbatim from r_native_frame.c (NB-16
 * texture-cache seam); the lightmap cache, world lease identity and
 * texture-oracle draws remain in the frame TU.
 */
#include "quakedef.h"
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "renderer/r_native_texture_cache.h"
#include "renderer/r_native_entity.h"
#include "renderer/r_native_overlay.h"
#include "renderer/r_native_pipeline.h"
#include "renderer/r_native_tmu0_sampler.h"
#include "renderer/r_native_world_uv.h"
#include "renderer/r_native_lightmap_layout.h"
#include "renderer/r_local.h"
#include "host.h"
#include "host_assets.h"
#include "sys.h"
#ifdef NQ_DOS_SST1
#include "renderer/r_native_sst_raster.h"
#include "renderer/r_native_sst_resources.h"
#endif
#include "tests/bench486/bench486_profile.h"

static uint32_t frame_texture_hash(const texture_t *texture,
        const r_native_world_texture_view_t *view, int lod_dither)
{
    uintptr_t value = (uintptr_t)texture;
    value >>= 4;
    value ^= value >> 11;
    value ^= value >> 19;
    value ^= view->source_x * 0x9e3779b9U;
    value ^= view->source_y * 0x85ebca6bU;
    value ^= view->width * 0xc2b2ae35U;
    value ^= view->height * 0x27d4eb2fU;
    if (lod_dither) value ^= 0x165667b1U;
    return (uint32_t)value & R_NATIVE_TEXTURE_CACHE_MASK;
}

int frame_texture_shape(const texture_t *texture,
        const r_native_world_texture_view_t *view, uint32_t *storage_bytes,
        GrLOD_t *small_lod, GrLOD_t *large_lod, GrAspectRatio_t *aspect,
        GrTextureFormat_t *format)
{
    uint32_t source_width, source_height, width, height, level, bytes;
    uint32_t level_width, level_height;
    int larger_lod, smaller_lod, ratio;
    if (!texture || !view || !storage_bytes || !small_lod || !large_lod ||
        !aspect || !format)
        return 0;
    source_width = texture->width;
    source_height = texture->height;
    width = view->width;
    height = view->height;
    if (source_width < 16U || source_height < 16U ||
        source_width > 4096U || source_height > 4096U ||
        source_width % 8U || source_height % 8U ||
        !width || !height || width > 256U || height > 256U ||
        (width & (width - 1U)) || (height & (height - 1U)) ||
        width > height * 8U || height > width * 8U ||
        view->source_x >= source_width || view->source_y >= source_height ||
        (!view->cropped && (view->source_x || view->source_y ||
         width != source_width || height != source_height)))
        return 0;

    switch (width > height ? width : height) {
    case 256U: larger_lod = GR_LOD_256; break;
    case 128U: larger_lod = GR_LOD_128; break;
    case 64U: larger_lod = GR_LOD_64; break;
    case 32U: larger_lod = GR_LOD_32; break;
    case 16U: larger_lod = GR_LOD_16; break;
    default: return 0;
    }
    level_width = width;
    level_height = height;
    for (level = 0; level < MIPLEVELS - 1U; ++level) {
        if (level_width > 1U) level_width >>= 1;
        if (level_height > 1U) level_height >>= 1;
    }
    switch (level_width > level_height ? level_width : level_height) {
    case 32U: smaller_lod = GR_LOD_32; break;
    case 16U: smaller_lod = GR_LOD_16; break;
    case 8U: smaller_lod = GR_LOD_8; break;
    case 4U: smaller_lod = GR_LOD_4; break;
    case 2U: smaller_lod = GR_LOD_2; break;
    default: return 0;
    }
    if (width == height) *aspect = GR_ASPECT_1x1;
    else if (width > height) {
        ratio = (int)(width / height);
        if (ratio == 2) *aspect = GR_ASPECT_2x1;
        else if (ratio == 4) *aspect = GR_ASPECT_4x1;
        else if (ratio == 8) *aspect = GR_ASPECT_8x1;
        else return 0;
    } else {
        ratio = (int)(height / width);
        if (ratio == 2) *aspect = GR_ASPECT_1x2;
        else if (ratio == 4) *aspect = GR_ASPECT_1x4;
        else if (ratio == 8) *aspect = GR_ASPECT_1x8;
        else return 0;
    }
    *large_lod = (GrLOD_t)larger_lod;
    /* Quake's turbulent surface mapper always samples its 64x64 base. */
    *small_lod = texture->name[0] == '*' ? *large_lod : (GrLOD_t)smaller_lod;
    *format = texture->name[0] == '{' ? GR_TEXFMT_ARGB_1555 : GR_TEXFMT_RGB_565;

    bytes = (uint32_t)sizeof(*texture);
    level_width = source_width;
    level_height = source_height;
    for (level = 0; level < MIPLEVELS; ++level) {
        uint32_t level_bytes;
        if (texture->offsets[level] != bytes || level_width > UINT32_MAX / level_height)
            return 0;
        level_bytes = level_width * level_height;
        if (bytes > UINT32_MAX - level_bytes) return 0;
        bytes += level_bytes;
        if (level_width > 1U) level_width >>= 1;
        if (level_height > 1U) level_height >>= 1;
    }
    *storage_bytes = bytes;
    return 1;
}

static int frame_texture_crop_prepare(const texture_t *texture,
        const r_native_world_texture_view_t *view, GrTextureFormat_t format,
        const byte *mapped_source)
{
    nq_tex_format_t cpu_format;
    nq_tex_result_t result;
    uint32_t level, bytes_per_texel;
    int ap88 = format == GR_TEXFMT_AP_88;
    if (!texture || !view || (!view->cropped && !ap88)) return 0;
    cpu_format = (format == GR_TEXFMT_ARGB_1555 || ap88) ? NQ_TEX_ARGB1555 :
            (format == GR_TEXFMT_P_8 ? NQ_TEX_INDEX8 : NQ_TEX_RGB565);
    bytes_per_texel = cpu_format == NQ_TEX_INDEX8 ? 1U : 2U;
    result = NQ_TexturePlan(view->width, view->height, MIPLEVELS,
            cpu_format, &r_native_frame_texture_workspace.plan);
    if (result != NQ_TEX_OK ||
        r_native_frame_texture_workspace.plan.bytes >
                sizeof(r_native_frame_texture_pixels))
        return 0;
    if (ap88) {
        unsigned index;
        for (index = 0; index < 256U; ++index) {
            unsigned alpha = index == 255U ? 0U : index >= 224U ? 255U : 127U;
            r_native_frame_texture_workspace.table.texel[index] = (uint16_t)((alpha << 8) | index);
        }
    } else if (!mapped_source) {
        result = NQ_TextureBuildTable(cpu_format, &r_native_frame_palette,
                cpu_format == NQ_TEX_INDEX8 ? &r_native_frame_world_indexed_slots : NULL,
                cpu_format == NQ_TEX_ARGB1555 ? 255 : -1,
                &r_native_frame_texture_workspace.table);
        if (result != NQ_TEX_OK) return 0;
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TEXTURE_CONVERT);
    for (level = 0; level < MIPLEVELS; ++level) {
        const nq_tex_level_t *output_level =
                &r_native_frame_texture_workspace.plan.levels[level];
        const byte *source = mapped_source
                ? mapped_source + (texture->offsets[level] - sizeof(*texture))
                : (const byte *)texture + texture->offsets[level];
        uint32_t source_width = (uint32_t)texture->width >> level;
        uint32_t source_height = (uint32_t)texture->height >> level;
        uint32_t source_x = view->source_x >> level;
        uint32_t source_y = view->source_y >> level;
        uint32_t y, x;
        for (y = 0; y < output_level->height; ++y) {
            uint32_t sy = source_y + y;
            uint32_t sx = source_x;
            uint32_t row_offset;
            while (sy >= source_height) sy -= source_height;
            row_offset = output_level->offset +
                    y * output_level->width * bytes_per_texel;
            if (mapped_source) {
                const byte *row = source + sy * source_width;
                byte *target = r_native_frame_texture_pixels + row_offset;
                uint32_t left = output_level->width;
                /* Split only at the original source period. The indexed
                 * bytes already use the current world palette slots. */
                while (left) {
                    uint32_t span = source_width - sx;
                    if (span > left) span = left;
                    memcpy(target, row + sx, span);
                    target += span;
                    left -= span;
                    sx = 0U;
                }
                continue;
            }
            if (bytes_per_texel == 2U) {
                /* NB-10: hoist the row base and store one word per texel
                 * (memcpy keeps it correct at any buffer alignment). */
                uint16_t *target_row = (uint16_t *)(void *)
                        (r_native_frame_texture_pixels + row_offset);
                const byte *source_row = source + sy * source_width;
                if (format == GR_TEXFMT_RGB_565) {
                    uint32_t left = output_level->width;
                    /* Wrap between spans so each source range translates linearly. */
                    while (left) {
                        uint32_t span = source_width - sx;
                        const byte *input = source_row + sx;
                        if (span > left) span = left;
                        for (x = 0; x < span; ++x) {
                            uint16_t packed = r_native_frame_texture_workspace.table.texel[
                                    input[x]];
                            memcpy(target_row + x, &packed, sizeof(packed));
                        }
                        target_row += span;
                        left -= span;
                        sx = 0U;
                    }
                    continue;
                }
                for (x = 0; x < output_level->width; ++x) {
                    uint16_t packed = r_native_frame_texture_workspace.table.texel[
                            source_row[sx]];
                    memcpy(target_row + x, &packed, sizeof(packed));
                    if (++sx == source_width) sx = 0U;
                }
                continue;
            }
            for (x = 0; x < output_level->width; ++x) {
                uint16_t packed = r_native_frame_texture_workspace.table.texel[
                        source[sy * source_width + sx]];
                uint32_t output_offset = row_offset + x * bytes_per_texel;
                r_native_frame_texture_pixels[output_offset] = (byte)packed;
                if (++sx == source_width) sx = 0U;
            }
        }
    }
    BENCH486_PROFILE_LEAVE ();
    return 1;
}


typedef struct {
    GrTexInfo info;
    uint32_t address;
    uint8_t lod_dither;
} r_native_world_tail_texture_t;

static r_native_world_tail_texture_t r_native_frame_world_tail[R_NATIVE_WORLD_TAIL_SLOTS];
static uint32_t r_native_frame_world_tail_count;

/* Capture the Gu cursor and individual alias reservations before a reset
 * removes them. Gu free space and raw alias tails have different owners. */
void frame_texture_pressure_report(const char *kind, const char *name,
        uint32_t bytes, uint32_t available)
{
    uint32_t total = r_native_frame_tmu_bytes[GR_TMU0];
    uint32_t slot;
    if (developer.value == 0.0f)
        return;
    Con_DPrintf("Glide: TMU0 pressure frame=%d generation=%lu kind=%s asset=%.16s bytes=%lu capacity=%lu gu_free=%lu world_tails=%lu/%u\n",
            r_framecount, (unsigned long)r_native_frame_arena_generation,
            kind, name, (unsigned long)bytes, (unsigned long)total,
            (unsigned long)available, (unsigned long)r_native_frame_world_tail_count,
            R_NATIVE_WORLD_TAIL_SLOTS);
    for (slot = 0; slot < r_native_frame_alias_skin_count; ++slot) {
        const r_native_alias_skin_t *entry = &r_native_frame_alias_skins[slot];
        if (entry->generation != r_native_frame_arena_generation || !entry->span_bytes)
            continue;
        Con_DPrintf("Glide: TMU0 pressure alias slot=%lu offset=%lu bytes=%lu live=%lu last_use=%d raw=%u separate_mask=%u\n",
                (unsigned long)slot, (unsigned long)entry->span_address,
                (unsigned long)entry->span_bytes, (unsigned long)entry->live_bytes,
                entry->last_request_frame, (unsigned)entry->raw_source,
                (unsigned)(entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE &&
                           entry->fullbright_mipmap != entry->mipmap));
    }
}

static GrMipMapId_t frame_world_tail_upload(GrLOD_t small_lod, GrLOD_t large_lod,
        GrAspectRatio_t aspect, GrTextureFormat_t format, byte *pixels,
        int lod_dither)
{
    r_native_alias_skin_t *selected;
    r_native_world_tail_texture_t *entry;
    GrTexInfo info;
    uint32_t bytes;

    if (format != GR_TEXFMT_P_8 ||
        r_native_frame_world_tail_count >= R_NATIVE_WORLD_TAIL_SLOTS)
        return GR_NULL_MIPMAP_HANDLE;
    info.smallLod = small_lod;
    info.largeLod = large_lod;
    info.aspectRatio = aspect;
    info.format = format;
    info.data = pixels;
    bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    if (!bytes || (bytes & 7U))
        return GR_NULL_MIPMAP_HANDLE;
    selected = frame_alias_tail_find(bytes);
    if (!selected)
        selected = frame_alias_tail_evict(bytes);
    if (!selected)
        return GR_NULL_MIPMAP_HANDLE;
    entry = &r_native_frame_world_tail[r_native_frame_world_tail_count];
    entry->address = frame_alias_tail_claim(selected, bytes);
    grTexDownloadMipMap(GR_TMU0, entry->address, GR_MIPMAPLEVELMASK_BOTH, &info);
    info.data = NULL;
    entry->info = info;
    entry->lod_dither = (uint8_t)(lod_dither != 0);
    return MAX_MIPMAPS_PER_SST + r_native_frame_world_tail_count++;
}
void frame_gu_texture_source(GrMipMapId_t handle)
{
    guTexSource(handle);
    /* Managed binds install the allocation's LOD state as well as its source. */
    frame_tmu0_lod_bias_invalidate();
}

void frame_world_texture_sampler(int bilinear)
{
    GrTextureFilterMode_t filter = bilinear ? GR_TEXTUREFILTER_BILINEAR :
            GR_TEXTUREFILTER_POINT_SAMPLED;
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
    frame_tmu0_filter_mode(filter, filter);
    frame_world_texture_lod_bias();
}

void frame_world_texture_source(GrMipMapId_t handle, int bilinear)
{
    uint32_t index = (uint32_t)handle - MAX_MIPMAPS_PER_SST;
    /* Only this binder consumes the engine IDs reserved for tail textures. */
    if (index < r_native_frame_world_tail_count) {
        r_native_world_tail_texture_t *entry = &r_native_frame_world_tail[index];
        grTexMipMapMode(GR_TMU0, entry->info.smallLod == entry->info.largeLod
                ? GR_MIPMAP_DISABLE : entry->lod_dither
                    ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST,
                FXFALSE);
        frame_world_texture_sampler(bilinear);
        /* grTexSource preserves the bias established by the shared sampler. */
        grTexSource(GR_TMU0, entry->address, GR_MIPMAPLEVELMASK_BOTH, &entry->info);
    } else if (handle < MAX_MIPMAPS_PER_SST) {
        frame_gu_texture_source(handle);
        /* guTexSource restores the texture's LOD/format but merges the
         * current TMU clamp and filter bits. Reassert the requested wrap
         * sampler after binding; BSP diffuse faces use bilinear filtering,
         * while point-sampled probes request it explicitly. */
        frame_world_texture_sampler(bilinear);
    }
    frame_world_texture_lod_bias();
}

/* Keep one machine-readable record of each BSP base-texture bind in the
 * captured frame. The project-owned backend exposes its software binding
 * state; this is not a physical-register readback. */
void frame_world_texture_trace(const texture_t *texture,
        const msurface_t *surface, GrMipMapId_t handle, int lightmapped,
        int multipass, int turbulent, int sky, int unlit)
{
    static const byte source_indices[MIPLEVELS] = {224U, 232U, 244U, 252U};
    const GrMipMapInfo *glide_info = NULL;
    const GrTexInfo *tail_info = NULL;
    rnb_texture_binding_t sampler_binding;
    uint32_t index;
    uint32_t t_lod = 0U;
    uint16_t labels[MIPLEVELS];
    int lod_probe, binding_ok, bias_quarters = 0;
    int format = -1, tmu = -1, lod_min = -1, lod_max = -1, aspect = -1;

    if (developer.value == 0.0f || r_native_lfb_capture.value == 0.0f ||
            r_native_lfb_capture_attempted || !texture || !surface)
        return;
    /* A targeted capture needs the texture map for just its selected frame.
     * Avoid writing every bind from the preceding timedemo frames to the DOS
     * console log; those records add I/O cost without helping inspect the
     * captured image. */
    if (r_native_lfb_capture_frame.value > 0.0f &&
            r_native_lfb_capture_frame.value != (float)r_framecount)
        return;

    index = (uint32_t)handle - MAX_MIPMAPS_PER_SST;
    if (index < r_native_frame_world_tail_count) {
        tail_info = &r_native_frame_world_tail[index].info;
        format = (int)tail_info->format;
        tmu = (int)GR_TMU0;
        lod_min = (int)tail_info->smallLod;
        lod_max = (int)tail_info->largeLod;
        aspect = (int)tail_info->aspectRatio;
    } else if ((uint32_t)handle < MAX_MIPMAPS_PER_SST) {
        glide_info = guTexGetMipMapInfo(handle);
        if (glide_info && glide_info->valid) {
            format = (int)glide_info->format;
            tmu = (int)glide_info->tmu;
            lod_min = (int)glide_info->lod_min;
            lod_max = (int)glide_info->lod_max;
            aspect = (int)glide_info->aspect_ratio;
        }
    }

    lod_probe = frame_texture_lod_probe_active(texture);
    binding_ok = RNB_TextureBinding(&sampler_binding);
    if (binding_ok) {
        t_lod = sampler_binding.t_lod;
        bias_quarters = (int)((t_lod >> 12) & 63U);
        if (bias_quarters & 32) bias_quarters -= 64;
    }
    if (lod_probe && !r_native_frame_texture_lod_probe_reported) {
        unsigned level;
        int p8 = format == (int)GR_TEXFMT_P_8 &&
                r_native_frame_world_indexed_palette_last != 0U;
        frame_texture_lod_probe_labels(p8, labels);
        if (p8) {
            Con_DPrintf("NQLOD_LABELS_JSON:{\"schemaVersion\":1,\"encoding\":\"p8\",\"mips\":[");
            for (level = 0U; level < MIPLEVELS; ++level) {
                uint32_t rgb = r_native_frame_world_indexed_palette.data[
                        labels[level]];
                Con_DPrintf("%s{\"level\":%u,\"sourceIndex\":%u,\"slot\":%u,\"rgb\":%lu}",
                        level ? "," : "", level,
                        (unsigned)source_indices[level],
                        (unsigned)labels[level], (unsigned long)(rgb & 0x00ffffffU));
            }
            Con_DPrintf("]}\n");
        } else {
            Con_DPrintf("NQLOD_LABELS_JSON:{\"schemaVersion\":1,\"encoding\":\"rgb565\",\"mips\":[");
            for (level = 0U; level < MIPLEVELS; ++level)
                Con_DPrintf("%s{\"level\":%u,\"sourceIndex\":%u,\"rgb565\":%u}",
                        level ? "," : "", level,
                        (unsigned)source_indices[level],
                        (unsigned)labels[level]);
            Con_DPrintf("]}\n");
        }
        r_native_frame_texture_lod_probe_reported = 1;
    }

    Con_DPrintf("Glide: NQTX_BIND frame=%d handle=%u name=%.16s fmt=%d tmu=%d lod=%d..%d aspect=%d size=%dx%d surface=%d,%d,%d,%d lm=%d mp=%d turb=%d sky=%d unlit=%d lodProbe=%d pipeline=%u requestedBias=%.2f biasQuarters=%d tLod=0x%08lX binding=%d\n",
            r_framecount, (unsigned)handle, texture->name, format, tmu,
            lod_min, lod_max, aspect, texture->width, texture->height,
            surface->texturemins[0], surface->texturemins[1],
            surface->extents[0], surface->extents[1], lightmapped, multipass,
            turbulent, sky, unlit, lod_probe,
            (unsigned)r_native_frame_texture_pipeline,
            r_native_bsp_lod_bias.value, bias_quarters,
            (unsigned long)t_lod, binding_ok);
}
void frame_texture_cache_clear_cpu(void)
{
    r_native_frame_world_light_frame = -1;
    frame_overlay_cache_clear();
    r_native_frame_world_tail_count = 0U;
    memset(r_native_frame_textures, 0, sizeof(r_native_frame_textures));
    memset(r_native_frame_crop_stream, 0, sizeof(r_native_frame_crop_stream));
    r_native_frame_crop_stream_source = NULL;
    r_native_frame_crop_indexed_source = NULL;
    r_native_frame_crop_stream_uploads = r_native_frame_crop_stream_reuses = 0U;
    memset(r_native_frame_alias_skins, 0, sizeof(r_native_frame_alias_skins));
    memset(r_native_frame_alias_grade_maps, 0,
            sizeof(r_native_frame_alias_grade_maps));
    memset(r_native_frame_lightmaps, 0, sizeof(r_native_frame_lightmaps));
    r_native_frame_texture_count = 0;
    r_native_frame_alias_skin_count = 0;
    r_native_frame_lightmap_count = 0;
    r_native_frame_lightmap_next = 0U;
    r_native_frame_lightmap_end = 0U;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_bound_lightmap = NULL;
    r_native_frame_alias_last_load_id = 0;
    r_native_frame_alias_last_skin_offset = 0;
    r_native_frame_alias_last_colormap = NULL;
    r_native_frame_alias_last_palette = NULL;
    r_native_frame_alias_last_generation = 0;
    r_native_frame_alias_last_frame = -1;
    r_native_frame_alias_last_width = 0;
    r_native_frame_alias_last_height = 0;
    r_native_frame_alias_last_failed = 0;
    r_native_frame_alias_last_fullbright_fallback = 0;
    r_native_frame_alias_last_fullbright_paletted = 0;
    r_native_frame_alias_last_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_alias_last_fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_fullbright_p8_scratch_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_fullbright_p8_scratch_side = 0U;
    r_native_frame_fullbright_p8_scratch_lod_dither = 0;
    r_native_frame_fullbright_p8_scratch_in_flight = 0;
    r_native_frame_fullbright_p8_scratch_texture = NULL;
    r_native_frame_fullbright_p8_scratch_source_x = 0U;
    r_native_frame_fullbright_p8_scratch_source_y = 0U;
    r_native_frame_fullbright_p8_scratch_width = 0U;
    r_native_frame_fullbright_p8_scratch_height = 0U;
    r_native_frame_fullbright_p8_scratch_generation = 0U;
}

#ifdef NQ_DOS_SST1
static int frame_world_texture_evict(int last_request_frame, int *drained);
static int frame_world_crop_evict(uint32_t required, int *drained);

static int frame_texture_pressure_evict_world(r_native_texture_class_t class_id,
        int fullbright_mask, uint32_t required, int *drained)
{
    if (r_native_frame_tmu_bytes[GR_TMU0] == 2U * 1024U * 1024U) {
        if (class_id == R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN &&
                r_native_frame_world_pending_present &&
                frame_alias_recycle_slot(required, r_native_frame_tmu_bytes[GR_TMU0],
                    r_framecount - 1) < r_native_frame_alias_skin_count)
            return 0; /* The alias caller can reuse this contiguous span. */
        /* BSP visitors can retain the current face's texture handles. After
         * BSP and brush submission, only the queued hardware draws need a
         * drain before the entity or overlay pass can reclaim those ranges. */
        if (r_native_frame_world_pending_present &&
                (class_id == R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN ||
                 class_id == R_NATIVE_TEXTURE_CLASS_OVERLAY)) {
            if (frame_world_texture_evict(r_framecount, drained)) return 1;
            return class_id == R_NATIVE_TEXTURE_CLASS_OVERLAY &&
                    !r_native_frame_idle_failed && !RNB_LastError() &&
                    frame_world_crop_evict(required, drained);
        }
        /* An ARGB1555 mask is allocated before its base enters the world table.
         * The owned lightmapped draw allocates its lightmap before the base.
         * Both can reclaim completed faces after draining queued readers. */
        if (fullbright_mask || class_id == R_NATIVE_TEXTURE_CLASS_LIGHTMAP) {
            if (frame_world_texture_evict(r_framecount, drained)) return 1;
            return !r_native_frame_idle_failed && !RNB_LastError() &&
                    frame_world_crop_evict(required, drained);
        }
    }
    return class_id == R_NATIVE_TEXTURE_CLASS_OVERLAY &&
            frame_world_texture_evict(r_framecount - 8, drained);
}
#endif

/* Measure allocator use only in developer runs. The normal render path pays
 * one disabled branch per texture allocation and performs no extra Glide
 * memory queries. guTexMemQueryAvail deltas include Glide's allocator padding
 * for each successful handle, unlike width*height payload estimates. */
GrMipMapId_t frame_texture_allocate(r_native_texture_class_t class_id,
        int tmu, int lod_mask, int width, int height, int format,
        int mipmap_mode, int lod0, int lod1, int aspect, int clamp_s,
        int clamp_t, int min_filter, int mag_filter, float lod_bias,
        int lod_blend)
{
    GrMipMapId_t handle;
    r_native_texture_tmu_residency_t *tmu_residency;
    r_native_texture_class_residency_t *class_residency;
    uint32_t available_before, available_after;
    int unit, measure, injected_failure, failures_remaining;

    if (r_native_frame_idle_failed) return GR_NULL_MIPMAP_HANDLE;

    unit = tmu == GR_TMU0 ? 0 : (tmu == GR_TMU1 ? 1 : -1);
    measure = developer.value != 0.0f && r_native_frame_owner.glide_open &&
        unit >= 0 && (unsigned)class_id < R_NATIVE_TEXTURE_CLASS_COUNT;
    available_before = available_after = 0U;
    tmu_residency = NULL;
    class_residency = NULL;
    if (measure) {
        tmu_residency = &r_native_frame_texture_residency[unit];
        class_residency = &tmu_residency->classes[class_id];
        available_before = (uint32_t)guTexMemQueryAvail(tmu);
        if (!tmu_residency->baseline_valid) {
            tmu_residency->baseline_free_bytes = available_before;
            tmu_residency->baseline_valid = 1;
        }
    }

    failures_remaining = (int)r_native_test_fail_texture_allocation_count.value;
    if (failures_remaining > 2) failures_remaining = 2;
    injected_failure = failures_remaining > 0 &&
            (unsigned)class_id < R_NATIVE_TEXTURE_CLASS_COUNT &&
            r_native_test_fail_texture_allocation.value ==
                (float)((unsigned)class_id + 1U);
    if (injected_failure) {
        if (!r_native_frame_test_allocation_failure_limit)
            r_native_frame_test_allocation_failure_limit = failures_remaining;
        r_native_frame_test_failed_allocation_class = (int)class_id;
        r_native_frame_test_failed_allocation_tmu = tmu;
        r_native_frame_test_failed_allocation_width = width;
        r_native_frame_test_failed_allocation_height = height;
        --failures_remaining;
        Cvar_SetValue("r_native_test_fail_texture_allocation_count",
                (float)failures_remaining);
        Con_Printf("NQFAIL_ALLOC class=%s tmu=%u width=%d height=%d\n",
                r_native_texture_class_names[class_id], (unsigned)tmu,
                width, height);
        if (!failures_remaining) {
            Cvar_SetValue("r_native_test_fail_texture_allocation", 0.0f);
            if (r_native_frame_test_allocation_failure_limit > 1) {
                Con_Printf("NQTEST_ALLOC_EXHAUSTED class=%s tmu=%u width=%d height=%d failures=%d\n",
                        r_native_texture_class_names[class_id], (unsigned)tmu,
                        width, height,
                        r_native_frame_test_allocation_failure_limit);
                r_native_frame_test_failed_allocation_class = -1;
                r_native_frame_test_failed_allocation_tmu = -1;
            }
            r_native_frame_test_allocation_failure_limit = 0;
        }
        handle = GR_NULL_MIPMAP_HANDLE;
    } else {
#ifdef NQ_DOS_SST1
        int fullbright_mask = class_id == R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT &&
                format == GR_TEXFMT_ARGB_1555 &&
                r_native_frame_tmu_bytes[GR_TMU0] == 2U * 1024U * 1024U;
#endif
        handle = guTexAllocateMemory(tmu, lod_mask, width, height, format,
                mipmap_mode, (GrLOD_t)lod0, (GrLOD_t)lod1, aspect, clamp_s,
                clamp_t, min_filter, mag_filter, lod_bias, lod_blend);
#ifdef NQ_DOS_SST1
        if (handle == GR_NULL_MIPMAP_HANDLE && unit == 0 &&
                RNB_TextureManagedCount() < RNB_MAX_TEXTURES &&
                !RNB_LastError() && r_native_texture_oracle.value == 0.0f &&
                (class_id == R_NATIVE_TEXTURE_CLASS_OVERLAY ||
                 class_id == R_NATIVE_TEXTURE_CLASS_WORLD_BASE ||
                 class_id == R_NATIVE_TEXTURE_CLASS_LIGHTMAP ||
                 class_id == R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN || fullbright_mask)) {
            GrTexInfo info = {lod0, lod1, aspect, format, NULL};
            uint32_t required = grTexTextureMemRequired(lod_mask, &info);
            uint32_t available = guTexMemQueryAvail(tmu);
            uint32_t scratch_bytes = 0, world_bytes = 0;
            int drained = 0;

            while (required) {
                uint32_t after_free;
                int scratch = frame_overlay_evict_scratch(&drained);
                if (!scratch && (r_native_frame_idle_failed || RNB_LastError() ||
                        !frame_texture_pressure_evict_world(class_id, fullbright_mask,
                            required, &drained)))
                    break;
                after_free = guTexMemQueryAvail(tmu);
                if (scratch)
                    scratch_bytes += after_free - available;
                else
                    world_bytes += after_free - available;
                available = after_free;
                if (available < required) continue;
                if (measure) {
                    ++class_residency->allocation_calls;
                    ++class_residency->allocation_failures;
                    available_before = available;
                }
                handle = guTexAllocateMemory(tmu, lod_mask, width, height, format,
                        mipmap_mode, (GrLOD_t)lod0, (GrLOD_t)lod1, aspect,
                        clamp_s, clamp_t, min_filter, mag_filter, lod_bias, lod_blend);
                if (handle != GR_NULL_MIPMAP_HANDLE || RNB_LastError()) break;
            }
            if (scratch_bytes || world_bytes)
                Con_DPrintf("Glide: texture pressure reclaimed frame=%d generation=%lu class=%s requested=%lu scratch=%lu world=%lu result=%s\n",
                        r_framecount, (unsigned long)r_native_frame_arena_generation,
                        r_native_texture_class_names[class_id], (unsigned long)required,
                        (unsigned long)scratch_bytes, (unsigned long)world_bytes,
                        handle != GR_NULL_MIPMAP_HANDLE ? "allocated" : "miss");
            if (RNB_LastError()) r_native_frame_idle_failed = 1;
        }
#endif
    }
#ifndef NQ_DOS_SST1
    /* Glide allocates IDs monotonically across both TMUs until Gu reset. */
    if (handle != GR_NULL_MIPMAP_HANDLE)
        r_native_frame_texture_handles_used = (uint32_t)handle + 1U;
#endif
    if (handle != GR_NULL_MIPMAP_HANDLE &&
        r_native_frame_test_failed_allocation_class == (int)class_id &&
        r_native_frame_test_failed_allocation_tmu == tmu &&
        r_native_frame_test_failed_allocation_width == width &&
        r_native_frame_test_failed_allocation_height == height) {
        Con_Printf("NQTEST_ALLOC_RECOVERY class=%s tmu=%u width=%d height=%d handle=%lu\n",
                r_native_texture_class_names[class_id], (unsigned)tmu,
                width, height, (unsigned long)handle);
        r_native_frame_test_failed_allocation_class = -1;
        r_native_frame_test_failed_allocation_tmu = -1;
    }
    if (measure) {
        available_after = (uint32_t)guTexMemQueryAvail(tmu);
        ++class_residency->allocation_calls;
        if (handle == GR_NULL_MIPMAP_HANDLE) {
            ++class_residency->allocation_failures;
        } else if (available_before >= available_after) {
            class_residency->allocator_bytes +=
                    available_before - available_after;
        } else {
            ++class_residency->increasing_deltas;
        }
    }
    return handle;
}

static void frame_texture_residency_report(int unit, const char *cause,
        uint32_t generation, uint32_t free_bytes)
{
    const r_native_texture_tmu_residency_t *tmu_residency;
    const r_native_texture_class_residency_t *class_residency;
    uint32_t i, tracked_bytes, observed_bytes, unattributed_bytes;

    if (unit < 0 || (unsigned)unit >= R_NATIVE_TEXTURE_RESIDENCY_TMU_COUNT)
        return;
    tmu_residency = &r_native_frame_texture_residency[unit];
    tracked_bytes = 0U;
    for (i = 0; i < R_NATIVE_TEXTURE_CLASS_COUNT; ++i) {
        class_residency = &tmu_residency->classes[i];
        tracked_bytes += class_residency->allocator_bytes;
        if (!class_residency->allocation_calls &&
            !class_residency->allocation_failures &&
            !class_residency->increasing_deltas)
            continue;
        Con_DPrintf("Glide: texture residency generation=%lu cause=%s tmu=%u class=%s allocations=%lu failures=%lu allocator_bytes=%lu increasing_deltas=%lu\n",
                (unsigned long)generation, cause ? cause : "unspecified",
                (unsigned)unit, r_native_texture_class_names[i],
                (unsigned long)class_residency->allocation_calls,
                (unsigned long)class_residency->allocation_failures,
                (unsigned long)class_residency->allocator_bytes,
                (unsigned long)class_residency->increasing_deltas);
    }
    if (!tmu_residency->baseline_valid) return;
    observed_bytes = tmu_residency->baseline_free_bytes > free_bytes ?
            tmu_residency->baseline_free_bytes - free_bytes : 0U;
    unattributed_bytes = observed_bytes > tracked_bytes ?
            observed_bytes - tracked_bytes : 0U;
    Con_DPrintf("Glide: texture residency total generation=%lu cause=%s tmu=%u baseline_free=%lu current_free=%lu observed_used=%lu tracked_allocations=%lu untracked_delta=%lu\n",
            (unsigned long)generation, cause ? cause : "unspecified",
            (unsigned)unit,
            (unsigned long)tmu_residency->baseline_free_bytes,
            (unsigned long)free_bytes, (unsigned long)observed_bytes,
            (unsigned long)tracked_bytes,
            (unsigned long)unattributed_bytes);
}

static uint32_t frame_p8_fullbright_side_for_view(
        const r_native_world_texture_view_t *view)
{
    if (r_native_frame_fullbright_p8_scratch_side == R_NATIVE_FULLBRIGHT_P8_SIDE ||
        view->width > R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE ||
        view->height > R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE)
        return R_NATIVE_FULLBRIGHT_P8_SIDE;
    return R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE;
}

static int frame_p8_fullbright_scratch_allocate(uint32_t side, int lod_dither)
{
    GrMipMapId_t handle;
    int compact;
    lod_dither = lod_dither != 0;
    if (r_native_frame_fullbright_p8_scratch_side >= side &&
            r_native_frame_fullbright_p8_scratch_lod_dither == lod_dither)
        return 1;
    if (r_native_frame_fullbright_p8_scratch_side > side)
        side = r_native_frame_fullbright_p8_scratch_side;
    compact = side == R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE;
    if (!r_native_frame_owner.glide_open) return 0;
    /* Move both the LOD interval and the bias by two octaves for the
     * compact chain, keeping normalized S/T and source mip selection. */
    handle = frame_texture_allocate(
            R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT, GR_TMU0,
            GR_MIPMAPLEVELMASK_BOTH, (int)side, (int)side, GR_TEXFMT_P_8,
            lod_dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST,
            compact ? GR_LOD_8 : GR_LOD_32,
            compact ? GR_LOD_64 : GR_LOD_256, GR_ASPECT_1x1,
            GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
            GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED, compact ? 2.0f : 0.0f, FXFALSE);
    if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
    r_native_frame_fullbright_p8_scratch_mipmap = handle;
    r_native_frame_fullbright_p8_scratch_side = side;
    r_native_frame_fullbright_p8_scratch_lod_dither = lod_dither;
    /* The old allocation stays resident until reset. Queued draws may
     * finish reading it while first use writes the new address. */
    r_native_frame_fullbright_p8_scratch_in_flight = 0;
    Con_DPrintf("Glide: world fullbright scratch side=%lu generation=%lu\n",
            (unsigned long)side, (unsigned long)r_native_frame_arena_generation);
    return 1;
}

static int frame_world_fullbright_p8_download(void)
{
    /* Glide texture downloads write TMU memory but do not wait for the
     * rasterizer. The shared P8 scratch allocation must not be overwritten
     * while queued fullbright triangles can still sample its old contents. */
    if (r_native_frame_fullbright_p8_scratch_in_flight) {
        if (!frame_wait_idle("world-fullbright-scratch-reuse")) return 0;
        r_native_frame_fullbright_p8_scratch_in_flight = 0;
    }
    guTexDownloadMipMap(r_native_frame_fullbright_p8_scratch_mipmap,
            r_native_frame_texture_pixels, NULL);
    return 1;
}

int frame_texture_cache_reset(int drain, const char *cause)
{
    uint32_t old_generation, texture_entries, lightmap_entries;
    uint32_t free_before, free_after, free_before_tmu1, free_after_tmu1;
    uint32_t drain_microseconds, arena_microseconds;
    double drain_started, arena_started, elapsed;
    int trace_reset, time_drain;
    old_generation = r_native_frame_arena_generation;
    texture_entries = r_native_frame_texture_count;
    lightmap_entries = r_native_frame_lightmap_count;
    free_before = free_after = 0U;
    free_before_tmu1 = free_after_tmu1 = 0U;
    drain_microseconds = arena_microseconds = 0U;
    drain_started = arena_started = 0.0;
    elapsed = 0.0;
    trace_reset = developer.value != 0.0f &&
            r_native_frame_owner.glide_open;
    time_drain = trace_reset && drain;
    if (r_native_frame_owner.glide_open) {
        if (trace_reset) {
            free_before = (uint32_t)guTexMemQueryAvail(GR_TMU0);
            if (r_native_frame_tmu_count >= 2U)
                free_before_tmu1 = (uint32_t)guTexMemQueryAvail(GR_TMU1);
            frame_texture_residency_report(0, cause, old_generation,
                    free_before);
            if (r_native_frame_tmu_count >= 2U)
                frame_texture_residency_report(1, cause, old_generation,
                        free_before_tmu1);
            Con_DPrintf("Glide: texture handles generation=%lu used=%lu capacity=%lu\n",
                    (unsigned long)old_generation,
#ifdef NQ_DOS_SST1
                    (unsigned long)RNB_TextureManagedCount(),
                    (unsigned long)RNB_MAX_TEXTURES);
#else
                    (unsigned long)r_native_frame_texture_handles_used,
                    (unsigned long)MAX_MIPMAPS_PER_SST);
#endif
            if (r_native_frame_crop_stream_uploads)
                Con_DPrintf("Glide: streamed crops generation=%lu uploads=%lu overwrites=%lu\n",
                        (unsigned long)old_generation,
                        (unsigned long)r_native_frame_crop_stream_uploads,
                        (unsigned long)r_native_frame_crop_stream_reuses);
        }
        if (time_drain) arena_started = Sys_FloatTime();
        if (drain) {
            if (time_drain) drain_started = Sys_FloatTime();
            if (!frame_wait_idle(cause)) return 0;
            if (time_drain) {
                elapsed = Sys_FloatTime() - drain_started;
                if (elapsed > 0.0)
                    drain_microseconds = (uint32_t)(elapsed * 1000000.0 + 0.5);
            }
            r_native_frame_lightmap_update_idle_done = 1;
        }
        memset(r_native_frame_texture_residency, 0,
                sizeof(r_native_frame_texture_residency));
#ifdef NQ_DOS_SST1
        if (!RNB_TextureResetChecked()) return 0;
#else
        guTexMemReset();
#endif
        free_after = (uint32_t)guTexMemQueryAvail(GR_TMU0);
        r_native_frame_crop_slot_mask = free_after >= 2U * 1024U * 1024U;
        r_native_frame_texture_handles_used = 0;
    }
    frame_texture_cache_clear_cpu();
    if (r_native_frame_base_retry_failed)
        memset(r_native_frame_base_failed_shapes, 0,
                sizeof(r_native_frame_base_failed_shapes));
    ++r_native_frame_arena_generation;
    if (!r_native_frame_arena_generation) ++r_native_frame_arena_generation;
    if (time_drain) {
        elapsed = Sys_FloatTime() - arena_started;
        if (elapsed > 0.0)
            arena_microseconds = (uint32_t)(elapsed * 1000000.0 + 0.5);
    }
    if (trace_reset) {
        if (r_native_frame_tmu_count >= 2U)
            free_after_tmu1 = (uint32_t)guTexMemQueryAvail(GR_TMU1);
        if (r_native_frame_lightmap_probe_lookups) {
            uint32_t average_x100;
            average_x100 =
                    (r_native_frame_lightmap_probe_total /
                     r_native_frame_lightmap_probe_lookups) * 100U +
                    ((r_native_frame_lightmap_probe_total %
                      r_native_frame_lightmap_probe_lookups) * 100U) /
                     r_native_frame_lightmap_probe_lookups;
            Con_DPrintf("Glide: lightmap cache probes generation=%lu lookups=%lu total=%lu max=%lu average_x100=%lu\n",
                    (unsigned long)old_generation,
                    (unsigned long)r_native_frame_lightmap_probe_lookups,
                    (unsigned long)r_native_frame_lightmap_probe_total,
                    (unsigned long)r_native_frame_lightmap_probe_max,
                    (unsigned long)average_x100);
        }
        Con_DPrintf("Glide: texture arena reset cause=%s generation=%lu->%lu texture_entries=%lu lightmap_entries=%lu free_bytes=%lu->%lu drain=%d\n",
                cause ? cause : "unspecified",
                (unsigned long)old_generation,
                (unsigned long)r_native_frame_arena_generation,
                (unsigned long)texture_entries,
                (unsigned long)lightmap_entries,
                (unsigned long)free_before, (unsigned long)free_after,
                drain != 0);
        if (time_drain)
            Con_DPrintf("Glide: texture arena timing cause=%s generation=%lu->%lu frame=%d drain_us=%lu arena_us=%lu\n",
                    cause ? cause : "unspecified",
                    (unsigned long)old_generation,
                    (unsigned long)r_native_frame_arena_generation,
                    r_framecount,
                    (unsigned long)drain_microseconds,
                    (unsigned long)arena_microseconds);
        if (r_native_frame_tmu_count >= 2U)
            Con_DPrintf("Glide: texture arena reset TMU1 free_bytes=%lu->%lu\n",
                    (unsigned long)free_before_tmu1,
                    (unsigned long)free_after_tmu1);
    }
    r_native_frame_lightmap_probe_lookups = 0U;
    r_native_frame_lightmap_probe_total = 0U;
    r_native_frame_lightmap_probe_max = 0U;
    return 1;
}

static int frame_p8_fullbright_size_blocked(uint32_t side)
{
    return r_native_frame_fullbright_p8_scratch_side < side &&
            (r_native_frame_fullbright_failed_sizes & side) != 0U;
}

static int frame_p8_fullbright_recover(uint32_t side, int lod_dither)
{
    if (!frame_texture_cache_reset(1,
                "world-fullbright-allocation-failed")) return 0;
    /* The supported sizes are distinct powers of two. A failed 256x256
     * reservation leaves the compact chain eligible for allocation. */
    if (!frame_p8_fullbright_scratch_allocate(side, lod_dither))
        r_native_frame_fullbright_failed_sizes |= side;
    return 1;
}
static void frame_world_fullbright_palette_prepare(void)
{
    unsigned index;
    if (!r_native_frame_p8_fullbright_supported || !host_basepal) {
        r_native_frame_world_fullbright_p8 = 0;
        return;
    }
    if (r_native_frame_fullbright_palette_checked &&
        r_native_frame_fullbright_palette_source == host_basepal)
        return;

    r_native_frame_fullbright_palette_source = host_basepal;
    r_native_frame_fullbright_palette_checked = 1;
    r_native_frame_world_fullbright_p8 = 0;
    memset(&r_native_frame_fullbright_palette, 0,
            sizeof(r_native_frame_fullbright_palette));
    for (index = 224U; index < 256U; ++index) {
        unsigned red = host_basepal[index * 3U];
        unsigned green = host_basepal[index * 3U + 1U];
        unsigned blue = host_basepal[index * 3U + 2U];
        if (!(red | green | blue)) return;
        r_native_frame_fullbright_palette.data[index] =
                (red << 16) | (green << 8) | blue;
    }
    frame_alias_build_palette_map(host_basepal);
    grTexDownloadTable(GR_TMU0, GR_TEXTABLE_PALETTE,
            &r_native_frame_fullbright_palette);
    grChromakeyValue(0U);
    grChromakeyMode(GR_CHROMAKEY_DISABLE);
    r_native_frame_world_fullbright_p8 = 1;
}

void frame_world_indexed_palette_select(int world)
{
    if (!r_native_frame_world_indexed_palette_last ||
        r_native_frame_world_indexed_palette_active == world)
        return;
    grTexDownloadTablePartial(GR_TMU0, GR_TEXTABLE_PALETTE,
            world ? &r_native_frame_world_indexed_palette :
                    &r_native_frame_fullbright_palette,
            1, (int)r_native_frame_world_indexed_palette_last);
    r_native_frame_world_indexed_palette_active = world;
}

void frame_finish_masked_light_run(void)
{
    if (r_native_frame_texture_pipeline != R_NATIVE_MASKED_LIGHT_PIPELINE) return;
    grAlphaControlsITRGBLighting(FXFALSE);
    grTexDownloadTable(GR_TMU0, GR_TEXTABLE_PALETTE,
            r_native_frame_world_indexed_palette_active ? &r_native_frame_world_indexed_palette :
            &r_native_frame_fullbright_palette);
    r_native_frame_texture_pipeline = 1U;
}

static void frame_world_indexed_palette_prepare(void)
{
    unsigned index, next = 1U;
    GuTexPalette *palette = &r_native_frame_world_indexed_palette;
    r_native_frame_world_indexed_palette_last = 0;
    if (!r_native_frame_world_fullbright_p8) return;

    /* Keep the raw world-fullbright indices and the black chromakey
     * identical in both palettes. The world base uses an opaque pass. */
    *palette = r_native_frame_fullbright_palette;
    for (index = 0; index < 256U; ++index) {
        unsigned slot;
        unsigned red = r_native_frame_palette.rgb[index][0] >> 3;
        unsigned green = r_native_frame_palette.rgb[index][1] >> 2;
        unsigned blue = r_native_frame_palette.rgb[index][2] >> 3;
        uint32_t rgb = (((red << 3) | (red >> 2)) << 16) |
                (((green << 2) | (green >> 4)) << 8) |
                ((blue << 3) | (blue >> 2));
        for (slot = 0; slot < next; ++slot) {
            if (palette->data[slot] == rgb) break;
        }
        if (slot == next) {
            for (slot = 224U; slot < 256U; ++slot) {
                if (palette->data[slot] == rgb) break;
            }
            if (slot == 256U) {
                if (next == 224U) return;
                slot = next++;
                palette->data[slot] = rgb;
            }
        }
        r_native_frame_world_indexed_slots.index[index] = (byte)slot;
    }
    r_native_frame_world_indexed_palette_last = next - 1U;
    Con_DPrintf("Glide: indexed world palette entries=%u\n", next - 1U);
}

int frame_texture_lod_probe_active(const texture_t *texture)
{
    return r_native_texture_lod_probe.value != 0.0f && texture &&
            texture->name[0] != '{' && texture->name[0] != '*' &&
            strncmp(texture->name, "sky", 3) != 0;
}

void frame_texture_lod_probe_labels(int p8,
        uint16_t labels[MIPLEVELS])
{
    static const byte source_indices[MIPLEVELS] = {224U, 232U, 244U, 252U};
    unsigned level;
    for (level = 0U; level < MIPLEVELS; ++level) {
        unsigned index = source_indices[level];
        if (p8) {
            labels[level] = r_native_frame_world_indexed_slots.index[index];
        } else {
            const byte *rgb = host_basepal + index * 3U;
            labels[level] = (uint16_t)(((unsigned)(rgb[0] >> 3) << 11) |
                    ((unsigned)(rgb[1] >> 2) << 5) | (rgb[2] >> 3));
        }
    }
}

r_native_fullbright_state_t frame_world_fullbright_p8_upload(
        const texture_t *texture, uint32_t storage_bytes,
        const r_native_world_texture_view_t *view, uint32_t side,
        int lod_dither)
{
    nq_tex_result_t prepared;
    int has_fullbright, transparent_index;
    if (!texture || !view || !host_basepal)
        return R_NATIVE_FULLBRIGHT_FALLBACK;
    if (r_native_frame_fullbright_p8_scratch_texture == texture &&
        r_native_frame_fullbright_p8_scratch_source_x == view->source_x &&
        r_native_frame_fullbright_p8_scratch_source_y == view->source_y &&
        r_native_frame_fullbright_p8_scratch_width == view->width &&
        r_native_frame_fullbright_p8_scratch_height == view->height &&
        r_native_frame_fullbright_p8_scratch_generation ==
            r_native_frame_arena_generation &&
        r_native_frame_fullbright_p8_scratch_lod_dither == (lod_dither != 0))
        return R_NATIVE_FULLBRIGHT_READY;
    transparent_index = texture->name[0] == '{' ? 255 : -1;
    prepared = R_NativeTexturePrepareFullbright(texture, storage_bytes,
            &r_native_frame_palette, NULL, NQ_TEX_INDEX8,
            transparent_index, view->source_x, view->source_y,
            view->width, view->height, side, side,
            &r_native_frame_texture_workspace, r_native_frame_texture_pixels,
            sizeof(r_native_frame_texture_pixels), &has_fullbright);
    if (prepared != NQ_TEX_OK) return R_NATIVE_FULLBRIGHT_FALLBACK;
    if (!has_fullbright) return R_NATIVE_FULLBRIGHT_ABSENT;
    if (frame_p8_fullbright_size_blocked(side) ||
        !frame_p8_fullbright_scratch_allocate(side, lod_dither))
        return R_NATIVE_FULLBRIGHT_DEFERRED;

    if (!frame_world_fullbright_p8_download())
        return R_NATIVE_FULLBRIGHT_DEFERRED;
    r_native_frame_fullbright_p8_scratch_texture = texture;
    r_native_frame_fullbright_p8_scratch_source_x = view->source_x;
    r_native_frame_fullbright_p8_scratch_source_y = view->source_y;
    r_native_frame_fullbright_p8_scratch_width = view->width;
    r_native_frame_fullbright_p8_scratch_height = view->height;
    r_native_frame_fullbright_p8_scratch_generation =
            r_native_frame_arena_generation;
    return R_NATIVE_FULLBRIGHT_READY;
}

/* Quake shades indexed texels through colormap.lmp, whose 64 rows are not a
 * linear grayscale ramp. Build a bright-row texture palette and the closest
 * scalar intensity for each software light grade so the fixed-function TMU
 * modulation follows Quake's palette transfer on both one- and two-TMU cards.
 */
void frame_world_palette_prepare(void)
{
    const byte *colormap;
    unsigned index, grade, channel;
    if (!host_basepal) return;
    colormap = Host_GetColormap();
    if (r_native_frame_palette_source == host_basepal &&
        r_native_frame_colormap_source == colormap &&
        r_native_frame_grade_intensity_valid) {
        frame_world_fullbright_palette_prepare();
        return;
    }

    frame_finish_masked_light_run();
    frame_world_indexed_palette_select(0);
    /* The map-weighted fit depends on the palette and colormap inputs too. */
    r_native_frame_world_grade_prepared = 0;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_world_grade_reported = 0;
    r_native_frame_grade_material_count = 0U;

    if (r_native_frame_palette_source || r_native_frame_colormap_source) {
        if (r_native_frame_palette_source != host_basepal) {
            r_native_frame_world_fullbright_p8 = 0;
            r_native_frame_fullbright_palette_checked = 0;
            r_native_frame_fullbright_palette_source = NULL;
        }
        if (!frame_texture_cache_reset(1, "palette-change")) return;
    }

    if (colormap) {
        for (index = 0; index < 256U; ++index) {
            unsigned mapped = colormap[index];
            for (channel = 0; channel < 3U; ++channel)
                r_native_frame_palette.rgb[index][channel] =
                    host_basepal[mapped * 3U + channel];
        }

        if (!R_NativeLightmapBuildIntensityTransfer(host_basepal, colormap,
                    NULL, 256U, VID_GRADES,
                    r_native_frame_grade_intensity)) {
            for (grade = 0; grade < VID_GRADES; ++grade)
                r_native_frame_grade_intensity[grade] = (uint8_t)(
                        ((VID_GRADES - 1U - grade) * 255U +
                         (VID_GRADES - 1U) / 2U) / (VID_GRADES - 1U));
        }
    } else {
        memcpy(&r_native_frame_palette, host_basepal,
                sizeof(r_native_frame_palette));
        for (grade = 0; grade < VID_GRADES; ++grade)
            r_native_frame_grade_intensity[grade] = (uint8_t)(
                    ((VID_GRADES - 1U - grade) * 255U +
                     (VID_GRADES - 1U) / 2U) / (VID_GRADES - 1U));
    }

    for (index = 0; index < 256U; ++index) {
        const byte *rgb = index >= 224U ? host_basepal + index * 3U :
                r_native_frame_palette.rgb[index];
        r_native_frame_masked_palette.data[index] =
                ((uint32_t)rgb[0] << 16) | ((uint32_t)rgb[1] << 8) | rgb[2];
    }
    r_native_frame_palette_source = host_basepal;
    r_native_frame_colormap_source = colormap;
    r_native_frame_grade_intensity_valid = 1;

    /* P8 cuts the world companion residency in half. Black maps to the
     * framebuffer chromakey, so retain 1555 for Rev-0 and unsafe palettes. */
    frame_world_fullbright_palette_prepare();
    frame_world_indexed_palette_prepare();
}

/* Add the shaded base-color texels to the world lightmap-fit histogram.
 * Quake fullbright indices are restored by a separate pass, and index 255 is
 * transparent in masked textures, so none of these indices should influence
 * the scalar fit used by the ordinary lightmapped base pass. */
static uint32_t frame_world_grade_histogram_add(const uint8_t *pixels,
        uint32_t texels, uint32_t histogram[256])
{
    uint32_t index, shaded_texels = 0U;

    if (!pixels || !histogram) return 0U;
    for (index = 0U; index < texels; ++index) {
        unsigned source = pixels[index];
        if (source >= R_NATIVE_WORLD_GRADE_SHADED_COLORS) continue;
        ++histogram[source];
        ++shaded_texels;
    }
    return shaded_texels;
}

static int frame_world_grade_weights_normalize(uint32_t histogram[256],
        uint32_t shaded_texels)
{
    uint32_t source, weighted_sources = 0U, weight_budget, scale;
    for (source = 0U; source < R_NATIVE_WORLD_GRADE_SHADED_COLORS; ++source)
        if (histogram[source]) ++weighted_sources;
    if (!weighted_sources ||
        weighted_sources >= R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT)
        return 0;
    weight_budget = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT - weighted_sources;
    scale = shaded_texels / weight_budget +
            (shaded_texels % weight_budget != 0U);
    for (source = 0U; source < R_NATIVE_WORLD_GRADE_SHADED_COLORS; ++source) {
        uint32_t weight = histogram[source] ? histogram[source] / scale : 0U;
        if (histogram[source] && !weight) weight = 1U;
        histogram[source] = weight;
    }
    return 1;
}

static int frame_world_grade_texture_mip0(const texture_t *texture,
        const uint8_t **pixels, uint32_t *texels)
{
    uint32_t width, height, count, mip_bytes, allocation_bytes;
    if (!texture || !pixels || !texels ||
        !frame_span(texture, 1U, sizeof(*texture),
            offsetof(struct { char c; texture_t value; }, value)))
        return 0;
    width = texture->width;
    height = texture->height;
    if (!width || !height || width > 4096U || height > 4096U ||
        width > UINT32_MAX / height)
        return 0;
    count = width * height;
    if (count > R_NATIVE_WORLD_GRADE_MAX_TEXELS) return 0;
    mip_bytes = (count / 64U) * 85U;
    allocation_bytes = (uint32_t)sizeof(*texture) + mip_bytes;
    if (texture->offsets[0] < sizeof(*texture) ||
        texture->offsets[0] > allocation_bytes ||
        count > allocation_bytes - texture->offsets[0])
        return 0;
    *pixels = (const uint8_t *)texture + texture->offsets[0];
    if (!frame_span(*pixels, count, 1U, 1U)) return 0;
    *texels = count;
    return 1;
}

static int frame_world_grade_texture_slot(const texture_t *texture,
        uint32_t *slot)
{
    uint32_t index;
    if (!texture || !r_native_frame_grade_textures ||
        r_native_frame_grade_texture_count <= 0 ||
        (uint32_t)r_native_frame_grade_texture_count >
            R_NATIVE_WORLD_GRADE_MAX_TEXTURES)
        return 0;
    for (index = 0U; index <
            (uint32_t)r_native_frame_grade_texture_count; ++index) {
        if (r_native_frame_grade_textures[index] != texture) continue;
        if (slot) *slot = index;
        return 1;
    }
    return 0;
}

static int frame_world_grade_animation_root(const texture_t *texture,
        const texture_t **root)
{
    const texture_t *node = texture;
    uint32_t step;
    int total;
    if (!texture || !root ||
        !frame_span(texture, 1U, sizeof(*texture),
            offsetof(struct { char c; texture_t value; }, value)))
        return 0;
    total = texture->anim_total;
    if (total <= 0) return 0;
    for (step = 0U; step < R_NATIVE_WORLD_GRADE_MAX_TEXTURES; ++step) {
        if (!node ||
            !frame_span(node, 1U, sizeof(*node),
                offsetof(struct { char c; texture_t value; }, value)) ||
            node->anim_total != total || node->anim_min < 0 ||
            node->anim_max <= node->anim_min || node->anim_max > total)
            return 0;
        if (!node->anim_min) {
            *root = node;
            return 1;
        }
        if (!node->anim_next) return 0;
        node = node->anim_next;
    }
    return 0;
}

static int frame_world_grade_material_group(const texture_t *texture,
        r_native_frame_grade_group_t *group)
{
    const texture_t *root, *alternate_root = NULL;
    if (!texture || !group || !frame_world_grade_texture_slot(texture, NULL) ||
        !frame_span(texture, 1U, sizeof(*texture),
            offsetof(struct { char c; texture_t value; }, value)))
        return 0;

    group->primary = texture;
    group->alternate = NULL;
    group->animated = 0;
    if (!texture->anim_total && !texture->anim_next &&
        !texture->alternate_anims) {
        group->key = texture;
        return 1;
    }
    if (texture->anim_total <= 0 || !texture->anim_next ||
        !frame_world_grade_animation_root(texture, &root) ||
        texture->alternate_anims != root->alternate_anims)
        return 0;
    if (root->alternate_anims) {
        if (!frame_world_grade_animation_root(root->alternate_anims,
                    &alternate_root) ||
            alternate_root != root->alternate_anims ||
            alternate_root->alternate_anims != root)
            return 0;
        group->key = (uintptr_t)root < (uintptr_t)alternate_root ?
                root : alternate_root;
    } else {
        group->key = root;
    }
    group->primary = root;
    group->alternate = alternate_root;
    group->animated = 1;
    return 1;
}

static int frame_world_grade_animation_collect(const texture_t *root,
        const texture_t *alternate_root, const texture_t **frames,
        const uint8_t **pixels, uint32_t *texel_counts,
        uint32_t *frame_count)
{
    const texture_t *node = root;
    uint32_t visited, world_limit;
    int expected_min = 0, total;
    if (!root || !frames || !pixels || !texel_counts || !frame_count ||
        !frame_span(root, 1U, sizeof(*root),
            offsetof(struct { char c; texture_t value; }, value)) ||
        root->anim_total <= 0 || root->anim_min != 0 ||
        !r_native_frame_grade_textures ||
        r_native_frame_grade_texture_count <= 0)
        return 0;
    total = root->anim_total;
    world_limit = (uint32_t)r_native_frame_grade_texture_count;
    if (world_limit > R_NATIVE_WORLD_GRADE_MAX_TEXTURES) return 0;

    for (visited = 0U; visited < world_limit; ++visited) {
        const texture_t *next;
        uint32_t i, texels;
        const uint8_t *mip0;
        if (!node ||
            !frame_span(node, 1U, sizeof(*node),
                offsetof(struct { char c; texture_t value; }, value)) ||
            node->anim_total != total ||
            node->anim_min != expected_min ||
            node->anim_max <= node->anim_min || node->anim_max > total ||
            node->alternate_anims != alternate_root ||
            !frame_world_grade_texture_slot(node, NULL) ||
            !frame_world_grade_texture_mip0(node, &mip0, &texels) ||
            *frame_count >= R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES)
            return 0;
        for (i = 0U; i < *frame_count; ++i)
            if (frames[i] == node) return 0;
        frames[*frame_count] = node;
        pixels[*frame_count] = mip0;
        texel_counts[*frame_count] = texels;
        ++*frame_count;
        expected_min = node->anim_max;
        next = node->anim_next;
        if (next == root) return expected_min == total;
        if (!next || next == node) return 0;
        node = next;
    }
    return 0;
}

static int frame_world_grade_material_fit(
        const r_native_frame_grade_group_t *group,
        uint8_t transfer[VID_GRADES])
{
    const uint8_t *pixels[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    const texture_t *frames[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    uint32_t texel_counts[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    uint32_t frame_count = 0U, texels;
    const byte *colormap = Host_GetColormap();

    if (!group || !group->key || !group->primary || !transfer ||
        !host_basepal || !colormap)
        return 0;
    if (!group->animated) {
        if (!frame_world_grade_texture_mip0(group->primary,
                    &pixels[0], &texels))
            return 0;
        texel_counts[0] = texels;
        frame_count = 1U;
    } else {
        if (!frame_world_grade_animation_collect(group->primary,
                    group->alternate, frames, pixels, texel_counts,
                    &frame_count))
            return 0;
        if (group->alternate &&
            !frame_world_grade_animation_collect(group->alternate,
                    group->primary, frames, pixels, texel_counts,
                    &frame_count))
            return 0;
    }
    return R_NativeLightmapBuildTextureSetIntensityTransfer(host_basepal,
            colormap, pixels, texel_counts, frame_count,
            R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES, transfer);
}

/* Cache one transfer per static material or complete animation group. Every
 * frame in a primary/alternate pair uses one union histogram to prevent the
 * fitted light curve from changing as the base texture animates. Invalid
 * chains and cache overflow retain the map-wide fit. */
const uint8_t *frame_world_grade_material_transfer(
        const texture_t *texture, const texture_t **grade_texture)
{
    const uint8_t *fallback = r_native_frame_world_grade_intensity_valid ?
            r_native_frame_world_grade_intensity :
            (r_native_frame_grade_intensity_valid ?
             r_native_frame_grade_intensity : NULL);
    r_native_frame_grade_group_t group;
    uint32_t i;
    r_native_frame_grade_material_t *material;

    if (grade_texture) *grade_texture = NULL;
    if (!frame_world_grade_material_group(texture, &group)) return fallback;
    for (i = 0U; i < r_native_frame_grade_material_count; ++i) {
        material = &r_native_frame_grade_materials[i];
        if (material->texture != group.key) continue;
        if (!material->valid) return fallback;
        if (grade_texture) *grade_texture = group.key;
        return material->transfer;
    }
    if (r_native_frame_grade_material_count >=
            R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES)
        return fallback;

    material = &r_native_frame_grade_materials[
            r_native_frame_grade_material_count++];
    material->texture = group.key;
    material->valid = (uint8_t)frame_world_grade_material_fit(
            &group, material->transfer);
    if (!material->valid) return fallback;
    if (grade_texture) *grade_texture = group.key;
    return material->transfer;
}

/* Fit the world lightmap transfer to shaded mip-0 indices present in this
 * BSP's loaded texture set. The bounded frequency fit is map-specific, but
 * remains an approximation rather than exact index-dependent colormap output.
 * Alias lighting keeps the global fit. */
void frame_world_grade_prepare(const model_t *world)
{
    uint32_t histogram[256];
    uint32_t total_texels = 0U, shaded_texels = 0U, decoded_textures = 0U;
    uint32_t texture_slot;
    const byte *colormap;
    int valid = 0;
    int lod_probe_state;

    if (!world) return;
    frame_world_palette_prepare();
    lod_probe_state = r_native_texture_lod_probe.value != 0.0f;
    if (r_native_frame_texture_lod_probe_state != lod_probe_state) {
        if (!frame_texture_cache_reset(1, "texture-lod-probe-toggle"))
            return;
        r_native_frame_texture_lod_probe_state = lod_probe_state;
        r_native_frame_texture_lod_probe_reported = 0;
        r_native_frame_world_grade_prepared = 0;
    }
    if (r_native_frame_world_grade_prepared &&
        r_native_frame_grade_world == world &&
        r_native_frame_grade_textures == world->textures &&
        r_native_frame_grade_texture_count == world->numtextures &&
        memcmp(r_native_frame_grade_world_name, world->name,
                sizeof(r_native_frame_grade_world_name)) == 0)
        return;

    if (r_native_frame_grade_world != world ||
        r_native_frame_grade_textures != world->textures ||
        r_native_frame_grade_texture_count != world->numtextures ||
        memcmp(r_native_frame_grade_world_name, world->name,
                sizeof(r_native_frame_grade_world_name)) != 0)
        r_native_frame_texture_lod_probe_reported = 0;

    r_native_frame_world_grade_prepared = 1;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_grade_material_count = 0U;
    r_native_frame_grade_world = world;
    r_native_frame_grade_textures = world->textures;
    r_native_frame_grade_texture_count = world->numtextures;
    memcpy(r_native_frame_grade_world_name, world->name,
            sizeof(r_native_frame_grade_world_name));
    memset(histogram, 0, sizeof(histogram));

    colormap = Host_GetColormap();
    if (!host_basepal || !colormap || !r_native_frame_grade_intensity_valid ||
        world->numtextures <= 0 ||
        (uint32_t)world->numtextures > R_NATIVE_WORLD_GRADE_MAX_TEXTURES ||
        !frame_span(world->textures, (uint32_t)world->numtextures,
            sizeof(*world->textures),
            offsetof(struct { char c; texture_t *value; }, value)))
        goto report;

    for (texture_slot = 0U;
            texture_slot < (uint32_t)world->numtextures; ++texture_slot) {
        const texture_t *texture = world->textures[texture_slot];
        const byte *pixels;
        uint32_t width, height, texels, mip_bytes, allocation_bytes, index;
        if (!texture) continue;
        if (!frame_span(texture, 1U, sizeof(*texture),
                offsetof(struct { char c; texture_t value; }, value)))
            goto report;
        width = texture->width;
        height = texture->height;
        if (!width || !height || width > 4096U || height > 4096U ||
            width > UINT32_MAX / height)
            goto report;
        texels = width * height;
        if (texels > R_NATIVE_WORLD_GRADE_MAX_TEXELS - total_texels)
            goto report;
        mip_bytes = (texels / 64U) * 85U;
        allocation_bytes = (uint32_t)sizeof(*texture) + mip_bytes;
        if (texture->offsets[0] < sizeof(*texture) ||
            texture->offsets[0] > allocation_bytes ||
            texels > allocation_bytes - texture->offsets[0])
            goto report;
        pixels = (const byte *)texture + texture->offsets[0];
        if (!frame_span(pixels, texels, 1U, 1U)) goto report;
        shaded_texels += frame_world_grade_histogram_add(
                pixels, texels, histogram);
        total_texels += texels;
        ++decoded_textures;
    }
    if (!decoded_textures || !shaded_texels) goto report;

    /* Reserve one weight for every color present, then use the remaining
     * 32-bit-safe budget for frequency detail. The sum cannot exceed the
     * transfer helper's shared i486-safe weight bound. */
    if (!frame_world_grade_weights_normalize(histogram, shaded_texels))
        goto report;

    if (!R_NativeLightmapBuildIntensityTransfer(host_basepal, colormap,
                histogram, R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES,
                r_native_frame_world_grade_intensity))
        goto report;
    valid = 1;
    r_native_frame_world_grade_intensity_valid = 1;

report:
    if (!r_native_frame_world_grade_reported) {
        Con_DPrintf("Glide: world lightmap transfer map=%s textures=%lu texels=%lu shaded=%lu weighted=%d\n",
                world->name, (unsigned long)decoded_textures,
                (unsigned long)total_texels, (unsigned long)shaded_texels,
                valid);
        r_native_frame_world_grade_reported = 1;
    }
}

/* Map-replacement/shutdown invalidation for the world material-grade fit.
 * Callers own the BSP identity state; this clears only cached grade results. */
void frame_world_grade_invalidate(void)
{
    r_native_frame_world_grade_prepared = 0;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_world_grade_reported = 0;
    r_native_frame_grade_material_count = 0U;
    r_native_frame_grade_world = NULL;
    r_native_frame_grade_textures = NULL;
    r_native_frame_grade_texture_count = 0;
    memset(r_native_frame_grade_world_name, 0,
            sizeof(r_native_frame_grade_world_name));
}

#ifdef NQ_DOS_SST1
static unsigned frame_crop_victim(const r_native_frame_crop_pair_t *pair,
        GrLOD_t small_lod, GrTextureFormat_t format, int lod_dither)
{
    unsigned victim = pair->recent ^ r_native_frame_crop_slot_mask;
    const r_native_frame_crop_slot_t *older = &pair->slots[victim];
    const r_native_frame_crop_slot_t *recent = &pair->slots[pair->recent];
    uint32_t frame = (uint32_t)r_framecount;

    /* Keep an unvisited crop from the previous view through the current
     * stream of misses. A hit makes the recent slot useful to this view. */
    if (r_native_frame_crop_slot_mask && !pair->recent_was_hit &&
            older->texture && frame - older->last_request_frame == 1U &&
            recent->texture && recent->last_request_frame == frame &&
            older->format == format && recent->format == format &&
            older->small_lod == small_lod && recent->small_lod == small_lod &&
            older->lod_dither == lod_dither && recent->lod_dither == lod_dither)
        return pair->recent;
    return victim;
}
#endif

static int frame_texture_stream_crop(const texture_t *texture,
        const r_native_world_texture_view_t *view, GrMipMapId_t *mipmap,
        int lod_dither)
{
    uint32_t storage_bytes;
    const byte *mapped_source = NULL;
    GrLOD_t small_lod, large_lod;
    GrAspectRatio_t aspect;
    GrTextureFormat_t format;
    r_native_frame_crop_pair_t *pair;
    r_native_frame_crop_slot_t *slot;
    GrMipMapId_t handle;
    unsigned i;
    int lod_probe = frame_texture_lod_probe_active(texture);
    int prepared;

    if (!view->cropped || (texture->width <= 256U && texture->height <= 256U) ||
        !frame_texture_shape(texture, view, &storage_bytes, &small_lod,
                &large_lod, &aspect, &format) || format != GR_TEXFMT_RGB_565)
        return 0;
    if (r_native_frame_crop_stream_source != texture) {
        const byte *source = (const byte *)texture;
        r_native_frame_crop_stream_source = texture;
        r_native_frame_crop_stream_opaque = 1;
        for (i = sizeof(*texture); i < storage_bytes; ++i) {
            if (source[i] >= 224U) {
                r_native_frame_crop_stream_opaque = 0;
                break;
            }
        }
    }
    if (!r_native_frame_crop_stream_opaque) return 0;
    if (r_native_frame_world_indexed_palette_last) format = GR_TEXFMT_P_8;

    pair = &r_native_frame_crop_stream[large_lod - GR_LOD_256][aspect - GR_ASPECT_8x1];
    for (i = 0; i <= r_native_frame_crop_slot_mask; ++i) {
        slot = &pair->slots[i];
        if (slot->texture == texture && slot->source_x == view->source_x &&
                slot->source_y == view->source_y &&
                slot->lod_dither == (uint8_t)(lod_dither != 0)) {
            pair->recent = i;
#ifdef NQ_DOS_SST1
            slot->last_request_frame = (uint32_t)r_framecount;
            pair->recent_was_hit = 1;
#endif
            if (developer.value != 0.0f) ++r_native_frame_view_crop_hits;
            *mipmap = slot->mipmap;
            return 1;
        }
    }
    i = pair->recent ^ r_native_frame_crop_slot_mask;
#ifdef NQ_DOS_SST1
    if (!lod_probe && !r_native_frame_texture_oracle_selected &&
            r_native_texture_oracle.value == 0.0f)
        i = frame_crop_victim(pair, small_lod, format, lod_dither != 0);
#endif
    slot = &pair->slots[i];
    if (format == GR_TEXFMT_P_8 &&
            storage_bytes - sizeof(*texture) <= sizeof(r_native_frame_crop_indices)) {
        if (r_native_frame_crop_indexed_source != texture) {
            const byte *source = (const byte *)texture + sizeof(*texture);
            uint32_t j;
            for (j = 0U; j < storage_bytes - sizeof(*texture); ++j)
                r_native_frame_crop_indices[j] = r_native_frame_world_indexed_slots.index[source[j]];
            r_native_frame_crop_indexed_source = texture;
        }
        mapped_source = r_native_frame_crop_indices;
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_CROP_CONVERT);
    prepared = frame_texture_crop_prepare(texture, view, format, mapped_source);
    BENCH486_PROFILE_LEAVE ();
    if (!prepared) return 0;
    if (lod_probe) {
        uint16_t labels[MIPLEVELS];
        int p8 = format == GR_TEXFMT_P_8;
        frame_texture_lod_probe_labels(p8, labels);
        if (!R_NativeTextureFillMipLabels(r_native_frame_texture_pixels,
                    sizeof(r_native_frame_texture_pixels), view->width,
                    view->height, p8 ? 1U : 2U, labels))
            return 0;
    }
    if (slot->texture && slot->lod_dither == (uint8_t)(lod_dither != 0)) {
        /* Posted draws can still reference the old contents. */
        int idle;
        BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_CROP_DRAIN);
        idle = frame_wait_idle("streamed-crop-reuse");
        BENCH486_PROFILE_LEAVE ();
        if (!idle) return 0;
        handle = slot->mipmap;
        if (r_native_frame_bound_texture == handle)
            r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
        if (developer.value != 0.0f) ++r_native_frame_crop_stream_reuses;
    } else {
        /* A different mip-selection mode requires a new managed handle:
         * guTexSource restores the mode captured at allocation. */
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view->width,
                (int)view->height, format,
                small_lod == large_lod ? GR_MIPMAP_DISABLE : lod_dither
                    ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST,
                small_lod, large_lod,
                aspect, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
                0.0f, FXFALSE);
        if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
#ifdef NQ_DOS_SST1
        slot->small_lod = (uint8_t)small_lod;
        slot->format = (uint8_t)format;
#endif
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_CROP_UPLOAD);
    guTexDownloadMipMap(handle, r_native_frame_texture_pixels, NULL);
    BENCH486_PROFILE_LEAVE ();
    if (developer.value != 0.0f) {
        ++r_native_frame_crop_stream_uploads;
        ++r_native_frame_view_crop_uploads;
    }
    slot->texture = texture;
    slot->source_x = view->source_x;
    slot->source_y = view->source_y;
    slot->mipmap = handle;
    slot->lod_dither = (uint8_t)(lod_dither != 0);
    pair->recent = i;
#ifdef NQ_DOS_SST1
    slot->last_request_frame = (uint32_t)r_framecount;
    pair->recent_was_hit = 0;
#endif
    *mipmap = handle;
    return 1;
}

int frame_masked_ap88(const texture_t *texture)
{
    return r_native_frame_tmu_count == 1U && r_native_frame_p8_fullbright_supported &&
            texture->name[0] == '{';
}

static void frame_world_texture_remove(uint32_t hole)
{
    uint32_t slot = (hole + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    while (r_native_frame_textures[slot].texture) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        r_native_world_texture_view_t view;
        uint32_t home;
        view.source_x = entry->source_x;
        view.source_y = entry->source_y;
        view.width = entry->width;
        view.height = entry->height;
        home = frame_texture_hash(entry->texture, &view, entry->lod_dither);
        /* Move only entries whose original probe path crosses the hole. */
        if (((slot - home) & R_NATIVE_TEXTURE_CACHE_MASK) >=
                ((slot - hole) & R_NATIVE_TEXTURE_CACHE_MASK)) {
            r_native_frame_textures[hole] = *entry;
            hole = slot;
        }
        slot = (slot + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    }
    r_native_frame_textures[hole].texture = NULL;
    --r_native_frame_texture_count;
}

static GrMipMapId_t frame_world_texture_recycle(const texture_t *texture,
        const r_native_world_texture_view_t *view, GrLOD_t small_lod,
        GrLOD_t large_lod, GrAspectRatio_t aspect, GrTextureFormat_t format,
        int lod_dither)
{
    uint32_t slot, oldest = R_NATIVE_TEXTURE_CACHE_ENTRIES;
    GrMipMapId_t handle;
    int last_request_frame = r_framecount - 8;
    if (r_native_frame_tmu_count != 1U || r_native_frame_texture_oracle_selected)
        return GR_NULL_MIPMAP_HANDLE;
#ifdef NQ_DOS_SST1
    /* Reuse the matching reservation when possible to conserve the owned
     * provider's generation IDs during sustained 2 MiB pressure. */
    if (r_native_frame_tmu_bytes[GR_TMU0] == 2U * 1024U * 1024U &&
            format == GR_TEXFMT_RGB_565 && r_native_texture_oracle.value == 0.0f &&
            !(r_native_frame_test_failed_allocation_class == R_NATIVE_TEXTURE_CLASS_WORLD_BASE &&
              r_native_frame_test_failed_allocation_tmu == GR_TMU0 &&
              r_native_frame_test_failed_allocation_width == (int)view->width &&
              r_native_frame_test_failed_allocation_height == (int)view->height))
        last_request_frame = r_framecount;
    else
#endif
    if (format != GR_TEXFMT_P_8 ||
            r_native_frame_tmu_bytes[GR_TMU0] > 1024U * 1024U)
        return GR_NULL_MIPMAP_HANDLE;
    for (slot = 0; slot < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++slot) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        const GrMipMapInfo *info;
        if (!entry->texture || entry->width != view->width || entry->height != view->height ||
                entry->lod_dither != (uint8_t)(lod_dither != 0) ||
                entry->mipmap >= MAX_MIPMAPS_PER_SST)
            continue;
        if (last_request_frame != r_framecount)
            Con_DPrintf("Glide: world reuse candidate frame=%d owner=%.16s last_use=%d handle=%u mask_state=%u\n",
                    r_framecount, entry->texture->name, entry->last_request_frame,
                    (unsigned)entry->mipmap, (unsigned)entry->fullbright_state);
        if (entry->last_request_frame > last_request_frame ||
                entry->fullbright_state != R_NATIVE_FULLBRIGHT_ABSENT ||
                entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE ||
                (oldest < R_NATIVE_TEXTURE_CACHE_ENTRIES && entry->last_request_frame >=
                    r_native_frame_textures[oldest].last_request_frame))
            continue;
        info = guTexGetMipMapInfo(entry->mipmap);
        if (!info || !info->valid || info->tmu != GR_TMU0 || info->format != format ||
                info->lod_min != small_lod || info->lod_max != large_lod ||
                info->aspect_ratio != aspect)
            continue;
        oldest = slot;
    }
    if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES)
        return GR_NULL_MIPMAP_HANDLE;

    /* BSP visitors retain a handle only for the current face. Earlier faces
     * may still be queued in Glide, so finish them before changing the bytes. */
    if (!frame_wait_idle("world-texture-recycle"))
        return GR_NULL_MIPMAP_HANDLE;
    handle = r_native_frame_textures[oldest].mipmap;
    Con_DPrintf("Glide: world texture recycled frame=%d old=%.16s new=%.16s last_use=%d handle=%u\n",
            r_framecount, r_native_frame_textures[oldest].texture->name, texture->name,
            r_native_frame_textures[oldest].last_request_frame, (unsigned)handle);
    frame_world_texture_remove(oldest);
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return handle;
}

static GrMipMapId_t frame_world_tail_recycle(const texture_t *texture,
        GrLOD_t small_lod, GrLOD_t large_lod, GrAspectRatio_t aspect,
        GrTextureFormat_t format, byte *pixels, int lod_dither)
{
    GrTexInfo info;
    uint32_t slot, oldest = R_NATIVE_TEXTURE_CACHE_ENTRIES, bytes;
    GrMipMapId_t handle;
    r_native_world_tail_texture_t *tail;

    if (!texture || !pixels || format != GR_TEXFMT_P_8 ||
            r_native_frame_tmu_count != 1U ||
            r_native_frame_tmu_bytes[GR_TMU0] > 1024U * 1024U ||
            r_native_frame_texture_oracle_selected)
        return GR_NULL_MIPMAP_HANDLE;

    info.smallLod = small_lod;
    info.largeLod = large_lod;
    info.aspectRatio = aspect;
    info.format = format;
    info.data = pixels;
    bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    if (!bytes || (bytes & 7U))
        return GR_NULL_MIPMAP_HANDLE;

    for (slot = 0; slot < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++slot) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        GrTexInfo resident_info;
        uint32_t index, capacity;

        if (!entry->texture || entry->mipmap < (GrMipMapId_t)MAX_MIPMAPS_PER_SST ||
                (uint32_t)entry->mipmap >= MAX_MIPMAPS_PER_SST +
                    r_native_frame_world_tail_count ||
                entry->lod_dither != (uint8_t)(lod_dither != 0) ||
                entry->last_request_frame > r_framecount - 8 ||
                entry->fullbright_state != R_NATIVE_FULLBRIGHT_ABSENT ||
                entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE ||
                (oldest < R_NATIVE_TEXTURE_CACHE_ENTRIES &&
                 entry->last_request_frame >=
                    r_native_frame_textures[oldest].last_request_frame))
            continue;

        index = (uint32_t)entry->mipmap - MAX_MIPMAPS_PER_SST;
        tail = &r_native_frame_world_tail[index];
        if (tail->info.format != GR_TEXFMT_P_8)
            continue;
        resident_info = tail->info;
        resident_info.data = NULL;
        capacity = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH,
                &resident_info);
        if (!capacity || capacity < bytes)
            continue;
        oldest = slot;
    }
    if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES)
        return GR_NULL_MIPMAP_HANDLE;

    handle = r_native_frame_textures[oldest].mipmap;
    tail = &r_native_frame_world_tail[(uint32_t)handle - MAX_MIPMAPS_PER_SST];
    /* A raw tail can still be sampled by queued BSP faces. Retire the least
     * recently requested compatible tail only after those draws have drained. */
    if (!frame_wait_idle("world-texture-tail-recycle"))
        return GR_NULL_MIPMAP_HANDLE;
    Con_DPrintf("Glide: world tail recycled frame=%d old=%.16s new=%.16s last_use=%d handle=%u address=%lu bytes=%lu\n",
            r_framecount, r_native_frame_textures[oldest].texture->name,
            texture->name, r_native_frame_textures[oldest].last_request_frame,
            (unsigned)handle, (unsigned long)tail->address,
            (unsigned long)bytes);
    frame_world_texture_remove(oldest);
    grTexDownloadMipMap(GR_TMU0, tail->address, GR_MIPMAPLEVELMASK_BOTH,
            &info);
    info.data = NULL;
    tail->info = info;
    tail->lod_dither = (uint8_t)(lod_dither != 0);
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return handle;
}

#ifdef NQ_DOS_SST1
static int frame_world_crop_evict(uint32_t required, int *drained)
{
    unsigned lod, aspect, i, victim = 0;
    r_native_frame_crop_pair_t *victim_pair = NULL;
    uint32_t best = UINT32_MAX;
    GrMipMapId_t handle;

    /* A request can arrive with ample fragmented space. The crop stream
     * owns its reservations separately from the world table. Its completed
     * faces no longer need those handles once the queued reads have drained. */
    for (lod = 0; lod < 5U; ++lod) {
        for (aspect = 0; aspect < 7U; ++aspect) {
            r_native_frame_crop_pair_t *pair =
                    &r_native_frame_crop_stream[lod][aspect];
            for (i = 0; i <= r_native_frame_crop_slot_mask; ++i) {
                const r_native_frame_crop_slot_t *slot = &pair->slots[i];
                const GrMipMapInfo *managed;
                GrTexInfo info;
                uint32_t bytes;
                if (!slot->texture) continue;
                managed = guTexGetMipMapInfo(slot->mipmap);
                if (!managed || !managed->valid || managed->tmu != GR_TMU0)
                    continue;
                info.smallLod = managed->lod_min;
                info.largeLod = managed->lod_max;
                info.aspectRatio = managed->aspect_ratio;
                info.format = managed->format;
                info.data = NULL;
                bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
                if (bytes >= required && bytes < best) {
                    best = bytes;
                    victim_pair = pair;
                    victim = i;
                }
            }
        }
    }
    if (!victim_pair) return 0;
    if (!*drained) {
        if (!frame_wait_idle("world-crop-evict")) return 0;
        *drained = 1;
    }
    handle = victim_pair->slots[victim].mipmap;
    if (!RNB_TextureFree(handle)) {
        r_native_frame_idle_failed = 1;
        return 0;
    }
    Con_DPrintf("Glide: streamed crop evicted frame=%d owner=%.16s bytes=%lu\n",
            r_framecount, victim_pair->slots[victim].texture->name, (unsigned long)best);
    memset(&victim_pair->slots[victim], 0, sizeof(victim_pair->slots[victim]));
    victim_pair->recent = victim ^ r_native_frame_crop_slot_mask;
    victim_pair->recent_was_hit = 0;
    if (r_native_frame_bound_texture == handle)
        r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return 1;
}

static int frame_world_texture_evict(int last_request_frame, int *drained)
{
    uint32_t slot, oldest = R_NATIVE_TEXTURE_CACHE_ENTRIES;
    GrMipMapId_t handle;
    for (slot = 0; slot < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++slot) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        if (!entry->texture || entry->mipmap == GR_NULL_MIPMAP_HANDLE ||
                entry->mipmap >= MAX_MIPMAPS_PER_SST ||
                entry->last_request_frame > last_request_frame ||
                entry->fullbright_state != R_NATIVE_FULLBRIGHT_ABSENT ||
                entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE)
            continue;
        if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES ||
                entry->last_request_frame <
                    r_native_frame_textures[oldest].last_request_frame)
            oldest = slot;
    }
    if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES) return 0;
    if (!*drained) {
        if (!frame_wait_idle("world-texture-evict")) return 0;
        *drained = 1;
    }
    handle = r_native_frame_textures[oldest].mipmap;
    if (!RNB_TextureFree(handle)) {
        r_native_frame_idle_failed = 1;
        return 0;
    }
    Con_DPrintf("Glide: world texture evicted frame=%d owner=%.16s last_use=%d handle=%u\n",
            r_framecount, r_native_frame_textures[oldest].texture->name,
            r_native_frame_textures[oldest].last_request_frame,
            (unsigned)handle);
    frame_world_texture_remove(oldest);
    if (r_native_frame_bound_texture == handle)
        r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return 1;
}

static GrMipMapId_t frame_world_texture_retry(const texture_t *texture,
        int width, int height, GrMipMapMode_t mipmap_mode, const GrTexInfo *info)
{
    uint32_t required = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, info);
    unsigned evictions = 0;
    int drained = 0;
    /* A world-base miss enters here before the new face holds its base.
     * The visitor has submitted earlier faces and only their queued GPU
     * readers can still reference the evicted handle. */
    int reclaim_completed_faces =
            r_native_frame_tmu_bytes[GR_TMU0] == 2U * 1024U * 1024U;
    int last_request_frame = r_framecount - (reclaim_completed_faces ? 0 : 8);
    if (!required || r_native_frame_idle_failed || RNB_LastError() ||
            RNB_TextureManagedCount() >= RNB_MAX_TEXTURES)
        return GR_NULL_MIPMAP_HANDLE;

    /* Available bytes include separate free ranges. Only allocating the
     * requested shape proves that a usable contiguous span exists. */
    while (frame_world_texture_evict(last_request_frame, &drained) ||
            (reclaim_completed_faces && !r_native_frame_idle_failed &&
             !RNB_LastError() && frame_world_crop_evict(required, &drained))) {
        GrMipMapId_t handle;
        ++evictions;
        if (guTexMemQueryAvail(GR_TMU0) < required) continue;
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, width, height, info->format,
                mipmap_mode, info->smallLod, info->largeLod, info->aspectRatio,
                GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
                0.0f, FXFALSE);
        if (handle != GR_NULL_MIPMAP_HANDLE) {
            Con_DPrintf("Glide: world texture recovered frame=%d generation=%lu asset=%.16s bytes=%lu evictions=%u\n",
                    r_framecount, (unsigned long)r_native_frame_arena_generation,
                    texture->name, (unsigned long)required, evictions);
            return handle;
        }
        if (RNB_LastError()) break;
    }
    return GR_NULL_MIPMAP_HANDLE;
}
#endif

int frame_texture_upload(const texture_t *texture,
        const msurface_t *surface, GrMipMapId_t *mipmap,
        GrMipMapId_t *fullbright_mipmap, int *fullbright_fallback,
        int lod_dither)
{
    uint32_t storage_bytes, slot, probe, fullbright_side, failure_class;
    uint32_t sample_offset, source_index, mapped_index, expected_packed;
    uint32_t actual_packed, red, green, blue, base_upload_capacity;
    const byte *source_pixels;
    byte *base_upload_pixels;
    r_native_world_texture_view_t view;
    GrLOD_t small_lod, large_lod;
    GrMipMapMode_t mipmap_mode;
    GrAspectRatio_t aspect;
    GrTextureFormat_t format;
    GrMipMapId_t handle;
    GrMipMapId_t fullbright_handle = GR_NULL_MIPMAP_HANDLE;
    r_native_fullbright_state_t fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    int indexed, probe_fullbright, has_fullbright = 0, retried_fullbright = 0;
    int lod_probe;
    nq_tex_result_t prepared;
    if (r_native_frame_idle_failed || !texture || !surface || !mipmap || !host_basepal ||
        !r_native_world_texture_view(texture->width, texture->height,
            surface->texturemins[0], surface->texturemins[1],
            surface->extents[0], surface->extents[1], &view))
        return 0;
    lod_probe = frame_texture_lod_probe_active(texture);
    lod_dither = lod_dither != 0 &&
            (!lod_probe || r_native_texture_lod_probe_dither.value != 0.0f) &&
            !r_native_frame_texture_oracle_selected &&
            r_native_texture_oracle.value == 0.0f;
    if (fullbright_mipmap) *fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    if (fullbright_fallback) *fullbright_fallback = 0;
    if (frame_texture_stream_crop(texture, &view, mipmap, lod_dither)) return 1;

retry_upload:
    slot = frame_texture_hash(texture, &view, lod_dither);
    for (probe = 0; probe < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++probe) {
        r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        if (entry->texture == texture && entry->source_x == view.source_x &&
            entry->source_y == view.source_y && entry->width == view.width &&
            entry->height == view.height &&
            entry->lod_dither == (uint8_t)lod_dither) {
            entry->last_request_frame = r_framecount;
            *mipmap = entry->mipmap;
            /* A repeat-sampler diagnostic may select a texture already in
             * the cache. Refresh its independent RGB565 reference before the
             * face-selection test reads the staged edge texels. */
            if (r_native_texture_oracle.value != 0.0f && !view.cropped &&
                    texture->name[0] != '{') {
                if (!frame_texture_shape(texture, &view, &storage_bytes,
                            &small_lod, &large_lod, &aspect, &format) ||
                        R_NativeTexturePrepare(texture, storage_bytes,
                            &r_native_frame_palette, &r_native_frame_texture_workspace,
                            r_native_frame_texture_pixels,
                            sizeof(r_native_frame_texture_pixels)) != NQ_TEX_OK)
                    return 0;
            }
            if (!lod_probe && r_native_frame_world_fullbright_p8 &&
                (entry->fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED ||
                 (entry->fullbright_state == R_NATIVE_FULLBRIGHT_READY &&
                 (r_native_frame_fullbright_p8_scratch_texture != texture ||
                 r_native_frame_fullbright_p8_scratch_source_x != view.source_x ||
                 r_native_frame_fullbright_p8_scratch_source_y != view.source_y ||
                 r_native_frame_fullbright_p8_scratch_width != view.width ||
                 r_native_frame_fullbright_p8_scratch_height != view.height ||
                 r_native_frame_fullbright_p8_scratch_generation !=
                    r_native_frame_arena_generation ||
                 r_native_frame_fullbright_p8_scratch_lod_dither !=
                    (lod_dither != 0))))) {
                GrLOD_t cached_small_lod, cached_large_lod;
                GrAspectRatio_t cached_aspect;
                GrTextureFormat_t cached_format;
                fullbright_side = frame_p8_fullbright_side_for_view(&view);
                if (!frame_p8_fullbright_size_blocked(fullbright_side)) {
                    if (frame_texture_shape(texture, &view, &storage_bytes,
                            &cached_small_lod, &cached_large_lod,
                            &cached_aspect, &cached_format)) {
                        entry->fullbright_state = frame_world_fullbright_p8_upload(
                                texture, storage_bytes, &view, fullbright_side,
                                lod_dither);
                        if (entry->fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED &&
                            !retried_fullbright)
                            goto retry_fullbright;
                    } else {
                        entry->fullbright_state = R_NATIVE_FULLBRIGHT_FALLBACK;
                    }
                    entry->fullbright_mipmap =
                        entry->fullbright_state == R_NATIVE_FULLBRIGHT_READY ?
                        r_native_frame_fullbright_p8_scratch_mipmap : GR_NULL_MIPMAP_HANDLE;
                }
            }
            if (fullbright_mipmap && entry->fullbright_state == R_NATIVE_FULLBRIGHT_READY)
                *fullbright_mipmap = entry->fullbright_mipmap;
            if (fullbright_fallback && (entry->fullbright_state == R_NATIVE_FULLBRIGHT_FALLBACK ||
                                        entry->fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED))
                *fullbright_fallback = 1;
            return 1;
        }
        if (!entry->texture) break;
        slot = (slot + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    }
    if (probe == R_NATIVE_TEXTURE_CACHE_ENTRIES ||
        r_native_frame_texture_count >= R_NATIVE_TEXTURE_CACHE_RESET_AT) {
        if (!frame_texture_cache_reset(1, "texture-entry-cap")) return 0;
    }

    if (!frame_texture_shape(texture, &view, &storage_bytes,
                &small_lod, &large_lod, &aspect, &format))
        return 0;

    indexed = format == GR_TEXFMT_RGB_565 &&
            r_native_frame_world_indexed_palette_last &&
            (lod_probe || view.cropped ||
             storage_bytes - (uint32_t)sizeof(*texture) <=
                sizeof(r_native_frame_overlay_pixels));
    mipmap_mode = small_lod == large_lod ? GR_MIPMAP_DISABLE :
            lod_dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST;
    failure_class = (uint32_t)indexed | (mipmap_mode == GR_MIPMAP_DISABLE ? 2U : 0U);
    if (r_native_frame_base_retry_failed &&
        (r_native_frame_base_failed_shapes[failure_class][large_lod - GR_LOD_256] &
            (1U << (aspect - GR_ASPECT_8x1))))
        return 0;

    if (frame_masked_ap88(texture)) format = GR_TEXFMT_AP_88;
    probe_fullbright = !lod_probe && !view.cropped &&
            format != GR_TEXFMT_AP_88 && r_fullbright.value != 0.0f &&
            !r_native_frame_fullbright_texture_probe_reported;
    if (view.cropped || format == GR_TEXFMT_AP_88) {
        if (indexed) format = GR_TEXFMT_P_8;
        if (!frame_texture_crop_prepare(texture, &view, format, NULL)) return 0;
    } else if (!indexed || probe_fullbright || r_native_frame_texture_oracle_selected ||
            r_native_texture_oracle.value != 0.0f) {
        prepared = R_NativeTexturePrepare(texture, storage_bytes,
                &r_native_frame_palette, &r_native_frame_texture_workspace,
                r_native_frame_texture_pixels,
                sizeof(r_native_frame_texture_pixels));
        if (prepared != NQ_TEX_OK) return 0;
    }
    /* A single non-invasive oracle distinguishes a bad CPU palette/packing
     * result from a later TMU upload or raster-state failure in fullbright. */
    if (probe_fullbright) {
        source_pixels = (const byte *)texture + sizeof(*texture);
        sample_offset = (texture->height / 2U) * texture->width +
                texture->width / 2U;
        source_index = source_pixels[sample_offset];
        mapped_index = r_native_frame_colormap_source ?
                r_native_frame_colormap_source[source_index] : source_index;
        red = r_native_frame_palette.rgb[source_index][0];
        green = r_native_frame_palette.rgb[source_index][1];
        blue = r_native_frame_palette.rgb[source_index][2];
        if (format == GR_TEXFMT_ARGB_1555) {
            expected_packed = source_index == 255U ? 0U :
                    (0x8000U | ((red >> 3) << 10) |
                     ((green >> 3) << 5) | (blue >> 3));
        } else {
            expected_packed = ((red >> 3) << 11) |
                    ((green >> 2) << 5) | (blue >> 3);
        }
        actual_packed = (uint32_t)r_native_frame_texture_pixels[
                sample_offset * 2U] |
                ((uint32_t)r_native_frame_texture_pixels[
                 sample_offset * 2U + 1U] << 8);
        Con_DPrintf("Glide: fullbright texture probe size=%ux%u format=%d index=%lu mapped=%lu rgb=%lu,%lu,%lu expected=%04lx actual=%04lx\n",
                (unsigned)texture->width, (unsigned)texture->height,
                (int)format, (unsigned long)source_index,
                (unsigned long)mapped_index, (unsigned long)red,
                (unsigned long)green, (unsigned long)blue,
                (unsigned long)expected_packed, (unsigned long)actual_packed);
        r_native_frame_fullbright_texture_probe_reported = 1;
    }
    base_upload_pixels = r_native_frame_texture_pixels;
    base_upload_capacity = sizeof(r_native_frame_texture_pixels);
    if (!view.cropped && indexed) {
        const byte *indices = (const byte *)texture + sizeof(*texture);
        uint32_t i, count = mipmap_mode == GR_MIPMAP_DISABLE
                ? view.width * view.height : storage_bytes - (uint32_t)sizeof(*texture);
        /* frame_texture_shape validated the packed source mip levels.
         * Leave any independent RGB565 reference intact for the oracle. */
        base_upload_pixels = (byte *)r_native_frame_overlay_pixels;
        base_upload_capacity = sizeof(r_native_frame_overlay_pixels);
        for (i = 0; i < count; ++i)
            base_upload_pixels[i] =
                    r_native_frame_world_indexed_slots.index[indices[i]];
        format = GR_TEXFMT_P_8;
    }
    if (lod_probe) {
        uint16_t labels[MIPLEVELS];
        int p8 = format == GR_TEXFMT_P_8;
        frame_texture_lod_probe_labels(p8, labels);
        if (!R_NativeTextureFillMipLabels(base_upload_pixels,
                    base_upload_capacity, view.width, view.height,
                    p8 ? 1U : 2U, labels))
            return 0;
        format = p8 ? GR_TEXFMT_P_8 : GR_TEXFMT_RGB_565;
    }
    handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
            GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
            (int)view.height, format,
            mipmap_mode, small_lod, large_lod, aspect,
            GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
            GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
            0.0f, FXFALSE);
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)
        handle = frame_world_tail_upload(small_lod, large_lod, aspect,
                format, base_upload_pixels, lod_dither);
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)
        handle = frame_world_texture_recycle(texture, &view, small_lod, large_lod,
                aspect, format, lod_dither);
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)
        handle = frame_world_tail_recycle(texture, small_lod, large_lod,
                aspect, format, base_upload_pixels, lod_dither);
#ifdef NQ_DOS_SST1
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed &&
            !(r_native_frame_test_failed_allocation_class == R_NATIVE_TEXTURE_CLASS_WORLD_BASE &&
              r_native_frame_test_failed_allocation_tmu == GR_TMU0 &&
              r_native_frame_test_failed_allocation_width == (int)view.width &&
              r_native_frame_test_failed_allocation_height == (int)view.height)) {
        GrTexInfo info = { small_lod, large_lod, aspect, format, NULL };
        handle = frame_world_texture_retry(texture, (int)view.width,
                (int)view.height, mipmap_mode, &info);
    }
    if (handle == GR_NULL_MIPMAP_HANDLE &&
            (r_native_frame_idle_failed || RNB_LastError())) {
        r_native_frame_idle_failed = 1;
        return 0;
    }
#endif
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed) {
        /* Local reuse failed. Drain queued work before resetting the arena
         * and trying this texture against the empty allocator. */
        if (developer.value != 0.0f) {
            GrTexInfo info = { small_lod, large_lod, aspect, format, NULL };
            frame_texture_pressure_report("world-base", texture->name,
                    grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info),
                    guTexMemQueryAvail(GR_TMU0));
        }
        if (!frame_texture_cache_reset(1, "texture-allocation-failed"))
            return 0;
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
                (int)view.height, format,
                mipmap_mode, small_lod, large_lod, aspect,
                GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
                0.0f, FXFALSE);
        /* Other views can still fit. Let them allocate without evicting
         * the arena again if this frame's empty-arena retry failed. */
        if (handle == GR_NULL_MIPMAP_HANDLE)
            r_native_frame_base_retry_failed = 1;
    }
    if (handle == GR_NULL_MIPMAP_HANDLE) {
        /* Glide's cursor and handle count only grow within a generation. */
        r_native_frame_base_failed_shapes[failure_class][large_lod - GR_LOD_256] |=
                1U << (aspect - GR_ASPECT_8x1);
        return 0;
    }
    if (handle < MAX_MIPMAPS_PER_SST)
        guTexDownloadMipMap(handle, base_upload_pixels, NULL);

    if (format == GR_TEXFMT_AP_88) {
        /* Texture alpha distinguishes cutout, diffuse and emissive texels. */
        fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    } else if (r_native_frame_texture_oracle_selected) {
        /* The pixel oracle reads this CPU staging buffer after the base
         * upload; it retires this temporary cache when it completes. */
        fullbright_state = R_NATIVE_FULLBRIGHT_UNCHECKED;
    } else if (lod_probe) {
        fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    } else {
        if (r_native_frame_world_fullbright_p8) {
            fullbright_side = frame_p8_fullbright_side_for_view(&view);
            fullbright_state = frame_world_fullbright_p8_upload(texture,
                    storage_bytes, &view, fullbright_side, lod_dither);
            if (fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED &&
                !retried_fullbright && !frame_p8_fullbright_size_blocked(fullbright_side))
                goto retry_fullbright;
            if (fullbright_state == R_NATIVE_FULLBRIGHT_READY)
                fullbright_handle = r_native_frame_fullbright_p8_scratch_mipmap;
        } else {
            prepared = R_NativeTexturePrepareFullbright(texture,
                    storage_bytes, &r_native_frame_palette, NULL,
                    NQ_TEX_ARGB1555,
                    format == GR_TEXFMT_ARGB_1555 ? 255 : -1,
                    view.source_x, view.source_y, view.width, view.height,
                    view.width, view.height,
                    &r_native_frame_texture_workspace,
                    r_native_frame_texture_pixels,
                    sizeof(r_native_frame_texture_pixels), &has_fullbright);
            if (prepared != NQ_TEX_OK) {
                fullbright_state = R_NATIVE_FULLBRIGHT_FALLBACK;
            } else if (has_fullbright) {
                fullbright_handle = frame_texture_allocate(
                        R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT, GR_TMU0,
                        GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
                        (int)view.height, GR_TEXFMT_ARGB_1555,
                        mipmap_mode, small_lod, large_lod, aspect,
                        GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                        GR_TEXTUREFILTER_POINT_SAMPLED,
                        GR_TEXTUREFILTER_POINT_SAMPLED, 0.0f,
                        FXFALSE);
                if (fullbright_handle == GR_NULL_MIPMAP_HANDLE) {
#ifdef NQ_DOS_SST1
                    if (r_native_frame_idle_failed || RNB_LastError()) {
                        r_native_frame_idle_failed = 1;
                        return 0;
                    }
#endif
                    if (!retried_fullbright)
                        goto retry_fullbright;
                    fullbright_state = R_NATIVE_FULLBRIGHT_FALLBACK;
                } else {
                    guTexDownloadMipMap(fullbright_handle,
                            r_native_frame_texture_pixels, NULL);
                    fullbright_state = R_NATIVE_FULLBRIGHT_READY;
                }
            }
        }
    }

    slot = frame_texture_hash(texture, &view, lod_dither);
    for (probe = 0; probe < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++probe) {
        r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        if (!entry->texture) {
            entry->texture = texture;
            entry->source_x = view.source_x;
            entry->source_y = view.source_y;
            entry->width = view.width;
            entry->height = view.height;
            entry->mipmap = handle;
            entry->fullbright_mipmap = fullbright_handle;
            entry->last_request_frame = r_framecount;
            entry->fullbright_state = fullbright_state;
            entry->lod_dither = (uint8_t)lod_dither;
            ++r_native_frame_texture_count;
            *mipmap = handle;
            if (fullbright_mipmap && fullbright_state == R_NATIVE_FULLBRIGHT_READY)
                *fullbright_mipmap = fullbright_handle;
            if (fullbright_fallback && (fullbright_state == R_NATIVE_FULLBRIGHT_FALLBACK ||
                                        fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED))
                *fullbright_fallback = 1;
            return 1;
        }
        slot = (slot + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    }
    return 0;

retry_fullbright:
    /* A reset invalidates the base texture too, so restart the whole upload.
     * Shared P8 masks reserve their scratch texture during recovery; the
     * ARGB1555 path only needs the same drained arena reset before retrying. */
    if (r_native_frame_world_fullbright_p8) {
        if (!frame_p8_fullbright_recover(fullbright_side, lod_dither)) return 0;
    } else if (!frame_texture_cache_reset(1,
                "world-fullbright-allocation-failed")) {
        return 0;
    }
    retried_fullbright = 1;
    goto retry_upload;
}

