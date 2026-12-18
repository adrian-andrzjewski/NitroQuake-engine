/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "renderer/r_native_lightmap_layout.h"

typedef int GrLOD_t;
typedef int GrAspectRatio_t;
typedef int GrChipID_t;
typedef struct { GrLOD_t smallLod, largeLod; GrAspectRatio_t aspectRatio;
                 int format; void *data; } GrTexInfo;
#define MAXLIGHTMAPS 4
#define MAX_DLIGHTS 32
#define VID_CBITS 6
#define VID_GRADES (1U << VID_CBITS)
typedef struct texture_s texture_t;
typedef struct {
    float origin[3], radius, die, decay, minlight;
    int key;
} dlight_t;
typedef struct {
    int extents[2], dlightframe;
    unsigned int dlightbits;
    uint8_t styles[MAXLIGHTMAPS];
} msurface_t;
typedef struct {
    const msurface_t *surface;
    const texture_t *grade_texture;
    uint32_t address, light_bits;
    int lightadj[MAXLIGHTMAPS], ambient, frame, read_frame, brush_pass;
    uint8_t lod, aspect, fullbright, dynamic;
} r_native_frame_lightmap_t;
typedef struct {
    dlight_t lights[MAX_DLIGHTS];
    uint32_t active, changed;
    int pass, prepared, reuse_drained;
} r_native_brush_lights_t;
typedef float vec3_t[3];
typedef int model_t;
typedef struct {
    model_t *model;
    vec3_t origin, angles;
} entity_t;
#define VectorCopy(a, b) memcpy((b), (a), sizeof(vec3_t))
static void VectorSubtract(const vec3_t a, const vec3_t b, vec3_t out)
{
    unsigned i;
    for (i = 0; i < 3U; ++i) out[i] = a[i] - b[i];
}
typedef struct {
    struct { uint32_t reciprocal_w_2_30; } raster;
    int32_t light_s_over_w_14_18, light_t_over_w_14_18;
} r_native_bsp_textured_vertex_t;

enum {
    GR_LOD_128 = 1,
    GR_LOD_32 = 3,
    GR_LOD_16 = 4,
    GR_LOD_8 = 5,
    GR_LOD_4 = 6,
    GR_LOD_2 = 7,
    GR_LOD_1 = 8
};

enum {
    GR_ASPECT_1x1 = 101,
    GR_ASPECT_2x1 = 102,
    GR_ASPECT_4x1 = 104,
    GR_ASPECT_8x1 = 108,
    GR_ASPECT_1x2 = 201,
    GR_ASPECT_1x4 = 204,
    GR_ASPECT_1x8 = 208
};

#define GR_TMU0 0
#define GR_TMU1 1
#define GR_MIPMAPLEVELMASK_BOTH 3
#define GR_TEXFMT_INTENSITY_8 3
#define GR_MIPMAP_DISABLE 0
#define GR_TEXTURECLAMP_CLAMP 1
#define GR_TEXTUREFILTER_POINT_SAMPLED 0
#define GR_TEXTUREFILTER_BILINEAR 1
#define GR_NULL_MIPMAP_HANDLE UINT32_MAX
typedef uint32_t GrMipMapId_t;
#define R_NATIVE_TEXTURE_CLASS_LIGHTMAP 2
#define R_NATIVE_LIGHTMAP_BLOCK_SIDE 128U
#define R_NATIVE_LIGHTMAP_BLOCK_BYTES 16384U
#define R_NATIVE_LIGHTMAP_CACHE_ENTRIES 8U
#define R_NATIVE_LIGHTMAP_CACHE_MASK (R_NATIVE_LIGHTMAP_CACHE_ENTRIES - 1U)
#define R_NATIVE_LIGHTMAP_CACHE_LIMIT 6U
#define FXFALSE 0
#define BANK_BYTES 0x200000U

static uint32_t r_native_frame_lightmap_next, r_native_frame_lightmap_end;
static uint32_t utility_next;
static uint32_t fixture_alloc_begin;
static uint32_t r_native_frame_tmu_bytes[2] = {2U * BANK_BYTES, 2U * BANK_BYTES};
static uint32_t fixture_loan_address;
static uint32_t fixture_bytes = 8U;
static unsigned fixture_failures, fixture_reservations, fixture_resets, fixture_uploads;
static unsigned r_native_frame_arena_generation, fixture_base_resets, fixture_base_attempts;
static unsigned r_native_frame_tmu_count = 1U;
static int r_native_frame_lightmap_allocation_blocked, r_native_frame_lightmap_update_idle_done;
static int fixture_fail_frame_retry_reset;
static int r_native_frame_idle_failed;
static int r_native_frame_world_light_frame = -1;
static dlight_t cl_dlights[MAX_DLIGHTS];
static const dlight_t *r_native_lightmap_lights = cl_dlights;
static const entity_t fixture_entity = {.origin = {1.0f, 2.0f, 3.0f}};
static const entity_t *currententity = &fixture_entity;
static r_native_frame_lightmap_t r_native_frame_lightmaps[R_NATIVE_LIGHTMAP_CACHE_ENTRIES];
static uint32_t r_native_frame_lightmap_count, r_native_frame_lightmap_probe_lookups;
static uint32_t r_native_frame_lightmap_probe_total, r_native_frame_lightmap_probe_max;
static uint8_t r_native_frame_lightmap_pixels[64];
static int d_lightstylevalue[256], r_framecount = 1;
static struct { int ambientlight; } r_refdef;
static struct { float value; } developer, r_fullbright, r_native_texture_oracle;
static unsigned fixture_dlight_probes, fixture_light_rotations;
static uint32_t fixture_contributing_lights = UINT32_MAX;

/* A tile's semantic payload records its rendering inputs, independently of
 * cache tags and the production dirty predicate. It replaces pixel generation
 * only in the cache-contract mode; packing/math have their separate oracles. */
typedef struct {
    const msurface_t *surface;
    const texture_t *material;
    int styles[MAXLIGHTMAPS], ambient, fullbright;
    uint32_t mask, light_words[MAX_DLIGHTS][5];
} fixture_cache_payload_t;
static int fixture_cache_contract_mode, fixture_idle_failure;
static const texture_t *fixture_build_material;
static fixture_cache_payload_t fixture_built_payload;
static struct { int valid; fixture_cache_payload_t payload; } fixture_gpu_tiles[8];
static unsigned fixture_cache_requests, fixture_cache_hits, fixture_cache_rebuilds;
static unsigned fixture_idle_waits, fixture_idle_failures;

static void fixture_cache_payload(const msurface_t *surface,
        const texture_t *material, const int *styles, fixture_cache_payload_t *out)
{
    unsigned slot;
    memset(out, 0, sizeof(*out));
    out->surface = surface;
    out->material = material;
    memcpy(out->styles, styles, sizeof(out->styles));
    out->ambient = r_refdef.ambientlight;
    out->fullbright = r_fullbright.value != 0.0f;
    if (surface->dlightframe == r_framecount)
        out->mask = (uint32_t)surface->dlightbits;
    for (slot = 0; slot < MAX_DLIGHTS; ++slot) {
        if (!(out->mask & (1U << slot))) continue;
        memcpy(out->light_words[slot], cl_dlights[slot].origin, sizeof(vec3_t));
        memcpy(&out->light_words[slot][3], &cl_dlights[slot].radius, sizeof(float));
        memcpy(&out->light_words[slot][4], &cl_dlights[slot].minlight, sizeof(float));
    }
}

static void R_EntityRotate(vec3_t value)
{
    float x = value[0];
    value[0] = value[1];
    value[1] = -x;
    ++fixture_light_rotations;
}

static int R_DlightContributes(const msurface_t *surface)
{
    ++fixture_dlight_probes;
    return ((uint32_t)surface->dlightbits & fixture_contributing_lights) != 0;
}

static uint32_t grTexTextureMemRequired(int mask, GrTexInfo *info)
{
    assert(mask == GR_MIPMAPLEVELMASK_BOTH && info->smallLod == info->largeLod);
    assert(info->format == GR_TEXFMT_INTENSITY_8);
    return fixture_bytes;
}

static uint32_t frame_texture_allocate(int texture_class, GrChipID_t tmu,
        int mask, unsigned width, unsigned height, int format, int mode,
        GrLOD_t small_lod, GrLOD_t large_lod, GrAspectRatio_t aspect,
        int clamp_s, int clamp_t, int min_filter, int mag_filter,
        float bias, int lod_blend)
{
    uint32_t bytes = width * height;
    assert(texture_class == R_NATIVE_TEXTURE_CLASS_LIGHTMAP && tmu == 0);
    assert(mask == GR_MIPMAPLEVELMASK_BOTH && format == GR_TEXFMT_INTENSITY_8);
    assert(mode == GR_MIPMAP_DISABLE && small_lod == large_lod);
    assert(width == (256U >> large_lod) && !(bytes & 7U));
    assert((aspect == GR_ASPECT_1x1 && height == width) ||
           (aspect == GR_ASPECT_2x1 && height * 2U == width));
    assert(clamp_s == GR_TEXTURECLAMP_CLAMP && clamp_t == GR_TEXTURECLAMP_CLAMP);
    assert(min_filter == GR_TEXTUREFILTER_BILINEAR &&
           mag_filter == GR_TEXTUREFILTER_BILINEAR && bias == 0.0f && !lod_blend);
    ++fixture_reservations;
    if (fixture_failures) {
        --fixture_failures;
        return GR_NULL_MIPMAP_HANDLE;
    }
    if (utility_next < BANK_BYTES && utility_next + bytes > BANK_BYTES)
        utility_next = BANK_BYTES;
    if (r_native_frame_tmu_bytes[tmu] - utility_next < bytes)
        return GR_NULL_MIPMAP_HANDLE;
    fixture_alloc_begin = utility_next;
    utility_next += bytes;
    return 0U;
}

static uint32_t guTexMemQueryAvail(GrChipID_t tmu)
{
    assert(tmu == 0);
    return r_native_frame_tmu_bytes[tmu] - utility_next;
}

static int RNB_TextureAddress(uint32_t id, uint32_t *address)
{
    (void)id;
    if (!address || !fixture_reservations) return 0;
    *address = fixture_alloc_begin;
    return 1;
}

static void Con_DPrintf(const char *format, ...)
{
    (void)format;
}

static int frame_lightmap_tail_block(GrChipID_t tmu)
{
    if (tmu != GR_TMU0 || !fixture_loan_address)
        return 0;
    r_native_frame_lightmap_next = fixture_loan_address;
    r_native_frame_lightmap_end = fixture_loan_address + R_NATIVE_LIGHTMAP_BLOCK_BYTES;
    fixture_loan_address = 0;
    return 1;
}

static uint32_t frame_lightmap_hash(const msurface_t *surface)
{
    assert(surface);
    return 0;
}

static const uint8_t *frame_world_grade_material_transfer(
        const texture_t *texture, const texture_t **grade_texture)
{
    static const uint8_t transfer[VID_GRADES] = {0};
    fixture_build_material = fixture_cache_contract_mode ? texture : NULL;
    if (grade_texture) *grade_texture = fixture_build_material;
    return transfer;
}

static void frame_lightmap_build(const msurface_t *surface,
        const uint8_t *transfer, const int *lightadj,
        int columns, int rows, int width, int height)
{
    assert(surface && transfer && lightadj && columns > 0 && rows > 0 && width >= columns && height >= rows);
    if (fixture_cache_contract_mode)
        fixture_cache_payload(surface, fixture_build_material, lightadj, &fixture_built_payload);
}

static int frame_texture_cache_reset(int drain, const char *cause)
{
    assert(drain && (!strcmp(cause, "lightmap-allocation-failed") ||
                     !strcmp(cause, "lightmap-cache-limit") ||
                     !strcmp(cause, "fixture-base-reset")));
    ++fixture_resets;
    ++r_native_frame_arena_generation;
    r_native_frame_lightmap_count = 0;
    r_native_frame_lightmap_next = r_native_frame_lightmap_end = utility_next = 0;
    memset(r_native_frame_lightmaps, 0, sizeof(r_native_frame_lightmaps));
    r_native_frame_world_light_frame = -1;
    memset(fixture_gpu_tiles, 0, sizeof(fixture_gpu_tiles));
    return 1;
}

static int frame_wait_idle(const char *cause)
{
    (void)cause;
    ++fixture_idle_waits;
    if (fixture_cache_contract_mode) {
        if (fixture_idle_failure) {
            ++fixture_idle_failures;
            r_native_frame_idle_failed = 1;
            return 0;
        }
    }
    return 1;
}

static void grTexDownloadMipMapLevel(GrChipID_t tmu, uint32_t address,
        GrLOD_t lod, GrLOD_t large_lod, GrAspectRatio_t aspect, int format,
        int mask, const void *pixels)
{
    assert(tmu == GR_TMU0 && lod == large_lod);
    assert(fixture_cache_contract_mode ? address < 64U && !(address & 7U) : address == 0U);
    assert(aspect == GR_ASPECT_1x1 && format == GR_TEXFMT_INTENSITY_8);
    assert(mask == GR_MIPMAPLEVELMASK_BOTH && pixels == r_native_frame_lightmap_pixels);
    ++fixture_uploads;
    if (fixture_cache_contract_mode) {
        fixture_gpu_tiles[address / 8U].valid = 1;
        memcpy(&fixture_gpu_tiles[address / 8U].payload, &fixture_built_payload,
                sizeof(fixture_built_payload));
    }
}

/* PRODUCTION_LIGHTMAP_SHAPE_INSERTED_HERE */

static int frame_texture_upload(const void *texture, const msurface_t *surface,
        uint32_t *mipmap, uint32_t *fullbright_mipmap, int *fullbright_fallback,
        int lod_dither)
{
    assert(!texture && surface);
    (void)lod_dither;
    if (fixture_base_resets) {
        --fixture_base_resets;
        frame_texture_cache_reset(1, "fixture-base-reset");
    }
    ++fixture_base_attempts;
    *mipmap = r_native_frame_arena_generation;
    *fullbright_mipmap = 0;
    *fullbright_fallback = 0;
    return 1;
}

/* Production aliases the profiled upload wrappers to the plain uploads in
 * non-PROFILE486 builds; mirror that for the extracted pair slice. */
#define frame_texture_upload_profiled frame_texture_upload
#define frame_lightmap_upload_profiled frame_lightmap_upload

static void check_lightmap_pair(unsigned lightmap_failures, unsigned base_resets,
        unsigned expected_base_attempts, int expected_lightmapped)
{
    const msurface_t face = {{0, 0}, r_framecount, 1, {0, 255, 255, 255}};
    const msurface_t *surface = &face;
    const r_native_frame_lightmap_t *lightmap = NULL;
    const void *texture = NULL;
    const struct { r_native_brush_lights_t *brush_lights; } context = {NULL}, *sink = &context;
    uint32_t mipmap, fullbright_mipmap, generation;
    int attempt, lightmap_uploaded, lightmap_uploaded_any, textured, lightmapped;
    int fullbright_fallback;

    frame_texture_cache_reset(1, "fixture-base-reset");
    r_native_frame_lightmap_allocation_blocked = 0;
    fixture_failures = lightmap_failures;
    fixture_base_resets = base_resets;
    fixture_base_attempts = 0;
    /* PRODUCTION_LIGHTMAP_PAIR_INSERTED_HERE */
    assert(textured && lightmapped == expected_lightmapped);
    assert(mipmap == r_native_frame_arena_generation);
    assert(lightmap_uploaded_any && fixture_base_attempts == expected_base_attempts);
    if (lightmapped) {
        assert(lightmap->surface == surface && lightmap->light_bits == 1U);
        assert(lightmap->frame == r_framecount);
    }
}

static float reference_coordinate(int32_t fixed, uint32_t w, int extent,
        uint32_t texture_side)
{
    double reciprocal_w = (double)w / 1073741824.0;
    double sample = ((double)fixed / 262144.0) / reciprocal_w;
    double maximum = (double)extent / 16.0;
    if (sample < 0.0) sample = 0.0;
    if (sample > maximum) sample = maximum;
    sample += 0.5;
    return (float)(sample * (256.0 / (double)texture_side) * reciprocal_w);
}

static void check_clamp_boundaries(void)
{
    static const uint32_t reciprocal_values[] = {
        1U, 4097U, 16777213U, 536870913U, 1073741824U, UINT32_MAX
    };
    msurface_t surface;
    int columns, rows;
    for (columns = 1; columns <= 17; ++columns) {
        surface.extents[0] = (columns - 1) * 16;
        for (rows = 1; rows <= 17; ++rows) {
            r_native_frame_lightmap_projection_t projection = {0};
            uint32_t width = 0U, height = 0U, side;
            unsigned n;
            surface.extents[1] = (rows - 1) * 16;
            assert(frame_lightmap_texture_shape(columns, rows, &width, &height,
                        NULL, NULL));
            side = width > height ? width : height;
            for (n = 0; n < sizeof(reciprocal_values) / sizeof(reciprocal_values[0]); ++n) {
                uint32_t w = reciprocal_values[n];
                int32_t s = (int32_t)((uint64_t)surface.extents[0] * w >> 16);
                int32_t t = (int32_t)((uint64_t)surface.extents[1] * w >> 16);
                r_native_bsp_textured_vertex_t triangle[3] = {
                    {{w}, s - 1, t - 1}, {{w}, s, t}, {{w}, s + 1, t + 1}
                };
                float sow[3], tow[3];
                unsigned i;
                assert(frame_lightmap_coordinates(&surface, triangle, sow, tow, &projection, 0U));
                for (i = 0; i < 3; ++i) {
                    assert(sow[i] == reference_coordinate(triangle[i].light_s_over_w_14_18,
                                w, surface.extents[0], side));
                    assert(tow[i] == reference_coordinate(triangle[i].light_t_over_w_14_18,
                                w, surface.extents[1], side));
                }
            }
        }
    }
}

static void check_projected_coordinates(void)
{
    msurface_t surface = {.extents = {48, 112}};
    r_native_frame_lightmap_projection_t projection = {0};
    r_native_bsp_textured_vertex_t triangle[3] = {
        {{536870912U}, -65536, 131072},
        {{268435456U}, 32768, 65536},
        {{134217728U}, INT32_MAX, INT32_MAX}
    };
    float sow[3], tow[3];
    assert(frame_lightmap_coordinates(&surface, triangle, sow, tow, &projection, 0U));
    assert(projection.ready);
    assert(sow[0] == 8.0f && tow[0] == 24.0f);
    assert(sow[1] == 8.0f && tow[1] == 12.0f);
    assert(sow[2] == 14.0f && tow[2] == 30.0f);

    triangle[2].raster.reciprocal_w_2_30 = UINT32_MAX;
    assert(frame_lightmap_coordinates(&surface, triangle, sow, tow, &projection, 2U));
    assert(sow[0] == 8.0f && sow[1] == 8.0f);
    assert(tow[0] == 24.0f && tow[1] == 12.0f);
    assert(sow[2] == 448.0f && tow[2] == 960.0f);
    triangle[2].raster.reciprocal_w_2_30 = 0U;
    assert(!frame_lightmap_coordinates(&surface, triangle, sow, tow, &projection, 0U));
    triangle[2].raster.reciprocal_w_2_30 = 134217728U;
    surface.extents[0] = 17;
    projection.ready = 0;
    assert(frame_lightmap_coordinates(&surface, triangle, sow, tow, &projection, 0U));
    assert(sow[2] == 6.25f && tow[2] == 30.0f);
    surface.extents[0] = -1;
    projection.ready = 0;
    assert(!frame_lightmap_coordinates(&surface, triangle, sow, tow, &projection, 0U));
    assert(!projection.ready);
}

static void check_address_bounds(void)
{
    const uint32_t utility_total = r_native_frame_tmu_bytes[0];
    uint32_t address;
    assert(frame_lightmap_address(0, GR_LOD_1, GR_ASPECT_1x1, &address));
    assert(address == 0U && utility_next == R_NATIVE_LIGHTMAP_BLOCK_BYTES);
    fixture_bytes = 1024U;
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == 8U && utility_next == R_NATIVE_LIGHTMAP_BLOCK_BYTES);

    r_native_frame_lightmap_next = r_native_frame_lightmap_end;
    utility_next = BANK_BYTES - 8U;
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == BANK_BYTES && utility_next == BANK_BYTES + R_NATIVE_LIGHTMAP_BLOCK_BYTES);

    r_native_frame_lightmap_next = r_native_frame_lightmap_end;
    utility_next = utility_total - R_NATIVE_LIGHTMAP_BLOCK_BYTES;
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(r_native_frame_lightmap_end == utility_total - 8U);
    r_native_frame_lightmap_next = r_native_frame_lightmap_end;
    address = 0xdeadbeefU;
    assert(!frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == 0xdeadbeefU && utility_next == utility_total);

    fixture_loan_address = 103808U;
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == 103808U && r_native_frame_lightmap_end == 120192U);
    assert(utility_next == utility_total);
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == 104832U && fixture_loan_address == 0U);
    r_native_frame_lightmap_next = r_native_frame_lightmap_end;
    assert(!frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == 104832U);

    utility_next = utility_total - 16376U;
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == utility_total - 16376U && utility_next == address + 8192U);
    r_native_frame_lightmap_next = r_native_frame_lightmap_end;
    assert(frame_lightmap_address(0, GR_LOD_32, GR_ASPECT_1x1, &address));
    assert(address == utility_total - 8184U && utility_next == address + 4096U);

    r_native_frame_lightmap_next = r_native_frame_lightmap_end;
    utility_next = utility_total - 16U;
    fixture_bytes = 8U;
    assert(frame_lightmap_address(0, GR_LOD_1, GR_ASPECT_1x1, &address));
    assert(address == utility_total - 16U && utility_next == utility_total - 8U);
    assert(!frame_lightmap_address(0, GR_LOD_1, GR_ASPECT_1x1, &address));
    assert(address == utility_total - 16U && utility_next == utility_total - 8U);
}

static void check_allocation_recovery(void)
{
    const msurface_t surface = {.extents = {48, 48}, .styles = {255, 255, 255, 255}};
    const r_native_frame_lightmap_t *lightmap = NULL;
    int uploaded = 0;
    unsigned i;

    fixture_bytes = 16;
    fixture_failures = 2;
    fixture_reservations = 0;
    for (i = 0; i < 32; ++i)
        assert(!frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(!uploaded && !lightmap && !fixture_uploads);
    assert(fixture_reservations == 2 && fixture_resets == 1);

    /* Start a new frame with a transient failure on its first request. */
    ++r_framecount;
    r_native_frame_lightmap_allocation_blocked = 0;
    fixture_failures = 1;
    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(uploaded && lightmap && lightmap->surface == &surface);
    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL) && !uploaded);
    assert(fixture_reservations == 4 && fixture_resets == 2 && fixture_uploads == 1);
}

static void check_invalid_shape_preserves_cache(void)
{
    const msurface_t invalid = {.extents = {257, 0}, .styles = {255, 255, 255, 255}};
    const r_native_frame_lightmap_t *entry = NULL;
    unsigned resets = fixture_resets;
    int uploaded = 1;

    r_native_frame_lightmap_count = R_NATIVE_LIGHTMAP_CACHE_LIMIT;
    assert(!frame_lightmap_upload(&invalid, &entry, &uploaded, NULL));
    assert(!uploaded && !entry && fixture_resets == resets);
    assert(r_native_frame_lightmap_count == R_NATIVE_LIGHTMAP_CACHE_LIMIT);
}

static void check_cache_limit_recovery(void)
{
    const msurface_t surface = {.extents = {48, 48}, .styles = {255, 255, 255, 255}};
    const msurface_t new_surface = {.extents = {48, 48}, .styles = {255, 255, 255, 255}};
    const r_native_frame_lightmap_t *lightmap = NULL;
    unsigned resets_before, generation_before, reservations_before, uploads_before;
    int uploaded = 0;

    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_bytes = 16U;
    fixture_failures = 0U;
    r_native_frame_lightmap_allocation_blocked = 0;
    r_native_frame_idle_failed = 0;
    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(uploaded && lightmap && lightmap->surface == &surface);

    /* The compact fixture shares one fake texture address, so seed the count
     * directly instead of inserting entries that would alias that address. */
    r_native_frame_lightmap_count = R_NATIVE_LIGHTMAP_CACHE_LIMIT;
    resets_before = fixture_resets;
    generation_before = r_native_frame_arena_generation;
    reservations_before = fixture_reservations;
    uploads_before = fixture_uploads;
    ++r_framecount;

    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(!uploaded && fixture_resets == resets_before);
    assert(fixture_uploads == uploads_before);

    assert(frame_lightmap_upload(&new_surface, NULL, &lightmap, &uploaded, NULL));
    assert(uploaded && lightmap && lightmap->surface == &new_surface);
    assert(fixture_resets == resets_before + 1U);
    assert(r_native_frame_arena_generation == generation_before + 1U);
    assert(r_native_frame_lightmap_count == 1U);
    assert(fixture_reservations == reservations_before + 1U);
    assert(fixture_uploads == uploads_before + 1U);

    assert(frame_lightmap_upload(&new_surface, NULL, &lightmap, &uploaded, NULL));
    assert(!uploaded && fixture_resets == resets_before + 1U);
    assert(fixture_uploads == uploads_before + 1U);
}

static void check_memory_pressure_recovery(void)
{
    const msurface_t surface = {.extents = {48, 48}, .styles = {255, 255, 255, 255}};
    const r_native_frame_lightmap_t *lightmap = NULL;
    unsigned resets_before, generation_before, reservations_before, uploads_before;
    int uploaded = 0;

    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_bytes = 16U;
    fixture_failures = 0U;
    fixture_loan_address = 0U;
    r_native_frame_lightmap_allocation_blocked = 0;
    r_native_frame_idle_failed = 0;
    utility_next = r_native_frame_tmu_bytes[GR_TMU0] - 8U;
    resets_before = fixture_resets;
    generation_before = r_native_frame_arena_generation;
    reservations_before = fixture_reservations;
    uploads_before = fixture_uploads;
    ++r_framecount;

    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(uploaded && lightmap && lightmap->surface == &surface);
    assert(fixture_resets == resets_before + 1U);
    assert(r_native_frame_arena_generation == generation_before + 1U);
    assert(r_native_frame_lightmap_count == 1U);
    assert(fixture_reservations >= reservations_before + 2U);
    assert(fixture_uploads == uploads_before + 1U);
    assert(utility_next == R_NATIVE_LIGHTMAP_BLOCK_BYTES);
}

static void fixture_cache_frame(msurface_t *surface, uint32_t mask, int advance);

static void check_unrecoverable_pressure_blocks_frame(void)
{
    msurface_t surface = {.extents = {48, 48}, .styles = {255, 255, 255, 255}};
    const r_native_frame_lightmap_t *lightmap = NULL;
    uint32_t tmu_bytes = r_native_frame_tmu_bytes[GR_TMU0];
    unsigned resets_before, generation_before, reservations_before, uploads_before;
    unsigned idle_waits_before;
    int ambient_before;
    int uploaded = 0;

    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_bytes = 16U;
    fixture_failures = 0U;
    fixture_loan_address = 0U;
    r_native_frame_lightmap_allocation_blocked = 0;
    r_native_frame_idle_failed = 0;
    r_native_frame_tmu_bytes[GR_TMU0] = 8U;
    resets_before = fixture_resets;
    generation_before = r_native_frame_arena_generation;
    reservations_before = fixture_reservations;
    uploads_before = fixture_uploads;
    ++r_framecount;

    assert(!frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(!uploaded && !lightmap && r_native_frame_lightmap_allocation_blocked);
    assert(fixture_resets == resets_before + 1U);
    assert(r_native_frame_arena_generation == generation_before + 1U);
    assert(r_native_frame_lightmap_count == 0U);
    assert(fixture_reservations >= reservations_before + 2U);
    assert(fixture_uploads == uploads_before);

    assert(!frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(fixture_resets == resets_before + 1U);
    assert(fixture_reservations >= reservations_before + 2U);
    assert(fixture_uploads == uploads_before);

    r_native_frame_tmu_bytes[GR_TMU0] = tmu_bytes;
    uploaded = 0;
    fixture_fail_frame_retry_reset = 1;
    fixture_cache_frame(&surface, 0U, 1);
    fixture_fail_frame_retry_reset = 0;
    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(uploaded && lightmap && lightmap->surface == &surface);
    assert(fixture_resets == resets_before + 1U);
    assert(r_native_frame_arena_generation == generation_before + 1U);
    assert(r_native_frame_lightmap_count == 1U);
    assert(fixture_uploads == uploads_before + 1U);

    ambient_before = r_refdef.ambientlight;
    idle_waits_before = fixture_idle_waits;
    r_refdef.ambientlight = ambient_before + 1;
    uploaded = 0;
    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(uploaded && fixture_idle_waits == idle_waits_before + 1U);
    r_refdef.ambientlight = ambient_before + 2;
    fixture_fail_frame_retry_reset = 1;
    fixture_cache_frame(&surface, 0U, 1);
    fixture_fail_frame_retry_reset = 0;
    uploaded = 0;
    assert(frame_lightmap_upload(&surface, &lightmap, &uploaded, NULL));
    assert(uploaded && fixture_idle_waits == idle_waits_before + 2U);
    r_refdef.ambientlight = ambient_before;
}

static void check_stationary_lights(void)
{
    const r_native_frame_lightmap_t *entry;
    msurface_t surface = {{0, 0}, 10, 1, {0, 255, 255, 255}};
    r_native_brush_lights_t brush = {.active = 1U, .changed = UINT32_MAX, .pass = 1};
    int uploaded;
    unsigned uploads;

    memset(r_native_frame_lightmaps, 0, sizeof(r_native_frame_lightmaps));
    r_native_frame_lightmap_count = 0;
    r_native_frame_lightmap_next = r_native_frame_lightmap_end = utility_next = 0;
    r_native_frame_lightmap_allocation_blocked = 0;
    r_native_frame_world_light_frame = -1;
    r_framecount = 10;
    cl_dlights[0].radius = 180.0f;
    uploads = fixture_uploads;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    assert(entry->frame == 10 && entry->light_bits == 1U);

    surface.dlightframe = ++r_framecount;
    cl_dlights[0].die = 1.0f;
    cl_dlights[0].decay = 2.0f;
    cl_dlights[0].key = -2;
    cl_dlights[31].origin[2] = 95.0f;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && !uploaded);
    assert(entry->frame == 11 && entry->read_frame == 11 && fixture_uploads == uploads + 1);

    surface.dlightframe = ++r_framecount;
    cl_dlights[0].origin[1] = 1.0f;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    surface.dlightframe = ++r_framecount;
    cl_dlights[0].radius = 179.0f;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    surface.dlightframe = ++r_framecount;
    cl_dlights[0].minlight = 8.0f;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    surface.dlightframe = ++r_framecount;
    d_lightstylevalue[0] += 22;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    surface.dlightframe = ++r_framecount;
    surface.dlightbits = 1U << 31;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    surface.dlightframe = r_framecount += 2;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    ++r_framecount;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    assert(!entry->dynamic && fixture_uploads == uploads + 8);

    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && !uploaded);
    ++brush.pass;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    ++r_framecount;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    assert(fixture_uploads == uploads + 11);
}

static void next_brush_frame(r_native_brush_lights_t *brush)
{
    ++r_framecount;
    brush->prepared = 0;
    r_native_lightmap_lights = cl_dlights;
}

static void check_stationary_brush(void)
{
    const r_native_frame_lightmap_t *entry;
    r_native_brush_light_history_t history = {0};
    msurface_t surface = {{0, 0}, 0, 0, {1, 255, 255, 255}};
    r_native_brush_lights_t brush = {.active = 1U, .pass = 1};
    model_t models[2];
    entity_t entity = {.model = &models[0]}, other;
    unsigned i, uploads = fixture_uploads, probes = fixture_dlight_probes;
    unsigned rotations = fixture_light_rotations;
    int uploaded;

    memset(r_native_frame_lightmaps, 0, sizeof(r_native_frame_lightmaps));
    r_native_frame_lightmap_count = 0;
    r_native_frame_lightmap_next = r_native_frame_lightmap_end = utility_next = 0;
    r_native_frame_world_light_frame = -1;

    for (i = 0; i < 64; ++i) {
        next_brush_frame(&brush);
        brush.changed = frame_brush_light_changes(&history, &entity);
        assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush));
        assert(uploaded == (i == 0));
    }
    assert(fixture_uploads == uploads + 1 && entry->frame == r_framecount);
    assert(fixture_dlight_probes == probes + 1);
    assert(fixture_light_rotations == rotations + 1 && !brush.prepared);

    next_brush_frame(&brush);
    ++d_lightstylevalue[1];
    brush.changed = frame_brush_light_changes(&history, &entity);
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    assert(fixture_dlight_probes == probes + 1);
    assert(fixture_light_rotations == rotations + 2 && brush.prepared);

    next_brush_frame(&brush);
    cl_dlights[31].origin[0] += 2.0f;
    brush.changed = frame_brush_light_changes(&history, &entity);
    assert(brush.changed == (1U << 31));
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && !uploaded);
    assert(fixture_dlight_probes == probes + 1);

    next_brush_frame(&brush);
    cl_dlights[0].origin[0] += 2.0f;
    brush.changed = frame_brush_light_changes(&history, &entity);
    assert(brush.changed == 1U);
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);

    for (i = 0; i < 3U; ++i) {
        next_brush_frame(&brush);
        entity.origin[i] += 0.125f;
        brush.changed = frame_brush_light_changes(&history, &entity);
        assert(brush.changed == UINT32_MAX);
        assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    }
    for (i = 0; i < 3U; ++i) {
        next_brush_frame(&brush);
        entity.angles[i] += 1.40625f;
        brush.changed = frame_brush_light_changes(&history, &entity);
        assert(brush.changed == UINT32_MAX);
        assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    }

    next_brush_frame(&brush);
    brush.active |= 2U;
    brush.changed = frame_brush_light_changes(&history, &entity);
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);

    next_brush_frame(&brush);
    brush.active = 0U;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    assert(!entry->dynamic && fixture_uploads == uploads + 11);
    assert(fixture_dlight_probes == probes + 9);
    assert(fixture_light_rotations == rotations + 11);

    r_framecount += 2;
    /* Advance world history separately: a world gap must not hide a missing
     * brush gap key by independently returning UINT32_MAX. */
    (void)frame_lightmap_world_light_changes();
    ++r_framecount;
    assert(frame_brush_light_changes(&history, &entity) == UINT32_MAX);
    ++r_framecount;
    entity.model = &models[1];
    assert(frame_brush_light_changes(&history, &entity) == UINT32_MAX);
    other = entity;
    ++r_framecount;
    assert(frame_brush_light_changes(&history, &other) == UINT32_MAX);
    fprintf(stderr, "BRUSH_HISTORY_JSON:{\"pass\":true,\"transformAxes\":6,\"identityControls\":3}\n");
}

static void check_rejected_brush_light(void)
{
    const r_native_frame_lightmap_t *entry;
    const msurface_t surface = {{0, 0}, 0, 0, {1, 255, 255, 255}};
    r_native_brush_lights_t brush = {.active = 1U, .pass = 1};
    unsigned i, probes = fixture_dlight_probes;
    unsigned rotations = fixture_light_rotations;
    int uploaded;

    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_contributing_lights = 0U;
    for (i = 0; i < 64; ++i) {
        next_brush_frame(&brush);
        assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush));
        assert(uploaded == (i == 0) && !entry->dynamic);
    }
    assert(fixture_dlight_probes == probes + 1);

    next_brush_frame(&brush);
    ++d_lightstylevalue[1];
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    assert(!entry->dynamic && fixture_dlight_probes == probes + 1);
    assert(!brush.prepared && fixture_light_rotations == rotations + 1);

    ++brush.pass;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && !uploaded);
    assert(!entry->dynamic && fixture_dlight_probes == probes + 2);

    next_brush_frame(&brush);
    brush.changed = 1U;
    fixture_contributing_lights = 1U;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, &brush) && uploaded);
    assert(entry->dynamic && fixture_dlight_probes == probes + 3);
    assert(fixture_light_rotations == rotations + 3);
    r_native_lightmap_lights = cl_dlights;

    fixture_contributing_lights = UINT32_MAX;
}

static void check_rejected_world_light(void)
{
    const r_native_frame_lightmap_t *entry = NULL;
    msurface_t surface = {{0, 0}, 0, 1, {1, 255, 255, 255}};
    unsigned i, uploads = fixture_uploads, probes = fixture_dlight_probes;
    int uploaded;

    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_contributing_lights = 0U;
    r_framecount = 100;
    for (i = 0; i < 64U; ++i) {
        surface.dlightframe = r_framecount;
        assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL));
        assert(uploaded == (i == 0U) && !entry->dynamic);
        assert(entry->light_bits == 1U && entry->frame == r_framecount);
        ++r_framecount;
    }
    assert(fixture_uploads == uploads + 1U && fixture_dlight_probes == probes + 1U);

    fixture_contributing_lights = 1U;
    surface.dlightframe = r_framecount;
    cl_dlights[0].origin[0] += 1.0f;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    assert(entry->dynamic && entry->light_bits == 1U);

    fixture_contributing_lights = 0U;
    ++r_framecount;
    surface.dlightframe = r_framecount;
    cl_dlights[0].origin[0] += 1.0f;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && uploaded);
    assert(!entry->dynamic && entry->light_bits == 1U);
    ++r_framecount;
    surface.dlightframe = r_framecount;
    assert(frame_lightmap_upload(&surface, &entry, &uploaded, NULL) && !uploaded);
    assert(fixture_uploads == uploads + 3U && fixture_dlight_probes == probes + 3U);
    fprintf(stderr, "WORLD_PHANTOM_JSON:{\"pass\":true,\"markedFrames\":64,"
            "\"uploads\":3,\"predicateProbes\":3}\n");
    fixture_contributing_lights = UINT32_MAX;
}

static void check_brush_light_preparation(void)
{
    r_native_brush_lights_t brush = {.active = 1U | (1U << 31)};
    const dlight_t light = {.origin = {4.0f, 8.0f, 12.0f}, .radius = 48.0f, .minlight = 7.0f};
    unsigned rotations = fixture_light_rotations;

    cl_dlights[0] = cl_dlights[31] = light;
    frame_prepare_brush_lights(&brush);
    assert(brush.prepared && r_native_lightmap_lights == brush.lights);
    assert(fixture_light_rotations == rotations + 2);
    assert(brush.lights[0].origin[0] == 6.0f && brush.lights[0].origin[1] == -3.0f);
    assert(brush.lights[31].origin[2] == 9.0f && brush.lights[31].minlight == 7.0f);
    assert(cl_dlights[31].origin[0] == 4.0f && brush.lights[0].radius == 48.0f);
    frame_prepare_brush_lights(&brush);
    assert(fixture_light_rotations == rotations + 2);
    r_native_lightmap_lights = cl_dlights;
}

static unsigned reference_intensity(unsigned shade, const uint8_t *table)
{
    if (table) {
        unsigned grade = shade >> 8;
        return table[grade < VID_GRADES ? grade : VID_GRADES - 1U];
    }
    if (shade <= 4U) return 255U;
    if (shade > 16320U) shade = 16320U;
    return (65280U - shade * 4U + 128U) / 256U;
}

static void check_packing(int columns, int rows, int width, int height)
{
    static const unsigned examples[] = {0, 1, 4, 31, 32, 33, 255, 256, 16320, 16321, 16384, UINT32_MAX};
    unsigned samples[18 * 18];
    uint8_t table[VID_GRADES], output[32 * 32 + 2];
    size_t i;
    int mode, x, y;

    for (i = 0; i < VID_GRADES; ++i) table[i] = (uint8_t)(i * 127U + 37U);
    for (i = 0; i < (size_t)(columns * rows); ++i)
        samples[i] = i < sizeof(examples) / sizeof(examples[0]) ?
                examples[i] : (unsigned)((i * 1297U + rows * 1777U + columns) % 19457U);
    for (mode = 0; mode < 2; ++mode) {
        const uint8_t *transfer = mode ? table : NULL;
        memset(output, 0xd2, sizeof(output));
        frame_lightmap_pack_i8(samples, transfer, output + 1, columns, rows, width, height);
        for (y = 0; y < height; ++y) {
            int source_row = (y < rows ? y : rows - 1) * columns;
            for (x = 0; x < width; ++x) {
                int source_column = x < columns ? x : columns - 1;
                assert(output[1 + y * width + x] ==
                        reference_intensity(samples[source_row + source_column], transfer));
            }
        }
        assert(output[0] == 0xd2);
        for (i = 1 + width * height; i < sizeof(output); ++i)
            assert(output[i] == 0xd2);
    }
}

static void check_fractional_fallback(void)
{
    unsigned sample;
    uint8_t pixel;
    for (sample = 0; sample <= 16324U; ++sample) {
        frame_lightmap_pack_i8(&sample, NULL, &pixel, 1, 1, 1, 1);
        assert(pixel == reference_intensity(sample, NULL));
    }
}

static void fixture_cache_require(int condition, const char *stage)
{
    if (condition) return;
    fprintf(stderr, "CACHE_CONTRACT_MISMATCH stage=%s request=%u frame=%d\n",
            stage, fixture_cache_requests, r_framecount);
    exit(20);
}

static void fixture_cache_frame(msurface_t *surface, uint32_t mask, int advance)
{
    r_framecount += advance;
    /* PRODUCTION_FRAME_RETRY_RESET_INSERTED_HERE */
    surface->dlightframe = mask ? r_framecount : r_framecount - 1;
    if (mask) surface->dlightbits = mask;
}

static void fixture_cache_request(msurface_t *surface,
        const texture_t *material, int expected_upload)
{
    fixture_cache_payload_t wanted;
    const r_native_frame_lightmap_t *entry = NULL;
    int weights[MAXLIGHTMAPS], uploaded = -1, i;
    unsigned before = fixture_uploads;
    for (i = 0; i < MAXLIGHTMAPS; ++i)
        weights[i] = surface->styles[i] == 255 ? 0 : d_lightstylevalue[surface->styles[i]];
    fixture_cache_payload(surface, material, weights, &wanted);
    ++fixture_cache_requests;
    fixture_cache_require(frame_lightmap_upload(surface, material, &entry, &uploaded, NULL), "request");
    fixture_cache_require(entry && entry->surface == surface && entry->address < 64U &&
            !(entry->address & 7U) && entry->read_frame == r_framecount, "entry-identity");
    fixture_cache_require(fixture_gpu_tiles[entry->address / 8U].valid &&
            !memcmp(&wanted, &fixture_gpu_tiles[entry->address / 8U].payload, sizeof(wanted)),
            "retained-tile-inputs");
    fixture_cache_require(uploaded == expected_upload && fixture_uploads == before + (unsigned)uploaded,
            "upload-policy");
    fixture_cache_hits += !uploaded;
    fixture_cache_rebuilds += uploaded;
}

static void check_world_cache_contract(void)
{
    msurface_t surfaces[8];
    static int materials[2];
    const texture_t *a = (const texture_t *)&materials[0];
    const texture_t *b = (const texture_t *)&materials[1];
    const r_native_frame_lightmap_t *entry;
    fixture_cache_payload_t retained;
    unsigned slot, field, i, pass, before, resets;
    int uploaded;

    fixture_cache_contract_mode = 1;
    memset(surfaces, 0, sizeof(surfaces));
    memset(cl_dlights, 0, sizeof(cl_dlights));
    memset(d_lightstylevalue, 0, sizeof(d_lightstylevalue));
    for (i = 0; i < 8; ++i) {
        surfaces[i].styles[0] = 0;
        surfaces[i].styles[1] = 1;
        surfaces[i].styles[2] = 2;
        surfaces[i].styles[3] = 255;
    }
    for (slot = 0; slot < MAX_DLIGHTS; ++slot) {
        cl_dlights[slot].origin[0] = (float)slot;
        cl_dlights[slot].radius = 64.0f;
        cl_dlights[slot].minlight = 8.0f;
    }
    d_lightstylevalue[0] = 256;
    d_lightstylevalue[1] = 264;
    d_lightstylevalue[2] = 528;
    r_framecount = 20;
    r_refdef.ambientlight = 0;
    r_fullbright.value = 0;
    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    d_lightstylevalue[255] = 999;
    d_lightstylevalue[5] = 999;
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    for (i = 0; i < 3; ++i) {
        ++d_lightstylevalue[i];
        fixture_cache_frame(&surfaces[0], 0, 1);
        fixture_cache_request(&surfaces[0], a, 1);
    }
    surfaces[0].styles[3] = 3; /* Equal effective weight is still reusable. */
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    d_lightstylevalue[3] = 128;
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    d_lightstylevalue[7] = d_lightstylevalue[0];
    surfaces[0].styles[0] = 7;
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    d_lightstylevalue[0] += 30;
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    surfaces[0].styles[0] = 0;
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 1);

    for (slot = 0; slot < MAX_DLIGHTS; ++slot) {
        uint32_t mask = 1U << slot;
        fixture_cache_frame(&surfaces[0], mask, 1);
        fixture_cache_request(&surfaces[0], a, 1);
        fixture_cache_request(&surfaces[0], a, 0);
        for (field = 0; field < 5; ++field) {
            float *value = field < 3 ? &cl_dlights[slot].origin[field] :
                    field == 3 ? &cl_dlights[slot].radius : &cl_dlights[slot].minlight;
            *value += 0.25f;
            fixture_cache_frame(&surfaces[0], mask, 1);
            fixture_cache_request(&surfaces[0], a, 1);
        }
        cl_dlights[(slot + 1U) % MAX_DLIGHTS].origin[2] += 0.5f;
        cl_dlights[slot].die += 100;
        cl_dlights[slot].decay += 1;
        ++cl_dlights[slot].key;
        for (i = 0; i < 8; ++i) {
            fixture_cache_frame(&surfaces[0], mask, 1);
            fixture_cache_request(&surfaces[0], a, 0);
        }
        fixture_cache_frame(&surfaces[0], mask, 2);
        fixture_cache_request(&surfaces[0], a, 1);
        fixture_cache_frame(&surfaces[0], mask, 1);
        fixture_cache_request(&surfaces[0], a, 0);
        fixture_cache_frame(&surfaces[0], 0, 1); /* Expiry retains stale surface bits. */
        fixture_cache_request(&surfaces[0], a, 1);
        cl_dlights[slot].radius += 1;
        fixture_cache_frame(&surfaces[0], 0, 1);
        fixture_cache_request(&surfaces[0], a, 0);
    }
    fixture_cache_frame(&surfaces[0], 1U, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    fixture_cache_frame(&surfaces[0], 0x80000001U, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    fixture_cache_frame(&surfaces[0], 0x80000000U, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    fixture_cache_frame(&surfaces[0], 0x80000000U, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    fixture_cache_frame(&surfaces[0], 0x80000001U, 1);
    fixture_cache_request(&surfaces[0], a, 1);

    r_refdef.ambientlight = 7;
    fixture_cache_frame(&surfaces[0], 0x80000001U, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    fixture_cache_request(&surfaces[0], a, 0);
    r_refdef.ambientlight = 0;
    fixture_cache_request(&surfaces[0], a, 1);
    r_fullbright.value = 1;
    fixture_cache_request(&surfaces[0], a, 1);
    r_fullbright.value = 2;
    fixture_cache_request(&surfaces[0], a, 0);
    r_fullbright.value = 0;
    fixture_cache_request(&surfaces[0], a, 1);
    fixture_cache_request(&surfaces[0], b, 1);
    fixture_cache_request(&surfaces[0], b, 0);
    fixture_cache_request(&surfaces[0], a, 1);

    /* All hashes deliberately collide. Track each sampled address, not just
     * the last uploaded payload, across full-table resets and pointer reuse. */
    frame_texture_cache_reset(1, "fixture-base-reset");
    for (pass = 0; pass < 3; ++pass) {
        for (i = 0; i < 5; ++i) {
            fixture_cache_frame(&surfaces[i], 0, 1);
            fixture_cache_request(&surfaces[i], a, pass == 0);
        }
    }
    resets = fixture_resets;
    for (i = 5; i < 8; ++i) {
        fixture_cache_frame(&surfaces[i], 0, 1);
        fixture_cache_request(&surfaces[i], a, 1);
    }
    fixture_cache_require(fixture_resets == resets + 1U, "capacity-reset");
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_request(&surfaces[0], a, 1);
    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_cache_request(&surfaces[0], a, 1);

    entry = &r_native_frame_lightmaps[0];
    memcpy(&retained, &fixture_gpu_tiles[entry->address / 8U].payload, sizeof(retained));
    before = fixture_uploads;
    ++d_lightstylevalue[0];
    fixture_idle_failure = 1;
    fixture_cache_frame(&surfaces[0], 0, 1);
    fixture_cache_require(!frame_lightmap_upload(&surfaces[0], a, &entry, &uploaded, NULL) &&
            !uploaded && r_native_frame_idle_failed, "failed-drain-rejected");
    fixture_cache_require(fixture_uploads == before &&
            !memcmp(&retained, &fixture_gpu_tiles[0].payload, sizeof(retained)), "failed-drain-preserves-tile");
    fixture_cache_require(!frame_lightmap_upload(&surfaces[0], a, &entry, &uploaded, NULL) &&
            fixture_uploads == before, "quarantined-request");
    fixture_idle_failure = r_native_frame_idle_failed = 0;
    frame_texture_cache_reset(1, "fixture-base-reset");
    fixture_cache_request(&surfaces[0], a, 1);
    printf("{\"pass\":true,\"requests\":%u,\"hits\":%u,\"rebuilds\":%u,"
           "\"selectedWordChanges\":160,\"slots\":32,\"idleFailures\":%u,\"idleWaits\":%u,\"resets\":%u}\n",
           fixture_cache_requests, fixture_cache_hits, fixture_cache_rebuilds,
           fixture_idle_failures, fixture_idle_waits, fixture_resets);
}

int main(int argc, char **argv)
{
    int columns, rows;
    uint32_t width = 0U, height = 0U;
    GrLOD_t lod;
    GrAspectRatio_t aspect;

    if (argc == 2 && !strcmp(argv[1], "--cache-contract")) {
        check_world_cache_contract();
        return 0;
    }
    assert(argc == 1);

    check_projected_coordinates();
    check_clamp_boundaries();
    for (columns = 1; columns <= 18; ++columns) {
        for (rows = 1; rows <= 18; ++rows) {
            if (!frame_lightmap_texture_shape(columns, rows, &width, &height,
                        &lod, &aspect))
                return 1;
            check_packing(columns, rows, (int)width, (int)height);
            printf("%d,%d,%lu,%lu,%d,%d\n", columns, rows,
                    (unsigned long)width, (unsigned long)height,
                    (int)lod, (int)aspect);
        }
    }
    if (frame_lightmap_texture_shape(0, 1, &width, &height, &lod, &aspect) ||
        frame_lightmap_texture_shape(1, 0, &width, &height, &lod, &aspect) ||
        frame_lightmap_texture_shape(19, 1, &width, &height, &lod, &aspect) ||
        frame_lightmap_texture_shape(1, 19, &width, &height, &lod, &aspect) ||
        frame_lightmap_texture_shape(1, 1, NULL, &height, &lod, &aspect) ||
        frame_lightmap_texture_shape(1, 1, &width, NULL, &lod, &aspect))
        return 2;
    check_address_bounds();
    check_allocation_recovery();
    check_lightmap_pair(0, 0, 1, 1);
    check_lightmap_pair(1, 0, 1, 1);
    check_lightmap_pair(0, 1, 2, 1);
    check_lightmap_pair(0, 3, 4, 0);
    check_invalid_shape_preserves_cache();
    check_stationary_lights();
    check_rejected_world_light();
    check_stationary_brush();
    check_rejected_brush_light();
    check_brush_light_preparation();
    check_fractional_fallback();
    check_cache_limit_recovery();
    check_memory_pressure_recovery();
    check_unrecoverable_pressure_blocks_frame();
    return 0;
}
