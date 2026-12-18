/* SPDX-License-Identifier: GPL-2.0-or-later
 * Pure RGB565 water-warp kernel used by the native Glide framebuffer path.
 */
#ifndef R_NATIVE_WARP_H
#define R_NATIVE_WARP_H

#include <stdint.h>

/* Caller-owned lookups remain immutable between preparation and row draws.
 * No source/destination/LFB pointer is retained in the plan. */
typedef struct nq_native_warp_plan_s {
    uint32_t destination_width, destination_height;
    const int *turbulence;
    const uint32_t *source_row_offsets;
    const int *column_lookup;
} nq_native_warp_plan_t;

int NQ_NativeWarpPrepare(nq_native_warp_plan_t *plan,
        uint32_t source_stride, uint32_t source_width, uint32_t source_height,
        uint32_t destination_width, uint32_t destination_height,
        const int *turbulence, uint32_t turbulence_count,
        uint32_t *source_row_offsets, uint32_t row_lookup_count,
        int *column_lookup, uint32_t column_lookup_count);
/* destination is the full viewport origin, freshly acquired for this call.
 * first_row selects global warp coordinates, preserving phase across bands. */
int NQ_NativeWarpRows(const nq_native_warp_plan_t *plan,
        const uint16_t *source, volatile uint16_t *destination,
        uint32_t destination_stride, uint32_t first_row, uint32_t row_count);
/* Render one logical warp row into a short caller-owned RGB565 row buffer. */
int NQ_NativeWarpRow(const nq_native_warp_plan_t *plan,
        const uint16_t *source, uint32_t row, volatile uint16_t *destination);

/* Apply Quake's compressed sine-warp sampling to a compact RGB565 source.
 * destination points at the top-left output pixel and may be volatile LFB
 * memory. Lookup workspaces are supplied by the single-threaded caller. */
int NQ_NativeWarpRGB565(const uint16_t *source, uint32_t source_stride,
        volatile uint16_t *destination, uint32_t destination_stride,
        uint32_t source_width, uint32_t source_height,
        uint32_t destination_width, uint32_t destination_height,
        const int *turbulence, uint32_t turbulence_count,
        uint32_t *source_row_offsets, uint32_t row_lookup_count,
        int *column_lookup, uint32_t column_lookup_count);

#endif
