/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned frontend overlay: glyph/picture/fade textures, tile clears,
 * and the public 2D draw entry points.
 * Moved verbatim from r_native_frame.c (NB-16 third seam); the shared
 * raster submit, UV-scale, texture-allocate and idle helpers remain
 * in the frame TU and are declared in the header.
 */
#include "quakedef.h"
#include "renderer/r_native_overlay.h"
#include "renderer/r_native_frame.h"
#include "renderer/r_native_fade_mask.h"
#include "renderer/r_native_fog.h"

GrMipMapId_t
    r_native_frame_overlay_scratch[R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
uint32_t
    r_native_frame_overlay_scratch_generation[R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
uint8_t
    r_native_frame_overlay_scratch_used[R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
const mspriteframe_t *
    r_native_frame_scratch_sprite[R_NATIVE_OVERLAY_SCRATCH_SLOTS];
uint16_t r_native_frame_overlay_pixels[R_NATIVE_OVERLAY_TEXTURE_PIXELS];
GrMipMapId_t r_native_frame_overlay_font = GR_NULL_MIPMAP_HANDLE;
int r_native_frame_overlay_font_used;
const byte *r_native_frame_overlay_font_source;
uint32_t r_native_frame_overlay_font_palette_hash;
uint32_t r_native_frame_overlay_font_generation;
int r_native_frame_overlay_font_rowbytes;
GrMipMapId_t r_native_frame_overlay_fade = GR_NULL_MIPMAP_HANDLE;
uint32_t r_native_frame_overlay_fade_generation;
const byte *r_native_frame_overlay_palette_source;
uint32_t r_native_frame_overlay_palette_hash;
int r_native_frame_overlay_palette_hash_valid;
uint32_t r_native_frame_overlay_scale_x_fixed;
uint32_t r_native_frame_overlay_scale_y_fixed;
int r_native_frame_overlay_phase;
int r_native_frame_overlay_life_open;
int r_native_frame_overlay_cache_reset_this_frame;
uint8_t r_native_frame_overlay_pipeline;
uint32_t r_native_frame_overlay_drop_glyphs;
uint32_t r_native_frame_overlay_drop_pictures;
uint32_t r_native_frame_overlay_drop_fades;
int r_native_frame_overlay_drop_reported;
r_native_pending_tileclear_t
    r_native_frame_pending_tileclears[R_NATIVE_PENDING_TILECLEAR_COUNT];
uint32_t r_native_frame_pending_tileclear_count;

enum {
    R_NATIVE_OVERLAY_DROP_GLYPH,
    R_NATIVE_OVERLAY_DROP_PICTURE,
    R_NATIVE_OVERLAY_DROP_FADE
};

int frame_overlay_draw_tile_clear(int x, int y, int width, int height,
        const uint8_t *pixels, int tile_width, int tile_height,
        int source_rowbytes, const uint8_t *palette_rgb);
int frame_overlay_flush_pending_tileclears(void);

void frame_overlay_note_drop(int kind)
{
    switch (kind) {
    case R_NATIVE_OVERLAY_DROP_GLYPH:
        ++r_native_frame_overlay_drop_glyphs;
        break;
    case R_NATIVE_OVERLAY_DROP_PICTURE:
        ++r_native_frame_overlay_drop_pictures;
        break;
    case R_NATIVE_OVERLAY_DROP_FADE:
        ++r_native_frame_overlay_drop_fades;
        break;
    }
}

void frame_overlay_report_drops(void)
{
    uint32_t glyphs = r_native_frame_overlay_drop_glyphs;
    uint32_t pictures = r_native_frame_overlay_drop_pictures;
    uint32_t fades = r_native_frame_overlay_drop_fades;
    r_native_frame_overlay_drop_glyphs = 0;
    r_native_frame_overlay_drop_pictures = 0;
    r_native_frame_overlay_drop_fades = 0;
    if (!glyphs && !pictures && !fades) {
        r_native_frame_overlay_drop_reported = 0;
        return;
    }
    if (r_native_frame_overlay_drop_reported) return;
    r_native_frame_overlay_drop_reported = 1;
    Con_Printf("Glide: overlay allocation failed; dropped glyph=%lu picture=%lu fade=%lu\n",
            (unsigned long)glyphs, (unsigned long)pictures,
            (unsigned long)fades);
}

void frame_overlay_cache_clear(void)
{
    uint32_t i;
    for (i = 0; i < R_NATIVE_OVERLAY_SCRATCH_ENTRIES; ++i) {
        r_native_frame_overlay_scratch[i] = GR_NULL_MIPMAP_HANDLE;
        r_native_frame_overlay_scratch_generation[i] = 0;
        r_native_frame_overlay_scratch_used[i] = 0;
    }
    memset(r_native_frame_scratch_sprite, 0, sizeof(r_native_frame_scratch_sprite));
    r_native_frame_overlay_font = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_overlay_font_used = 0;
    r_native_frame_overlay_font_source = NULL;
    r_native_frame_overlay_font_palette_hash = 0;
    r_native_frame_overlay_font_generation = 0;
    r_native_frame_overlay_font_rowbytes = 0;
    r_native_frame_overlay_fade = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_overlay_fade_generation = 0;
    r_native_frame_overlay_palette_source = NULL;
    r_native_frame_overlay_palette_hash = 0;
    r_native_frame_overlay_palette_hash_valid = 0;
}

int frame_overlay_lod(uint32_t size, GrLOD_t *lod)
{
    if (!lod) return 0;
    switch (size) {
    case 1U: *lod = GR_LOD_1; return 1;
    case 2U: *lod = GR_LOD_2; return 1;
    case 4U: *lod = GR_LOD_4; return 1;
    case 8U: *lod = GR_LOD_8; return 1;
    case 16U: *lod = GR_LOD_16; return 1;
    case 32U: *lod = GR_LOD_32; return 1;
    case 64U: *lod = GR_LOD_64; return 1;
    case 128U: *lod = GR_LOD_128; return 1;
    case 256U: *lod = GR_LOD_256; return 1;
    default: return 0;
    }
}

int frame_overlay_texture_plan(uint32_t width, uint32_t height,
        r_native_overlay_texture_plan_t *plan)
{
    uint32_t long_side = 1U, short_side, aspect = 1U, index = 0U, aspect_index = 0U;
    if (!plan || !width || !height ||
        width > R_NATIVE_OVERLAY_TEXTURE_SIDE ||
        height > R_NATIVE_OVERLAY_TEXTURE_SIDE)
        return 0;
    while (long_side < width || long_side < height)
        long_side <<= 1;
    short_side = long_side;
    if (width > height) {
        /* Short axis: smallest power of two covering the height. The aspect
         * must be an SST-1 legal 1, 2, 4 or 8; height < width guarantees it. */
        short_side = 1U;
        while (short_side < height) short_side <<= 1;
#ifdef NQ_DOS_SST1
        /* A thin strip only needs enough padding for the widest legal
         * aspect. The sampler still uses the same long-axis coordinate scale. */
        if (short_side < long_side / 8U)
            short_side = long_side / 8U;
#endif
        aspect = long_side / short_side;
        if (aspect != 1U && aspect != 2U && aspect != 4U && aspect != 8U) {
            short_side = long_side;
            aspect = 1U;
        }
    }
    while ((1U << index) < long_side) ++index;
    while ((1U << aspect_index) < aspect) ++aspect_index;
    if (index >= R_NATIVE_OVERLAY_SCRATCH_COUNT ||
        !frame_overlay_lod(long_side, &plan->lod))
        return 0;
    plan->long_side = long_side;
    plan->width = long_side;
    plan->height = short_side;
    plan->slot = index * R_NATIVE_OVERLAY_SCRATCH_ASPECTS + aspect_index;
    switch (aspect) {
    case 2U: plan->aspect = GR_ASPECT_2x1; break;
    case 4U: plan->aspect = GR_ASPECT_4x1; break;
    case 8U: plan->aspect = GR_ASPECT_8x1; break;
    default: plan->aspect = GR_ASPECT_1x1; break;
    }
    return 1;
}

static int frame_overlay_slot_plan(uint32_t slot,
        r_native_overlay_texture_plan_t *plan)
{
    uint32_t index = slot / R_NATIVE_OVERLAY_SCRATCH_ASPECTS;
    uint32_t aspect = 1U << (slot % R_NATIVE_OVERLAY_SCRATCH_ASPECTS);
    uint32_t long_side = 1U << index;
    if (slot >= R_NATIVE_OVERLAY_SCRATCH_SLOTS ||
        index >= R_NATIVE_OVERLAY_SCRATCH_COUNT ||
        !frame_overlay_lod(long_side, &plan->lod))
        return 0;
    plan->long_side = long_side;
    plan->width = long_side;
    plan->height = long_side / aspect;
    plan->slot = slot;
    switch (aspect) {
    case 2U: plan->aspect = GR_ASPECT_2x1; break;
    case 4U: plan->aspect = GR_ASPECT_4x1; break;
    case 8U: plan->aspect = GR_ASPECT_8x1; break;
    default: plan->aspect = GR_ASPECT_1x1; break;
    }
    return 1;
}

/* Glide's SST-1 texture coordinates span 0..256 across LOD0, regardless of
 * the allocated texture dimensions. */

int frame_overlay_scratch_texture(const r_native_overlay_texture_plan_t *plan,
        GrTextureFormat_t format, GrMipMapId_t *mipmap);

#ifdef NQ_DOS_SST1
static uint64_t frame_overlay_reserved_slots[2];

int frame_overlay_evict_scratch(int *drained)
{
    uint32_t slot, victim = R_NATIVE_OVERLAY_SCRATCH_ENTRIES, largest = 0;
    GrMipMapId_t handle;
    for (slot = 0; slot < R_NATIVE_OVERLAY_SCRATCH_ENTRIES; ++slot) {
        r_native_overlay_texture_plan_t plan;
        uint32_t format = slot / R_NATIVE_OVERLAY_SCRATCH_SLOTS;
        uint32_t shape = slot % R_NATIVE_OVERLAY_SCRATCH_SLOTS;
        uint32_t bytes;
        if (r_native_frame_overlay_scratch[slot] == GR_NULL_MIPMAP_HANDLE ||
                r_native_frame_overlay_scratch_generation[slot] !=
                    r_native_frame_arena_generation ||
                (frame_overlay_reserved_slots[format] & ((uint64_t)1 << shape)) ||
                !frame_overlay_slot_plan(shape, &plan))
            continue;
        bytes = plan.width * plan.height * 2U;
        if (bytes > largest) {
            largest = bytes;
            victim = slot;
        }
    }
    if (victim == R_NATIVE_OVERLAY_SCRATCH_ENTRIES) return 0;
    if (!*drained) {
        if (!frame_wait_idle("overlay-scratch-evict")) return 0;
        *drained = 1;
    }
    handle = r_native_frame_overlay_scratch[victim];
    if (!RNB_TextureFree(handle)) {
        r_native_frame_idle_failed = 1;
        return 0;
    }
    r_native_frame_overlay_scratch[victim] = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_overlay_scratch_generation[victim] = 0;
    r_native_frame_overlay_scratch_used[victim] = 0;
    if (victim < R_NATIVE_OVERLAY_SCRATCH_SLOTS)
        r_native_frame_scratch_sprite[victim] = NULL;
    if (r_native_frame_bound_texture == handle)
        r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return 1;
}
#endif

int frame_overlay_reserve_slots(uint64_t slots,
        GrTextureFormat_t format)
{
    int reserved = 0;
#ifdef NQ_DOS_SST1
    unsigned format_index = format == GR_TEXFMT_RGB_565;
    uint64_t previous_slots = frame_overlay_reserved_slots[format_index];
    frame_overlay_reserved_slots[format_index] |= slots;
#endif
    for (;;) {
        uint32_t generation = r_native_frame_arena_generation;
        uint32_t slot;
        for (slot = 0; slot < R_NATIVE_OVERLAY_SCRATCH_SLOTS; ++slot) {
            r_native_overlay_texture_plan_t plan;
            GrMipMapId_t mipmap;
            if (!(slots & ((uint64_t)1 << slot))) continue;
            if (!frame_overlay_slot_plan(slot, &plan) ||
                !frame_overlay_scratch_texture(&plan, format, &mipmap))
                goto done;
        }
        /* Allocation may reset the shared arena. Rebuild every needed slot
         * after that reset before allowing the first picture tile to draw. */
        if (generation == r_native_frame_arena_generation) {
            reserved = 1;
            break;
        }
    }
done:
#ifdef NQ_DOS_SST1
    frame_overlay_reserved_slots[format_index] = previous_slots;
#endif
    return reserved;
}

int frame_overlay_reset_arena(void)
{
    if (r_native_frame_overlay_cache_reset_this_frame) return 0;
    if (!frame_texture_cache_reset(1, "overlay-allocation-failed")) return 0;
    r_native_frame_overlay_cache_reset_this_frame = 1;
    return 1;
}

GrMipMapId_t frame_overlay_allocate_texture_format(uint32_t width,
        uint32_t height, GrAspectRatio_t aspect, GrLOD_t lod,
        GrTextureFormat_t format)
{
    GrMipMapId_t handle;
    handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_OVERLAY,
            GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)width, (int)height, format,
            GR_MIPMAP_DISABLE, lod, lod, aspect,
            GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP,
            GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED, 0.0f, FXFALSE);
    if (handle == GR_NULL_MIPMAP_HANDLE && frame_overlay_reset_arena())
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_OVERLAY,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)width, (int)height,
                format,
                GR_MIPMAP_DISABLE, lod, lod, aspect,
                GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP,
                GR_TEXTUREFILTER_POINT_SAMPLED,
                GR_TEXTUREFILTER_POINT_SAMPLED,
                0.0f, FXFALSE);
    return handle;
}

GrMipMapId_t frame_overlay_allocate_texture(uint32_t side, GrLOD_t lod)
{
    return frame_overlay_allocate_texture_format(side, side, GR_ASPECT_1x1,
            lod, GR_TEXFMT_ARGB_1555);
}

int frame_overlay_fade_texture(GrMipMapId_t *mipmap)
{
    GrMipMapId_t handle;
    if (!mipmap) return 0;
    if (r_native_frame_overlay_fade != GR_NULL_MIPMAP_HANDLE &&
        r_native_frame_overlay_fade_generation ==
                r_native_frame_arena_generation) {
        *mipmap = r_native_frame_overlay_fade;
        return 1;
    }
    handle = frame_overlay_allocate_texture(R_NATIVE_FADE_MASK_SIDE,
            GR_LOD_128);
    if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
    R_NativeFadeMaskBuild(r_native_frame_overlay_pixels);
    guTexDownloadMipMap(handle, r_native_frame_overlay_pixels, NULL);
    r_native_frame_overlay_fade = handle;
    r_native_frame_overlay_fade_generation = r_native_frame_arena_generation;
    *mipmap = handle;
    return 1;
}

int frame_overlay_scratch_texture(const r_native_overlay_texture_plan_t *plan,
        GrTextureFormat_t format, GrMipMapId_t *mipmap)
{
    uint32_t cache_slot;
    GrMipMapId_t handle;
    if (r_native_frame_idle_failed || !plan ||
        plan->slot >= R_NATIVE_OVERLAY_SCRATCH_SLOTS || !mipmap ||
        (format != GR_TEXFMT_ARGB_1555 && format != GR_TEXFMT_RGB_565))
        return 0;
    cache_slot = plan->slot + (format == GR_TEXFMT_RGB_565 ?
            R_NATIVE_OVERLAY_SCRATCH_SLOTS : 0U);
    if (r_native_frame_overlay_scratch[cache_slot] !=
                GR_NULL_MIPMAP_HANDLE &&
        r_native_frame_overlay_scratch_generation[cache_slot] ==
                r_native_frame_arena_generation) {
        *mipmap = r_native_frame_overlay_scratch[cache_slot];
        return 1;
    }
    handle = frame_overlay_allocate_texture_format(plan->width, plan->height,
            plan->aspect, plan->lod, format);
    if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
    r_native_frame_overlay_scratch[cache_slot] = handle;
    r_native_frame_overlay_scratch_generation[cache_slot] =
            r_native_frame_arena_generation;
    *mipmap = handle;
    return 1;
}

void frame_overlay_build_tile(const byte *pixels, int source_rowbytes,
        uint32_t source_x, uint32_t source_y, uint32_t width, uint32_t height,
        uint32_t storage_side, const byte *palette, int transparent_index,
        const byte *translation, GrTextureFormat_t format);
GrTextureFormat_t frame_overlay_picture_format(int transparent_index);

int frame_overlay_picture_texture(const byte *pixels,
        int source_rowbytes, uint32_t source_x, uint32_t source_y,
        uint32_t width, uint32_t height, const byte *palette,
        int transparent_index, const byte *translation,
        const mspriteframe_t *sprite, GrMipMapId_t *mipmap)
{
    r_native_overlay_texture_plan_t plan;
    GrTextureFormat_t format;
    uint32_t cache_slot;
    if (!frame_overlay_texture_plan(width, height, &plan))
        return 0;
    format = frame_overlay_picture_format(transparent_index);
    cache_slot = plan.slot + (format == GR_TEXFMT_RGB_565 ?
            R_NATIVE_OVERLAY_SCRATCH_SLOTS : 0U);
    if (!frame_overlay_scratch_texture(&plan, format, mipmap))
        return 0;
    /* Sprite frames are immutable until the map hunk is released. A keyed
     * picture can use the same physical slot, so tag every ARGB1555 write. */
    if (sprite && r_native_frame_scratch_sprite[plan.slot] == sprite)
        return 1;
    frame_overlay_build_tile(pixels, source_rowbytes, source_x, source_y,
            width, height, plan.width, palette, transparent_index, translation,
            format);
    /* Texture-memory downloads do not idle the rasterizer. A prior overlay
     * may still be sampling this shared scratch handle, so retire its draws
     * before replacing the contents. This is per image upload, never per
     * triangle; static world textures keep their separate resident handles. */
    if (r_native_frame_overlay_scratch_used[cache_slot]) {
        if (!frame_wait_idle("overlay-scratch-reuse")) return 0;
        r_native_frame_overlay_scratch_used[cache_slot] = 0;
    }
    guTexDownloadMipMap(*mipmap, r_native_frame_overlay_pixels, NULL);
    r_native_frame_overlay_scratch_used[cache_slot] = 1;
    if (format == GR_TEXFMT_ARGB_1555)
        r_native_frame_scratch_sprite[plan.slot] = sprite;
    if (sprite) {
        ++r_native_frame_sprite_uploads;
        ++r_native_frame_sprite_frame_uploads;
    }
    return 1;
}

uint16_t frame_overlay_palette_pixel(const byte *palette,
        unsigned index)
{
    return (uint16_t)(0x8000U |
            ((uint16_t)(palette[index * 3U] >> 3) << 10) |
            ((uint16_t)(palette[index * 3U + 1U] >> 3) << 5) |
            (uint16_t)(palette[index * 3U + 2U] >> 3));
}

uint16_t frame_overlay_palette_pixel_rgb565(const byte *palette,
        unsigned index)
{
    return (uint16_t)(((uint16_t)(palette[index * 3U] >> 3) << 11) |
            ((uint16_t)(palette[index * 3U + 1U] >> 2) << 5) |
            (uint16_t)(palette[index * 3U + 2U] >> 3));
}

GrTextureFormat_t frame_overlay_picture_format(int transparent_index)
{
    /* Opaque indexed UI keeps RGB565's sixth green bit. Keyed images need the
     * ARGB1555 alpha bit and retain Glide's one-bit transparency mask. */
    return transparent_index >= 0 ? GR_TEXFMT_ARGB_1555 : GR_TEXFMT_RGB_565;
}

/* Per-format 256-entry palette LUTs, rebuilt only when the palette content
 * changes. Indexed conversion is per pixel on every HUD upload, so paying the
 * 256-entry build once beats repeating the shifts and masks per texel. */
static uint16_t frame_overlay_lut[2][256];
static uint32_t frame_overlay_lut_hash[2];
static int frame_overlay_lut_valid[2];

static const uint16_t *frame_overlay_palette_lut(const byte *palette,
        GrTextureFormat_t format)
{
    int which = format == GR_TEXFMT_RGB_565 ? 1 : 0;
    uint32_t hash;
    unsigned i;
    if (!r_native_frame_overlay_palette_hash_valid ||
            r_native_frame_overlay_palette_source != palette) {
        r_native_frame_overlay_palette_source = palette;
        r_native_frame_overlay_palette_hash = frame_overlay_palette_hash(palette);
        r_native_frame_overlay_palette_hash_valid = 1;
    }
    hash = r_native_frame_overlay_palette_hash;
    if (!frame_overlay_lut_valid[which] || frame_overlay_lut_hash[which] != hash) {
        for (i = 0; i < 256U; ++i)
            frame_overlay_lut[which][i] = which ?
                    frame_overlay_palette_pixel_rgb565(palette, i) :
                    frame_overlay_palette_pixel(palette, i);
        frame_overlay_lut_hash[which] = hash;
        frame_overlay_lut_valid[which] = 1;
    }
    return frame_overlay_lut[which];
}

void frame_overlay_build_tile(const byte *pixels, int source_rowbytes,
        uint32_t source_x, uint32_t source_y, uint32_t width, uint32_t height,
        uint32_t storage_stride, const byte *palette, int transparent_index,
        const byte *translation, GrTextureFormat_t format)
{
    uint32_t x, y;
    const uint16_t *lut = frame_overlay_palette_lut(palette, format);
    /* Only the used rows are ever sampled (point sampling, t < height), so
     * clear those rows instead of the whole allocation. */
    memset(r_native_frame_overlay_pixels, 0,
            storage_stride * height * sizeof(uint16_t));
    for (y = 0; y < height; ++y) {
        const byte *source = pixels +
                (source_y + y) * (uint32_t)source_rowbytes + source_x;
        uint16_t *destination = r_native_frame_overlay_pixels +
                y * storage_stride;
        for (x = 0; x < width; ++x) {
            unsigned index = source[x];
            if (transparent_index >= 0 && index == (unsigned)transparent_index)
                continue;
            if (translation) index = translation[index];
            destination[x] = lut[index];
        }
    }
}

uint32_t frame_overlay_palette_hash(const byte *palette)
{
    uint32_t i, hash = 2166136261U;
    for (i = 0; i < 768U; ++i)
        hash = (hash ^ palette[i]) * 16777619U;
    return hash;
}

int frame_overlay_font_texture(const byte *font_atlas,
        int font_rowbytes, const byte *palette, GrMipMapId_t *mipmap)
{
    uint32_t x, y, palette_hash;
    GrMipMapId_t handle;
    int changed;
    if (r_native_frame_idle_failed || !font_atlas || font_rowbytes < (int)R_NATIVE_OVERLAY_FONT_SIDE ||
        !palette || !mipmap)
        return 0;
    if (!r_native_frame_overlay_palette_hash_valid ||
        r_native_frame_overlay_palette_source != palette) {
        r_native_frame_overlay_palette_source = palette;
        r_native_frame_overlay_palette_hash = frame_overlay_palette_hash(palette);
        r_native_frame_overlay_palette_hash_valid = 1;
    }
    palette_hash = r_native_frame_overlay_palette_hash;
    changed = r_native_frame_overlay_font == GR_NULL_MIPMAP_HANDLE ||
        r_native_frame_overlay_font_generation != r_native_frame_arena_generation ||
        r_native_frame_overlay_font_source != font_atlas ||
        r_native_frame_overlay_font_rowbytes != font_rowbytes ||
        r_native_frame_overlay_font_palette_hash != palette_hash;
    if (!changed) {
        *mipmap = r_native_frame_overlay_font;
        return 1;
    }
    if (r_native_frame_overlay_font == GR_NULL_MIPMAP_HANDLE ||
        r_native_frame_overlay_font_generation != r_native_frame_arena_generation) {
        handle = frame_overlay_allocate_texture(R_NATIVE_OVERLAY_FONT_SIDE,
                GR_LOD_128);
        if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
    } else {
        handle = r_native_frame_overlay_font;
        if (r_native_frame_overlay_font_used) {
            if (!frame_wait_idle("overlay-font-reuse")) return 0;
            r_native_frame_overlay_font_used = 0;
        }
    }
    memset(r_native_frame_overlay_pixels, 0, R_NATIVE_OVERLAY_FONT_BYTES);
    {
        const uint16_t *lut = frame_overlay_palette_lut(palette,
                GR_TEXFMT_ARGB_1555);
        for (y = 0; y < R_NATIVE_OVERLAY_FONT_SIDE; ++y) {
            const byte *source = font_atlas + y * (uint32_t)font_rowbytes;
            uint16_t *destination = r_native_frame_overlay_pixels +
                    y * R_NATIVE_OVERLAY_FONT_SIDE;
            for (x = 0; x < R_NATIVE_OVERLAY_FONT_SIDE; ++x) {
                unsigned index = source[x];
                if (index)
                    destination[x] = lut[index];
            }
        }
    }
    guTexDownloadMipMap(handle, r_native_frame_overlay_pixels, NULL);
    r_native_frame_overlay_font = handle;
    r_native_frame_overlay_font_source = font_atlas;
    r_native_frame_overlay_font_rowbytes = font_rowbytes;
    r_native_frame_overlay_font_palette_hash = palette_hash;
    r_native_frame_overlay_font_generation = r_native_frame_arena_generation;
    *mipmap = handle;
    return 1;
}

void frame_overlay_use_texture(void)
{
    if (r_native_frame_overlay_pipeline == 1U) return;
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaTestReferenceValue(0);
    grAlphaTestFunction(GR_CMP_GREATER);
    guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    if (r_native_frame_tmu_count >= 2U)
        grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
            GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    r_native_frame_texture_pipeline = 4U;
    r_native_frame_overlay_pipeline = 1U;
}

void frame_overlay_use_tiled_texture(void)
{
    if (r_native_frame_overlay_pipeline == 3U) return;
    frame_overlay_use_texture();
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_WRAP,
            GR_TEXTURECLAMP_WRAP);
    r_native_frame_overlay_pipeline = 3U;
}

void frame_overlay_use_solid(int blend)
{
    uint8_t pipeline = blend ? 2U : 0U;
    if (r_native_frame_overlay_pipeline == pipeline) return;
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(blend ? GR_BLEND_SRC_ALPHA : GR_BLEND_ONE,
            blend ? GR_BLEND_ONE_MINUS_SRC_ALPHA : GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    r_native_frame_texture_pipeline = 4U;
    r_native_frame_overlay_pipeline = pipeline;
}

void frame_overlay_vertex(GrVertex *vertex, float x, float y,
        float r, float g, float b, float a, float s, float t)
{
    memset(vertex, 0, sizeof(*vertex));
    vertex->x = x;
    vertex->y = y;
    vertex->r = r;
    vertex->g = g;
    vertex->b = b;
    vertex->a = a;
    vertex->oow = 1.0f;
    vertex->ooz = 0.0f;
    vertex->tmuvtx[0].sow = s;
    vertex->tmuvtx[0].tow = t;
    vertex->tmuvtx[0].oow = 1.0f;
}


void frame_overlay_quad(float x0, float y0, float x1, float y1,
        float r, float g, float b, float a,
        float s0, float t0, float s1, float t1)
{
    GrVertex vertices[4];
    frame_overlay_vertex(&vertices[0], x0, y0, r, g, b, a, s0, t0);
    frame_overlay_vertex(&vertices[1], x1, y0, r, g, b, a, s1, t0);
    frame_overlay_vertex(&vertices[2], x1, y1, r, g, b, a, s1, t1);
    frame_overlay_vertex(&vertices[3], x0, y1, r, g, b, a, s0, t1);
    frame_submit_triangle(&vertices[0], &vertices[1], &vertices[2]);
    frame_submit_triangle(&vertices[0], &vertices[2], &vertices[3]);
}

int frame_overlay_clip_rect(int x, int y, int width, int height,
        int *left, int *top, int *right, int *bottom)
{
    int64_t x1, y1;
    if (width <= 0 || height <= 0 || vid.width <= 0 || vid.height <= 0 ||
        !left || !top || !right || !bottom)
        return 0;
    x1 = (int64_t)x + (int64_t)width;
    y1 = (int64_t)y + (int64_t)height;
    if (x1 <= 0 || y1 <= 0 || x >= vid.width || y >= vid.height) return 1;
    *left = x < 0 ? 0 : x;
    *top = y < 0 ? 0 : y;
    *right = x1 > vid.width ? vid.width : (int)x1;
    *bottom = y1 > vid.height ? vid.height : (int)y1;
    return *right > *left && *bottom > *top ? 2 : 1;
}

int frame_overlay_scale_x(int x)
{
    if (x >= vid.width) return 640;
    return (int)(((uint32_t)x * r_native_frame_overlay_scale_x_fixed) >> 16);
}

int frame_overlay_scale_y(int y)
{
    if (y >= vid.height) return 480;
    return (int)(((uint32_t)y * r_native_frame_overlay_scale_y_fixed) >> 16);
}

int R_NativeFrameOverlayReady(void)
{
    r_native_life_result_t result;
    int console_only;
    if (!R_NativeFrameIsActive()) return 0;
    /* The 3D scene, warp and contents tint are complete; 2D drawing starts
     * here and must not inherit table fog. The debug calibration triangle is
     * drawn first, while fog is still meaningful. */
    R_NativeFogCalibrationDraw();
    R_NativeFogEnd();
    if (r_native_frame_overlay_phase && r_native_frame_overlay_life_open)
        return 1;
    if (r_native_frame_overlay_phase || r_native_frame_overlay_life_open)
        return 0;

    /* Map/shutdown cleanup can synchronously request a screen update after it
     * has closed the current frame but before the lifecycle owner is released.
     * Treat that update as a temporary software-overlay pass; opening a Glide
     * frame here would re-enter the owner while its cleanup callbacks run. */
    if (R_NativeEngineCleanupInProgress()) return 1;

    /* V_RenderView intentionally skips the 3D view while the forced console
     * covers the screen. Still open a Glide frame so the console and menus can
     * be drawn directly into the hardware backbuffer and presented normally. */
    console_only = !r_native_frame_world_pending_present;
    result = R_NativeEngineBeginFrame();
    if (result != R_NATIVE_LIFE_OK) {
        Con_Printf("Glide: overlay frame begin failed (%d) console_only=%d\n",
                (int)result, console_only);
        return 0;
    }
    result = R_NativeEngineMarkGpuWork();
    if (result != R_NATIVE_LIFE_OK) {
        (void)R_NativeEngineAbortFrame();
        return 0;
    }
    if (r_native_frame_alias_failure_pending) {
        result = R_NativeEngineFailFrame(R_NATIVE_LIFE_BACKEND);
        if (result != R_NATIVE_LIFE_QUARANTINED) {
            Con_Printf("Glide: alias submission failure quarantine failed (%d)\n",
                    (int)result);
        } else {
            Con_Printf("NQTEST_ALIAS_QUARANTINE result=PASS\n");
        }
        return 0;
    }
    /* Scene/warp borrows have ended. Start the UI phase with a fresh mix even
     * when the last intermediate service was less than one interval ago. */
    S_ExtraUpdateAtRenderBoundary();
    if (console_only) grBufferClear(0x00101018U, 255, 0U);
    r_native_frame_overlay_life_open = 1;
    r_native_frame_overlay_phase = 1;
    r_native_frame_world_pending_present = 1;
    r_native_frame_overlay_pipeline = 255U;
    r_native_frame_overlay_cache_reset_this_frame = 0;
    r_native_frame_overlay_palette_hash_valid = 0;
    r_native_frame_overlay_scale_x_fixed = vid.width > 0 ?
            (640U * 65536U) / (uint32_t)vid.width : 0U;
    r_native_frame_overlay_scale_y_fixed = vid.height > 0 ?
            (480U * 65536U) / (uint32_t)vid.height : 0U;
    if (r_native_frame_pending_tileclear_count &&
        !frame_overlay_flush_pending_tileclears())
        Con_Printf("Glide: deferred console background could not be drawn\n");
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    return 1;
}

int R_NativeFrameDrawGlyph(int x, int y, int glyph,
        const uint8_t *font_atlas, int font_rowbytes,
        const uint8_t *palette_rgb)
{
    GrMipMapId_t mipmap;
    int clipped_left, clipped_top, clipped_right, clipped_bottom;
    int clip, source_x, source_y, width, height;
    float uv_scale;
    if (!r_native_frame_overlay_phase || !r_native_frame_overlay_life_open ||
        !R_NativeFrameIsActive())
        return 0;
    glyph &= 255;
    clip = frame_overlay_clip_rect(x, y, 8, 8, &clipped_left, &clipped_top,
            &clipped_right, &clipped_bottom);
    if (clip != 2) return 1;
    source_x = (glyph & 15) * 8 + clipped_left - x;
    source_y = (glyph >> 4) * 8 + clipped_top - y;
    width = clipped_right - clipped_left;
    height = clipped_bottom - clipped_top;
    if (!frame_overlay_font_texture(font_atlas, font_rowbytes,
                palette_rgb, &mipmap)) {
        frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_GLYPH);
        return 1;
    }
    frame_overlay_use_texture();
    if (r_native_frame_bound_texture != mipmap) {
        frame_gu_texture_source(mipmap);
        r_native_frame_bound_texture = mipmap;
    }
    uv_scale = frame_glide_uv_scale(R_NATIVE_OVERLAY_FONT_SIDE);
    frame_overlay_quad((float)frame_overlay_scale_x(clipped_left),
            (float)frame_overlay_scale_y(clipped_top),
            (float)frame_overlay_scale_x(clipped_right),
            (float)frame_overlay_scale_y(clipped_bottom),
            255.0f, 255.0f, 255.0f, 255.0f,
            (float)source_x * uv_scale, (float)source_y * uv_scale,
            (float)(source_x + width) * uv_scale,
            (float)(source_y + height) * uv_scale);
    r_native_frame_overlay_font_used = 1;
    return 1;
}

int R_NativeFrameDrawIndexed(int x, int y, int width, int height,
        const uint8_t *pixels, int source_rowbytes,
        const uint8_t *palette_rgb, int transparent_index,
        const uint8_t *translation)
{
    int clipped_left, clipped_top, clipped_right, clipped_bottom;
    int clip;
    uint32_t image_x, image_y, visible_width, visible_height;
    uint32_t tile_y;
    uint64_t required_slots = 0;
    if (!r_native_frame_overlay_phase || !r_native_frame_overlay_life_open ||
        !R_NativeFrameIsActive())
        return 0;
    if (!pixels || !palette_rgb || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || source_rowbytes < width ||
        source_rowbytes > 4096 || transparent_index < -1 ||
        transparent_index > 255)
        return 1;
    clip = frame_overlay_clip_rect(x, y, width, height, &clipped_left,
            &clipped_top, &clipped_right, &clipped_bottom);
    if (clip != 2) return 1;
    image_x = (uint32_t)(clipped_left - x);
    image_y = (uint32_t)(clipped_top - y);
    visible_width = (uint32_t)(clipped_right - clipped_left);
    visible_height = (uint32_t)(clipped_bottom - clipped_top);

    /* Reserve every scratch texture size before submitting the first tile.
     * A texture-arena reset can invalidate prior handles, so the reservation
     * helper repeats after any reset and fails before this image is drawn. */
    for (tile_y = 0; tile_y < visible_height;
            tile_y += R_NATIVE_OVERLAY_TILE_HEIGHT) {
        uint32_t tile_height = visible_height - tile_y;
        uint32_t tile_x;
        if (tile_height > R_NATIVE_OVERLAY_TILE_HEIGHT)
            tile_height = R_NATIVE_OVERLAY_TILE_HEIGHT;
        for (tile_x = 0; tile_x < visible_width;
                tile_x += R_NATIVE_OVERLAY_TILE_WIDTH) {
            uint32_t tile_width = visible_width - tile_x;
            r_native_overlay_texture_plan_t plan;
            if (tile_width > R_NATIVE_OVERLAY_TILE_WIDTH)
                tile_width = R_NATIVE_OVERLAY_TILE_WIDTH;
            if (!frame_overlay_texture_plan(tile_width, tile_height, &plan))
                return 1;
            required_slots |= (uint64_t)1 << plan.slot;
        }
    }
    if (!frame_overlay_reserve_slots(required_slots,
                frame_overlay_picture_format(transparent_index))) {
        frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_PICTURE);
        return 1;
    }

    for (tile_y = 0; tile_y < visible_height;
            tile_y += R_NATIVE_OVERLAY_TILE_HEIGHT) {
        uint32_t tile_height = visible_height - tile_y;
        uint32_t tile_x;
        if (tile_height > R_NATIVE_OVERLAY_TILE_HEIGHT)
            tile_height = R_NATIVE_OVERLAY_TILE_HEIGHT;
        for (tile_x = 0; tile_x < visible_width;
                tile_x += R_NATIVE_OVERLAY_TILE_WIDTH) {
            uint32_t tile_width = visible_width - tile_x;
            r_native_overlay_texture_plan_t plan;
            GrMipMapId_t mipmap;
            int dest_x, dest_y, screen_x, screen_y;
            int screen_right, screen_bottom;
            float uv_scale;
            if (tile_width > R_NATIVE_OVERLAY_TILE_WIDTH)
                tile_width = R_NATIVE_OVERLAY_TILE_WIDTH;
            if (!frame_overlay_texture_plan(tile_width, tile_height, &plan))
                return 1;
            if (!frame_overlay_picture_texture(pixels, source_rowbytes,
                    image_x + tile_x, image_y + tile_y,
                    tile_width, tile_height, palette_rgb,
                    transparent_index, translation, NULL, &mipmap)) {
                frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_PICTURE);
                return 1;
            }
            frame_overlay_use_texture();
            if (r_native_frame_bound_texture != mipmap) {
                frame_gu_texture_source(mipmap);
                r_native_frame_bound_texture = mipmap;
            }
            dest_x = clipped_left + (int)tile_x;
            dest_y = clipped_top + (int)tile_y;
            screen_x = frame_overlay_scale_x(dest_x);
            screen_y = frame_overlay_scale_y(dest_y);
            screen_right = frame_overlay_scale_x(dest_x + (int)tile_width);
            screen_bottom = frame_overlay_scale_y(dest_y + (int)tile_height);
            uv_scale = frame_glide_uv_scale(plan.long_side);
            frame_overlay_quad((float)screen_x, (float)screen_y,
                    (float)screen_right, (float)screen_bottom,
                    255.0f, 255.0f, 255.0f, 255.0f,
                    0.0f, 0.0f, (float)tile_width * uv_scale,
                    (float)tile_height * uv_scale);
        }
    }
    return 1;
}

int frame_overlay_draw_tile_clear(int x, int y, int width, int height,
        const uint8_t *pixels, int tile_width, int tile_height,
        int source_rowbytes, const uint8_t *palette_rgb)
{
    GrMipMapId_t mipmap;
    int clipped_left, clipped_top, clipped_right, clipped_bottom;
    int clip, source_x, source_y, visible_width, visible_height;
    float uv_scale;
    if (!R_NativeFrameIsActive()) return 0;
    if (!pixels || !palette_rgb || width <= 0 || height <= 0 ||
        width > 4096 || height > 4096 || tile_width != 64 ||
        tile_height != 64 || source_rowbytes < tile_width ||
        source_rowbytes > 4096)
        return 1;
    clip = frame_overlay_clip_rect(x, y, width, height, &clipped_left,
            &clipped_top, &clipped_right, &clipped_bottom);
    if (clip != 2) return 1;
    if (!frame_overlay_picture_texture(pixels, source_rowbytes, 0U, 0U,
                64U, 64U, palette_rgb, -1, NULL, NULL, &mipmap)) {
        frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_PICTURE);
        return 1;
    }
    if (r_native_frame_bound_texture != mipmap) {
        frame_gu_texture_source(mipmap);
        r_native_frame_bound_texture = mipmap;
    }
    /* Bind first: grTexSource applies the allocation's stored CLAMP mode, so
     * the tiled overlay's WRAP mode must be selected afterward. */
    frame_overlay_use_tiled_texture();

    /* Keep Quake's 64x64 logical texture period as the 320x200 view scales
     * onto the 640x480 Glide surface. Normalize negative coordinates because
     * C remainder preserves the sign of its dividend. */
    source_x = (int)(((int64_t)x % 64 + 64) % 64) +
            clipped_left - x;
    source_y = (int)(((int64_t)y % 64 + 64) % 64) +
            clipped_top - y;
    visible_width = clipped_right - clipped_left;
    visible_height = clipped_bottom - clipped_top;
    uv_scale = frame_glide_uv_scale(64U);
    frame_overlay_quad((float)frame_overlay_scale_x(clipped_left),
            (float)frame_overlay_scale_y(clipped_top),
            (float)frame_overlay_scale_x(clipped_right),
            (float)frame_overlay_scale_y(clipped_bottom),
            255.0f, 255.0f, 255.0f, 255.0f,
            (float)source_x * uv_scale, (float)source_y * uv_scale,
            (float)(source_x + visible_width) * uv_scale,
            (float)(source_y + visible_height) * uv_scale);
    return 1;
}

int frame_overlay_flush_pending_tileclears(void)
{
    uint32_t i, count = r_native_frame_pending_tileclear_count;
    int result = 1;
    r_native_frame_pending_tileclear_count = 0;
    for (i = 0; i < count; ++i) {
        const r_native_pending_tileclear_t *pending =
                &r_native_frame_pending_tileclears[i];
        if (!frame_overlay_draw_tile_clear(pending->x, pending->y,
                pending->width, pending->height, pending->pixels,
                pending->tile_width, pending->tile_height,
                pending->source_rowbytes, pending->palette_rgb))
            result = 0;
    }
    return result;
}

int R_NativeFrameTileClear(int x, int y, int width, int height,
        const uint8_t *pixels, int tile_width, int tile_height,
        int source_rowbytes, const uint8_t *palette_rgb)
{
    if (!R_NativeFrameIsActive()) return 0;
    if (!r_native_frame_overlay_phase || !r_native_frame_overlay_life_open) {
        r_native_pending_tileclear_t *pending;
        if (!pixels || !palette_rgb || width <= 0 || height <= 0 ||
            width > 4096 || height > 4096 || tile_width != 64 ||
            tile_height != 64 || source_rowbytes < tile_width ||
            source_rowbytes > 4096)
            return 1;
        if (r_native_frame_pending_tileclear_count >=
                R_NATIVE_PENDING_TILECLEAR_COUNT) {
            Con_Printf("Glide: too many deferred tiled backgrounds this frame\n");
            return 1;
        }
        pending = &r_native_frame_pending_tileclears[
                r_native_frame_pending_tileclear_count++];
        pending->x = x;
        pending->y = y;
        pending->width = width;
        pending->height = height;
        pending->pixels = pixels;
        pending->tile_width = tile_width;
        pending->tile_height = tile_height;
        pending->source_rowbytes = source_rowbytes;
        pending->palette_rgb = palette_rgb;
        return 1;
    }
    return frame_overlay_draw_tile_clear(x, y, width, height, pixels,
            tile_width, tile_height, source_rowbytes, palette_rgb);
}

int R_NativeFrameFill(int x, int y, int width, int height,
        const uint8_t *palette_rgb, int color_index)
{
    int left, top, right, bottom, clip;
    int screen_left, screen_top, screen_right, screen_bottom;
    const byte *palette = palette_rgb;
    if (!r_native_frame_overlay_phase || !r_native_frame_overlay_life_open ||
        !R_NativeFrameIsActive())
        return 0;
    if (!palette || color_index < 0 || color_index > 255) return 1;
    clip = frame_overlay_clip_rect(x, y, width, height, &left, &top,
            &right, &bottom);
    if (clip != 2) return 1;
    frame_overlay_use_solid(0);
    screen_left = frame_overlay_scale_x(left);
    screen_top = frame_overlay_scale_y(top);
    screen_right = frame_overlay_scale_x(right);
    screen_bottom = frame_overlay_scale_y(bottom);
    frame_overlay_quad((float)screen_left, (float)screen_top,
            (float)screen_right, (float)screen_bottom,
            (float)palette[color_index * 3],
            (float)palette[color_index * 3 + 1],
            (float)palette[color_index * 3 + 2], 255.0f,
            0.0f, 0.0f, 0.0f, 0.0f);
    return 1;
}

int R_NativeFrameDarkFade(uint8_t alpha)
{
    GrMipMapId_t mipmap;
    float uv_scale;
    if (!r_native_frame_overlay_phase || !r_native_frame_overlay_life_open ||
        !R_NativeFrameIsActive())
        return 0;
    if (!alpha) return 1;
    /* Draw_FadeScreen passes 192, but its visual contract is the indexed
     * three-of-four mask, not uniform alpha blending. Track Quake's logical
     * raster dimensions through the fixed 640x480 Glide fullscreen quad. */
    if (!frame_overlay_fade_texture(&mipmap)) {
        frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_FADE);
        /* Keep Draw_FadeScreen from writing the fade into the unrelated VESA
         * framebuffer after the native Glide frame has already begun. */
        return 1;
    }
    if (r_native_frame_bound_texture != mipmap) {
        frame_gu_texture_source(mipmap);
        r_native_frame_bound_texture = mipmap;
    }
    /* grTexSource restores the allocation's CLAMP mode; apply WRAP after it
     * so the 4x2 stipple repeats across the full logical framebuffer. */
    frame_overlay_use_tiled_texture();
    uv_scale = frame_glide_uv_scale(R_NATIVE_FADE_MASK_SIDE);
    frame_overlay_quad(0.0f, 0.0f, 640.0f, 480.0f,
            255.0f, 255.0f, 255.0f, 255.0f,
            0.0f, 0.0f,
            (float)vid.width * uv_scale, (float)vid.height * uv_scale);
    return 1;
}
