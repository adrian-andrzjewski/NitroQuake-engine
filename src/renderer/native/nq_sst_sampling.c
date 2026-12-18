/* SPDX-License-Identifier: GPL-2.0-or-later
 * SST-1 textured-rect dispatch. S/T starts are raw signed 14.18 values;
 * perspective-correct W is held at 1/W = 1.0.
 */
#include "nq_sst_sampling.h"

#define NQ_SMP_TRIANGLE 0x080U
#define NQ_SMP_FBZCOLORPATH 0x104U
#define NQ_SMP_NOPCMD 0x120U
#define NQ_SMP_FBZMODE 0x110U
#define NQ_SMP_LFBMODE 0x114U
#define NQ_SMP_CLIP_LR 0x118U
#define NQ_SMP_CLIP_Y 0x11cU
#define NQ_SMP_TEXTUREMODE 0x300U
#define NQ_SMP_FORMAT_MASK (15U << 8)
#define NQ_SMP_TLOD 0x304U
#define NQ_SMP_TDETAIL 0x308U
#define NQ_SMP_TEXBASE 0x30cU
#define NQ_SMP_S 0x034U
#define NQ_SMP_T 0x038U
#define NQ_SMP_W 0x03cU
#define NQ_SMP_DSDX 0x054U
#define NQ_SMP_DTDX 0x058U
#define NQ_SMP_DWDX 0x05cU
#define NQ_SMP_DSDY 0x074U
#define NQ_SMP_DTDY 0x078U
#define NQ_SMP_DWDY 0x07cU

#define NQ_SMP_RGB565 (10U << 8)
#define NQ_SMP_ARGB1555 (11U << 8)
#define NQ_SMP_I8 (3U << 8)
#define NQ_SMP_TC_REPLACE ((1U << 12) | (1U << 18))
#define NQ_SMP_TCA_REPLACE ((1U << 21) | (1U << 27))
#define NQ_SMP_TMINFILTER (1U << 1)
#define NQ_SMP_TMAGFILTER (1U << 2)
#define NQ_SMP_RGBSEL_TREXOUT 1U
#define NQ_SMP_ENTEXTUREMAP (1U << 27)
#define NQ_SMP_RGBWRMASK (1U << 9)
#define NQ_SMP_ENDITHER (1U << 8)
#define NQ_SMP_W_ONE (1U << 30)

static int write(const nq_sst_io_t *io, uint32_t reg, uint32_t value)
{
    return io->write32(io->context, reg, value) ? -1 : 0;
}

nq_sst_result_t NQ_SST_SamplingDefault(nq_sst_sampling_t *state,
                                       uint32_t base_word, uint32_t lod,
                                       int bilinear)
{
    if (!state || base_word > NQ_SST_TEXBASE_MAX_2MIB_WORD || lod > 8U ||
        (bilinear != 0 && bilinear != 1)) return NQ_SST_INVALID;
    state->base_word = base_word;
    state->lod = lod;
    /* LOD min/max are raw 4.2 fields. DOSBox-X treats min=8 as a disabled
     * TMU. For the uniform LOD8 mip, keep min=7.75 and select 8 using one
     * full texture period per pixel. No LOD7 texels are sampled. */
    state->tLOD = lod == 8U ? 0x81fU : (lod << 2) | (lod << 8);
    state->textureMode = NQ_SMP_RGB565 | NQ_SMP_TC_REPLACE |
                         NQ_SMP_TCA_REPLACE |
                         (bilinear ? NQ_SMP_TMINFILTER | NQ_SMP_TMAGFILTER : 0U);
    state->dsdx = lod == 8U ? 256U << 18 : 0U;
    state->dtdx = 0U;
    state->dsdy = 0U;
    state->dtdy = 0U;
    state->bilinear = bilinear;
    state->dither = 1;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_SamplingSetGeometry(nq_sst_sampling_t *state,
                                           uint32_t width, uint32_t height)
{
    uint32_t geometry;
    if (!state) return NQ_SST_INVALID;
    if (NQ_SST_TextureGeometryBits16(width, height, &geometry) != NQ_TEX_OK)
        return NQ_SST_INVALID;
    state->tLOD = (state->tLOD & ~NQ_SST_TLOD_GEOMETRY_MASK) | geometry;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_SamplingSetClamp(nq_sst_sampling_t *state,
                                        int clamp_s, int clamp_t)
{
    if (!state || (clamp_s != 0 && clamp_s != 1) ||
        (clamp_t != 0 && clamp_t != 1)) return NQ_SST_INVALID;
    state->textureMode &= ~(NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T);
    if (clamp_s) state->textureMode |= NQ_SST_TEXTURE_CLAMP_S;
    if (clamp_t) state->textureMode |= NQ_SST_TEXTURE_CLAMP_T;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_SamplingSetFormat(nq_sst_sampling_t *state,
                                         nq_tex_format_t format)
{
    uint32_t hw_format;
    if (!state) return NQ_SST_INVALID;
    if (format == NQ_TEX_RGB565) hw_format = NQ_SMP_RGB565;
    else if (format == NQ_TEX_ARGB1555) hw_format = NQ_SMP_ARGB1555;
    else if (format == NQ_TEX_I8) hw_format = NQ_SMP_I8;
    else return NQ_SST_UNSUPPORTED;
    state->textureMode = (state->textureMode & ~NQ_SMP_FORMAT_MASK) | hw_format;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_SamplingSetDither(nq_sst_sampling_t *state,
                                         int enabled)
{
    if (!state || (enabled != 0 && enabled != 1)) return NQ_SST_INVALID;
    state->dither = enabled;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_SamplingSetPerspective(nq_sst_sampling_t *state,
                                              int enabled)
{
    if (!state || (enabled != 0 && enabled != 1)) return NQ_SST_INVALID;
    if (enabled) state->textureMode |= NQ_SST_TEXTURE_PERSPECTIVE;
    else state->textureMode &= ~NQ_SST_TEXTURE_PERSPECTIVE;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_TexturedRect(const nq_sst_io_t *io, uint32_t read_budget,
    const nq_sst_sampling_t *state, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t s_start_14_18,
    uint32_t t_start_14_18)
{
    nq_sst_result_t result;
    uint32_t xl, xr, yt, yb, i;
    static const uint32_t tri_v[2][6] = {
        {0U,1U, 2U,3U, 4U,5U},
        {2U,3U, 10U,11U, 8U,9U}
    };
    static const uint32_t tri_cmd[2] = {0U, 0x80000000U};
    uint32_t vertices[12];
    if (!io || !io->write32 || !io->read32 || !state ||
        (state->bilinear != 0 && state->bilinear != 1) ||
        (state->dither != 0 && state->dither != 1))
        return NQ_SST_INVALID;
    if (state->base_word > NQ_SST_TEXBASE_MAX_2MIB_WORD || left >= right || top >= bottom ||
        right > 640U || bottom > 480U)
        return NQ_SST_INVALID;
    result = NQ_SST_Drain(io, read_budget, 0);
    if (result != NQ_SST_OK) return result;
    xl = left * 16U; yt = top * 16U;
    xr = right * 16U; yb = bottom * 16U;
    vertices[0] = xl; vertices[1] = yt;
    vertices[2] = xr; vertices[3] = yt;
    vertices[4] = xl; vertices[5] = yb;
    vertices[6] = xr; vertices[7] = yt;
    vertices[8] = xr; vertices[9] = yb;
    vertices[10] = xl; vertices[11] = yb;
    if (write(io, NQ_SMP_FBZMODE, NQ_SMP_RGBWRMASK |
              (state->dither ? NQ_SMP_ENDITHER : 0U)) ||
        write(io, NQ_SMP_LFBMODE, 0U) ||
        write(io, NQ_SMP_CLIP_LR, (left << 16) | right) ||
        write(io, NQ_SMP_CLIP_Y, (top << 16) | bottom) ||
        /* SST-1 requires a NOP before changing fbzColorPath.textureEnable. */
        write(io, NQ_SMP_NOPCMD, 0U) ||
        write(io, NQ_SMP_FBZCOLORPATH, NQ_SMP_RGBSEL_TREXOUT | NQ_SMP_ENTEXTUREMAP) ||
        write(io, NQ_SMP_TEXTUREMODE, state->textureMode) ||
        write(io, NQ_SMP_TLOD, state->tLOD) ||
        write(io, NQ_SMP_TDETAIL, 0U) ||
        write(io, NQ_SMP_TEXBASE, state->base_word) ||
        write(io, NQ_SMP_S, s_start_14_18) ||
        write(io, NQ_SMP_T, t_start_14_18) ||
        write(io, NQ_SMP_W, NQ_SMP_W_ONE) ||
        write(io, NQ_SMP_DSDX, state->dsdx) ||
        write(io, NQ_SMP_DTDX, state->dtdx) ||
        write(io, NQ_SMP_DWDX, 0U) || write(io, NQ_SMP_DSDY, state->dsdy) ||
        write(io, NQ_SMP_DTDY, state->dtdy) || write(io, NQ_SMP_DWDY, 0U)) {
        return NQ_SST_IO_ERROR;
    }
    for (i = 0; i < 2U; ++i) {
        if (write(io, 0x008U, vertices[tri_v[i][0]]) ||
            write(io, 0x00cU, vertices[tri_v[i][1]]) ||
            write(io, 0x010U, vertices[tri_v[i][2]]) ||
            write(io, 0x014U, vertices[tri_v[i][3]]) ||
            write(io, 0x018U, vertices[tri_v[i][4]]) ||
            write(io, 0x01cU, vertices[tri_v[i][5]]) ||
            write(io, NQ_SMP_TRIANGLE, tri_cmd[i])) return NQ_SST_IO_ERROR;
    }
    return NQ_SST_Drain(io, read_budget, 0);
}
