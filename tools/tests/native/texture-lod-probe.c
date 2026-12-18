/* SPDX-License-Identifier: GPL-2.0-or-later
 * Bounded mip-label payload fixture for the DOSBox-X scene LOD probe.
 */
#include "renderer/r_native_texture.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static unsigned checks;

#define CHECK(expr) do { \
    ++checks; \
    if (!(expr)) { \
        fprintf(stderr, "FAIL line=%d check=%u: %s\n", \
                __LINE__, checks, #expr); \
        return 1; \
    } \
} while (0)

int main(void)
{
    static const uint16_t p8_labels[MIPLEVELS] = {224U, 232U, 244U, 252U};
    static const uint16_t rgb565_labels[MIPLEVELS] = {
        0xf800U, 0x07e0U, 0x001fU, 0xffe0U
    };
    uint8_t bytes[128], before[128];
    uint32_t level, i, offset;

    memset(bytes, 0xa5, sizeof(bytes));
    CHECK(R_NativeTextureFillMipLabels(bytes, 43U, 8U, 4U, 1U,
                p8_labels));
    offset = 0U;
    for (level = 0U; level < MIPLEVELS; ++level) {
        uint32_t width = 8U >> level;
        uint32_t height = 4U >> level;
        if (!width) width = 1U;
        if (!height) height = 1U;
        uint32_t count = width * height;
        for (i = 0U; i < count; ++i)
            CHECK(bytes[offset + i] == (uint8_t)p8_labels[level]);
        offset += count;
    }
    CHECK(offset == 43U);
    CHECK(bytes[43] == 0xa5U);

    memset(bytes, 0xa5, sizeof(bytes));
    CHECK(R_NativeTextureFillMipLabels(bytes, 86U, 8U, 4U, 2U,
                rgb565_labels));
    offset = 0U;
    for (level = 0U; level < MIPLEVELS; ++level) {
        uint32_t width = 8U >> level;
        uint32_t height = 4U >> level;
        if (!width) width = 1U;
        if (!height) height = 1U;
        uint32_t count = width * height;
        for (i = 0U; i < count; ++i) {
            CHECK(bytes[offset + i * 2U] ==
                    (uint8_t)rgb565_labels[level]);
            CHECK(bytes[offset + i * 2U + 1U] ==
                    (uint8_t)(rgb565_labels[level] >> 8));
        }
        offset += count * 2U;
    }
    CHECK(offset == 86U);

    memset(bytes, 0xa5, sizeof(bytes));
    memcpy(before, bytes, sizeof(bytes));
    CHECK(!R_NativeTextureFillMipLabels(bytes, 85U, 8U, 4U, 2U,
                rgb565_labels));
    CHECK(memcmp(bytes, before, sizeof(bytes)) == 0);
    CHECK(!R_NativeTextureFillMipLabels(bytes, sizeof(bytes), 8U, 4U, 3U,
                rgb565_labels));
    CHECK(!R_NativeTextureFillMipLabels(bytes, sizeof(bytes), 8U, 4U, 1U,
                NULL));
    CHECK(!R_NativeTextureFillMipLabels(NULL, sizeof(bytes), 8U, 4U, 1U,
                p8_labels));
    CHECK(!R_NativeTextureFillMipLabels(bytes, sizeof(bytes), 0U, 4U, 1U,
                p8_labels));

    {
        static const uint16_t invalid_p8[MIPLEVELS] = {224U, 232U, 244U, 256U};
        memset(bytes, 0x3c, sizeof(bytes));
        memcpy(before, bytes, sizeof(bytes));
        CHECK(!R_NativeTextureFillMipLabels(bytes, sizeof(bytes), 8U, 4U,
                    1U, invalid_p8));
        CHECK(memcmp(bytes, before, sizeof(bytes)) == 0);
    }

    {
        union {
            uint16_t labels[MIPLEVELS];
            uint8_t storage[128];
        } alias;
        uint32_t source[4] = {0U, 0U, 0U, 0U};
        uint16_t saved[MIPLEVELS] = {224U, 232U, 244U, 252U};
        memcpy(alias.labels, saved, sizeof(saved));
        CHECK(R_NativeTextureFillMipLabels(alias.storage,
                    sizeof(alias.storage), 8U, 4U, 1U, alias.labels));
        source[0] = alias.storage[0];
        source[1] = alias.storage[32];
        source[2] = alias.storage[40];
        source[3] = alias.storage[42];
        CHECK(source[0] == 224U && source[1] == 232U &&
                source[2] == 244U && source[3] == 252U);
    }

    printf("Native texture LOD labels PASS checks=%u\n", checks);
    return 0;
}
