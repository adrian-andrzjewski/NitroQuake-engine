/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned SST-1 pipeline-mode state: per-draw-class texture, colour, alpha and
 * depth setup. Moved from r_native_frame.c (NB-16 pipeline seam); the TMU0
 * sampler shadow, texture binding and palette preparation stay in their TUs.
 */
#ifndef R_NATIVE_PIPELINE_H
#define R_NATIVE_PIPELINE_H

#include <stdint.h>
#include "renderer/r_native_backend.h"

#define R_NATIVE_WHITE_BASE_PIPELINE 10U
#define R_NATIVE_PARTICLE_PIPELINE 11U
#define R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE 13U
#define R_NATIVE_MASKED_LIGHT_PIPELINE 14U
#define R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE 15U

/* Frame-owned state the pipeline TU reads/writes (defined in
 * r_native_frame.c). */
extern uint32_t r_native_frame_tmu_count;
extern GuTexPalette r_native_frame_masked_palette;

/* Pipeline id selected by the most recent mode call; 255 forces a rebind. */
extern uint8_t r_native_frame_texture_pipeline;

void frame_use_textured_pipeline_mode(int lightmapped, int opaque_alias,
        int white_base, int opaque_lightmap_base);
void frame_use_textured_pipeline(int lightmapped);
void frame_use_masked_light_pipeline(void);
void frame_use_fullbright_pipeline(int paletted, int packed);
void frame_use_sky_pipeline(void);
void frame_use_single_tmu_lightmap_pipeline(void);
void frame_use_flat_pipeline(int particles);
void frame_use_alias_pipeline(void);

#endif
