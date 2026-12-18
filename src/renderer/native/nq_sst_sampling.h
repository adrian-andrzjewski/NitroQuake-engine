/* SPDX-License-Identifier: GPL-2.0-or-later
 * SST1 textured triangle dispatch. Register facts from SST1 rev1.61 sections
 * 5/9 and the pinned Glide 2.x SST1 initializer field locations.
 */
#ifndef NQ_SST_SAMPLING_H
#define NQ_SST_SAMPLING_H

#include "nq_sst.h"
#include "nq_sst_texture.h"

typedef struct {
    uint32_t base_word;
    uint32_t lod;
    uint32_t tLOD;
    uint32_t textureMode;
    /* Raw 14.18 gradients per screen pixel. SST texture coordinates use
     * [0,255] for one complete texture repeat, independent of mip dimensions. */
    uint32_t dsdx;
    uint32_t dtdx;
    uint32_t dsdy;
    uint32_t dtdy;
    int bilinear;
    int dither;
} nq_sst_sampling_t;

#define NQ_SST_TEXTURE_CLAMP_S (1U << 6)
#define NQ_SST_TEXTURE_CLAMP_T (1U << 7)
#define NQ_SST_TEXTURE_PERSPECTIVE (1U << 0)
#define NQ_SST_TEXTURE_LOD_DITHER (1U << 4)
/* SST-1 textureMode bit 30 blends adjacent mip levels. */
#define NQ_SST_TEXTURE_TRILINEAR (1U << 30)

typedef struct {
    nq_sst_point_t screen; /* 12.4 screen coordinate */
    int32_t s_over_w_14_18; /* texture-domain S divided by W */
    int32_t t_over_w_14_18; /* texture-domain T divided by W */
    uint32_t reciprocal_w_2_30; /* positive signed 2.30 value */
    uint32_t depth_z; /* 0..65535, converted to the SST-1 20.12 Z iterator */
} nq_sst_textured_vertex_t;

typedef enum {
    NQ_SST_TEXTURE_REPLACE = 0,
    NQ_SST_TEXTURE_MULTIPLY = 1,
    NQ_SST_TEXTURE_MASK_REPLACE = 2
} nq_sst_texture_composite_t;

typedef struct {
    nq_sst_depth_t depth_test;
    int depth_write;
    nq_sst_texture_composite_t composite;
} nq_sst_textured_pass_t;

/* base_word is encoded in eight-byte TMU units. The caller must ensure it
 * belongs to a live reservation inside its qualified bank; this state helper
 * accepts the full 2 MiB profile range through NQ_SST_TEXBASE_MAX_2MIB_WORD.
 * LOD8 uses min=7.75/max=8 plus a full-period S gradient to avoid DOSBox-X's
 * min=8 TMU-disable convention. Other LODs have pinned limits/zero gradients.
 */
nq_sst_result_t NQ_SST_SamplingDefault(nq_sst_sampling_t *state,
                                       uint32_t base_word, uint32_t lod,
                                       int bilinear);
nq_sst_result_t NQ_SST_SamplingSetGeometry(nq_sst_sampling_t *state,
                                           uint32_t width, uint32_t height);
nq_sst_result_t NQ_SST_SamplingSetClamp(nq_sst_sampling_t *state,
                                        int clamp_s, int clamp_t);
nq_sst_result_t NQ_SST_SamplingSetFormat(nq_sst_sampling_t *state,
                                         nq_tex_format_t format);
nq_sst_result_t NQ_SST_SamplingSetDither(nq_sst_sampling_t *state,
                                         int enabled);
nq_sst_result_t NQ_SST_SamplingSetPerspective(nq_sst_sampling_t *state,
                                              int enabled);
nq_sst_result_t NQ_SST_TexturedRect(const nq_sst_io_t *io, uint32_t read_budget,
    const nq_sst_sampling_t *state, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t s_start_14_18,
    uint32_t t_start_14_18);

/* Submit one perspective-correct SST-1 texture-mapped triangle through the
 * owned device. S/W and T/W are signed 14.18, reciprocal W is positive signed
 * 2.30, and depth_z is 0..65535. Vertices may arrive in any order; the
 * primitive sorts them, derives gradients, applies subpixel correction and
 * submits one bounded FIFO burst. Sampling state must have perspective enabled.
 * The default single-texel LOD8 binding uses uniform affine texture iterators
 * while retaining the submitted Z plane; caller vertices/state are unchanged.
 * This does not choose texture coordinates, mip policy, camera/depth mapping,
 * clipping, or texture residency. A submission failure faults the device.
 */
nq_sst_result_t NQ_SST_TexturedTriangle(nq_sst_device_t *device,
    const nq_sst_sampling_t *state, const nq_sst_textured_vertex_t vertices[3],
    nq_sst_depth_t depth_test);

/* Explicit FBI pass controls over the same checked geometry/texture setup.
 * MULTIPLY uses source RGB * destination RGB with zero destination addend.
 * It enables phase-dependent destination recovery when dithering is enabled.
 * MASK_REPLACE requires ARGB1555 and accepts only nonzero texture alpha.
 * EQUAL plus depth_write=0 supplies coplanar lightmap/fullbright passes; a
 * depth test still requires a cleared, Z-compatible auxiliary buffer. Read-
 * only comparisons preserve its encoding ownership. Depth writes require an
 * enabled comparison. Each call sets blend/alpha/depth state explicitly;
 * subsequent ordinary TexturedTriangle calls restore opaque replacement.
 * Invalid controls issue no IO. Submission errors quarantine the device.
 */
nq_sst_result_t NQ_SST_TexturedTrianglePass(nq_sst_device_t *device,
    const nq_sst_sampling_t *state, const nq_sst_textured_vertex_t vertices[3],
    const nq_sst_textured_pass_t *pass);

#endif
