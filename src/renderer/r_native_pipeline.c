/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned SST-1 pipeline-mode state: per-draw-class texture, colour, alpha and
 * depth setup. Moved verbatim from r_native_frame.c (NB-16 pipeline seam).
 */
#include "quakedef.h"
#include "renderer/r_native_pipeline.h"
#include "renderer/r_native_tmu0_sampler.h"

uint8_t r_native_frame_texture_pipeline;

void frame_use_textured_pipeline_mode(int lightmapped, int opaque_alias,
        int white_base, int opaque_lightmap_base)
{
    uint8_t pipeline;
    int keep_single_tmu_combiners = !lightmapped &&
            r_native_frame_tmu_count == 1U &&
            r_native_frame_texture_pipeline == 3U;
    if (opaque_alias) pipeline = 5U;
    else if (lightmapped) pipeline = opaque_lightmap_base ? R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE : 2U;
    else if (opaque_lightmap_base) pipeline = R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE;
    else pipeline = white_base ? R_NATIVE_WHITE_BASE_PIPELINE : 1U;
    if (r_native_frame_texture_pipeline == pipeline) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    /* Pipeline changes establish a conservative point-sampling baseline.
     * The BSP source binder selects bilinear filtering for diffuse surfaces;
     * alias skins also use bilinear magnification after SST-1 resampling.
     * Skip the base/lightmap toggle used for every one-TMU triangle. */
    if (opaque_alias) {
        grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
        frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
                GR_TEXTURECLAMP_CLAMP);
        frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
                GR_TEXTUREFILTER_BILINEAR);
    } else if (r_native_frame_texture_pipeline != 1U &&
        r_native_frame_texture_pipeline != 2U &&
        r_native_frame_texture_pipeline != 3U &&
        r_native_frame_texture_pipeline != R_NATIVE_WHITE_BASE_PIPELINE &&
        r_native_frame_texture_pipeline != R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE &&
        r_native_frame_texture_pipeline != R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE) {
        grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);
        frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
                GR_TEXTUREFILTER_POINT_SAMPLED);
    }
    /* Opaque world faces resolve equal depth in the same draw order, including
     * fullbright/no-lightdata views. The two-pass base must acquire that depth
     * before applying its lightmap; alias spans also overwrite depth ties. */
    grDepthBufferFunction(opaque_alias || opaque_lightmap_base ? GR_CMP_GEQUAL : GR_CMP_GREATER);
    grDepthMask(FXTRUE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    if (lightmapped) {
        guTexCombineFunction(GR_TMU1, GR_TEXTURECOMBINE_DECAL);
        grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_SCALE_OTHER,
                GR_COMBINE_FACTOR_LOCAL, GR_COMBINE_FUNCTION_LOCAL,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    } else {
        if (r_native_frame_tmu_count >= 2U)
            grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                    GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                    GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        if (!keep_single_tmu_combiners)
            guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
        /* A one-TMU lightmapped face applies all lighting in the second
         * pass. Both passes can use the texture color directly. */
        if (!white_base || !keep_single_tmu_combiners)
            grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER,
                    white_base ? GR_COMBINE_FACTOR_ONE : GR_COMBINE_FACTOR_LOCAL,
                    white_base ? GR_COMBINE_LOCAL_NONE : GR_COMBINE_LOCAL_ITERATED,
                    GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    }
    if (!keep_single_tmu_combiners)
        grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    if (opaque_alias || pipeline == R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE) {
        /* The opaque one-TMU base uses P8 or RGB565. Its I8 lightmap
         * leaves alpha testing disabled on the return to the base pass. */
        if (r_native_frame_texture_pipeline != 3U)
            grAlphaTestFunction(GR_CMP_ALWAYS);
    } else {
        grAlphaTestReferenceValue(0);
        grAlphaTestFunction(GR_CMP_GREATER);
    }
    r_native_frame_texture_pipeline = pipeline;
}

void frame_use_textured_pipeline(int lightmapped)
{
    frame_use_textured_pipeline_mode(lightmapped, 0, 0, 0);
}

void frame_use_masked_light_pipeline(void)
{
    if (r_native_frame_texture_pipeline == R_NATIVE_MASKED_LIGHT_PIPELINE) return;
    frame_use_textured_pipeline(0);
    grTexDownloadTable(GR_TMU0, GR_TEXTABLE_PALETTE, &r_native_frame_masked_palette);
    grConstantColorValue(0x00ffffffU);
    grAlphaControlsITRGBLighting(FXTRUE);
    r_native_frame_texture_pipeline = R_NATIVE_MASKED_LIGHT_PIPELINE;
}

/* Draw only opaque palette indices 224..255 over the already-lit base pass.
 * Equal depth keeps the mask aligned without a second depth write. ARGB1555
 * and AP88 use texture alpha. Separate P8 masks use framebuffer chromakey. */
void frame_use_fullbright_pipeline(int paletted, int packed)
{
    uint8_t pipeline = packed ? 9U : (paletted ? 8U : 7U);
    if (r_native_frame_texture_pipeline == pipeline) return;
    grDepthBufferFunction(GR_CMP_EQUAL);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    if (r_native_frame_tmu_count >= 2U)
        grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaTestReferenceValue(packed ? 127U : 0U);
    if (paletted) {
        grChromakeyMode(GR_CHROMAKEY_ENABLE);
        grAlphaTestFunction(GR_CMP_ALWAYS);
    } else {
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
        grAlphaTestFunction(GR_CMP_GREATER);
    }
    r_native_frame_texture_pipeline = pipeline;
}

void frame_use_sky_pipeline(void)
{
    if (r_native_frame_texture_pipeline == 6U) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    grDepthBufferFunction(GR_CMP_GREATER);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    if (r_native_frame_tmu_count >= 2U)
        grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_LOCAL,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    r_native_frame_texture_pipeline = 6U;
}

void frame_use_single_tmu_lightmap_pipeline(void)
{
    int white_base = r_native_frame_texture_pipeline == R_NATIVE_WHITE_BASE_PIPELINE ||
            r_native_frame_texture_pipeline == R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE;
    int keep_single_tmu_combiners = r_native_frame_tmu_count == 1U &&
            (r_native_frame_texture_pipeline == 1U || white_base);
    if (r_native_frame_texture_pipeline == 3U) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    grDepthBufferFunction(GR_CMP_EQUAL);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_DST_COLOR, GR_BLEND_ZERO,
            GR_BLEND_ZERO, GR_BLEND_ONE);
    /* The one-TMU base pass uses the same TMU and alpha combiners.
     * Both Glide texture binding APIs retain those combine settings. */
    if (!keep_single_tmu_combiners)
        guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    if (!white_base)
        grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    if (!keep_single_tmu_combiners)
        grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    if (r_native_frame_texture_pipeline != R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE)
        grAlphaTestFunction(GR_CMP_ALWAYS);
    r_native_frame_texture_pipeline = 3U;
}

void frame_use_flat_pipeline(int particles)
{
    unsigned int pipeline = particles ? R_NATIVE_PARTICLE_PIPELINE : 0U;
    if (r_native_frame_texture_pipeline == pipeline) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    /* Quake's particle spans overwrite pixels at equal depth. */
    grDepthBufferFunction(particles ? GR_CMP_GEQUAL : GR_CMP_GREATER);
    grDepthMask(FXTRUE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    r_native_frame_texture_pipeline = pipeline;
}

void frame_use_alias_pipeline(void)
{
    frame_use_textured_pipeline_mode(0, 1, 0, 0);
}
