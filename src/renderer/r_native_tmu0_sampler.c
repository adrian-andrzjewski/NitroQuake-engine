/* SPDX-License-Identifier: GPL-2.0-or-later
 * TMU0 sampler-state shadow for the owned frame path.
 * Moved verbatim from r_native_frame.c (NB-16 second seam), plus two
 * trivial accessors replacing direct lod-bias flag writes from the
 * frame TU. Glide 2.x writes textureMode for every clamp/filter call,
 * even when the requested bits already match, so the shadow ensures
 * frequent world binds only restore stale state.
 */
#include "quakedef.h"
#include "renderer/r_native_tmu0_sampler.h"

int r_native_frame_tmu0_clamp_known;
GrTextureClampMode_t r_native_frame_tmu0_s_clamp;
GrTextureClampMode_t r_native_frame_tmu0_t_clamp;
int r_native_frame_tmu0_filter_known;
GrTextureFilterMode_t r_native_frame_tmu0_min_filter;
GrTextureFilterMode_t r_native_frame_tmu0_mag_filter;
int r_native_frame_tmu0_lod_bias_known;
float r_native_frame_tmu0_lod_bias;

void frame_tmu0_lod_bias_invalidate(void)
{
    r_native_frame_tmu0_lod_bias_known = 0;
}

void frame_tmu0_lod_bias_set(float bias)
{
    r_native_frame_tmu0_lod_bias = bias;
    r_native_frame_tmu0_lod_bias_known = 1;
}

/* Glide 2.x writes textureMode for every grTexClampMode/grTexFilterMode
 * call, even when the requested bits already match. Track the TMU0 fields
 * changed by this renderer so frequent world binds only restore stale state. */
void frame_tmu0_clamp_mode(GrTextureClampMode_t s, GrTextureClampMode_t t)
{
    if (!r_native_frame_tmu0_clamp_known ||
            r_native_frame_tmu0_s_clamp != s ||
            r_native_frame_tmu0_t_clamp != t) {
        grTexClampMode(GR_TMU0, s, t);
        r_native_frame_tmu0_s_clamp = s;
        r_native_frame_tmu0_t_clamp = t;
        r_native_frame_tmu0_clamp_known = 1;
    }
}

void frame_tmu0_filter_mode(GrTextureFilterMode_t min_filter,
        GrTextureFilterMode_t mag_filter)
{
    if (!r_native_frame_tmu0_filter_known ||
            r_native_frame_tmu0_min_filter != min_filter ||
            r_native_frame_tmu0_mag_filter != mag_filter) {
        grTexFilterMode(GR_TMU0, min_filter, mag_filter);
        r_native_frame_tmu0_min_filter = min_filter;
        r_native_frame_tmu0_mag_filter = mag_filter;
        r_native_frame_tmu0_filter_known = 1;
    }
}

void frame_tmu0_sampler_invalidate(void)
{
    r_native_frame_tmu0_clamp_known = 0;
    r_native_frame_tmu0_filter_known = 0;
    r_native_frame_tmu0_lod_bias_known = 0;
}


void frame_world_texture_lod_bias(void)
{
    float bias = r_native_bsp_lod_bias.value;
    if (!frame_finite((double)bias)) bias = 0.0f;
    if (bias < -8.0f) bias = -8.0f;
    if (bias > 7.75f) bias = 7.75f;
    if (!r_native_frame_tmu0_lod_bias_known ||
            r_native_frame_tmu0_lod_bias != bias) {
        grTexLodBiasValue(GR_TMU0, bias);
        r_native_frame_tmu0_lod_bias = bias;
        r_native_frame_tmu0_lod_bias_known = 1;
    }
}
