/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "renderer/r_native_bsp.h"
#include "renderer/r_native_world_uv.h"
#include "renderer/native/nq_texture.h"
#include "tests/bench486/bench486_profile.h"
#include <stdio.h>
#include <string.h>

typedef enum { GR_TEXFMT_ARGB_1555, GR_TEXFMT_P_8, GR_TEXFMT_AP_88, GR_TEXFMT_RGB_565 } GrTextureFormat_t;
#define CAPACITY 174080U
static byte r_native_frame_texture_pixels[CAPACITY];
static nq_tex_palette_t r_native_frame_palette;
static nq_tex_translation_t r_native_frame_world_indexed_slots;
static struct {
    nq_tex_plan_t plan;
    nq_tex_table_t table;
} r_native_frame_texture_workspace;
/* PRODUCTION_CROP_PACKER */

static struct {
    texture_t head;
    byte texels[170000];
} texture;
static byte unpacked[sizeof(texture.texels)];
static byte expected[CAPACITY], expected_rgb565[CAPACITY];
static uint32_t random_value = 0x32dd5567;

static unsigned next_number(void)
{
    random_value = random_value * 1664525U + 1013904223U;
    return random_value >> 8;
}

int main(void)
{
    static const uint32_t sizes[][2] = {
        {320,192}, {288,64}, {64,288}, {512,192}, {16,320},
        {320,16}, {240,192}, {192,128}, {368,256}
    };
    unsigned i, case_index;
    uint32_t byte_checks = 0U, cases = 0U;
    for (i = 0U; i < 256U; ++i) {
        r_native_frame_world_indexed_slots.index[i] = (byte)((i * 39U) ^ 0x5aU);
        r_native_frame_palette.rgb[i][0] = (byte)(i * 37U);
        r_native_frame_palette.rgb[i][1] = (byte)(i * 89U);
        r_native_frame_palette.rgb[i][2] = (byte)(i * 113U);
    }
    for (case_index = 0U; case_index < sizeof(sizes)/sizeof(sizes[0]); ++case_index) {
        const uint32_t w = sizes[case_index][0], h = sizes[case_index][1];
        uint32_t offset = 0U, pass;
        texture.head.width = w;
        texture.head.height = h;
        for (i = 0U; i < MIPLEVELS; ++i) {
            uint32_t count = (w >> i) * (h >> i), j;
            texture.head.offsets[i] = sizeof(texture.head) + offset;
            for (j = 0U; j < count; ++j) {
                texture.texels[offset + j] = (byte)next_number();
                unpacked[offset + j] =
                    r_native_frame_world_indexed_slots.index[texture.texels[offset + j]];
            }
            offset += count;
        }
        for (pass = 0U; pass < 112U; ++pass) {
            r_native_world_texture_view_t view;
            uint32_t width = 16U << (next_number() % 5U);
            uint32_t height = 16U << (next_number() % 5U);
            uint32_t level, count = 0U;
            if (width > 8U * height || height > 8U * width) continue;
            view.source_x = (next_number() % (w / 16U)) * 16U;
            view.source_y = (next_number() % (h / 16U)) * 16U;
            view.width = width;
            view.height = height;
            view.cropped = 1;
            for (level = 0U; level < MIPLEVELS; ++level) {
                uint32_t source_width = w >> level, source_height = h >> level;
                const byte *base = texture.texels + texture.head.offsets[level] - sizeof(texture.head);
                uint32_t y, x;
                for (y = 0U; y < (height >> level); ++y) {
                    uint32_t row = (((view.source_y >> level) + y) % source_height) * source_width;
                    for (x = 0U; x < (width >> level); ++x) {
                        uint32_t column = ((view.source_x >> level) + x) % source_width;
                        byte index = base[row + column];
                        const uint8_t *rgb = r_native_frame_palette.rgb[index];
                        uint16_t packed = (uint16_t)(((rgb[0] >> 3) << 11) |
                                ((rgb[1] >> 2) << 5) | (rgb[2] >> 3));
                        memcpy(expected_rgb565 + count * 2U, &packed, sizeof(packed));
                        expected[count++] = r_native_frame_world_indexed_slots.index[index];
                    }
                }
            }
            memset(r_native_frame_texture_pixels, 0x7b, sizeof(r_native_frame_texture_pixels));
            if (!frame_texture_crop_prepare(&texture.head, &view, GR_TEXFMT_P_8, unpacked) ||
                count != r_native_frame_texture_workspace.plan.bytes ||
                memcmp(expected, r_native_frame_texture_pixels, count) ||
                r_native_frame_texture_pixels[count] != 0x7b) return 1;
            memset(r_native_frame_texture_pixels, 0x7b, sizeof(r_native_frame_texture_pixels));
            if (!frame_texture_crop_prepare(&texture.head, &view, GR_TEXFMT_P_8, NULL) ||
                memcmp(expected, r_native_frame_texture_pixels, count) ||
                r_native_frame_texture_pixels[count] != 0x7b) return 2;
            memset(r_native_frame_texture_pixels, 0x7b, sizeof(r_native_frame_texture_pixels));
            if (!frame_texture_crop_prepare(&texture.head, &view, GR_TEXFMT_RGB_565, NULL) ||
                count * 2U != r_native_frame_texture_workspace.plan.bytes ||
                memcmp(expected_rgb565, r_native_frame_texture_pixels, count * 2U) ||
                (count * 2U < CAPACITY && r_native_frame_texture_pixels[count * 2U] != 0x7b)) return 3;
            ++cases;
            byte_checks += count;
        }
    }
    printf("Crop copies match %lu P8 and %lu RGB565 bytes in %u cases\n",
            (unsigned long)byte_checks, (unsigned long)byte_checks * 2UL, cases);
    return 0;
}
