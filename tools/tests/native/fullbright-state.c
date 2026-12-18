/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host Glide-call recorder for the production fullbright state transitions.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int FxBool;
typedef int GrCombineFunction_t;
typedef int GrCombineFactor_t;
typedef int GrCombineLocal_t;
typedef int GrCombineOther_t;
typedef int GrCmpFnc_t;
typedef int GrBlendFnc_t;
typedef int GrChipID_t;
typedef int GrTextureCombineFnc_t;
typedef int GrMipMapMode_t;
typedef int GrTextureClampMode_t;
typedef int GrTextureFilterMode_t;
typedef uint32_t GrMipMapId_t;
typedef int r_native_texture_class_t;
typedef struct { uint32_t width, height; } r_native_world_texture_view_t;

#define FXFALSE 0
#define FXTRUE 1
#define GR_TMU0 0
#define GR_TMU1 1
#define GR_CMP_GREATER 4
#define GR_CMP_EQUAL 2
#define GR_CMP_GEQUAL 6
#define GR_CMP_ALWAYS 7
#define GR_CHROMAKEY_DISABLE 0
#define GR_CHROMAKEY_ENABLE 1
#define GR_BLEND_ONE 1
#define GR_BLEND_ZERO 0
#define GR_BLEND_DST_COLOR 2
#define GR_COMBINE_FUNCTION_SCALE_OTHER 3
#define GR_COMBINE_FUNCTION_LOCAL 4
#define GR_COMBINE_FUNCTION_ZERO 0
#define GR_COMBINE_FACTOR_ONE 1
#define GR_COMBINE_FACTOR_LOCAL 2
#define GR_COMBINE_FACTOR_NONE 0
#define GR_COMBINE_LOCAL_NONE 0
#define GR_COMBINE_LOCAL_ITERATED 1
#define GR_COMBINE_OTHER_TEXTURE 1
#define GR_COMBINE_OTHER_NONE 0
#define GR_TEXTURECOMBINE_DECAL 1
#define GR_MIPMAP_NEAREST 1
#define GR_MIPMAP_NEAREST_DITHER 2
#define GR_MIPMAP_DISABLE 0
#define GR_TEXTURECLAMP_CLAMP 1
#define GR_TEXTUREFILTER_POINT_SAMPLED 1
#define GR_TEXTUREFILTER_BILINEAR 2
#define GR_NULL_MIPMAP_HANDLE ((GrMipMapId_t)-1)
#define GR_MIPMAPLEVELMASK_BOTH 3
#define GR_TEXFMT_P_8 5
#define GR_LOD_256 0
#define GR_LOD_64 2
#define GR_LOD_32 3
#define GR_LOD_8 5
#define GR_ASPECT_1x1 3
#define GR_TEXTURECLAMP_WRAP 0
#define R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT 1
#define R_NATIVE_FULLBRIGHT_P8_SIDE 256U
#define R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE 64U
#define R_NATIVE_WORLD_GRADE_SHADED_COLORS 224U

static uint8_t r_native_frame_texture_pipeline;
static uint32_t r_native_frame_tmu_count = 1U;
static int state_depth_compare, state_depth_mask;
static int state_blend_rgb_src, state_blend_rgb_dst;
static int state_blend_alpha_src, state_blend_alpha_dst;
static int state_alpha_compare, state_alpha_reference;
static int state_alpha_test_calls;
static int state_chromakey_mode;
static int state_tex_combine_zero_tmu1;
static int r_native_frame_tmu0_clamp_known;
static GrTextureClampMode_t r_native_frame_tmu0_s_clamp;
static GrTextureClampMode_t r_native_frame_tmu0_t_clamp;
static int r_native_frame_tmu0_filter_known;
static GrTextureFilterMode_t r_native_frame_tmu0_min_filter;
static GrTextureFilterMode_t r_native_frame_tmu0_mag_filter;
static int state_texture_clamp_s, state_texture_clamp_t;
static int state_texture_filter_min, state_texture_filter_mag;
static int state_mipmap_mode;
static int r_native_frame_tmu0_lod_bias_known;
static int state_call_count;
static int state_texture_combiner_calls, state_alpha_combiner_calls;
static int state_color_combiner_calls, state_color_factor, state_color_local;
static int r_native_frame_fullbright_p8_scratch_in_flight;
static int r_native_frame_fullbright_p8_scratch_lod_dither;
static uint32_t r_native_frame_fullbright_failed_sizes;
static unsigned recovery_drains;
static int wait_failure, reset_failure;

static GrMipMapId_t r_native_frame_fullbright_p8_scratch_mipmap = 77U;
static uint32_t r_native_frame_fullbright_p8_scratch_side;
static uint32_t r_native_frame_arena_generation;
static struct { int glide_open; } r_native_frame_owner;
static int alloc_calls, alloc_failure, alloc_valid;
static int alloc_width, alloc_small_lod, alloc_large_lod;
static float alloc_bias;
static uint8_t r_native_frame_texture_pixels[4];
static int upload_events[4];
static int upload_event_count;

#define EVENT_IDLE 1
#define EVENT_DOWNLOAD 2
#define R_NATIVE_WHITE_BASE_PIPELINE 10U
#define R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE 13U
#define R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE 15U

static int frame_texture_cache_reset(int drain, const char *cause)
{
    if (drain && strcmp(cause, "world-fullbright-allocation-failed") == 0)
        ++recovery_drains;
    if (reset_failure) return 0;
    r_native_frame_fullbright_p8_scratch_side = 0;
    r_native_frame_fullbright_p8_scratch_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_fullbright_p8_scratch_in_flight = 0;
    return 1;
}

static void grSstIdle(void)
{
    if (upload_event_count < 4)
        upload_events[upload_event_count++] = EVENT_IDLE;
}
static int frame_wait_idle(const char *cause)
{
    (void)cause;
    grSstIdle();
    return !wait_failure;
}
static void guTexDownloadMipMap(GrMipMapId_t mipmap, void *pixels,
        void *unused)
{
    (void)unused;
    if (mipmap != r_native_frame_fullbright_p8_scratch_mipmap ||
        pixels != r_native_frame_texture_pixels)
        upload_events[upload_event_count++] = 99;
    else if (upload_event_count < 4)
        upload_events[upload_event_count++] = EVENT_DOWNLOAD;
}

static GrMipMapId_t frame_texture_allocate(r_native_texture_class_t kind,
        int tmu, int lod_mask, int width, int height, int format,
        int mode, int small_lod, int large_lod, int aspect, int clamp_s,
        int clamp_t, int min_filter, int mag_filter, float bias, int trilinear)
{
    ++alloc_calls;
    alloc_width = width;
    alloc_small_lod = small_lod;
    alloc_large_lod = large_lod;
    alloc_bias = bias;
    alloc_valid = kind == R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT &&
        tmu == GR_TMU0 && lod_mask == GR_MIPMAPLEVELMASK_BOTH &&
        width == height && format == GR_TEXFMT_P_8 &&
        mode == GR_MIPMAP_NEAREST && aspect == GR_ASPECT_1x1 &&
        clamp_s == GR_TEXTURECLAMP_WRAP && clamp_t == GR_TEXTURECLAMP_WRAP &&
        min_filter == GR_TEXTUREFILTER_POINT_SAMPLED &&
        mag_filter == GR_TEXTUREFILTER_POINT_SAMPLED && !trilinear;
    return alloc_failure ? GR_NULL_MIPMAP_HANDLE : 100U + (unsigned)alloc_calls;
}

static void Con_DPrintf(const char *format, ...) { (void)format; }

static void grDepthBufferFunction(GrCmpFnc_t value)
{ state_depth_compare = value; ++state_call_count; }
static void grDepthMask(FxBool value)
{ state_depth_mask = value; ++state_call_count; }
static void grAlphaBlendFunction(GrBlendFnc_t a, GrBlendFnc_t b,
        GrBlendFnc_t c, GrBlendFnc_t d)
{ state_blend_rgb_src = a; state_blend_rgb_dst = b;
  state_blend_alpha_src = c; state_blend_alpha_dst = d; ++state_call_count; }
static void grTexCombine(GrChipID_t chip, GrCombineFunction_t a,
        GrCombineFactor_t b, GrCombineFunction_t c, GrCombineFactor_t d,
        FxBool e, FxBool f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f;
  if (chip == GR_TMU1) state_tex_combine_zero_tmu1 = 1;
  ++state_call_count; }
static void guTexCombineFunction(GrChipID_t chip,
        GrTextureCombineFnc_t value)
{ (void)chip; (void)value; ++state_call_count; ++state_texture_combiner_calls; }
static void grColorCombine(GrCombineFunction_t a, GrCombineFactor_t b,
        GrCombineLocal_t c, GrCombineOther_t d, FxBool e)
{ (void)a; (void)d; (void)e; ++state_call_count; ++state_color_combiner_calls;
  state_color_factor = b; state_color_local = c; }
static void grAlphaCombine(GrCombineFunction_t a, GrCombineFactor_t b,
        GrCombineLocal_t c, GrCombineOther_t d, FxBool e)
{ (void)a; (void)b; (void)c; (void)d; (void)e;
  ++state_call_count; ++state_alpha_combiner_calls; }
static void grAlphaTestReferenceValue(int value)
{ state_alpha_reference = value; ++state_call_count; ++state_alpha_test_calls; }
static void grAlphaTestFunction(GrCmpFnc_t value)
{ state_alpha_compare = value; ++state_call_count; ++state_alpha_test_calls; }
static void grChromakeyMode(int mode)
{ state_chromakey_mode = mode; ++state_call_count; }
static void grTexMipMapMode(GrChipID_t chip, GrMipMapMode_t mode, FxBool blend)
{ (void)chip; (void)blend; state_mipmap_mode = mode; ++state_call_count; }
static void grTexClampMode(GrChipID_t chip, GrTextureClampMode_t s,
        GrTextureClampMode_t t)
{ (void)chip; state_texture_clamp_s = s; state_texture_clamp_t = t;
  ++state_call_count; }
static void grTexFilterMode(GrChipID_t chip, GrTextureFilterMode_t min,
        GrTextureFilterMode_t mag)
{ (void)chip; state_texture_filter_min = min;
  state_texture_filter_mag = mag; ++state_call_count; }

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

#define STATE_CHECK(condition) do { \
    if (!(condition)) { \
        printf("FULLBRIGHT_STATE_FAIL=LINE%u\n", (unsigned)__LINE__); \
        return 0; \
    } \
    ++checks; \
} while (0)

static int fullbright_state_fixture(void)
{
    uint32_t checks = 0U;
    int before, texture_calls, alpha_calls, color_calls;
    uint32_t grade_histogram[256] = { 0U };
    const uint8_t grade_texels[] = { 0U, 223U, 224U, 255U, 1U, 239U };
    const uint8_t emissive_texels[] = { 224U, 255U };
    const r_native_world_texture_view_t small = { 64U, 16U };
    const r_native_world_texture_view_t tall = { 16U, 128U };
    const r_native_world_texture_view_t wide = { 128U, 16U };

    STATE_CHECK(frame_world_grade_histogram_add(grade_texels,
        (uint32_t)sizeof(grade_texels), grade_histogram) == 3U);
    STATE_CHECK(grade_histogram[0] == 1U && grade_histogram[1] == 1U &&
        grade_histogram[223] == 1U && grade_histogram[224] == 0U &&
        grade_histogram[255] == 0U);
    STATE_CHECK(frame_world_grade_histogram_add(emissive_texels,
        (uint32_t)sizeof(emissive_texels), grade_histogram) == 0U);
    STATE_CHECK(grade_histogram[224] == 0U && grade_histogram[255] == 0U);
    STATE_CHECK(frame_world_grade_histogram_add(NULL, 1U,
        grade_histogram) == 0U);
    STATE_CHECK(frame_world_grade_histogram_add(grade_texels, 1U,
        NULL) == 0U);

    r_native_frame_texture_pipeline = 0U;
    state_depth_mask = -1;
    state_depth_compare = 0;
    state_alpha_compare = 0;
    state_alpha_reference = -1;
    state_blend_rgb_src = state_blend_rgb_dst = -1;
    state_blend_alpha_src = state_blend_alpha_dst = -1;
    state_call_count = 0;
    frame_use_fullbright_pipeline(0, 0);
    STATE_CHECK(r_native_frame_texture_pipeline == 7U &&
        state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE);
    STATE_CHECK(state_alpha_compare == GR_CMP_GREATER &&
        state_alpha_reference == 0 &&
        state_chromakey_mode == GR_CHROMAKEY_DISABLE);
    STATE_CHECK(state_blend_rgb_src == GR_BLEND_ONE &&
        state_blend_rgb_dst == GR_BLEND_ZERO &&
        state_blend_alpha_src == GR_BLEND_ONE &&
        state_blend_alpha_dst == GR_BLEND_ZERO);
    before = state_call_count;
    frame_use_fullbright_pipeline(0, 0);
    STATE_CHECK(state_call_count == before);

    frame_use_textured_pipeline(0);
    STATE_CHECK(r_native_frame_texture_pipeline == 1U &&
        state_depth_compare == GR_CMP_GREATER && state_depth_mask == FXTRUE);
    STATE_CHECK(state_alpha_compare == GR_CMP_GREATER &&
        state_blend_rgb_src == GR_BLEND_ONE &&
        state_blend_rgb_dst == GR_BLEND_ZERO);
    texture_calls = state_texture_combiner_calls;
    alpha_calls = state_alpha_combiner_calls;
    frame_use_single_tmu_lightmap_pipeline();
    STATE_CHECK(r_native_frame_texture_pipeline == 3U &&
        state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE &&
        state_alpha_compare == GR_CMP_ALWAYS &&
        state_blend_rgb_src == GR_BLEND_DST_COLOR &&
        state_blend_rgb_dst == GR_BLEND_ZERO);
    frame_use_textured_pipeline(0);
    STATE_CHECK(state_texture_combiner_calls == texture_calls &&
        state_alpha_combiner_calls == alpha_calls);
    STATE_CHECK(r_native_frame_texture_pipeline == 1U &&
        state_depth_compare == GR_CMP_GREATER && state_depth_mask == FXTRUE &&
        state_alpha_compare == GR_CMP_GREATER && state_alpha_reference == 0);
    r_native_frame_texture_pipeline = 255U;
    frame_use_single_tmu_lightmap_pipeline();
    STATE_CHECK(state_texture_combiner_calls == texture_calls + 1 &&
        state_alpha_combiner_calls == alpha_calls + 1);
    frame_use_textured_pipeline(0);
    frame_use_alias_pipeline();
    STATE_CHECK(r_native_frame_texture_pipeline == 5U &&
        state_depth_compare == GR_CMP_GEQUAL && state_depth_mask == FXTRUE &&
        state_mipmap_mode == GR_MIPMAP_DISABLE && state_alpha_compare == GR_CMP_ALWAYS);
    frame_use_fullbright_pipeline(0, 0);
    frame_use_alias_pipeline();
    STATE_CHECK(r_native_frame_texture_pipeline == 5U &&
        state_depth_compare == GR_CMP_GEQUAL && state_depth_mask == FXTRUE &&
        state_texture_clamp_s == GR_TEXTURECLAMP_CLAMP &&
        state_texture_clamp_t == GR_TEXTURECLAMP_CLAMP &&
        state_texture_filter_min == GR_TEXTUREFILTER_BILINEAR &&
        state_texture_filter_mag == GR_TEXTUREFILTER_BILINEAR);
    before = state_call_count;
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
            GR_TEXTUREFILTER_BILINEAR);
    STATE_CHECK(state_call_count == before);
    frame_tmu0_sampler_invalidate();
    before = state_call_count;
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    STATE_CHECK(state_call_count == before + 2);
    frame_use_textured_pipeline(0);
    STATE_CHECK(state_texture_filter_min == GR_TEXTUREFILTER_POINT_SAMPLED &&
        state_texture_filter_mag == GR_TEXTUREFILTER_POINT_SAMPLED &&
        state_mipmap_mode == GR_MIPMAP_NEAREST);

    r_native_frame_texture_pipeline = 0U;
    r_native_frame_tmu_count = 2U;
    state_tex_combine_zero_tmu1 = 0;
    frame_use_fullbright_pipeline(0, 0);
    STATE_CHECK(state_tex_combine_zero_tmu1 == 1 &&
        state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE);
    frame_use_textured_pipeline(1);
    STATE_CHECK(r_native_frame_texture_pipeline == 2U &&
        state_depth_compare == GR_CMP_GREATER && state_depth_mask == FXTRUE);
    frame_use_fullbright_pipeline(0, 1);
    frame_use_textured_pipeline_mode(1, 0, 0, 1);
    STATE_CHECK(r_native_frame_texture_pipeline == R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE &&
        state_depth_compare == GR_CMP_GEQUAL && state_depth_mask == FXTRUE &&
        state_alpha_compare == GR_CMP_GREATER && state_alpha_reference == 0);

    r_native_frame_texture_pipeline = 0U;
    state_chromakey_mode = GR_CHROMAKEY_DISABLE;
    frame_use_fullbright_pipeline(1, 0);
    STATE_CHECK(r_native_frame_texture_pipeline == 8U &&
        state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE &&
        state_chromakey_mode == GR_CHROMAKEY_ENABLE &&
        state_alpha_compare == GR_CMP_ALWAYS);
    before = state_call_count;
    frame_use_fullbright_pipeline(1, 0);
    STATE_CHECK(state_call_count == before);
    frame_use_textured_pipeline(0);
    STATE_CHECK(r_native_frame_texture_pipeline == 1U &&
        state_chromakey_mode == GR_CHROMAKEY_DISABLE &&
        state_alpha_compare == GR_CMP_GREATER);

    frame_use_alias_pipeline();
    frame_use_fullbright_pipeline(0, 1);
    STATE_CHECK(r_native_frame_texture_pipeline == 9U &&
        state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE &&
        state_chromakey_mode == GR_CHROMAKEY_DISABLE &&
        state_alpha_compare == GR_CMP_GREATER && state_alpha_reference == 127);
    before = state_call_count;
    frame_use_fullbright_pipeline(0, 1);
    STATE_CHECK(state_call_count == before);
    frame_use_alias_pipeline();
    STATE_CHECK(r_native_frame_texture_pipeline == 5U &&
        state_depth_compare == GR_CMP_GEQUAL && state_depth_mask == FXTRUE &&
        state_alpha_compare == GR_CMP_ALWAYS);
    frame_use_textured_pipeline(0);
    STATE_CHECK(state_depth_compare == GR_CMP_GREATER &&
        state_alpha_compare == GR_CMP_GREATER && state_alpha_reference == 0);

    r_native_frame_tmu_count = 1U;
    frame_use_textured_pipeline_mode(0, 0, 1, 0);
    STATE_CHECK(r_native_frame_texture_pipeline == R_NATIVE_WHITE_BASE_PIPELINE &&
        state_color_factor == GR_COMBINE_FACTOR_ONE &&
        state_color_local == GR_COMBINE_LOCAL_NONE &&
        state_alpha_compare == GR_CMP_GREATER && state_alpha_reference == 0);
    color_calls = state_color_combiner_calls;
    texture_calls = state_texture_combiner_calls;
    alpha_calls = state_alpha_combiner_calls;
    frame_use_single_tmu_lightmap_pipeline();
    STATE_CHECK(r_native_frame_texture_pipeline == 3U &&
        state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE &&
        state_blend_rgb_src == GR_BLEND_DST_COLOR && state_alpha_compare == GR_CMP_ALWAYS);
    frame_use_textured_pipeline_mode(0, 0, 1, 0);
    STATE_CHECK(state_color_combiner_calls == color_calls &&
        state_texture_combiner_calls == texture_calls &&
        state_alpha_combiner_calls == alpha_calls);
    STATE_CHECK(state_depth_compare == GR_CMP_GREATER && state_depth_mask == FXTRUE &&
        state_blend_rgb_src == GR_BLEND_ONE && state_alpha_compare == GR_CMP_GREATER);

    frame_use_fullbright_pipeline(0, 1);
    before = state_alpha_test_calls;
    frame_use_textured_pipeline_mode(0, 0, 1, 1);
    STATE_CHECK(r_native_frame_texture_pipeline == R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE &&
        state_depth_compare == GR_CMP_GEQUAL && state_depth_mask == FXTRUE &&
        state_alpha_compare == GR_CMP_ALWAYS && state_alpha_test_calls == before + 1);
    before = state_alpha_test_calls;
    frame_use_single_tmu_lightmap_pipeline();
    STATE_CHECK(state_depth_compare == GR_CMP_EQUAL && state_depth_mask == FXFALSE &&
        state_blend_rgb_src == GR_BLEND_DST_COLOR && state_alpha_compare == GR_CMP_ALWAYS &&
        state_alpha_test_calls == before);
    frame_use_textured_pipeline_mode(0, 0, 1, 1);
    STATE_CHECK(state_depth_compare == GR_CMP_GEQUAL && state_depth_mask == FXTRUE &&
        state_alpha_compare == GR_CMP_ALWAYS && state_alpha_test_calls == before);
    frame_use_textured_pipeline(0);
    STATE_CHECK(state_color_factor == GR_COMBINE_FACTOR_LOCAL &&
        state_color_local == GR_COMBINE_LOCAL_ITERATED &&
        state_alpha_compare == GR_CMP_GREATER && state_alpha_reference == 0 &&
        state_alpha_test_calls == before + 2);

    upload_event_count = 0;
    r_native_frame_fullbright_p8_scratch_in_flight = 0;
    STATE_CHECK(frame_world_fullbright_p8_download());
    STATE_CHECK(upload_event_count == 1 &&
        upload_events[0] == EVENT_DOWNLOAD);
    STATE_CHECK(!r_native_frame_fullbright_p8_scratch_in_flight);

    upload_event_count = 0;
    r_native_frame_fullbright_p8_scratch_in_flight = 1;
    STATE_CHECK(frame_world_fullbright_p8_download());
    STATE_CHECK(upload_event_count == 2 &&
        upload_events[0] == EVENT_IDLE &&
        upload_events[1] == EVENT_DOWNLOAD);
    STATE_CHECK(!r_native_frame_fullbright_p8_scratch_in_flight);

    STATE_CHECK(frame_p8_fullbright_side_for_view(&small) == 64U);
    STATE_CHECK(frame_p8_fullbright_side_for_view(&tall) == 256U);
    STATE_CHECK(frame_p8_fullbright_side_for_view(&wide) == 256U);
    r_native_frame_fullbright_p8_scratch_mipmap = GR_NULL_MIPMAP_HANDLE;
    STATE_CHECK(!frame_p8_fullbright_scratch_allocate(64U, 0) && !alloc_calls);
    r_native_frame_owner.glide_open = 1;
    STATE_CHECK(frame_p8_fullbright_scratch_allocate(64U, 0) &&
        alloc_calls == 1 && alloc_valid && alloc_width == 64 &&
        alloc_small_lod == GR_LOD_8 && alloc_large_lod == GR_LOD_64 &&
        alloc_bias == 2.0f && r_native_frame_fullbright_p8_scratch_mipmap == 101U);
    r_native_frame_fullbright_p8_scratch_in_flight = 1;
    STATE_CHECK(frame_p8_fullbright_scratch_allocate(64U, 0) && alloc_calls == 1 &&
        r_native_frame_fullbright_p8_scratch_in_flight);
    alloc_failure = 1;
    STATE_CHECK(!frame_p8_fullbright_scratch_allocate(256U, 0) && alloc_calls == 2 &&
        r_native_frame_fullbright_p8_scratch_side == 64U &&
        r_native_frame_fullbright_p8_scratch_mipmap == 101U &&
        r_native_frame_fullbright_p8_scratch_in_flight);
    alloc_failure = 0;
    STATE_CHECK(frame_p8_fullbright_scratch_allocate(256U, 0) &&
        alloc_calls == 3 && alloc_valid && alloc_width == 256 &&
        alloc_small_lod == GR_LOD_32 && alloc_large_lod == GR_LOD_256 &&
        alloc_bias == 0.0f && r_native_frame_fullbright_p8_scratch_mipmap == 103U &&
        !r_native_frame_fullbright_p8_scratch_in_flight);
    STATE_CHECK(frame_p8_fullbright_side_for_view(&small) == 256U);
    STATE_CHECK(frame_p8_fullbright_scratch_allocate(64U, 0) && alloc_calls == 3 &&
        r_native_frame_fullbright_p8_scratch_mipmap == 103U);
    alloc_failure = 1;
    frame_p8_fullbright_recover(256U, 0);
    STATE_CHECK(recovery_drains == 1 && alloc_calls == 4 &&
        frame_p8_fullbright_size_blocked(256U) &&
        !frame_p8_fullbright_size_blocked(64U));
    alloc_failure = 0;
    STATE_CHECK(frame_p8_fullbright_scratch_allocate(64U, 0) && alloc_calls == 5 &&
        frame_p8_fullbright_size_blocked(256U));
    alloc_failure = 1;
    frame_p8_fullbright_recover(64U, 0);
    STATE_CHECK(recovery_drains == 2 && alloc_calls == 6 &&
        frame_p8_fullbright_size_blocked(64U) && frame_p8_fullbright_size_blocked(256U));

    /* Match the production frame entry before requesting either size again. */
    r_native_frame_fullbright_failed_sizes = 0U;
    STATE_CHECK(!frame_p8_fullbright_size_blocked(64U) &&
        !frame_p8_fullbright_size_blocked(256U));
    alloc_failure = 0;
    frame_p8_fullbright_recover(256U, 0);
    STATE_CHECK(recovery_drains == 3 && alloc_calls == 7 &&
        r_native_frame_fullbright_p8_scratch_side == 256U &&
        !frame_p8_fullbright_size_blocked(256U));
    alloc_failure = 1;
    frame_p8_fullbright_recover(64U, 0);
    STATE_CHECK(recovery_drains == 4 && alloc_calls == 8 &&
        frame_p8_fullbright_size_blocked(64U) &&
        !frame_p8_fullbright_size_blocked(256U));
    alloc_failure = 0;
    STATE_CHECK(frame_p8_fullbright_scratch_allocate(256U, 0) && alloc_calls == 9 &&
        !frame_p8_fullbright_size_blocked(64U));
    upload_event_count = 0;
    r_native_frame_fullbright_p8_scratch_in_flight = 1;
    wait_failure = 1;
    STATE_CHECK(!frame_world_fullbright_p8_download());
    STATE_CHECK(upload_event_count == 1 && upload_events[0] == EVENT_IDLE &&
        r_native_frame_fullbright_p8_scratch_in_flight);
    wait_failure = 0;
    STATE_CHECK(frame_world_fullbright_p8_download());
    STATE_CHECK(upload_event_count == 3 && upload_events[1] == EVENT_IDLE &&
        upload_events[2] == EVENT_DOWNLOAD && !r_native_frame_fullbright_p8_scratch_in_flight);
    reset_failure = 1;
    before = alloc_calls;
    STATE_CHECK(!frame_p8_fullbright_recover(256U, 0));
    STATE_CHECK(alloc_calls == before && r_native_frame_fullbright_p8_scratch_mipmap != GR_NULL_MIPMAP_HANDLE);
    reset_failure = 0;
    printf("FULLBRIGHT_STATE_PASS CHECKS=%u\n", (unsigned)checks);
    return 1;
}

int main(void)
{
    return fullbright_state_fixture() ? 0 : 1;
}

#undef STATE_CHECK
