/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual Quake texture_t fullbright-mask conversion and crop/mip fixture.
 */
#include "renderer/r_native_texture.h"
#include <stdio.h>
#include <string.h>

#define NQ_FULLBRIGHT_SOURCE_SIDE 32U
#define NQ_FULLBRIGHT_TARGET_SIDE 16U
#define NQ_FULLBRIGHT_SOURCE_PIXELS \
    (32U * 32U + 16U * 16U + 8U * 8U + 4U * 4U)
#define NQ_FULLBRIGHT_OUTPUT_BYTES (16U * 16U + 8U * 8U + 4U * 4U + 2U * 2U) * 2U
#define NQ_FULLBRIGHT_INDEX_BYTES \
    (16U * 16U + 8U * 8U + 4U * 4U + 2U * 2U)
#define NQ_FULLBRIGHT_SCRATCH_BYTES \
    (256U * 256U + 128U * 128U + 64U * 64U + 32U * 32U)
#define NQ_FULLBRIGHT_COMPACT_BYTES (64U * 64U + 32U * 32U + 16U * 16U + 8U * 8U)
#define NQ_FULLBRIGHT_NPOT_WIDTH 288U
#define NQ_FULLBRIGHT_NPOT_HEIGHT 192U
#define NQ_FULLBRIGHT_NPOT_SOURCE_PIXELS \
    (288U * 192U + 144U * 96U + 72U * 48U + 36U * 24U)

typedef union {
    uint32_t align;
    uint8_t bytes[sizeof(texture_t) + NQ_FULLBRIGHT_SOURCE_PIXELS];
} nq_fullbright_storage_t;

typedef union {
    uint32_t align;
    uint8_t bytes[sizeof(texture_t) + NQ_FULLBRIGHT_NPOT_SOURCE_PIXELS];
} nq_fullbright_npot_storage_t;

static nq_fullbright_storage_t nq_fullbright_storage;
static nq_fullbright_npot_storage_t nq_fullbright_npot_storage;
static nq_tex_palette_t nq_fullbright_palette;
static nq_tex_translation_t nq_fullbright_translation;
static nq_tex_table_t nq_fullbright_table;
static r_native_texture_workspace_t nq_fullbright_workspace;
static uint8_t nq_fullbright_output[NQ_FULLBRIGHT_OUTPUT_BYTES + 16U];
static uint8_t nq_fullbright_index_output[NQ_FULLBRIGHT_SCRATCH_BYTES + 16U];
static uint8_t nq_fullbright_compact_output[NQ_FULLBRIGHT_COMPACT_BYTES];

#define NQ_FULLBRIGHT_CHECK(condition) do { \
    if (!(condition)) { \
        printf("ENGINE_FULLBRIGHT_FAIL=LINE%u\n", (unsigned)__LINE__); \
        return 0; \
    } \
    ++checks; \
} while (0)

static uint16_t nq_fullbright_pixel(uint32_t index)
{
    return (uint16_t)(0x8000U |
        ((uint16_t)(nq_fullbright_palette.rgb[index][0] >> 3) << 10) |
        ((uint16_t)(nq_fullbright_palette.rgb[index][1] >> 3) << 5) |
        (uint16_t)(nq_fullbright_palette.rgb[index][2] >> 3));
}

static uint16_t nq_fullbright_read(const uint8_t *source)
{
    return (uint16_t)(source[0] | ((uint16_t)source[1] << 8));
}

static uint32_t nq_fullbright_make_texture(void)
{
    texture_t *texture = (texture_t *)nq_fullbright_storage.bytes;
    uint32_t width = NQ_FULLBRIGHT_SOURCE_SIDE;
    uint32_t height = NQ_FULLBRIGHT_SOURCE_SIDE;
    uint32_t offset = (uint32_t)sizeof(*texture), level, bytes;
    memset(nq_fullbright_storage.bytes, 0,
            sizeof(nq_fullbright_storage.bytes));
    texture->name[0] = '{';
    texture->width = NQ_FULLBRIGHT_SOURCE_SIDE;
    texture->height = NQ_FULLBRIGHT_SOURCE_SIDE;
    for (level = 0U; level < 4U; ++level) {
        uint32_t level_bytes = width * height;
        texture->offsets[level] = offset;
        memset(nq_fullbright_storage.bytes + offset, 223, level_bytes);
        offset += level_bytes;
        width >>= 1;
        height >>= 1;
    }
    bytes = offset;
    nq_fullbright_storage.bytes[texture->offsets[0] + 24U * 32U + 24U] = 224U;
    nq_fullbright_storage.bytes[texture->offsets[0] + 24U * 32U] = 225U;
    nq_fullbright_storage.bytes[texture->offsets[0] + 24U] = 226U;
    nq_fullbright_storage.bytes[texture->offsets[0]] = 255U;
    nq_fullbright_storage.bytes[texture->offsets[1] + 12U * 16U + 12U] = 240U;
    nq_fullbright_storage.bytes[texture->offsets[2] + 6U * 8U + 6U] = 250U;
    nq_fullbright_storage.bytes[texture->offsets[3] + 3U * 4U + 3U] = 255U;
    return bytes;
}

static uint32_t nq_fullbright_make_npot_texture(void)
{
    texture_t *texture = (texture_t *)nq_fullbright_npot_storage.bytes;
    uint32_t width = NQ_FULLBRIGHT_NPOT_WIDTH;
    uint32_t height = NQ_FULLBRIGHT_NPOT_HEIGHT;
    uint32_t offset = (uint32_t)sizeof(*texture), level;
    memset(nq_fullbright_npot_storage.bytes, 0,
            sizeof(nq_fullbright_npot_storage.bytes));
    texture->name[0] = 'w';
    texture->width = NQ_FULLBRIGHT_NPOT_WIDTH;
    texture->height = NQ_FULLBRIGHT_NPOT_HEIGHT;
    for (level = 0U; level < 4U; ++level) {
        uint32_t level_bytes = width * height;
        texture->offsets[level] = offset;
        memset(nq_fullbright_npot_storage.bytes + offset, 223U, level_bytes);
        offset += level_bytes;
        width >>= 1;
        height >>= 1;
    }
    nq_fullbright_npot_storage.bytes[texture->offsets[0] +
        160U * NQ_FULLBRIGHT_NPOT_WIDTH + 256U] = 225U;
    nq_fullbright_npot_storage.bytes[texture->offsets[0] +
        160U * NQ_FULLBRIGHT_NPOT_WIDTH] = 224U;
    nq_fullbright_npot_storage.bytes[texture->offsets[0] + 256U] = 226U;
    nq_fullbright_npot_storage.bytes[texture->offsets[0]] = 227U;
    nq_fullbright_npot_storage.bytes[texture->offsets[1] +
        80U * 144U + 128U] = 240U;
    nq_fullbright_npot_storage.bytes[texture->offsets[1] +
        80U * 144U] = 241U;
    nq_fullbright_npot_storage.bytes[texture->offsets[1] + 128U] = 242U;
    nq_fullbright_npot_storage.bytes[texture->offsets[1]] = 243U;
    nq_fullbright_npot_storage.bytes[texture->offsets[2] +
        40U * 72U + 64U] = 250U;
    nq_fullbright_npot_storage.bytes[texture->offsets[2] +
        40U * 72U] = 251U;
    nq_fullbright_npot_storage.bytes[texture->offsets[2] + 64U] = 252U;
    nq_fullbright_npot_storage.bytes[texture->offsets[2]] = 253U;
    nq_fullbright_npot_storage.bytes[texture->offsets[3] +
        20U * 36U + 32U] = 254U;
    nq_fullbright_npot_storage.bytes[texture->offsets[3] +
        20U * 36U] = 249U;
    nq_fullbright_npot_storage.bytes[texture->offsets[3] + 32U] = 248U;
    nq_fullbright_npot_storage.bytes[texture->offsets[3]] = 247U;
    return offset;
}

static int nq_fullbright_fixture_body(uint32_t *passed)
{
    texture_t *texture = (texture_t *)nq_fullbright_storage.bytes;
    uint8_t baseline[NQ_FULLBRIGHT_OUTPUT_BYTES];
    uint8_t saved[NQ_FULLBRIGHT_OUTPUT_BYTES + 16U];
    const uint32_t light_values[] = {0U, 64U, 127U, 255U};
    const nq_tex_format_t mask_formats[] = { NQ_TEX_INDEX8, NQ_TEX_ARGB1555 };
    uint32_t checks = 0U, bytes, npot_bytes, i, level, light;
    uint32_t level1_offset = 16U * 16U * 2U;
    uint32_t level2_offset = level1_offset + 8U * 8U * 2U;
    uint32_t level3_offset = level2_offset + 4U * 4U * 2U;
    int has_texels;

    for (i = 0U; i < 256U; ++i) {
        nq_fullbright_palette.rgb[i][0] = (uint8_t)i;
        nq_fullbright_palette.rgb[i][1] = (uint8_t)(255U - i);
        nq_fullbright_palette.rgb[i][2] = (uint8_t)(i ^ 0x5aU);
        nq_fullbright_translation.index[i] = (uint8_t)(255U - i);
    }
    bytes = nq_fullbright_make_texture();
    memset(nq_fullbright_output, 0x6b, sizeof(nq_fullbright_output));
    has_texels = -1;
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, NULL, NQ_TEX_ARGB1555, 255, 24U, 24U,
        NQ_FULLBRIGHT_TARGET_SIDE, NQ_FULLBRIGHT_TARGET_SIDE,
        NQ_FULLBRIGHT_TARGET_SIDE, NQ_FULLBRIGHT_TARGET_SIDE,
        &nq_fullbright_workspace, nq_fullbright_output,
        sizeof(nq_fullbright_output), &has_texels) == NQ_TEX_OK);
    NQ_FULLBRIGHT_CHECK(has_texels == 1 &&
        nq_fullbright_workspace.plan.format == NQ_TEX_ARGB1555 &&
        nq_fullbright_workspace.plan.count == 4U &&
        nq_fullbright_workspace.plan.bytes == NQ_FULLBRIGHT_OUTPUT_BYTES);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output) ==
        nq_fullbright_pixel(224U));
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output + 2U) == 0U);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output + 8U * 2U) ==
        nq_fullbright_pixel(225U));
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output + 8U * 16U * 2U) ==
        nq_fullbright_pixel(226U));
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output +
        (8U * 16U + 8U) * 2U) == 0U);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output +
        level1_offset) == nq_fullbright_pixel(240U));
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output +
        level2_offset) == nq_fullbright_pixel(250U));
    NQ_FULLBRIGHT_CHECK(nq_fullbright_read(nq_fullbright_output +
        level3_offset) == 0U);
    memcpy(baseline, nq_fullbright_output, sizeof(baseline));
    for (light = 0U; light < sizeof(light_values) / sizeof(light_values[0]);
            ++light) {
        unsigned index;
        (void)light_values[light];
        NQ_FULLBRIGHT_CHECK(NQ_TextureBuildFullbrightTable(
            NQ_TEX_ARGB1555, &nq_fullbright_palette, NULL, 255,
            &nq_fullbright_table) == NQ_TEX_OK);
        for (index = 0U; index < 256U; ++index) {
            uint16_t mask = nq_fullbright_table.texel[index];
            NQ_FULLBRIGHT_CHECK((mask & 0x8000U) ==
                ((index >= 224U && index != 255U) ? 0x8000U : 0U));
        }
        NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
            &nq_fullbright_palette, NULL, NQ_TEX_ARGB1555, 255, 24U, 24U,
            NQ_FULLBRIGHT_TARGET_SIDE, NQ_FULLBRIGHT_TARGET_SIDE,
            NQ_FULLBRIGHT_TARGET_SIDE, NQ_FULLBRIGHT_TARGET_SIDE,
            &nq_fullbright_workspace, nq_fullbright_output,
            sizeof(nq_fullbright_output), &has_texels) == NQ_TEX_OK &&
            !memcmp(baseline, nq_fullbright_output, sizeof(baseline)));
    }
    NQ_FULLBRIGHT_CHECK(NQ_TextureBuildFullbrightTable(
        NQ_TEX_ARGB1555, &nq_fullbright_palette,
        &nq_fullbright_translation, -1,
        &nq_fullbright_table) == NQ_TEX_OK);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_table.texel[223U] == 0U &&
        nq_fullbright_table.texel[224U] == nq_fullbright_pixel(31U) &&
        (nq_fullbright_table.texel[255U] & 0x8000U));
    NQ_FULLBRIGHT_CHECK(NQ_TextureBuildFullbrightTable(
        NQ_TEX_ARGB1555, &nq_fullbright_palette,
        &nq_fullbright_translation, 255,
        &nq_fullbright_table) == NQ_TEX_OK &&
        nq_fullbright_table.texel[255U] == 0U);

    NQ_FULLBRIGHT_CHECK(NQ_TexturePlan(NQ_FULLBRIGHT_TARGET_SIDE,
        NQ_FULLBRIGHT_TARGET_SIDE, 4U, NQ_TEX_INDEX8,
        &nq_fullbright_workspace.plan) == NQ_TEX_OK &&
        nq_fullbright_workspace.plan.bytes == NQ_FULLBRIGHT_INDEX_BYTES &&
        nq_fullbright_workspace.plan.bytes * 2U ==
            NQ_FULLBRIGHT_OUTPUT_BYTES);
    NQ_FULLBRIGHT_CHECK(NQ_TextureBuildFullbrightTable(
        NQ_TEX_INDEX8, &nq_fullbright_palette,
        &nq_fullbright_translation, 255, &nq_fullbright_table) == NQ_TEX_OK &&
        nq_fullbright_table.format == NQ_TEX_INDEX8 &&
        nq_fullbright_table.texel[223U] == 0U &&
        nq_fullbright_table.texel[224U] == 224U &&
        nq_fullbright_table.texel[255U] == 0U);
    memset(nq_fullbright_index_output, 0x3c,
            sizeof(nq_fullbright_index_output));
    has_texels = -1;
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, &nq_fullbright_translation, NQ_TEX_INDEX8,
        255, 24U, 24U, NQ_FULLBRIGHT_TARGET_SIDE,
        NQ_FULLBRIGHT_TARGET_SIDE, NQ_FULLBRIGHT_TARGET_SIDE,
        NQ_FULLBRIGHT_TARGET_SIDE, &nq_fullbright_workspace,
        nq_fullbright_index_output, sizeof(nq_fullbright_index_output),
        &has_texels) == NQ_TEX_OK && has_texels == 1 &&
        nq_fullbright_workspace.plan.format == NQ_TEX_INDEX8 &&
        nq_fullbright_workspace.plan.bytes == NQ_FULLBRIGHT_INDEX_BYTES);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[0] == 224U &&
        nq_fullbright_index_output[1] == 0U &&
        nq_fullbright_index_output[16U * 16U] == 240U &&
        nq_fullbright_index_output[16U * 16U + 1U] == 0U &&
        nq_fullbright_index_output[16U * 16U + 8U * 8U] == 250U &&
        nq_fullbright_index_output[NQ_FULLBRIGHT_INDEX_BYTES - 1U] == 0U);

    memset(nq_fullbright_index_output, 0x3c,
            sizeof(nq_fullbright_index_output));
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, &nq_fullbright_translation, NQ_TEX_INDEX8,
        255, 24U, 24U, 16U, 16U, 256U, 256U,
        &nq_fullbright_workspace, nq_fullbright_index_output,
        sizeof(nq_fullbright_index_output), &has_texels) == NQ_TEX_OK &&
        has_texels == 1 &&
        nq_fullbright_workspace.plan.bytes == NQ_FULLBRIGHT_SCRATCH_BYTES);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[0] == 224U &&
        nq_fullbright_index_output[15U] == 224U &&
        nq_fullbright_index_output[16U] == 0U &&
        nq_fullbright_index_output[128U] == 225U &&
        nq_fullbright_index_output[256U * 256U] == 240U &&
        nq_fullbright_index_output[256U * 256U + 15U] == 240U &&
        nq_fullbright_index_output[256U * 256U + 16U] == 0U &&
        nq_fullbright_index_output[256U * 256U + 128U * 128U] == 250U &&
        nq_fullbright_index_output[NQ_FULLBRIGHT_SCRATCH_BYTES - 1U] == 0U);
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, &nq_fullbright_translation, NQ_TEX_INDEX8,
        255, 24U, 24U, 64U, 64U, 256U, 256U,
        &nq_fullbright_workspace, nq_fullbright_index_output,
        sizeof(nq_fullbright_index_output), &has_texels) == NQ_TEX_OK &&
        has_texels == 1);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[0] == 224U &&
        nq_fullbright_index_output[32U] == 225U &&
        nq_fullbright_index_output[32U * 256U] == 226U &&
        nq_fullbright_index_output[256U * 256U] == 240U &&
        nq_fullbright_index_output[256U * 256U + 16U] == 0U);
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, &nq_fullbright_translation, NQ_TEX_INDEX8,
        255, 24U, 24U, 64U, 64U, 64U, 64U,
        &nq_fullbright_workspace, nq_fullbright_compact_output,
        sizeof(nq_fullbright_compact_output), &has_texels) == NQ_TEX_OK &&
        has_texels == 1 &&
        nq_fullbright_workspace.plan.bytes == NQ_FULLBRIGHT_COMPACT_BYTES);
    for (level = 0U; level < 4U; ++level) {
        const nq_tex_level_t *compact = &nq_fullbright_workspace.plan.levels[level];
        uint32_t wide = compact->width * 4U;
        uint32_t wide_offset = compact->offset * 16U;
        uint32_t x, y;
        for (y = 0U; y < wide; ++y) {
            for (x = 0U; x < wide; ++x) {
                NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[wide_offset + y * wide + x] ==
                    nq_fullbright_compact_output[compact->offset +
                        (y / 4U) * compact->width + x / 4U]);
            }
        }
    }

    npot_bytes = nq_fullbright_make_npot_texture();
    has_texels = -1;
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(
        (const texture_t *)nq_fullbright_npot_storage.bytes, npot_bytes,
        &nq_fullbright_palette, NULL, NQ_TEX_INDEX8, -1,
        256U, 160U, 512U, 256U, 256U, 256U,
        &nq_fullbright_workspace, nq_fullbright_index_output,
        sizeof(nq_fullbright_index_output), &has_texels) == NQ_TEX_OK &&
        has_texels == 1);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[0] == 225U &&
        nq_fullbright_index_output[16U] == 224U &&
        nq_fullbright_index_output[32U * 256U] == 226U &&
        nq_fullbright_index_output[32U * 256U + 16U] == 227U &&
        nq_fullbright_index_output[255U] == 0U);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[256U * 256U] == 240U &&
        nq_fullbright_index_output[256U * 256U + 8U] == 241U &&
        nq_fullbright_index_output[256U * 256U + 16U * 128U] == 242U &&
        nq_fullbright_index_output[256U * 256U + 16U * 128U + 8U] == 243U);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[320U * 256U] == 250U &&
        nq_fullbright_index_output[320U * 256U + 4U] == 251U &&
        nq_fullbright_index_output[320U * 256U + 8U * 64U] == 252U &&
        nq_fullbright_index_output[320U * 256U + 8U * 64U + 4U] == 253U);
    NQ_FULLBRIGHT_CHECK(nq_fullbright_index_output[336U * 256U] == 254U &&
        nq_fullbright_index_output[336U * 256U + 2U] == 249U &&
        nq_fullbright_index_output[336U * 256U + 4U * 32U] == 248U &&
        nq_fullbright_index_output[336U * 256U + 4U * 32U + 2U] == 247U);

    memset(nq_fullbright_output, 0x4d, sizeof(nq_fullbright_output));
    memcpy(saved, nq_fullbright_output, sizeof(saved));
    has_texels = 77;
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, NULL, NQ_TEX_ARGB1555, 255,
        24U, 24U, 16U, 16U, 16U, 16U,
        &nq_fullbright_workspace, nq_fullbright_output,
        NQ_FULLBRIGHT_OUTPUT_BYTES - 1U, &has_texels) == NQ_TEX_CAPACITY &&
        has_texels == 77 && !memcmp(saved, nq_fullbright_output, sizeof(saved)));
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, NULL, NQ_TEX_ARGB1555, 255,
        24U, 24U, 16U, 16U, 17U, 16U,
        &nq_fullbright_workspace, nq_fullbright_output,
        sizeof(nq_fullbright_output), &has_texels) == NQ_TEX_INVALID &&
        has_texels == 77 && !memcmp(saved, nq_fullbright_output, sizeof(saved)));
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, NULL, NQ_TEX_ARGB1555, 255,
        24U, 24U, 16U, 16U, 16U, 16U,
        &nq_fullbright_workspace, nq_fullbright_storage.bytes,
        sizeof(nq_fullbright_storage.bytes), &has_texels) == NQ_TEX_OVERLAP &&
        has_texels == 77 && !memcmp(saved, nq_fullbright_output, sizeof(saved)));

    for (level = 0U; level < 4U; ++level) {
        uint32_t width = NQ_FULLBRIGHT_SOURCE_SIDE >> level;
        uint32_t height = NQ_FULLBRIGHT_SOURCE_SIDE >> level;
        memset(nq_fullbright_storage.bytes + texture->offsets[level], 223U,
                width * height);
    }
    has_texels = -1;
    NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
        &nq_fullbright_palette, NULL, NQ_TEX_ARGB1555, 255,
        24U, 24U, 16U, 16U, 16U, 16U,
        &nq_fullbright_workspace, nq_fullbright_output,
        sizeof(nq_fullbright_output), &has_texels) == NQ_TEX_OK &&
        has_texels == 0);
    for (i = 0U; i < NQ_FULLBRIGHT_OUTPUT_BYTES; ++i)
        if (nq_fullbright_output[i] != 0U) break;
    NQ_FULLBRIGHT_CHECK(i == NQ_FULLBRIGHT_OUTPUT_BYTES);

    for (i = 0U; i < sizeof(mask_formats) / sizeof(mask_formats[0]); ++i) {
        nq_tex_format_t format = mask_formats[i];
        uint32_t k, output_bytes, last_mip;
        uint8_t *pixels = nq_fullbright_storage.bytes + texture->offsets[0];
        uint8_t *smallest = nq_fullbright_storage.bytes + texture->offsets[3];

        /* Index 255 is transparent even though it is in the bright range. */
        memset(pixels, 255U, bytes - texture->offsets[0]);
        memset(nq_fullbright_index_output, 0x3c, sizeof(nq_fullbright_index_output));
        NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
            &nq_fullbright_palette, NULL, format, 255, 0U, 0U, 16U, 16U,
            64U, 64U, &nq_fullbright_workspace, nq_fullbright_index_output,
            sizeof(nq_fullbright_index_output), &has_texels) == NQ_TEX_OK && !has_texels);
        output_bytes = nq_fullbright_workspace.plan.bytes;
        for (k = 0U; k < output_bytes && !nq_fullbright_index_output[k]; ++k) {}
        NQ_FULLBRIGHT_CHECK(k == output_bytes && nq_fullbright_index_output[k] == 0x3cU);

        smallest[15] = 244U;
        NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
            &nq_fullbright_palette, NULL, format, 255, 0U, 0U, 16U, 16U,
            64U, 64U, &nq_fullbright_workspace, nq_fullbright_index_output,
            sizeof(nq_fullbright_index_output), &has_texels) == NQ_TEX_OK && !has_texels);
        smallest[0] = 244U;
        NQ_FULLBRIGHT_CHECK(R_NativeTexturePrepareFullbright(texture, bytes,
            &nq_fullbright_palette, NULL, format, 255, 0U, 0U, 16U, 16U,
            64U, 64U, &nq_fullbright_workspace, nq_fullbright_index_output,
            sizeof(nq_fullbright_index_output), &has_texels) == NQ_TEX_OK && has_texels);
        last_mip = nq_fullbright_workspace.plan.levels[3].offset;
        NQ_FULLBRIGHT_CHECK(format == NQ_TEX_INDEX8 ?
            nq_fullbright_index_output[last_mip] == 244U :
            nq_fullbright_read(nq_fullbright_index_output + last_mip) ==
                nq_fullbright_pixel(244U));
    }

    *passed += checks;
    return 1;
}

int NQ_NativeFullbrightFixture(uint32_t *checks)
{
    if (!checks) return 0;
    *checks = 0U;
    if (!nq_fullbright_fixture_body(checks)) return 0;
    return 1;
}

#ifndef NQ_FULLBRIGHT_OBSERVER
int main(void)
{
    uint32_t checks = 0U;
    if (!NQ_NativeFullbrightFixture(&checks)) return 1;
    printf("NATIVE_FULLBRIGHT_PASS CHECKS=%u\n", (unsigned)checks);
    return 0;
}
#endif

#undef NQ_FULLBRIGHT_CHECK
