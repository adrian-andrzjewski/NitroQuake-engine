/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "../../../src/renderer/r_native_fade_mask.h"

#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#define GLIDE_OUTPUT_WIDTH 640U
#define GLIDE_OUTPUT_HEIGHT 480U

typedef struct {
    uint32_t width, height;
} logical_mode_t;

static uint32_t glide_sample_index(uint32_t output_pixel,
        uint32_t logical_extent, uint32_t output_extent)
{
    const float uv_scale = 256.0f / (float)R_NATIVE_FADE_MASK_SIDE;
    float coordinate = ((float)output_pixel + 0.5f) *
            (float)logical_extent / (float)output_extent * uv_scale;
    return (uint32_t)(coordinate * (float)R_NATIVE_FADE_MASK_SIDE / 256.0f) %
            R_NATIVE_FADE_MASK_SIDE;
}

static void check_output_mode(const uint16_t *pixels, logical_mode_t mode)
{
    uint32_t x, y, opaque_total = 0;

    for (y = 0; y < GLIDE_OUTPUT_HEIGHT; ++y) {
        uint32_t row_opaque = 0;
        for (x = 0; x < GLIDE_OUTPUT_WIDTH; ++x) {
            uint32_t source_x = glide_sample_index(x, mode.width,
                    GLIDE_OUTPUT_WIDTH);
            uint32_t source_y = glide_sample_index(y, mode.height,
                    GLIDE_OUTPUT_HEIGHT);
            uint16_t texel = pixels[(source_y % R_NATIVE_FADE_MASK_SIDE) *
                    R_NATIVE_FADE_MASK_SIDE +
                    (source_x % R_NATIVE_FADE_MASK_SIDE)];
            uint16_t expected = (source_x & 3U) !=
                    ((source_y & 1U) << 1) ? 0x8000U : 0U;
            assert(texel == expected);
            row_opaque += (texel >> 15) & 1U;
        }
        assert(row_opaque * 4U == GLIDE_OUTPUT_WIDTH * 3U);
        opaque_total += row_opaque;
    }
    assert(opaque_total * 4U ==
            GLIDE_OUTPUT_WIDTH * GLIDE_OUTPUT_HEIGHT * 3U);
}

int main(void)
{
    static uint16_t pixels[R_NATIVE_FADE_MASK_PIXELS];
    static const logical_mode_t modes[] = {{320U, 200U}, {640U, 480U}};
    uint32_t x, y, mode;

    R_NativeFadeMaskBuild(pixels);
    for (y = 0; y < R_NATIVE_FADE_MASK_SIDE; ++y) {
        uint32_t row_opaque = 0;
        for (x = 0; x < R_NATIVE_FADE_MASK_SIDE; ++x) {
            uint16_t expected =
                    ((x & 3U) != ((y & 1U) << 1)) ? 0x8000U : 0U;
            uint16_t texel = pixels[y * R_NATIVE_FADE_MASK_SIDE + x];
            assert(texel == expected);
            assert(!(texel & 0x7fffU));
            row_opaque += (texel >> 15) & 1U;
        }
        assert(row_opaque * 4U == R_NATIVE_FADE_MASK_SIDE * 3U);
    }

    /* Model the fullscreen Glide quad sampling the logical mask at output
     * pixel centers for both 320x200 and 640x480 Quake source modes. */
    for (mode = 0; mode < sizeof(modes) / sizeof(modes[0]); ++mode)
        check_output_mode(pixels, modes[mode]);

    /* Verify the alternating Quake phase: the transparent texel moves from
     * x=0 on even rows to x=2 on odd rows. */
    assert(!R_NativeFadeMaskTexel(0, 0));
    assert(R_NativeFadeMaskTexel(1, 0) == 0x8000U);
    assert(R_NativeFadeMaskTexel(2, 1) == 0U);
    assert(R_NativeFadeMaskTexel(3, 1) == 0x8000U);
    puts("Glide fade mask: 320x200 and 640x480 scaling passed");
    return 0;
}
