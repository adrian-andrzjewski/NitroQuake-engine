/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party bounded fog table arithmetic. No imported tables/code.
 */
#include "nq_fog.h"
#include <float.h>

static int finite_value(float value)
{
    return value == value && value <= FLT_MAX && value >= -FLT_MAX;
}

/* e^(-x) for finite x >= 0. Range reduction keeps the polynomial argument
 * inside [0, ln 2); six Taylor terms leave an error below 2e-5. Values past
 * 40 underflow far below one 8-bit fog step and return zero. No libm call is
 * emitted, so the isolated native library keeps an empty direct dependency
 * closure. */
static float exp_negative(float x)
{
    float remainder, term, sum, scale;
    int exponent, i;
    if (x > 40.0f) return 0.0f;
    exponent = (int)(x * 1.4426950408889634f);
    remainder = x - (float)exponent * 0.6931471805599453f;
    term = 1.0f;
    sum = 1.0f;
    for (i = 1; i <= 6; ++i) {
        term *= -remainder / (float)i;
        sum += term;
    }
    scale = 1.0f;
    while (exponent-- > 0) scale *= 0.5f;
    return sum * scale;
}

nq_fog_result_t NQ_FogFactor(nq_fog_mode_t mode, float distance,
    float near_value, float far_value, float density, float *output)
{
    float factor;
    if (!output || !finite_value(distance) || distance < 0.0f)
        return NQ_FOG_INVALID;
    if (mode == NQ_FOG_LINEAR) {
        if (!finite_value(near_value) || !finite_value(far_value) ||
            far_value <= near_value)
            return NQ_FOG_INVALID;
        factor = (distance - near_value) / (far_value - near_value);
    } else if (mode == NQ_FOG_EXP || mode == NQ_FOG_EXP2) {
        float x;
        if (!finite_value(density) || density < 0.0f)
            return NQ_FOG_INVALID;
        x = density * distance;
        if (mode == NQ_FOG_EXP2) x *= x;
        factor = 1.0f - exp_negative(x);
    } else {
        return NQ_FOG_INVALID;
    }
    if (!(factor > 0.0f)) factor = 0.0f;
    if (factor > 1.0f) factor = 1.0f;
    *output = factor;
    return NQ_FOG_OK;
}

nq_fog_result_t NQ_FogGenerateTable(nq_fog_mode_t mode, float near_value,
    float far_value, float density, float table[NQ_FOG_TABLE_ENTRIES])
{
    float generated[NQ_FOG_TABLE_ENTRIES];
    uint32_t i;
    if (!table) return NQ_FOG_INVALID;
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) {
        float position = (float)i / (float)(NQ_FOG_TABLE_ENTRIES - 1U);
        if (NQ_FogFactor(mode, position, near_value, far_value, density,
                &generated[i]) != NQ_FOG_OK)
            return NQ_FOG_INVALID;
    }
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) table[i] = generated[i];
    return NQ_FOG_OK;
}

static int quantize(float value, uint32_t *output)
{
    float scaled;
    if (!finite_value(value) || value < 0.0f || value > 1.0f) return 0;
    scaled = value * 255.0f + 0.5f;
    *output = (uint32_t)scaled;
    if (*output > 255U) *output = 255U;
    return 1;
}

nq_fog_result_t NQ_FogPackTable(const float table[NQ_FOG_TABLE_ENTRIES],
    uint32_t words[NQ_FOG_TABLE_WORDS])
{
    uint32_t packed[NQ_FOG_TABLE_WORDS] = {0};
    uint32_t blend[NQ_FOG_TABLE_ENTRIES];
    uint32_t i, delta, difference;
    if (!table || !words) return NQ_FOG_INVALID;
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i)
        if (!quantize(table[i], &blend[i])) return NQ_FOG_INVALID;
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) {
        /* SST-1 stores the delta in 6.2 format: six integer bits of the
         * difference between successive blends and two fractional bits. The
         * spec also bounds blend+delta to 255, so clamp both ways. */
        difference = i + 1U < NQ_FOG_TABLE_ENTRIES &&
                blend[i + 1U] > blend[i] ? blend[i + 1U] - blend[i] : 0U;
        delta = difference << 2;
        if (delta > 0xfcU) delta = 0xfcU;
        if (blend[i] + delta > 255U) delta = 255U - blend[i];
        delta &= 0xfcU;
        packed[i / 2U] |= (blend[i] << 8 | delta) << (16U * (i & 1U));
    }
    for (i = 0; i < NQ_FOG_TABLE_WORDS; ++i) words[i] = packed[i];
    return NQ_FOG_OK;
}
