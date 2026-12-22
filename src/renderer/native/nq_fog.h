/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned CPU fog table preparation. No device access or vendor ABI.
 */
#ifndef NQ_FOG_H
#define NQ_FOG_H

#include <stdint.h>

#define NQ_FOG_TABLE_ENTRIES 64U
#define NQ_FOG_TABLE_WORDS 32U

typedef enum {
    NQ_FOG_LINEAR,
    NQ_FOG_EXP,
    NQ_FOG_EXP2
} nq_fog_mode_t;

typedef enum {
    NQ_FOG_OK,
    NQ_FOG_INVALID
} nq_fog_result_t;

/* Generate 64 fog blend factors in [0,1] for table positions 0..63.
 * Position is d = index / 63, a normalized depth fraction chosen by the
 * caller's W mapping; this helper does not choose that mapping.
 *   LINEAR: clamp((d - near) / (far - near), 0, 1), requires far > near.
 *   EXP:    1 - e^(-density * d).
 *   EXP2:   1 - e^(-(density * d)^2).
 * Density is non-negative and finite; zero produces an all-zero table.
 * The exponential forms use a bounded polynomial approximation with no
 * libm dependency. Every output entry is finite and inside [0,1]. A failed
 * call leaves the output unchanged.
 */
nq_fog_result_t NQ_FogGenerateTable(nq_fog_mode_t mode, float near_value,
    float far_value, float density, float table[NQ_FOG_TABLE_ENTRIES]);

/* Evaluate one fog factor at a caller-supplied distance. LINEAR clamps
 * (distance - near) / (far - near) and requires far > near; EXP and EXP2 use
 * the non-negative density. distance must be finite and non-negative. The
 * output is in [0,1] and is unchanged on failure.
 */
nq_fog_result_t NQ_FogFactor(nq_fog_mode_t mode, float distance,
    float near_value, float far_value, float density, float *output);

/* Pack 64 blend factors into the 32-word SST-1 fogTable register layout:
 * word i carries entry 2i in bits 0..15 and entry 2i+1 in bits 16..31. Each
 * 16-bit entry stores the rounded 0..255 blend in its high byte and the
 * 6.2 sub-bucket delta slope in its low byte, clamped so blend+delta <= 255.
 * Inputs must be finite and inside [0,1]. A failed call leaves the output
 * unchanged.
 * This is a register payload only, not a W mapping or fog color choice.
 */
nq_fog_result_t NQ_FogPackTable(const float table[NQ_FOG_TABLE_ENTRIES],
    uint32_t words[NQ_FOG_TABLE_WORDS]);

#endif
