/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual Quake texture_t layout and independent indexed-mip conversion oracle.
 */
#include "renderer/r_native_texture.h"
#include <stdio.h>
#include <string.h>

#define R_NATIVE_TEXTURE_TEST_WIDTH 32U
#define R_NATIVE_TEXTURE_TEST_HEIGHT 32U
#define R_NATIVE_TEXTURE_TEST_PIXELS \
    (32U * 32U + 16U * 16U + 8U * 8U + 4U * 4U)

typedef union {
    uint32_t align;
    uint8_t bytes[sizeof(texture_t) + R_NATIVE_TEXTURE_TEST_PIXELS];
} r_native_texture_storage_t;

static r_native_texture_storage_t engine_texture_storage;
static nq_tex_palette_t engine_texture_palette;
static r_native_texture_workspace_t engine_texture_workspace;
static uint8_t engine_texture_output[2800];

#define NQ_TEXTURE_CHECK(condition) do { \
    if (!(condition)) { \
        printf("ENGINE_TEXTURE_FAIL=LINE%u\n", (unsigned)__LINE__); \
        return 0; \
    } \
    ++checks; \
} while (0)

static uint16_t r_native_texture_rgb565(uint32_t index)
{
    uint32_t r = engine_texture_palette.rgb[index][0];
    uint32_t g = engine_texture_palette.rgb[index][1];
    uint32_t b = engine_texture_palette.rgb[index][2];
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static uint16_t r_native_texture_argb1555(uint32_t index)
{
    uint32_t r = engine_texture_palette.rgb[index][0];
    uint32_t g = engine_texture_palette.rgb[index][1];
    uint32_t b = engine_texture_palette.rgb[index][2];
    return (uint16_t)(0x8000U | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

static uint16_t r_native_texture_read_le16(const uint8_t *source)
{
    return (uint16_t)(source[0] | ((uint16_t)source[1] << 8));
}

static uint32_t r_native_texture_fill(uint8_t index)
{
    texture_t *texture = (texture_t *)engine_texture_storage.bytes;
    uint32_t width = R_NATIVE_TEXTURE_TEST_WIDTH;
    uint32_t height = R_NATIVE_TEXTURE_TEST_HEIGHT;
    uint32_t offset = (uint32_t)sizeof(*texture), level, bytes = offset;
    for (level = 0U; level < 4U; ++level) {
        uint32_t mip_bytes = width * height;
        texture->offsets[level] = offset;
        memset(engine_texture_storage.bytes + offset, (int)(index + level), mip_bytes);
        offset += mip_bytes;
        bytes += mip_bytes;
        width >>= 1;
        height >>= 1;
    }
    return bytes;
}

static int r_native_texture_fixture_body(uint32_t *passed)
{
    texture_t *texture = (texture_t *)engine_texture_storage.bytes;
    const uint8_t *output;
    uint8_t saved[sizeof(engine_texture_output)];
    uint32_t storage_bytes, i, level, offset;
    uint32_t checks = 0U;

    memset(&engine_texture_palette, 0, sizeof(engine_texture_palette));
    for (i = 0U; i < 256U; ++i) {
        engine_texture_palette.rgb[i][0] = (uint8_t)i;
        engine_texture_palette.rgb[i][1] = (uint8_t)(255U - i);
        engine_texture_palette.rgb[i][2] = (uint8_t)(i ^ 0x5aU);
    }
    memset(engine_texture_storage.bytes, 0, sizeof(engine_texture_storage.bytes));
    memset(texture->name, 0, sizeof(texture->name));
    texture->width = R_NATIVE_TEXTURE_TEST_WIDTH;
    texture->height = R_NATIVE_TEXTURE_TEST_HEIGHT;
    storage_bytes = r_native_texture_fill(1U);
    memset(engine_texture_output, 0xa5, sizeof(engine_texture_output));
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes,
        &engine_texture_palette, &engine_texture_workspace, engine_texture_output,
        sizeof(engine_texture_output)) == NQ_TEX_OK);
    NQ_TEXTURE_CHECK(engine_texture_workspace.plan.format == NQ_TEX_RGB565 &&
        engine_texture_workspace.plan.count == 4U &&
        engine_texture_workspace.plan.bytes == R_NATIVE_TEXTURE_TEST_PIXELS * 2U);
    output = engine_texture_output;
    offset = 0U;
    for (level = 0U; level < 4U; ++level) {
        const nq_tex_level_t *mip = &engine_texture_workspace.plan.levels[level];
        uint16_t expected = r_native_texture_rgb565(1U + level);
        NQ_TEXTURE_CHECK(mip->offset == offset && mip->width == (32U >> level) &&
            mip->height == (32U >> level));
        NQ_TEXTURE_CHECK(r_native_texture_read_le16(output + offset) == expected);
        NQ_TEXTURE_CHECK(r_native_texture_read_le16(output + offset + mip->bytes - 2U) == expected);
        offset += mip->bytes;
    }
    NQ_TEXTURE_CHECK(engine_texture_output[offset] == 0xa5U &&
        engine_texture_output[sizeof(engine_texture_output) - 1U] == 0xa5U);

    /* A leading brace selects Quake's palette-index-255 coverage convention. */
    texture->name[0] = '{';
    engine_texture_storage.bytes[texture->offsets[0]] = 255U;
    engine_texture_storage.bytes[texture->offsets[0] + 1U] = 1U;
    memset(engine_texture_output, 0xa5, sizeof(engine_texture_output));
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes,
        &engine_texture_palette, &engine_texture_workspace, engine_texture_output,
        sizeof(engine_texture_output)) == NQ_TEX_OK);
    NQ_TEXTURE_CHECK(engine_texture_workspace.plan.format == NQ_TEX_ARGB1555 &&
        engine_texture_workspace.table.transparent_index == 255);
    NQ_TEXTURE_CHECK(r_native_texture_read_le16(engine_texture_output) == 0U &&
        r_native_texture_read_le16(engine_texture_output + 2U) ==
            r_native_texture_argb1555(1U));

    /* Reject malformed offsets, short allocations, output capacity and shapes
     * before touching the destination. */
    memset(engine_texture_output, 0x6b, sizeof(engine_texture_output));
    memcpy(saved, engine_texture_output, sizeof(saved));
    texture->offsets[2] += 1U;
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes,
        &engine_texture_palette, &engine_texture_workspace, engine_texture_output,
        sizeof(engine_texture_output)) == NQ_TEX_INVALID &&
        !memcmp(saved, engine_texture_output, sizeof(saved)));
    texture->offsets[2] -= 1U;
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes - 1U,
        &engine_texture_palette, &engine_texture_workspace, engine_texture_output,
        sizeof(engine_texture_output)) == NQ_TEX_CAPACITY &&
        !memcmp(saved, engine_texture_output, sizeof(saved)));
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes,
        &engine_texture_palette, &engine_texture_workspace, engine_texture_output,
        engine_texture_workspace.plan.bytes - 1U) == NQ_TEX_CAPACITY &&
        !memcmp(saved, engine_texture_output, sizeof(saved)));
    texture->width = 320U;
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes,
        &engine_texture_palette, &engine_texture_workspace, engine_texture_output,
        sizeof(engine_texture_output)) == NQ_TEX_INVALID &&
        !memcmp(saved, engine_texture_output, sizeof(saved)));
    texture->width = R_NATIVE_TEXTURE_TEST_WIDTH;
    NQ_TEXTURE_CHECK(R_NativeTexturePrepare(texture, storage_bytes,
        &engine_texture_palette, &engine_texture_workspace,
        engine_texture_storage.bytes, sizeof(engine_texture_storage.bytes)) == NQ_TEX_OVERLAP &&
        !memcmp(saved, engine_texture_output, sizeof(saved)));
    *passed += checks;
    return 1;
}

int NQ_NativeTextureFixture(uint32_t *checks)
{
    if (!checks) return 0;
    *checks = 0U;
    if (!r_native_texture_fixture_body(checks)) return 0;
    return 1;
}

#undef NQ_TEXTURE_CHECK
