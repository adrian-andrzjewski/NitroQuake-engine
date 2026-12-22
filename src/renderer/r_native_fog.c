/* SPDX-License-Identifier: GPL-2.0-or-later
 * Native frame fog policy. The 3D scene owns table fog; the 2D overlay does
 * not. SST-1 indexes the table with a 4-bit exponent and two mantissa bits of
 * normalized 1/W, so one octave of distance spans four entries. The absolute
 * index anchor is provisional until calibrated against captures.
 */
#include "quakedef.h"
#include "renderer/r_native_backend.h"
#include "renderer/r_native_fog.h"
#include "renderer/r_native_overlay.h"
#include "renderer/r_native_pipeline.h"
#include <math.h>
#include <string.h>

#ifdef NQ_DOS_SST1
#include "renderer/native/nq_fog.h"
#endif

static cvar_t r_fog = {"r_fog", "0"};
static cvar_t r_fog_mode = {"r_fog_mode", "2"};
static cvar_t r_fog_density = {"r_fog_density", "0.001"};
static cvar_t r_fog_color = {"r_fog_color", "0"};
static cvar_t r_fog_start = {"r_fog_start", "256"};
static cvar_t r_fog_end = {"r_fog_end", "4096"};
/* Anchor measured in DOSBox-X: a W sweep fitted four entries per octave with
 * a median anchor of 253 (fixed-slope fit 249), rounded to 256. */
static cvar_t r_fog_anchor_distance = {"r_fog_anchor_distance", "256"};
static cvar_t r_native_fog_calibrate = {"r_native_fog_calibrate", "0"};
static float fog_distance_scale[64];
static int fog_cvars_registered, fog_scale_ready, fog_active, fog_sky_paused;

void R_NativeFogRegisterCvars(void)
{
    if (fog_cvars_registered) return;
    Cvar_RegisterVariable(&r_fog);
    Cvar_RegisterVariable(&r_fog_mode);
    Cvar_RegisterVariable(&r_fog_density);
    Cvar_RegisterVariable(&r_fog_color);
    Cvar_RegisterVariable(&r_fog_start);
    Cvar_RegisterVariable(&r_fog_end);
    Cvar_RegisterVariable(&r_fog_anchor_distance);
    Cvar_RegisterVariable(&r_native_fog_calibrate);
    fog_cvars_registered = 1;
}

void R_NativeFogCalibrationDraw(void)
{
    GrVertex v[4];
    float table[64];
    uint32_t i;
    if (r_native_fog_calibrate.value == 0.0f) return;
    /* Linear ramp so a captured pixel value inverts to the 6-bit index. */
    for (i = 0; i < 64U; ++i) table[i] = (float)i / 63.0f;
    grFogColorValue(0xffffffU);
    grFogTable(table);
    grFogMode(GR_FOG_WITH_TABLE_ON);
    fog_active = 1;
    frame_use_flat_pipeline(1);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    memset(v, 0, sizeof(v));
    for (i = 0; i < 4U; ++i) {
        v[i].x = (i & 1U) ? 640.0f : 0.0f;
        v[i].y = (i & 2U) ? 480.0f : 0.0f;
        v[i].oow = R_NATIVE_FOG_CAL_OOW_LEFT +
                (R_NATIVE_FOG_CAL_OOW_RIGHT - R_NATIVE_FOG_CAL_OOW_LEFT) *
                (v[i].x / 640.0f);
        v[i].ooz = 32768.0f;
        v[i].a = 255.0f;
    }
    /* Route through the guarded submit so a failed resource drain stops
     * calibration geometry like every other frontend triangle. */
    frame_submit_triangle(&v[0], &v[1], &v[2]);
    frame_submit_triangle(&v[1], &v[3], &v[2]);
}

static void fog_generate(float table[64])
{
    int mode = (int)r_fog_mode.value;
    float near_value = r_fog_start.value, far_value = r_fog_end.value;
    float density = r_fog_density.value;
    float anchor = r_fog_anchor_distance.value;
    uint32_t i;
    if (!fog_scale_ready) {
        /* Four table entries per octave: scale[i] = 2^((i-32)/4). Repeated
         * multiplication avoids a libm dependency in the DOS runtime. */
        fog_distance_scale[32] = 1.0f;
        for (i = 33; i < 64U; ++i)
            fog_distance_scale[i] = fog_distance_scale[i - 1U] *
                    1.1892071150027211f;
        for (i = 32; i-- > 0U;)
            fog_distance_scale[i] = fog_distance_scale[i + 1U] /
                    1.1892071150027211f;
        fog_scale_ready = 1;
    }
    if (!(anchor > 0.0f) || anchor > 1.0e9f) anchor = 256.0f;
#ifdef NQ_DOS_SST1
    {
        nq_fog_mode_t owned = mode == 0 ? NQ_FOG_LINEAR :
                (mode == 1 ? NQ_FOG_EXP : NQ_FOG_EXP2);
        for (i = 0; i < 64U; ++i) {
            if (NQ_FogFactor(owned, anchor * fog_distance_scale[i],
                    near_value, far_value, density, &table[i]) != NQ_FOG_OK)
                table[i] = 0.0f;
        }
    }
#else
    for (i = 0; i < 64U; ++i) {
        float distance = anchor * fog_distance_scale[i];
        float factor;
        if (mode == 0) {
            factor = far_value > near_value ?
                    (distance - near_value) / (far_value - near_value) : 0.0f;
        } else {
            float x = density * distance;
            if (mode != 1) x *= x;
            factor = 1.0f - expf(-x);
        }
        table[i] = !(factor > 0.0f) ? 0.0f : (factor > 1.0f ? 1.0f : factor);
    }
#endif
}

void R_NativeFogBegin(void)
{
    float table[64], color_value;
    uint32_t color;
    if (r_fog.value == 0) {
        R_NativeFogEnd();
        return;
    }
    fog_generate(table);
    color_value = r_fog_color.value;
    color = !(color_value > 0.0f) ? 0U :
            (color_value >= 16777215.0f ? 0xffffffU : (uint32_t)color_value);
    grFogColorValue(color);
    grFogTable(table);
    grFogMode(GR_FOG_WITH_TABLE_ON);
    fog_active = 1;
    fog_sky_paused = 0;
}

void R_NativeFogEnd(void)
{
    fog_sky_paused = 0;
    if (!fog_active) return;
    grFogMode(GR_FOG_DISABLE);
    fog_active = 0;
}

void R_NativeFogSkyBegin(void)
{
    if (!fog_active || fog_sky_paused) return;
    grFogMode(GR_FOG_DISABLE);
    fog_sky_paused = 1;
}

void R_NativeFogSkyEnd(void)
{
    if (!fog_sky_paused) return;
    grFogMode(GR_FOG_WITH_TABLE_ON);
    fog_sky_paused = 0;
}
