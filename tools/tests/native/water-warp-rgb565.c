/* SPDX-License-Identifier: GPL-2.0-or-later
 * Golden coverage for the production RGB565 underwater warp kernel.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "renderer/r_native_warp.h"

static uint16_t small_source[8U * 6U];
static uint16_t small_destination[10U * 6U];
static uint16_t small_row[8U];
static uint16_t large_source[640U * 480U];
static uint16_t large_destination[640U * 480U];
static uint16_t banded_destination[640U * 480U];
static uint32_t small_rows[12];
static int small_columns[14];
static uint32_t large_rows[438];
static int large_columns[638];
static const int turbulence[640] = {
    0, 1, 2, 3, 4, 5, 6, 0
};

static int fail(const char *message)
{
    fprintf(stderr, "NATIVE_WARP_RGB565_FAIL %s\n", message);
    return 1;
}

int main(void)
{
    static const uint16_t expected[6][8] = {
        {0x1000,0x1000,0x1011,0x1011,0x1022,0x1022,0x1033,0x1004},
        {0x1000,0x1011,0x1011,0x1022,0x1022,0x1033,0x1034,0x1004},
        {0x1011,0x1011,0x1022,0x1022,0x1033,0x1034,0x1044,0x1015},
        {0x1011,0x1022,0x1022,0x1033,0x1034,0x1044,0x1045,0x1015},
        {0x1022,0x1022,0x1033,0x1034,0x1044,0x1045,0x1055,0x1026},
        {0x1022,0x1033,0x1034,0x1044,0x1045,0x1055,0x1056,0x1026}
    };
    int bad_turbulence[8] = {0, 1, 2, 3, 4, 5, 7, 0};
    int varied_turbulence[646];
    static const uint32_t bands[] = {1U, 7U, 16U, 31U, 432U};
    nq_native_warp_plan_t plan;
    uint32_t x, y, checks, phase, band, first, count;

    checks = 0;
    for (y = 0; y < 6U; ++y) {
        for (x = 0; x < 8U; ++x) {
            small_source[y * 8U + x] =
                    (uint16_t)(0x1000U + y * 16U + x);
            small_destination[y * 10U + x] = 0xdeadU;
        }
        small_destination[y * 10U + 8U] = 0xbeefU;
        small_destination[y * 10U + 9U] = 0xbeefU;
    }
    if (!NQ_NativeWarpRGB565(small_source, 8U, small_destination, 10U,
                8U, 6U, 8U, 6U, turbulence, 8U, small_rows, 12U,
                small_columns, 14U))
        return fail("small golden capture rejected");
    for (y = 0; y < 6U; ++y) {
        for (x = 0; x < 8U; ++x) {
            if (small_destination[y * 10U + x] != expected[y][x])
                return fail("small golden pixel mismatch");
            ++checks;
        }
        if (small_destination[y * 10U + 8U] != 0xbeefU ||
                small_destination[y * 10U + 9U] != 0xbeefU)
            return fail("destination row padding was overwritten");
        checks += 2U;
    }
    if (!NQ_NativeWarpPrepare(&plan, 8U, 8U, 6U, 8U, 6U,
                turbulence, 8U, small_rows, 12U, small_columns, 14U))
        return fail("small row plan rejected");
    for (y = 0; y < 6U; ++y) {
        if (!NQ_NativeWarpRow(&plan, small_source, y, small_row))
            return fail("small row render rejected");
        if (memcmp(small_row, small_destination + y * 10U,
                    sizeof(small_row)) != 0)
            return fail("single-row result differs from full warp");
        ++checks;
    }
    if (NQ_NativeWarpRow(&plan, small_source, 6U, small_row))
        return fail("out-of-range row was accepted");
    ++checks;

    memset(large_destination, 0x5a, sizeof(large_destination));
    for (y = 0; y < 480U; ++y)
        for (x = 0; x < 640U; ++x)
            large_source[y * 640U + x] = (uint16_t)(x + y * 13U);
    if (!NQ_NativeWarpRGB565(large_source, 640U,
                large_destination + 4U, 640U, 640U, 480U,
                632U, 432U, turbulence, 640U, large_rows, 438U,
                large_columns, 638U))
        return fail("640x480 to 632x432 viewport rejected");
    for (y = 0; y < 432U; ++y) {
        for (x = 0; x < 4U; ++x)
            if (large_destination[y * 640U + x] != 0x5a5aU)
                return fail("full-size warp escaped the left viewport edge");
        for (x = 4U; x < 636U; ++x)
            if (large_destination[y * 640U + x] == 0x5a5aU)
                return fail("full-size warp left a destination pixel unwritten");
        for (x = 636U; x < 640U; ++x)
            if (large_destination[y * 640U + x] != 0x5a5aU)
                return fail("full-size warp escaped the right viewport edge");
        checks += 640U;
    }
    for (y = 432U; y < 480U; ++y) {
        for (x = 0; x < 640U; ++x) {
            if (large_destination[y * 640U + x] != 0x5a5aU)
                return fail("full-size warp overwrote status-bar rows");
            ++checks;
        }
    }

    if (NQ_NativeWarpRGB565(small_source, 8U, small_destination, 10U,
                8U, 6U, 8U, 6U, bad_turbulence, 8U, small_rows, 12U,
                small_columns, 14U))
        return fail("invalid turbulence offset was accepted");
    if (NQ_NativeWarpRGB565(small_source, 8U, small_destination, 10U,
                8U, 6U, 8U, 6U, turbulence, 8U, small_rows, 11U,
                small_columns, 14U))
        return fail("short row lookup was accepted");
    if (NQ_NativeWarpRGB565(small_source, 0xffffffffU, small_destination,
                10U, 8U, 6U, 8U, 6U, turbulence, 8U, small_rows, 12U,
                small_columns, 14U))
        return fail("overflowing source row offset was accepted");
    if (NQ_NativeWarpRGB565(small_source, 7U, small_destination, 10U,
                8U, 6U, 8U, 6U, turbulence, 8U, small_rows, 12U,
                small_columns, 14U))
        return fail("short source stride was accepted");
    checks += 4U;

    for (x = 0; x < 646U; ++x) varied_turbulence[x] = (int)((x * 3U + x / 7U) % 7U);
    for (phase = 0; phase < 7U; ++phase) {
        memset(large_destination, 0x5a, sizeof(large_destination));
        if (!NQ_NativeWarpRGB565(large_source, 640U, large_destination + 4U,
                    640U, 312U, 180U, 632U, 432U, varied_turbulence + phase,
                    640U, large_rows, 438U, large_columns, 638U))
            return fail("phased reference warp rejected");
        if (!NQ_NativeWarpPrepare(&plan, 640U, 312U, 180U, 632U, 432U,
                    varied_turbulence + phase, 640U, large_rows, 438U,
                    large_columns, 638U))
            return fail("band plan rejected");
        for (band = 0; band < sizeof(bands) / sizeof(bands[0]); ++band) {
            memset(banded_destination, 0x5a, sizeof(banded_destination));
            for (first = 0; first < 432U; first += count) {
                count = 432U - first;
                if (count > bands[band]) count = bands[band];
                if (!NQ_NativeWarpRows(&plan, large_source, banded_destination + 4U,
                            640U, first, count))
                    return fail("band draw rejected");
            }
            if (memcmp(large_destination, banded_destination, sizeof(large_destination)))
                return fail("band phase, viewport or padding differs from full warp");
            checks += 640U * 480U;
        }
    }
    if (NQ_NativeWarpRows(&plan, large_source, banded_destination, 640U, 432U, 1U) ||
            NQ_NativeWarpRows(&plan, large_source, banded_destination, 640U, 1U, 0xffffffffU) ||
            NQ_NativeWarpRows(&plan, large_source, banded_destination, 631U, 0U, 1U) ||
            NQ_NativeWarpRows(&plan, large_source, banded_destination, 0xffffffffU, 1U, 1U))
        return fail("invalid band bounds or overflowing byte offset accepted");
    if (NQ_NativeWarpPrepare(&plan, 0x80000000U, 1U, 2U, 8U, 6U,
                turbulence, 8U, small_rows, 12U, small_columns, 14U))
        return fail("overflowing source byte offset accepted");
    if (NQ_NativeWarpPrepare(&plan, 8U, 8U, 6U, 8U, 6U,
                bad_turbulence, 8U, small_rows, 12U, small_columns, 14U) ||
            NQ_NativeWarpRows(&plan, small_source, small_destination, 10U, 0U, 6U))
        return fail("failed preparation left a usable stale plan");
    checks += 7U;

    printf("NATIVE_WARP_RGB565_PASS CHECKS=%lu\n", (unsigned long)checks);
    return 0;
}
