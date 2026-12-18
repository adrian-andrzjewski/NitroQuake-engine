/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef R_NATIVE_FADE_MASK_H
#define R_NATIVE_FADE_MASK_H

#include <stdint.h>

/* Quake's indexed fade leaves one pixel in each four-pixel group untouched.
 * A 128x128 repeating texture holds the 4x2 stipple while the Glide quad's
 * texture coordinates track vid.width/vid.height logical source pixels. */
#define R_NATIVE_FADE_MASK_SIDE 128U
#define R_NATIVE_FADE_MASK_PIXELS \
    (R_NATIVE_FADE_MASK_SIDE * R_NATIVE_FADE_MASK_SIDE)

static uint16_t R_NativeFadeMaskTexel(uint32_t x, uint32_t y)
{
    return (x & 3U) != ((y & 1U) << 1) ? 0x8000U : 0U;
}

static void R_NativeFadeMaskBuild(uint16_t *pixels)
{
    uint32_t x, y;
    for (y = 0; y < R_NATIVE_FADE_MASK_SIDE; ++y) {
        for (x = 0; x < R_NATIVE_FADE_MASK_SIDE; ++x) {
            pixels[y * R_NATIVE_FADE_MASK_SIDE + x] =
                    R_NativeFadeMaskTexel(x, y);
        }
    }
}

#endif
