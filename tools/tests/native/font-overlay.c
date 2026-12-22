/* Host fixture for the exact font-overlay helpers extracted from
 * src/renderer/r_native_frame.c by test-native-font-overlay.py.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char byte;
typedef unsigned int GrMipMapId_t;
typedef int GrLOD_t;
typedef int GrTextureFormat_t;
typedef struct { int index; } mspriteframe_t;

#define R_NATIVE_OVERLAY_FONT_SIDE 128U
#define R_NATIVE_OVERLAY_FONT_BYTES \
    (R_NATIVE_OVERLAY_FONT_SIDE * R_NATIVE_OVERLAY_FONT_SIDE * sizeof(uint16_t))
#define R_NATIVE_OVERLAY_TEXTURE_SIDE 256U
#define R_NATIVE_OVERLAY_TILE_WIDTH 256U
#define R_NATIVE_OVERLAY_TILE_HEIGHT 32U
#define R_NATIVE_OVERLAY_SCRATCH_COUNT 9U
#define R_NATIVE_OVERLAY_SCRATCH_ASPECTS 4U
#define R_NATIVE_OVERLAY_SCRATCH_SLOTS \
    (R_NATIVE_OVERLAY_SCRATCH_COUNT * R_NATIVE_OVERLAY_SCRATCH_ASPECTS)
#define R_NATIVE_OVERLAY_SCRATCH_FORMAT_COUNT 2U
#define R_NATIVE_OVERLAY_SCRATCH_ENTRIES \
    (R_NATIVE_OVERLAY_SCRATCH_SLOTS * R_NATIVE_OVERLAY_SCRATCH_FORMAT_COUNT)
#define R_NATIVE_FADE_MASK_SIDE 128U
#define R_NATIVE_OVERLAY_DROP_GLYPH 0
#define R_NATIVE_OVERLAY_DROP_PICTURE 1
#define R_NATIVE_OVERLAY_DROP_FADE 2
#define R_NATIVE_TEXTURE_CLASS_OVERLAY 4
#define GR_NULL_MIPMAP_HANDLE 0U
#define GR_TMU0 1
#define GR_MIPMAPLEVELMASK_BOTH 2
#define GR_TEXFMT_ARGB_1555 3
#define GR_TEXFMT_RGB_565 4
#define GR_MIPMAP_DISABLE 5
#define GR_LOD_1 6
#define GR_LOD_2 12
#define GR_LOD_4 13
#define GR_LOD_8 14
#define GR_LOD_16 15
#define GR_LOD_32 16
#define GR_LOD_128 7
#define GR_LOD_64 11
#define GR_LOD_256 17
#define GR_ASPECT_1x1 8
#define GR_ASPECT_2x1 9
#define GR_ASPECT_4x1 10
#define GR_ASPECT_8x1 11
#define GR_TEXTURECLAMP_CLAMP 9
#define GR_TEXTUREFILTER_POINT_SAMPLED 10
#define FXFALSE 0

typedef struct {
    float sow, tow, oow;
} GrTmuvtx;

typedef struct {
    float x, y, r, g, b, a, oow, ooz;
    GrTmuvtx tmuvtx[2];
} GrVertex;

typedef int GrAspectRatio_t;

typedef struct {
    uint32_t long_side;
    uint32_t width, height;
    uint32_t slot;
    GrLOD_t lod;
    GrAspectRatio_t aspect;
} r_native_overlay_texture_plan_t;

static struct {
    int width, height;
} vid;

static uint16_t r_native_frame_overlay_pixels[
    R_NATIVE_OVERLAY_TEXTURE_SIDE * R_NATIVE_OVERLAY_TEXTURE_SIDE];
static GrMipMapId_t r_native_frame_overlay_scratch[
    R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
static uint32_t r_native_frame_overlay_scratch_generation[
    R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
static uint8_t r_native_frame_overlay_scratch_used[
    R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
static const mspriteframe_t *r_native_frame_scratch_sprite[
    R_NATIVE_OVERLAY_SCRATCH_SLOTS];
static uint32_t r_native_frame_sprite_uploads;
static GrMipMapId_t r_native_frame_overlay_font = GR_NULL_MIPMAP_HANDLE;
static int r_native_frame_overlay_font_used;
static const byte *r_native_frame_overlay_font_source;
static uint32_t r_native_frame_overlay_font_palette_hash;
static uint32_t r_native_frame_overlay_font_generation;
static int r_native_frame_overlay_font_rowbytes;
static GrMipMapId_t r_native_frame_overlay_fade = GR_NULL_MIPMAP_HANDLE;
static uint32_t r_native_frame_overlay_fade_generation;
static uint32_t r_native_frame_arena_generation;
static const byte *r_native_frame_overlay_palette_source;
static uint32_t r_native_frame_overlay_palette_hash;
static int r_native_frame_overlay_palette_hash_valid;
static uint16_t frame_overlay_lut[2][256];
static uint32_t frame_overlay_lut_hash[2];
static int frame_overlay_lut_valid[2];
static uint32_t r_native_frame_overlay_scale_x_fixed;
static uint32_t r_native_frame_overlay_scale_y_fixed;
static GrMipMapId_t r_native_frame_bound_texture;
static int r_native_frame_tmu0_lod_bias_known;
static int r_native_frame_overlay_phase;
static int r_native_frame_overlay_life_open;
static uint32_t r_native_frame_overlay_drop_glyphs;
static uint32_t r_native_frame_overlay_drop_pictures;
static uint32_t r_native_frame_overlay_drop_fades;
static int r_native_frame_overlay_drop_reported;
static int triangles_drawn;
static int r_native_frame_idle_failed;
static uint32_t r_native_frame_sprite_frame_uploads;
static unsigned diagnostic_prints;
static char diagnostic_message[256];

static unsigned checks;
static unsigned allocations;
static unsigned downloads;
static unsigned idles;
static unsigned texture_binds;
static unsigned arena_reset_attempts;
static uint64_t frame_overlay_reserved_slots[2];
static unsigned pressure_reclaims;
static int reclaim_on_failure;
static int reject_texture_free;
static GrMipMapId_t last_freed;
static int frame_overlay_evict_scratch(int *drained);
static int RNB_TextureFree(GrMipMapId_t handle)
{
    if (reject_texture_free) return 0;
    last_freed = handle;
    ++pressure_reclaims;
    return 1;
}

static GrMipMapId_t next_handle = 40U;
static int last_allocation_tmu;
static int last_allocation_lod_mask;
static int last_allocation_width;
static int last_allocation_height;
static int last_allocation_format;
static int last_allocation_mipmap_mode;
static GrLOD_t last_allocation_large_lod;
static GrLOD_t last_allocation_small_lod;
static int last_allocation_aspect;
static int last_allocation_clamp_s;
static int last_allocation_clamp_t;
static int last_allocation_min_filter;
static int last_allocation_mag_filter;
static float last_allocation_lod_bias;
static int last_allocation_even_odd;
static int fail_next_allocation;
static uint16_t downloaded[128U * 128U];
static GrVertex captured_triangles[2][3];

static GrMipMapId_t guTexAllocateMemory(int tmu, int lod_mask, int width,
        int height, int format, int mipmap_mode, GrLOD_t large_lod,
        GrLOD_t small_lod, int aspect, int clamp_s, int clamp_t,
        int min_filter, int mag_filter, float lod_bias, int even_odd)
{
    ++allocations;
    last_allocation_tmu = tmu;
    last_allocation_lod_mask = lod_mask;
    last_allocation_width = width;
    last_allocation_height = height;
    last_allocation_format = format;
    last_allocation_mipmap_mode = mipmap_mode;
    last_allocation_large_lod = large_lod;
    last_allocation_small_lod = small_lod;
    last_allocation_aspect = aspect;
    last_allocation_clamp_s = clamp_s;
    last_allocation_clamp_t = clamp_t;
    last_allocation_min_filter = min_filter;
    last_allocation_mag_filter = mag_filter;
    last_allocation_lod_bias = lod_bias;
    last_allocation_even_odd = even_odd;
    if (fail_next_allocation) {
        fail_next_allocation = 0;
        return GR_NULL_MIPMAP_HANDLE;
    }
    return ++next_handle;
}

static GrMipMapId_t frame_texture_allocate(int class_id, int tmu,
        int lod_mask, int width, int height, int format, int mipmap_mode,
        int lod0, int lod1, int aspect, int clamp_s, int clamp_t,
        int min_filter, int mag_filter, float lod_bias, int even_odd)
{
    GrMipMapId_t handle;
    int drained = 0;
    (void)class_id;
    handle = guTexAllocateMemory(tmu, lod_mask, width, height, format,
            mipmap_mode, (GrLOD_t)lod0, (GrLOD_t)lod1, aspect, clamp_s,
            clamp_t, min_filter, mag_filter, lod_bias, even_odd);
    if (handle != GR_NULL_MIPMAP_HANDLE || !reclaim_on_failure ||
            !frame_overlay_evict_scratch(&drained))
        return handle;
    return guTexAllocateMemory(tmu, lod_mask, width, height, format,
            mipmap_mode, (GrLOD_t)lod0, (GrLOD_t)lod1, aspect, clamp_s,
            clamp_t, min_filter, mag_filter, lod_bias, even_odd);
}

static int frame_overlay_reset_arena(void)
{
    ++arena_reset_attempts;
    return 0;
}

static void Con_Printf(const char *format, ...)
{
    va_list args;
    (void)format;
    ++diagnostic_prints;
    va_start(args, format);
    vsnprintf(diagnostic_message, sizeof(diagnostic_message), format, args);
    va_end(args);
}

static void R_NativeFadeMaskBuild(uint16_t *pixels)
{
    memset(pixels, 0, R_NATIVE_FADE_MASK_SIDE *
            R_NATIVE_FADE_MASK_SIDE * sizeof(*pixels));
}

static void grSstIdle(void)
{
    ++idles;
}

/* Resource wait behavior is isolated here; bounded polling has its own test. */
static int frame_wait_idle(const char *cause)
{
    (void)cause;
    if (r_native_frame_idle_failed) return 0;
    grSstIdle();
    return 1;
}

static void guTexDownloadMipMap(GrMipMapId_t handle, const void *pixels,
        const void *table)
{
    (void)handle;
    (void)table;
    memcpy(downloaded, pixels, sizeof(downloaded));
    ++downloads;
}

static void guTexSource(GrMipMapId_t handle)
{
    (void)handle;
    ++texture_binds;
}

/* NB-16: the spliced production gu-source now calls the sampler TU. */
static void frame_tmu0_lod_bias_invalidate(void)
{
    r_native_frame_tmu0_lod_bias_known = 0;
}

static void grDrawTriangle(const GrVertex *a, const GrVertex *b,
        const GrVertex *c)
{
    if (triangles_drawn < 2) {
        captured_triangles[triangles_drawn][0] = *a;
        captured_triangles[triangles_drawn][1] = *b;
        captured_triangles[triangles_drawn][2] = *c;
    }
    ++triangles_drawn;
}

static void frame_overlay_use_texture(void)
{
}

static void frame_overlay_use_tiled_texture(void)
{
}

static int R_NativeFrameIsActive(void)
{
    return 1;
}

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

#define CHECK(expression) do { \
    ++checks; \
    if (!(expression)) { \
        printf("FONT_OVERLAY_FAIL line=%d: %s\n", __LINE__, #expression); \
        return 0; \
    } \
} while (0)

static void clear_fixture_state(void)
{
    memset(r_native_frame_overlay_pixels, 0,
            sizeof(r_native_frame_overlay_pixels));
    memset(r_native_frame_overlay_scratch, 0,
            sizeof(r_native_frame_overlay_scratch));
    memset(r_native_frame_overlay_scratch_generation, 0,
            sizeof(r_native_frame_overlay_scratch_generation));
    memset(r_native_frame_overlay_scratch_used, 0,
            sizeof(r_native_frame_overlay_scratch_used));
    memset(r_native_frame_scratch_sprite, 0, sizeof(r_native_frame_scratch_sprite));
    r_native_frame_sprite_uploads = 0U;
    r_native_frame_sprite_frame_uploads = 0U;
    r_native_frame_idle_failed = 0;
    memset(downloaded, 0, sizeof(downloaded));
    memset(captured_triangles, 0, sizeof(captured_triangles));
    r_native_frame_overlay_font = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_overlay_font_used = 0;
    r_native_frame_overlay_font_source = NULL;
    r_native_frame_overlay_font_palette_hash = 0U;
    r_native_frame_overlay_font_generation = 0U;
    r_native_frame_overlay_font_rowbytes = 0;
    r_native_frame_overlay_fade = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_overlay_fade_generation = 0U;
    r_native_frame_arena_generation = 1U;
    r_native_frame_overlay_palette_source = NULL;
    r_native_frame_overlay_palette_hash = 0U;
    r_native_frame_overlay_palette_hash_valid = 0;
    r_native_frame_overlay_scale_x_fixed = 0U;
    r_native_frame_overlay_scale_y_fixed = 0U;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_overlay_phase = 0;
    r_native_frame_overlay_life_open = 0;
    r_native_frame_overlay_drop_glyphs = 0U;
    r_native_frame_overlay_drop_pictures = 0U;
    r_native_frame_overlay_drop_fades = 0U;
    r_native_frame_overlay_drop_reported = 0;
    vid.width = 0;
    vid.height = 0;
    triangles_drawn = 0;
    allocations = 0U;
    downloads = 0U;
    idles = 0U;
    texture_binds = 0U;
    arena_reset_attempts = 0U;
    last_allocation_tmu = 0;
    last_allocation_lod_mask = 0;
    last_allocation_width = 0;
    last_allocation_height = 0;
    last_allocation_format = 0;
    last_allocation_mipmap_mode = 0;
    last_allocation_large_lod = 0;
    last_allocation_small_lod = 0;
    last_allocation_aspect = 0;
    last_allocation_clamp_s = 0;
    last_allocation_clamp_t = 0;
    last_allocation_min_filter = 0;
    last_allocation_mag_filter = 0;
    last_allocation_lod_bias = 0.0f;
    last_allocation_even_odd = 0;
    fail_next_allocation = 0;
    next_handle = 40U;
    diagnostic_prints = 0U;
    diagnostic_message[0] = '\0';
}

static int test_staging_and_cache(void)
{
    byte atlas[128U * 128U];
    byte palette[768];
    GrMipMapId_t handle, repeated;

    clear_fixture_state();
    memset(atlas, 0, sizeof(atlas));
    memset(palette, 0, sizeof(palette));
    palette[0] = 255U;
    palette[1] = 255U;
    palette[2] = 255U;
    palette[3] = 255U;
    palette[4] = 127U;
    palette[5] = 31U;
    palette[6] = 0U;
    palette[7] = 255U;
    palette[8] = 255U;
    atlas[1] = 1U;
    atlas[128U] = 2U;

    CHECK(frame_overlay_font_texture(atlas, 128, palette, &handle));
    CHECK(handle == 41U);
    CHECK(allocations == 1U);
    CHECK(last_allocation_tmu == GR_TMU0);
    CHECK(last_allocation_lod_mask == GR_MIPMAPLEVELMASK_BOTH);
    CHECK(last_allocation_width == 128);
    CHECK(last_allocation_height == 128);
    CHECK(last_allocation_format == GR_TEXFMT_ARGB_1555);
    CHECK(last_allocation_format != GR_TEXFMT_RGB_565);
    CHECK(last_allocation_mipmap_mode == GR_MIPMAP_DISABLE);
    CHECK(last_allocation_large_lod == GR_LOD_128);
    CHECK(last_allocation_small_lod == GR_LOD_128);
    CHECK(last_allocation_aspect == GR_ASPECT_1x1);
    CHECK(last_allocation_clamp_s == GR_TEXTURECLAMP_CLAMP);
    CHECK(last_allocation_clamp_t == GR_TEXTURECLAMP_CLAMP);
    CHECK(last_allocation_min_filter == GR_TEXTUREFILTER_POINT_SAMPLED);
    CHECK(last_allocation_mag_filter == GR_TEXTUREFILTER_POINT_SAMPLED);
    CHECK(last_allocation_lod_bias == 0.0f);
    CHECK(last_allocation_even_odd == FXFALSE);
    CHECK(arena_reset_attempts == 0U);
    CHECK(downloads == 1U);
    CHECK(r_native_frame_overlay_pixels[0] == 0U);
    CHECK(downloaded[0] == 0U);
    CHECK(r_native_frame_overlay_pixels[1] == 0xFDE3U);
    CHECK(downloaded[1] == 0xFDE3U);
    CHECK(r_native_frame_overlay_pixels[128U] == 0x83FFU);

    CHECK(frame_overlay_font_texture(atlas, 128, palette, &repeated));
    CHECK(repeated == handle);
    CHECK(allocations == 1U);
    CHECK(downloads == 1U);

    /* Match BeginOverlayFrame's production hash invalidation before the next
     * frame; mutation of this same palette address must trigger a new upload. */
    palette[3] = 0U;
    r_native_frame_overlay_palette_hash_valid = 0;
    r_native_frame_overlay_font_used = 1;
    CHECK(frame_overlay_font_texture(atlas, 128, palette, &repeated));
    CHECK(repeated == handle);
    CHECK(allocations == 1U);
    CHECK(downloads == 2U);
    CHECK(idles == 1U);
    CHECK(r_native_frame_overlay_font_used == 0);
    CHECK(downloaded[1] == 0x81E3U);

    r_native_frame_arena_generation = 2U;
    CHECK(frame_overlay_font_texture(atlas, 128, palette, &repeated));
    CHECK(repeated == 42U);
    CHECK(r_native_frame_overlay_font_generation == 2U);
    CHECK(allocations == 2U);
    CHECK(downloads == 3U);
    return 1;
}

static int scratch64(GrTextureFormat_t format, GrMipMapId_t *mipmap)
{
    r_native_overlay_texture_plan_t plan;
    if (!frame_overlay_texture_plan(64U, 64U, &plan)) return 0;
    return frame_overlay_scratch_texture(&plan, format, mipmap);
}

static int test_indexed_picture_formats(void)
{
    byte pixels[3] = {0U, 1U, 2U};
    byte palette[768];
    byte translation[256];
    GrMipMapId_t rgb565, argb1555, repeated;

    clear_fixture_state();
    memset(palette, 0, sizeof(palette));
    memset(translation, 0, sizeof(translation));
    palette[3] = 0U;
    palette[4] = 255U;
    palette[5] = 0U;
    palette[6] = 255U;
    palette[7] = 127U;
    palette[8] = 255U;
    translation[1] = 1U;
    translation[2] = 1U;

    CHECK(frame_overlay_picture_format(-1) == GR_TEXFMT_RGB_565);
    CHECK(frame_overlay_picture_format(0) == GR_TEXFMT_ARGB_1555);
    CHECK(frame_overlay_picture_format(255) == GR_TEXFMT_ARGB_1555);

    frame_overlay_build_tile(pixels, 3, 0U, 0U, 3U, 1U, 4U,
            palette, -1, translation, GR_TEXFMT_RGB_565);
    CHECK(r_native_frame_overlay_pixels[0] == 0U);
    CHECK(r_native_frame_overlay_pixels[1] == 0x07e0U);
    CHECK(r_native_frame_overlay_pixels[2] == 0x07e0U);
    CHECK(r_native_frame_overlay_pixels[3] == 0U);

    frame_overlay_build_tile(pixels, 3, 0U, 0U, 3U, 1U, 4U,
            palette, 0, NULL, GR_TEXFMT_ARGB_1555);
    CHECK(r_native_frame_overlay_pixels[0] == 0U);
    CHECK(r_native_frame_overlay_pixels[1] == 0x83e0U);
    CHECK(r_native_frame_overlay_pixels[2] == 0xfdffU);
    CHECK(r_native_frame_overlay_pixels[3] == 0U);

    CHECK(scratch64(GR_TEXFMT_RGB_565, &rgb565));
    CHECK(last_allocation_format == GR_TEXFMT_RGB_565);
    CHECK(scratch64(GR_TEXFMT_RGB_565, &repeated));
    CHECK(repeated == rgb565);
    CHECK(allocations == 1U);
    CHECK(scratch64(GR_TEXFMT_ARGB_1555, &argb1555));
    CHECK(last_allocation_format == GR_TEXFMT_ARGB_1555);
    CHECK(argb1555 != rgb565);
    CHECK(allocations == 2U);

    r_native_frame_arena_generation = 2U;
    CHECK(scratch64(GR_TEXFMT_RGB_565, &repeated));
    CHECK(repeated != rgb565);
    CHECK(r_native_frame_overlay_scratch_generation[60U] == 2U);
    CHECK(scratch64(GR_TEXFMT_ARGB_1555, &repeated));
    CHECK(repeated != argb1555);
    CHECK(r_native_frame_overlay_scratch_generation[24U] == 2U);
    CHECK(allocations == 4U);
    return 1;
}

static int check_vertex(const GrVertex *vertex, float x, float y,
        float sow, float tow)
{
    CHECK(vertex->x == x);
    CHECK(vertex->y == y);
    CHECK(vertex->tmuvtx[0].sow == sow);
    CHECK(vertex->tmuvtx[0].tow == tow);
    return 1;
}

static int test_sprite_scratch_contents(void)
{
    const mspriteframe_t first = {0}, second = {1};
    const byte first_pixels[2] = {1U, 255U}, second_pixels[2] = {255U, 2U};
    byte palette[768] = {0};
    GrMipMapId_t handle, repeated;

    clear_fixture_state();
    palette[3] = 255U;
    palette[7] = 255U;
    CHECK(frame_overlay_picture_texture(first_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, &first, &handle));
    CHECK(downloaded[0] == 0xfc00U && downloaded[1] == 0U);
    CHECK(downloads == 1U && idles == 0U && r_native_frame_sprite_uploads == 1U);
    r_native_frame_overlay_pixels[0] = 123U;
    CHECK(frame_overlay_picture_texture(first_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, &first, &repeated));
    CHECK(repeated == handle && r_native_frame_overlay_pixels[0] == 123U);
    CHECK(downloads == 1U && idles == 0U && r_native_frame_sprite_uploads == 1U);

    /* An opaque picture has its own same-size scratch slot. */
    CHECK(frame_overlay_picture_texture(first_pixels, 2, 0U, 0U, 2U, 1U,
                palette, -1, NULL, NULL, &repeated));
    CHECK(repeated != handle && downloads == 2U && idles == 0U);
    CHECK(frame_overlay_picture_texture(first_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, &first, &repeated));
    CHECK(repeated == handle && downloads == 2U && idles == 0U);

    CHECK(frame_overlay_picture_texture(second_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, &second, &repeated));
    CHECK(repeated == handle && downloaded[0] == 0U && downloaded[1] == 0x83e0U);
    CHECK(downloads == 3U && idles == 1U && r_native_frame_sprite_uploads == 2U);

    /* A keyed picture overwrites the sprite, including at the same size. */
    CHECK(frame_overlay_picture_texture(first_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, NULL, &repeated));
    CHECK(repeated == handle && downloads == 4U && idles == 2U);
    CHECK(frame_overlay_picture_texture(second_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, &second, &repeated));
    CHECK(repeated == handle && downloaded[0] == 0U && downloaded[1] == 0x83e0U);
    CHECK(downloads == 5U && idles == 3U && r_native_frame_sprite_uploads == 3U);

    frame_overlay_cache_clear();
    ++r_native_frame_arena_generation;
    CHECK(frame_overlay_picture_texture(second_pixels, 2, 0U, 0U, 2U, 1U,
                palette, 255, NULL, &second, &repeated));
    CHECK(repeated != handle && downloads == 6U && idles == 3U);
    CHECK(r_native_frame_sprite_uploads == 4U);
    return 1;
}

static int test_clipped_glyph_uvs(void)
{
    byte atlas[128U * 128U];
    byte palette[768];

    clear_fixture_state();
    memset(atlas, 0, sizeof(atlas));
    memset(palette, 0, sizeof(palette));
    vid.width = 320;
    vid.height = 200;
    r_native_frame_overlay_scale_x_fixed = 131072U;
    r_native_frame_overlay_scale_y_fixed = 157286U;
    r_native_frame_overlay_phase = 1;
    r_native_frame_overlay_life_open = 1;

    CHECK(R_NativeFrameDrawGlyph(-3, -2, 0x23, atlas, 128, palette));
    CHECK(triangles_drawn == 2);
    CHECK(texture_binds == 1U);
    CHECK(check_vertex(&captured_triangles[0][0], 0.0f, 0.0f, 54.0f, 36.0f));
    CHECK(check_vertex(&captured_triangles[0][1], 10.0f, 0.0f, 64.0f, 36.0f));
    CHECK(check_vertex(&captured_triangles[0][2], 10.0f, 14.0f, 64.0f, 48.0f));
    CHECK(check_vertex(&captured_triangles[1][2], 0.0f, 14.0f, 54.0f, 48.0f));

    triangles_drawn = 0;
    CHECK(R_NativeFrameDrawGlyph(316, 196, 0x23, atlas, 128, palette));
    CHECK(triangles_drawn == 2);
    CHECK(check_vertex(&captured_triangles[0][0], 632.0f, 470.0f,
                48.0f, 32.0f));
    CHECK(check_vertex(&captured_triangles[0][1], 640.0f, 470.0f,
                56.0f, 32.0f));
    CHECK(check_vertex(&captured_triangles[0][2], 640.0f, 480.0f,
                56.0f, 40.0f));
    CHECK(check_vertex(&captured_triangles[1][2], 632.0f, 480.0f,
                48.0f, 40.0f));
    return 1;
}

static int test_overlay_allocation_failures(void)
{
    byte atlas[128U * 128U];
    byte pixels[64U * 64U];
    byte palette[768];

    clear_fixture_state();
    memset(atlas, 0, sizeof(atlas));
    memset(pixels, 0, sizeof(pixels));
    memset(palette, 0, sizeof(palette));
    vid.width = 320;
    vid.height = 200;
    r_native_frame_overlay_scale_x_fixed = 131072U;
    r_native_frame_overlay_scale_y_fixed = 157286U;
    r_native_frame_overlay_phase = 1;
    r_native_frame_overlay_life_open = 1;

    fail_next_allocation = 1;
    CHECK(R_NativeFrameDrawGlyph(0, 0, 1, atlas, 128, palette));
    CHECK(triangles_drawn == 0);
    CHECK(r_native_frame_overlay_drop_glyphs == 1U);

    fail_next_allocation = 1;
    CHECK(R_NativeFrameDrawIndexed(0, 0, 2, 2, pixels, 2,
                palette, 0, NULL));
    CHECK(triangles_drawn == 0);
    CHECK(r_native_frame_overlay_drop_pictures == 1U);

    fail_next_allocation = 1;
    CHECK(frame_overlay_draw_tile_clear(0, 0, 64, 64, pixels, 64, 64,
                64, palette));
    CHECK(triangles_drawn == 0);
    CHECK(r_native_frame_overlay_drop_pictures == 2U);

    fail_next_allocation = 1;
    CHECK(R_NativeFrameDarkFade(192U));
    CHECK(triangles_drawn == 0);
    CHECK(r_native_frame_overlay_drop_fades == 1U);

    frame_overlay_report_drops();
    CHECK(diagnostic_prints == 1U);
    CHECK(strstr(diagnostic_message,
                "glyph=1 picture=2 fade=1") != NULL);
    CHECK(r_native_frame_overlay_drop_reported == 1);
    CHECK(r_native_frame_overlay_drop_glyphs == 0U);
    CHECK(r_native_frame_overlay_drop_pictures == 0U);
    CHECK(r_native_frame_overlay_drop_fades == 0U);

    frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_GLYPH);
    frame_overlay_report_drops();
    CHECK(diagnostic_prints == 1U);
    CHECK(r_native_frame_overlay_drop_glyphs == 0U);

    frame_overlay_report_drops();
    CHECK(r_native_frame_overlay_drop_reported == 0);
    frame_overlay_note_drop(R_NATIVE_OVERLAY_DROP_FADE);
    frame_overlay_report_drops();
    CHECK(diagnostic_prints == 2U);

    /* A transient allocation failure is recoverable on a later draw. */
    CHECK(R_NativeFrameDrawIndexed(0, 0, 2, 2, pixels, 2,
                palette, 0, NULL));
    CHECK(triangles_drawn == 2);
    return 1;
}

static int test_quarantined_submission(void)
{
    clear_fixture_state();
    r_native_frame_idle_failed = 1;
    frame_submit_triangle(NULL, NULL, NULL);
    CHECK(triangles_drawn == 0);
    CHECK(!frame_wait_idle("quarantined"));
    CHECK(idles == 0U);
    return 1;
}

static int test_overlay_scratch_reclamation(void)
{
    const mspriteframe_t sprite = {0};
    r_native_overlay_texture_plan_t large, small;
    GrMipMapId_t handle;
    unsigned before;
    int drained = 0;
    uint32_t other_format;
    clear_fixture_state();
    CHECK(frame_overlay_texture_plan(256, 1, &large));
    CHECK(large.width == 256 && large.height == 32 && large.aspect == GR_ASPECT_8x1);
    CHECK(frame_overlay_texture_plan(64, 4, &small));
    CHECK(small.width == 64 && small.height == 8 && small.aspect == GR_ASPECT_8x1);
    CHECK(frame_overlay_texture_plan(256, 256, &large));
    CHECK(frame_overlay_texture_plan(32, 32, &small));
    other_format = large.slot + R_NATIVE_OVERLAY_SCRATCH_SLOTS;
    CHECK(frame_overlay_scratch_texture(&large, GR_TEXFMT_ARGB_1555, &handle));
    r_native_frame_scratch_sprite[large.slot] = &sprite;
    CHECK(frame_overlay_scratch_texture(&large, GR_TEXFMT_RGB_565, &handle));
    r_native_frame_bound_texture = handle;
    fail_next_allocation = reclaim_on_failure = 1;
    CHECK(frame_overlay_reserve_slots(((uint64_t)1 << large.slot) |
            ((uint64_t)1 << small.slot), GR_TEXFMT_ARGB_1555));
    reclaim_on_failure = 0;
    CHECK(last_freed == handle && !r_native_frame_bound_texture);
    CHECK(!r_native_frame_overlay_scratch[other_format] &&
            r_native_frame_scratch_sprite[large.slot] == &sprite);
    CHECK(!frame_overlay_reserved_slots[0] && idles == 1 && arena_reset_attempts == 0);
    fail_next_allocation = 1;
    CHECK(!frame_overlay_reserve_slots((uint64_t)1 << 16, GR_TEXFMT_ARGB_1555));
    CHECK(!frame_overlay_reserved_slots[0]);

    before = pressure_reclaims;
    r_native_frame_idle_failed = 1;
    CHECK(!frame_overlay_evict_scratch(&drained) && pressure_reclaims == before);
    r_native_frame_idle_failed = 0;
    reject_texture_free = 1;
    CHECK(!frame_overlay_evict_scratch(&drained) && pressure_reclaims == before);
    CHECK(r_native_frame_idle_failed && r_native_frame_scratch_sprite[large.slot] == &sprite);
    reject_texture_free = r_native_frame_idle_failed = 0;
    CHECK(frame_overlay_evict_scratch(&drained));
    CHECK(!r_native_frame_scratch_sprite[large.slot] &&
            !r_native_frame_overlay_scratch_generation[large.slot] &&
            !r_native_frame_overlay_scratch_used[large.slot]);
    before = downloads;
    {
        static byte pixels[256U * 256U];
        static byte palette[768];
        CHECK(frame_overlay_picture_texture(pixels, 256, 0, 0, 256, 256,
                palette, 255, NULL, &sprite, &handle));
    }
    CHECK(downloads == before + 1U);
    return 1;
}

int main(void)
{
    if (!test_staging_and_cache() || !test_indexed_picture_formats() ||
        !test_sprite_scratch_contents() ||
        !test_clipped_glyph_uvs() ||
        !test_overlay_allocation_failures() || !test_quarantined_submission() ||
        !test_overlay_scratch_reclamation())
        return 1;
    printf("FONT_OVERLAY_PASS CHECKS=%u\n", checks);
    return 0;
}
