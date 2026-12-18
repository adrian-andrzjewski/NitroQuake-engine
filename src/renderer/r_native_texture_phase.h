/* SPDX-License-Identifier: GPL-2.0-or-later
 * Face-local BSP UV phase for axes using the complete source period.
 */
#ifndef R_NATIVE_TEXTURE_PHASE_H
#define R_NATIVE_TEXTURE_PHASE_H

#include "r_native_world_uv.h"

/* BSP UVs are relative to texturemins. An axis stored at the original
 * texture origin needs its face phase restored before Glide samples it. */
static int r_native_world_texture_phase(uint32_t source_width,
        uint32_t source_height, int32_t min_s, int32_t min_t,
        const r_native_world_texture_view_t *view,
        double *phase_s, double *phase_t)
{
    double scale;
    if (!view || !phase_s || !phase_t || !source_width || !source_height ||
            !r_native_world_uv_scale(view->width, view->height, &scale, 0))
        return 0;
    if (!view->cropped && (view->source_x || view->source_y ||
            view->width != source_width || view->height != source_height ||
            source_width > 256U || source_height > 256U ||
            !r_native_world_texture_power_of_two(source_width) ||
            !r_native_world_texture_power_of_two(source_height)))
        return 0;

    *phase_s = view->width == source_width && !view->source_x ?
            (double)((uint32_t)min_s & (source_width - 1U)) * scale : 0.0;
    *phase_t = view->height == source_height && !view->source_y ?
            (double)((uint32_t)min_t & (source_height - 1U)) * scale : 0.0;
    return 1;
}

#endif
