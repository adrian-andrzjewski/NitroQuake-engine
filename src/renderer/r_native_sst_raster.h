/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef R_NATIVE_SST_RASTER_H
#define R_NATIVE_SST_RASTER_H
#include <stdint.h>
/* Reset logical state only at a new mode lifetime. Other owned MMIO services
 * invalidate cached hardware words and FIFO credits before accessing the GPU. */
void RNB_RasterBegin(void);
void RNB_RasterInvalidate(void);
/* Submit a flat, depth-tested pixel rectangle through the owned FBI path.
 * Bounds are exclusive 640x480 pixels; depth is the frame's raw Z16 code.
 * The call invalidates triangle-state shadows around the direct primitive. */
int RNB_DrawParticleRect(uint32_t left, uint32_t top, uint32_t right,
        uint32_t bottom, uint32_t rgb, uint32_t depth);
/* Optional synchronous observer of successfully submitted float triangles.
 * State follows the provider's 13-word resolved state order; XY is raw 12.4.
 * Plane rows are IEEE-754 start/dX/dY words, meaningful only in used_planes.
 * This reports submitted inputs, not GPU readback or raster ownership. The
 * observer must not reenter the renderer or retain the borrowed record. */
typedef struct {
    uint32_t state[13], xy[6], used_planes, planes[8][3], command;
} rnb_raster_trace_t;
typedef void (*rnb_raster_trace_fn)(void *context, const rnb_raster_trace_t *record);
void RNB_RasterTraceSet(rnb_raster_trace_fn observer, void *context);
#endif
