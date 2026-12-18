/* SPDX-License-Identifier: GPL-2.0-or-later
 * Independent deterministic RGB565 sampling oracle. No GPU, DOS, production
 * source or external assets. Models an intended integer sampling contract;
 * it is not evidence of SST1 hardware rounding or filtering behavior.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define ORACLE_FRAC_BITS 4
#define ORACLE_ONE 16u
#define ORACLE_HALF 8u

static uint32_t vectors, checks;

static uint16_t pack565(uint32_t r5, uint32_t g6, uint32_t b5)
{
    assert(r5 < 32u && g6 < 64u && b5 < 32u);
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

static void unpack565(uint16_t value, uint32_t *r5, uint32_t *g6, uint32_t *b5)
{
    *r5 = ((uint32_t)value >> 11) & 31u;
    *g6 = ((uint32_t)value >> 5) & 63u;
    *b5 = (uint32_t)value & 31u;
}

static uint32_t ref_pack8(uint32_t r, uint32_t g, uint32_t b)
{
    return (r / 8u) * 2048u + (g / 4u) * 32u + (b / 8u);
}

static uint32_t blend_component(uint32_t a, uint32_t b, uint32_t weight)
{
    assert(weight < ORACLE_ONE);
    return ((a * (ORACLE_ONE - weight) + b * weight + ORACLE_HALF) >> ORACLE_FRAC_BITS);
}

static uint32_t bilinear_component(uint32_t c00, uint32_t c10,
                                   uint32_t c01, uint32_t c11,
                                   uint32_t fx, uint32_t fy)
{
    uint32_t w00, w10, w01, w11, sum;
    assert(fx < ORACLE_ONE && fy < ORACLE_ONE);
    w00 = (ORACLE_ONE - fx) * (ORACLE_ONE - fy);
    w10 = fx * (ORACLE_ONE - fy);
    w01 = (ORACLE_ONE - fx) * fy;
    w11 = fx * fy;
    sum = c00 * w00 + c10 * w10 + c01 * w01 + c11 * w11;
    return ((sum + ORACLE_ONE * ORACLE_ONE / 2u) >> (2u * ORACLE_FRAC_BITS));
}

static int32_t floor_div16(int32_t value)
{
    int32_t q = value / (int32_t)ORACLE_ONE;
    int32_t r = value % (int32_t)ORACLE_ONE;
    if (r < 0) --q;
    return q;
}

static void axis(uint32_t size, int32_t coord, int wrap,
                 uint32_t *index, uint32_t *next, uint32_t *frac)
{
    int32_t base, raw_next;
    assert(size != 0u && (size & (size - 1u)) == 0u);
    base = floor_div16(coord);
    *frac = (uint32_t)(coord - base * (int32_t)ORACLE_ONE);
    assert(*frac < ORACLE_ONE);
    raw_next = base + 1;
    if (wrap) {
        *index = (uint32_t)base & (size - 1u);
        *next = (uint32_t)raw_next & (size - 1u);
    } else {
        *index = base < 0 ? 0u : ((uint32_t)base > size - 1u ? size - 1u : (uint32_t)base);
        *next = raw_next < 0 ? 0u : ((uint32_t)raw_next > size - 1u ? size - 1u : (uint32_t)raw_next);
    }
}

static uint16_t sample565(const uint16_t *texels, uint32_t size,
                          int32_t sx, int32_t sy, int wrap)
{
    uint32_t x0, x1, y0, y1, fx, fy;
    uint32_t ar, ag, ab, br, bg, bb, cr, cg, cb, dr, dg, db;
    uint16_t t00, t10, t01, t11, result;
    axis(size, sx, wrap, &x0, &x1, &fx);
    axis(size, sy, wrap, &y0, &y1, &fy);
    t00 = texels[y0 * size + x0];
    t10 = texels[y0 * size + x1];
    t01 = texels[y1 * size + x0];
    t11 = texels[y1 * size + x1];
    unpack565(t00, &ar, &ag, &ab);
    unpack565(t10, &br, &bg, &bb);
    unpack565(t01, &cr, &cg, &cb);
    unpack565(t11, &dr, &dg, &db);
    result = pack565(bilinear_component(ar, br, cr, dr, fx, fy),
                     bilinear_component(ag, bg, cg, dg, fx, fy),
                     bilinear_component(ab, bb, cb, db, fx, fy));
    ++vectors;
    return result;
}

static uint16_t nearest565(const uint16_t *texels, uint32_t size,
                           int32_t sx, int32_t sy, int wrap)
{
    uint32_t x0, x1, y0, y1, fx, fy;
    int32_t x, y;
    (void)fx; (void)fy; (void)x1; (void)y1;
    axis(size, sx, wrap, &x0, &x1, &fx);
    axis(size, sy, wrap, &y0, &y1, &fy);
    x = (int32_t)x0;
    y = (int32_t)y0;
    ++vectors;
    return texels[(uint32_t)y * size + (uint32_t)x];
}

static uint32_t select_lod(int32_t lambda16, uint32_t levels)
{
    int32_t lod;
    assert(levels != 0u);
    lod = (lambda16 + (int32_t)ORACLE_HALF) >> ORACLE_FRAC_BITS;
    if (lod < 0) lod = 0;
    if ((uint32_t)lod > levels - 1u) lod = (int32_t)(levels - 1u);
    ++vectors;
    return (uint32_t)lod;
}

static void select_lod_pair(int32_t lambda16, uint32_t levels,
                            uint32_t *lo, uint32_t *hi, uint32_t *weight)
{
    uint32_t whole, frac;
    assert(levels != 0u);
    if (lambda16 <= 0) {
        *lo = *hi = 0u; *weight = 0u;
    } else {
        whole = (uint32_t)lambda16 >> ORACLE_FRAC_BITS;
        frac = (uint32_t)lambda16 & (ORACLE_ONE - 1u);
        if (whole >= levels - 1u) {
            *lo = *hi = levels - 1u; *weight = 0u;
        } else {
            *lo = whole; *hi = whole + 1u; *weight = frac;
        }
    }
    ++vectors;
}

static uint16_t blend565(uint16_t a, uint16_t b, uint32_t weight)
{
    uint32_t ar, ag, ab, br, bg, bb;
    unpack565(a, &ar, &ag, &ab);
    unpack565(b, &br, &bg, &bb);
    ++vectors;
    return pack565(blend_component(ar, br, weight),
                   blend_component(ag, bg, weight),
                   blend_component(ab, bb, weight));
}

static void packing_tests(void)
{
    uint32_t r, g, b, r5, g6, b5;
    for (r = 0u; r < 32u; ++r) for (g = 0u; g < 64u; ++g) for (b = 0u; b < 32u; ++b) {
        uint16_t p = pack565(r, g, b);
        assert(ref_pack8(r * 8u, g * 4u, b * 8u) == (uint32_t)p);
        unpack565(p, &r5, &g6, &b5);
        assert(r5 == r && g6 == g && b5 == b);
        ++checks;
    }
}

static void sampling_tests(void)
{
    static const uint16_t block[4] = { 0xf800u, 0x07e0u, 0x001fu, 0xffffu };
    assert(sample565(block, 2u, 0, 0, 0) == 0xf800u);
    assert(sample565(block, 2u, 16, 0, 0) == 0x07e0u);
    assert(sample565(block, 2u, 0, 16, 0) == 0x001fu);
    assert(sample565(block, 2u, 16, 16, 0) == 0xffffu);
    assert(nearest565(block, 2u, 15, 15, 0) == 0xf800u);
    assert(nearest565(block, 2u, 28, 28, 0) == 0xffffu);
    assert(sample565(block, 2u, 8, 8, 0) == 0x8410u);
    assert(sample565(block, 2u, 28, 28, 0) == 0xffffu);
    assert(sample565(block, 2u, -8, -8, 0) == 0xf800u);
    assert(sample565(block, 2u, -8, -8, 1) == 0x8410u);
    assert(sample565(block, 2u, 36, 4, 1) == 0x9a08u);
    checks += 11u;
}

static void lod_tests(void)
{
    uint32_t lo, hi, weight;
    assert(select_lod(-16, 4) == 0u);
    assert(select_lod(0, 4) == 0u);
    assert(select_lod(4, 4) == 0u);
    assert(select_lod(8, 4) == 1u);
    assert(select_lod(20, 4) == 1u);
    assert(select_lod(60, 4) == 4u - 1u);
    assert(select_lod(100, 3) == 2u);
    assert(blend565(0xf800u, 0x07e0u, 8u) == 0x8400u);
    checks += 8u;
    select_lod_pair(0, 4, &lo, &hi, &weight);
    assert(lo == 0u && hi == 0u && weight == 0u);
    select_lod_pair(20, 4, &lo, &hi, &weight);
    assert(lo == 1u && hi == 2u && weight == 4u);
    select_lod_pair(31, 4, &lo, &hi, &weight);
    assert(lo == 1u && hi == 2u && weight == 15u);
    select_lod_pair(48, 4, &lo, &hi, &weight);
    assert(lo == 3u && hi == 3u && weight == 0u);
    checks += 4u;
}

static void negative_controls(void)
{
    static const uint16_t block[4] = { 0xf800u, 0x07e0u, 0x001fu, 0xffffu };
    assert(sample565(block, 2u, 8, 8, 0) != 0xf800u);
    assert(sample565(block, 2u, 8, 8, 0) != 0x07e0u);
    assert(nearest565(block, 2u, 28, 28, 0) != 0xf800u);
    assert(select_lod(60, 4) != 0u);
    assert(blend565(0xf800u, 0x07e0u, 8u) != 0xf800u);
    checks += 5u;
}

int main(void)
{
    packing_tests();
    sampling_tests();
    lod_tests();
    negative_controls();
    printf("Texel oracle PASS: vectors=%u checks=%u\n", vectors, checks);
    return 0;
}
