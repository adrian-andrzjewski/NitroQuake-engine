/* SPDX-License-Identifier: GPL-2.0-or-later
 * TMU0 sampler-state shadow for the owned frame path.
 * Moved from r_native_frame.c (NB-16 second seam); the shadow globals
 * and helpers live in r_native_tmu0_sampler.c.
 */
#ifndef R_NATIVE_TMU0_SAMPLER_H
#define R_NATIVE_TMU0_SAMPLER_H

/* Precondition: quakedef.h is included first (it has no include guard and
 * pulls in the unguarded bspfile.h/d_iface.h exactly once, in frame.c
 * order). Gr* types and grTex* macros come from the backend binding. */
#include "renderer/r_native_backend.h"

/* Shared finite check, defined in r_native_frame.c. */
int frame_finite(double value);
/* BSP LOD-bias cvar, defined and registered in r_native_frame.c. */
extern cvar_t r_native_bsp_lod_bias;

/* Write TMU0 clamp/filter only when the shadow is unknown or changed. */
void frame_tmu0_clamp_mode(GrTextureClampMode_t s, GrTextureClampMode_t t);
void frame_tmu0_filter_mode(GrTextureFilterMode_t min_filter,
        GrTextureFilterMode_t mag_filter);
/* Forget all shadow state (context creation/shutdown). */
void frame_tmu0_sampler_invalidate(void);
/* Forget only the LOD-bias shadow (managed texture source installs). */
void frame_tmu0_lod_bias_invalidate(void);
/* Record an externally applied LOD bias as the shadow value. */
void frame_tmu0_lod_bias_set(float bias);
/* Reapply the BSP LOD-bias cvar to TMU0 when the shadow is stale. */
void frame_world_texture_lod_bias(void);

#endif
