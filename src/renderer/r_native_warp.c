/* SPDX-License-Identifier: GPL-2.0-or-later
 * Portable RGB565 kernel matching Quake's D_WarpScreen coordinate mapping.
 */
#include "renderer/r_native_warp.h"
#include <stddef.h>

#define NQ_NATIVE_WARP_PADDING 6U

int NQ_NativeWarpPrepare(nq_native_warp_plan_t *plan,
        uint32_t source_stride, uint32_t source_width, uint32_t source_height,
        uint32_t destination_width, uint32_t destination_height,
        const int *turbulence, uint32_t turbulence_count,
        uint32_t *source_row_offsets, uint32_t row_lookup_count,
        int *column_lookup, uint32_t column_lookup_count)
{
    uint32_t row_count, column_count, turbulence_required;
    uint32_t i;
    int row_index;
    float width_ratio, height_ratio;

    if (!plan) return 0;
    plan->destination_height = 0U;
    if (!turbulence || !source_row_offsets ||
            !column_lookup || !source_width || !source_height ||
            !destination_width || !destination_height ||
            source_stride < source_width ||
            source_width > 0x7ffffff9U || source_height > 0x7ffffff9U ||
            destination_width > 0x7ffffff9U ||
            destination_height > 0x7ffffff9U)
        return 0;

    /* The pixel loop adds a column index to these precomputed row offsets.
     * Reject inputs whose largest source index would overflow that offset. */
    if (source_height - 1U >
            (0x7fffffffU - (source_width - 1U)) / source_stride)
        return 0;

    row_count = destination_height + NQ_NATIVE_WARP_PADDING;
    column_count = destination_width + NQ_NATIVE_WARP_PADDING;
    turbulence_required = destination_width > destination_height ?
            destination_width : destination_height;
    if (row_lookup_count < row_count ||
            column_lookup_count < column_count ||
            turbulence_count < turbulence_required)
        return 0;

    for (i = 0; i < turbulence_required; ++i)
        if (turbulence[i] < 0 || turbulence[i] > 6)
            return 0;

    width_ratio = (float)source_width / (float)destination_width;
    height_ratio = (float)source_height / (float)destination_height;
    for (i = 0; i < row_count; ++i) {
        float sample = (float)i * height_ratio * (float)source_height /
                (float)(source_height + NQ_NATIVE_WARP_PADDING);
        row_index = (int)sample;
        if (row_index < 0 || (uint32_t)row_index >= source_height)
            return 0;
        source_row_offsets[i] = (uint32_t)row_index * source_stride;
    }
    for (i = 0; i < column_count; ++i) {
        float sample = (float)i * width_ratio * (float)source_width /
                (float)(source_width + NQ_NATIVE_WARP_PADDING);
        column_lookup[i] = (int)sample;
        if (column_lookup[i] < 0 ||
                (uint32_t)column_lookup[i] >= source_width)
            return 0;
    }

    plan->destination_width = destination_width;
    plan->turbulence = turbulence;
    plan->source_row_offsets = source_row_offsets;
    plan->column_lookup = column_lookup;
    plan->destination_height = destination_height;
    return 1;
}

int NQ_NativeWarpRows(const nq_native_warp_plan_t *plan,
        const uint16_t *source, volatile uint16_t *destination,
        uint32_t destination_stride, uint32_t first_row, uint32_t row_count)
{
    const uint32_t *source_row_offsets;
    const int *turbulence, *column_lookup;
    uint32_t x, y, destination_width;
    if (!plan || !source || !destination || !plan->destination_height ||
            !plan->destination_width ||
            !plan->source_row_offsets || !plan->column_lookup || !plan->turbulence ||
            destination_stride < plan->destination_width ||
            first_row > plan->destination_height ||
            row_count > plan->destination_height - first_row)
        return 0;
    if (row_count && first_row + row_count - 1U >
            (0x7fffffffU - (plan->destination_width - 1U)) / destination_stride)
        return 0;
    /* A volatile LFB store must not force per-pixel reloads through the plan.
     * The single-threaded caller owns these immutable lookup arrays. */
    source_row_offsets = plan->source_row_offsets;
    turbulence = plan->turbulence;
    column_lookup = plan->column_lookup;
    destination_width = plan->destination_width;
    for (y = first_row; y < first_row + row_count; ++y) {
        volatile uint16_t *destination_row = destination +
                (size_t)y * destination_stride;
        uint32_t column_offset = (uint32_t)turbulence[y];
        for (x = 0; x < destination_width; ++x) {
            uint32_t source_row_offset = source_row_offsets[y + (uint32_t)turbulence[x]];
            uint32_t source_x = (uint32_t)column_lookup[x + column_offset];
            destination_row[x] = source[source_row_offset + source_x];
        }
    }
    return 1;
}

int NQ_NativeWarpRow(const nq_native_warp_plan_t *plan,
        const uint16_t *source, uint32_t row, volatile uint16_t *destination)
{
    const uint32_t *source_row_offsets;
    const int *turbulence, *column_lookup;
    uint32_t x, column_offset, destination_width;
    if (!plan || !source || !destination || !plan->destination_height ||
            !plan->destination_width || row >= plan->destination_height ||
            !plan->source_row_offsets || !plan->column_lookup || !plan->turbulence)
        return 0;
    source_row_offsets = plan->source_row_offsets;
    turbulence = plan->turbulence;
    column_lookup = plan->column_lookup;
    destination_width = plan->destination_width;
    column_offset = (uint32_t)turbulence[row];
    for (x = 0; x < destination_width; ++x) {
        uint32_t source_row_offset = source_row_offsets[
                row + (uint32_t)turbulence[x]];
        uint32_t source_x = (uint32_t)column_lookup[x + column_offset];
        destination[x] = source[source_row_offset + source_x];
    }
    return 1;
}

int NQ_NativeWarpRGB565(const uint16_t *source, uint32_t source_stride,
        volatile uint16_t *destination, uint32_t destination_stride,
        uint32_t source_width, uint32_t source_height,
        uint32_t destination_width, uint32_t destination_height,
        const int *turbulence, uint32_t turbulence_count,
        uint32_t *source_row_offsets, uint32_t row_lookup_count,
        int *column_lookup, uint32_t column_lookup_count)
{
    nq_native_warp_plan_t plan;
    if (!source || !destination || destination_stride < destination_width ||
            !NQ_NativeWarpPrepare(&plan, source_stride, source_width, source_height,
                destination_width, destination_height, turbulence, turbulence_count,
                source_row_offsets, row_lookup_count, column_lookup, column_lookup_count))
        return 0;
    return NQ_NativeWarpRows(&plan, source, destination, destination_stride,
            0U, destination_height);
}
