/* SPDX-License-Identifier: GPL-2.0-or-later
 * Production Glide sampler-state helper fixture. It models guTexSource's
 * documented behavior of retaining the previous TMU clamp/filter fields.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <float.h>

#define STRINGIFY_INNER(value) #value
#define STRINGIFY(value) STRINGIFY_INNER(value)
#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "sampler-state fixture failure at line %s: %s\n", \
                STRINGIFY(__LINE__), #condition); \
        exit(1); \
    } \
    ++checks; \
} while (0)

typedef unsigned GrChipID_t;
typedef int GrMipMapId_t;
typedef int GrTextureClampMode_t;
typedef int GrTextureFilterMode_t;
typedef int GrLOD_t;
typedef int GrMipMapMode_t;
typedef int GrAspectRatio_t;
typedef struct {
    uint32_t address;
    int lod, aspect;
} r_native_frame_lightmap_t;
typedef struct {
    GrLOD_t smallLod, largeLod;
    int aspectRatio, format;
    void *data;
} GrTexInfo;
typedef struct {
    GrTexInfo info;
    uint32_t address;
    int lod_dither;
} r_native_world_tail_texture_t;
typedef struct {
    float value;
} test_cvar_t;

enum {
    GR_TMU0 = 0,
    GR_TMU1 = 1,
    GR_MIPMAP_DISABLE = 0,
    GR_MIPMAP_NEAREST = 1,
    GR_MIPMAP_NEAREST_DITHER = 2,
    GR_MIPMAPLEVELMASK_BOTH = 3,
    GR_TEXFMT_INTENSITY_8 = 4,
    GR_TEXTURECLAMP_WRAP = 0,
    GR_TEXTURECLAMP_CLAMP = 1,
    GR_TEXTUREFILTER_POINT_SAMPLED = 0,
    GR_TEXTUREFILTER_BILINEAR = 1,
    GR_NULL_MIPMAP_HANDLE = -1,
    GR_LOD_8 = 8,
    GR_LOD_64 = 64,
    FXFALSE = 0,
    FXTRUE = 1,
    MAX_MIPMAPS_PER_SST = 64
};

static int r_native_frame_tmu0_clamp_known;
static GrTextureClampMode_t r_native_frame_tmu0_s_clamp;
static GrTextureClampMode_t r_native_frame_tmu0_t_clamp;
static int r_native_frame_tmu0_filter_known;
static GrTextureFilterMode_t r_native_frame_tmu0_min_filter;
static GrTextureFilterMode_t r_native_frame_tmu0_mag_filter;
static int r_native_frame_tmu0_lod_bias_known;
static float r_native_frame_tmu0_lod_bias;
static uint32_t r_native_frame_world_tail_count;
static r_native_world_tail_texture_t r_native_frame_world_tail[2];
static unsigned r_native_frame_tmu_count = 1;
static GrMipMapId_t r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
static const r_native_frame_lightmap_t *r_native_frame_bound_lightmap;
static test_cvar_t r_native_bsp_lod_bias = {0.0f};

static GrTextureClampMode_t hw_s_clamp, hw_t_clamp;
static GrTextureFilterMode_t hw_min_filter, hw_mag_filter;
static GrMipMapMode_t hw_mipmap_mode;
static int hw_lod_blend;
static uint32_t clamp_writes, filter_writes, mipmap_writes, bias_writes;
static uint32_t source_writes, gu_source_writes;
static uint32_t last_source_address;
static GrChipID_t last_source_tmu;
static GrMipMapId_t last_gu_handle;
static float last_bias;
static char events[32];
static uint32_t event_count;
static uint32_t checks;

static void event(char value)
{
    CHECK(event_count < sizeof(events));
    events[event_count++] = value;
}

static void grTexClampMode(GrChipID_t tmu, GrTextureClampMode_t s,
        GrTextureClampMode_t t)
{
    CHECK(tmu == GR_TMU0);
    hw_s_clamp = s;
    hw_t_clamp = t;
    ++clamp_writes;
    event('C');
}

static void grTexFilterMode(GrChipID_t tmu, GrTextureFilterMode_t min_filter,
        GrTextureFilterMode_t mag_filter)
{
    CHECK(tmu == GR_TMU0);
    hw_min_filter = min_filter;
    hw_mag_filter = mag_filter;
    ++filter_writes;
    event('F');
}

static void grTexMipMapMode(GrChipID_t tmu, GrMipMapMode_t mode, int lod_blend)
{
    CHECK(tmu == GR_TMU0 && (lod_blend == FXFALSE || lod_blend == FXTRUE));
    hw_mipmap_mode = mode;
    hw_lod_blend = lod_blend;
    ++mipmap_writes;
    event('M');
}

static void grTexLodBiasValue(GrChipID_t tmu, float bias)
{
    CHECK(tmu == GR_TMU0);
    last_bias = bias;
    ++bias_writes;
    event('B');
}

static void grTexSource(GrChipID_t tmu, uint32_t address, uint32_t mask,
        const GrTexInfo *info)
{
    CHECK((tmu == GR_TMU0 || tmu == GR_TMU1) &&
          mask == GR_MIPMAPLEVELMASK_BOTH && info);
    last_source_address = address;
    last_source_tmu = tmu;
    ++source_writes;
    event('S');
}

static void guTexSource(GrMipMapId_t handle)
{
    /* Managed sources restore their allocation's zero LOD bias. */
    last_gu_handle = handle;
    last_bias = 0.0f;
    ++gu_source_writes;
    event('G');
}

/* PRODUCTION_SAMPLER_STATE_HELPERS_INSERTED_HERE */

static void bind_cached_world(GrMipMapId_t handle, int bilinear)
{
    if (r_native_frame_bound_texture != handle) {
        frame_world_texture_source(handle, bilinear);
        r_native_frame_bound_texture = handle;
    } else
        frame_world_texture_sampler(bilinear);
}

static void bind_alias_skin(GrMipMapId_t handle)
{
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
            GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
            GR_TEXTUREFILTER_BILINEAR);
    frame_gu_texture_source(handle);
    r_native_frame_bound_texture = handle;
}

static void check_lightmap_bind_invalidation(void)
{
    r_native_frame_lightmap_t lightmap;
    uint32_t before_gu, before_clamp, before_filter;

    r_native_frame_tmu_count = 1;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    lightmap.address = 0x34000U;
    lightmap.lod = GR_LOD_8;
    lightmap.aspect = 0;
    bind_cached_world(21, 1);
    CHECK(r_native_frame_bound_texture == 21);
    CHECK(hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
          hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
          hw_mag_filter == GR_TEXTUREFILTER_BILINEAR);

    before_filter = filter_writes;
    bind_alias_skin(22);
    CHECK(r_native_frame_bound_texture == 22 &&
          hw_s_clamp == GR_TEXTURECLAMP_CLAMP &&
          hw_t_clamp == GR_TEXTURECLAMP_CLAMP &&
          hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
          hw_mag_filter == GR_TEXTUREFILTER_BILINEAR &&
          filter_writes == before_filter);
    bind_cached_world(21, 1);
    CHECK(r_native_frame_bound_texture == 21 &&
          hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
          hw_t_clamp == GR_TEXTURECLAMP_WRAP &&
          hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
          hw_mag_filter == GR_TEXTUREFILTER_BILINEAR &&
          filter_writes == before_filter);

    before_gu = gu_source_writes;
    before_filter = filter_writes;
    bind_cached_world(21, 0);
    CHECK(r_native_frame_bound_texture == 21 &&
          hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
          hw_t_clamp == GR_TEXTURECLAMP_WRAP &&
          hw_min_filter == GR_TEXTUREFILTER_POINT_SAMPLED &&
          hw_mag_filter == GR_TEXTUREFILTER_POINT_SAMPLED &&
          filter_writes == before_filter + 1 &&
          gu_source_writes == before_gu);
    bind_cached_world(21, 1);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
          hw_mag_filter == GR_TEXTUREFILTER_BILINEAR &&
          filter_writes == before_filter + 2 &&
          gu_source_writes == before_gu);

    before_gu = gu_source_writes;
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    before_filter = filter_writes;
    frame_bind_lightmap(&lightmap);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    CHECK(last_source_tmu == GR_TMU0 && last_source_address == lightmap.address);
    CHECK(hw_s_clamp == GR_TEXTURECLAMP_CLAMP &&
          hw_t_clamp == GR_TEXTURECLAMP_CLAMP);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
          hw_mag_filter == GR_TEXTUREFILTER_BILINEAR &&
          filter_writes == before_filter + 1);

    bind_cached_world(21, 1);
    CHECK(gu_source_writes == before_gu + 1);
    CHECK(r_native_frame_bound_texture == 21);
    CHECK(hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
          hw_t_clamp == GR_TEXTURECLAMP_WRAP);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
          hw_mag_filter == GR_TEXTUREFILTER_BILINEAR &&
          filter_writes == before_filter + 1);
    before_gu = gu_source_writes;
    before_clamp = clamp_writes;
    before_filter = filter_writes;
    bind_cached_world(21, 1);
    CHECK(gu_source_writes == before_gu &&
          clamp_writes == before_clamp && filter_writes == before_filter);

    r_native_frame_tmu_count = 2;
    before_clamp = clamp_writes;
    before_filter = filter_writes;
    frame_bind_lightmap(&lightmap);
    CHECK(last_source_tmu == GR_TMU1);
    CHECK(r_native_frame_bound_texture == 21);
    CHECK(clamp_writes == before_clamp && filter_writes == before_filter);
}

static void check_gu_world_binds(void)
{
    uint32_t before_clamp, before_filter;

    clamp_writes = filter_writes = mipmap_writes = bias_writes = 0;
    source_writes = gu_source_writes = event_count = 0;
    r_native_frame_world_tail_count = 0;
    r_native_frame_tmu_count = 1;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    r_native_bsp_lod_bias.value = -0.5f;
    frame_tmu0_sampler_invalidate();
    hw_s_clamp = GR_TEXTURECLAMP_CLAMP;
    hw_t_clamp = GR_TEXTURECLAMP_CLAMP;
    hw_min_filter = GR_TEXTUREFILTER_BILINEAR;
    hw_mag_filter = GR_TEXTUREFILTER_BILINEAR;

    frame_world_texture_source(12, 1);
    CHECK(last_gu_handle == 12);
    CHECK(hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
           hw_t_clamp == GR_TEXTURECLAMP_WRAP);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
           hw_mag_filter == GR_TEXTUREFILTER_BILINEAR);
    CHECK(clamp_writes == 1 && filter_writes == 1 &&
          last_bias == -0.5f && bias_writes == 1);

    before_clamp = clamp_writes;
    before_filter = filter_writes;
    frame_world_texture_source(12, 1);
    CHECK(gu_source_writes == 2 && last_bias == -0.5f && bias_writes == 2);
    CHECK(clamp_writes == before_clamp && filter_writes == before_filter);

    /* A one-TMU lightmap or alias may switch S/T to CLAMP before the next face. */
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
    before_clamp = clamp_writes;
    before_filter = filter_writes;
    frame_world_texture_source(13, 1);
    CHECK(last_gu_handle == 13);
    CHECK(hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
           hw_t_clamp == GR_TEXTURECLAMP_WRAP);
    CHECK(clamp_writes == before_clamp + 1 &&
           filter_writes == before_filter);

    frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
            GR_TEXTUREFILTER_BILINEAR);
    before_clamp = clamp_writes;
    before_filter = filter_writes;
    frame_world_texture_source(14, 1);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
           hw_mag_filter == GR_TEXTUREFILTER_BILINEAR);
    before_filter = filter_writes;
    frame_world_texture_source(14, 0);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_POINT_SAMPLED &&
           hw_mag_filter == GR_TEXTUREFILTER_POINT_SAMPLED);
    CHECK(clamp_writes == before_clamp &&
           filter_writes == before_filter + 1);
    r_native_bsp_lod_bias.value = 0.0f;
}

static void check_tail_world_binds(void)
{
    uint32_t before_clamp, before_filter, before_source;
    r_native_frame_world_tail_count = 1;
    r_native_frame_world_tail[0].address = 0x123400U;
    r_native_frame_world_tail[0].info.smallLod = GR_LOD_8;
    r_native_frame_world_tail[0].info.largeLod = GR_LOD_64;
    r_native_frame_world_tail[0].info.data = (void *)0;
    r_native_frame_world_tail[0].lod_dither = 1;

    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    before_clamp = clamp_writes;
    before_filter = filter_writes;
    before_source = source_writes;
    r_native_frame_tmu0_lod_bias_known = 0;
    event_count = 0;

    frame_world_texture_source(MAX_MIPMAPS_PER_SST, 1);
    CHECK(hw_mipmap_mode == GR_MIPMAP_NEAREST_DITHER && hw_lod_blend == FXFALSE);
    CHECK(hw_s_clamp == GR_TEXTURECLAMP_WRAP &&
           hw_t_clamp == GR_TEXTURECLAMP_WRAP);
    CHECK(hw_min_filter == GR_TEXTUREFILTER_BILINEAR &&
           hw_mag_filter == GR_TEXTUREFILTER_BILINEAR);
    CHECK(last_bias == 0.0f && last_source_address == 0x123400U);
    CHECK(clamp_writes == before_clamp + 1 &&
           filter_writes == before_filter + 1 &&
           source_writes == before_source + 1);
    CHECK(event_count == 5 && events[0] == 'M' && events[1] == 'C' &&
           events[2] == 'F' && events[3] == 'B' && events[4] == 'S');

    frame_world_texture_source(MAX_MIPMAPS_PER_SST, 1);
    CHECK(clamp_writes == before_clamp + 1 &&
           filter_writes == before_filter + 1);
    CHECK(source_writes == before_source + 2);

    r_native_frame_world_tail[0].lod_dither = 0;
    frame_world_texture_source(MAX_MIPMAPS_PER_SST, 1);
    CHECK(hw_mipmap_mode == GR_MIPMAP_NEAREST && hw_lod_blend == FXFALSE);
}

static void check_context_invalidation(void)
{
    uint32_t before_clamp = clamp_writes;
    uint32_t before_filter = filter_writes;

    frame_tmu0_sampler_invalidate();
    hw_s_clamp = GR_TEXTURECLAMP_WRAP;
    hw_t_clamp = GR_TEXTURECLAMP_WRAP;
    hw_min_filter = GR_TEXTUREFILTER_POINT_SAMPLED;
    hw_mag_filter = GR_TEXTUREFILTER_POINT_SAMPLED;
    frame_world_texture_source(15, 1);
    CHECK(clamp_writes == before_clamp + 1 &&
           filter_writes == before_filter + 1);
}

static void check_world_lod_bias(void)
{
    uint32_t before_bias;
    r_native_frame_world_tail_count = 0;
    r_native_frame_tmu0_lod_bias_known = 0;
    r_native_bsp_lod_bias.value = 0.0f;
    bias_writes = 0;
    frame_world_texture_source(15, 1);
    CHECK(last_bias == 0.0f && bias_writes == 1);

    r_native_bsp_lod_bias.value = -0.5f;
    event_count = 0;
    frame_world_texture_source(16, 1);
    CHECK(last_bias == -0.5f && bias_writes == 2 &&
            events[event_count - 1] == 'B');

    frame_world_texture_source(16, 1);
    CHECK(last_bias == -0.5f && bias_writes == 3);

    r_native_bsp_lod_bias.value = 99.0f;
    frame_world_texture_source(17, 1);
    CHECK(last_bias == 7.75f && bias_writes == 4 &&
            events[event_count - 1] == 'B');

    r_native_bsp_lod_bias.value = -99.0f;
    frame_world_texture_source(18, 1);
    CHECK(last_bias == -8.0f && bias_writes == 5 &&
            events[event_count - 1] == 'B');
    r_native_bsp_lod_bias.value = 0.0f;
    frame_world_texture_source(18, 1);
    CHECK(last_bias == 0.0f && bias_writes == 6 &&
            events[event_count - 1] == 'B');

    r_native_bsp_lod_bias.value = FLT_MAX;
    frame_world_texture_source(18, 1);
    CHECK(last_bias == 7.75f && bias_writes == 7);
    r_native_bsp_lod_bias.value = 0.0f;

    r_native_frame_bound_texture = 18;
    before_bias = bias_writes;
    r_native_bsp_lod_bias.value = 0.25f;
    bind_cached_world(18, 1);
    CHECK(last_bias == 0.25f && bias_writes == before_bias + 1);
    r_native_bsp_lod_bias.value = 0.0f;
    bind_cached_world(18, 1);
    CHECK(last_bias == 0.0f && bias_writes == before_bias + 2);
}

int main(void)
{
    check_lightmap_bind_invalidation();
    check_gu_world_binds();
    check_tail_world_binds();
    check_context_invalidation();
    check_world_lod_bias();
    printf("NATIVE_SAMPLER_STATE_HOST_PASS checks=%lu\n", (unsigned long)checks);
    return 0;
}
