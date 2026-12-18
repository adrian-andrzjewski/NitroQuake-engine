/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host-only integration oracle for Quake texture preparation and SST CPU plans.
 * No TMU access, device capability or GPU-backed allocation is used.
 */
#include "renderer/r_native_texture.h"
#include "renderer/native/nq_sst_arena.h"
#include "renderer/native/nq_sst_texture.h"
#include <stdio.h>
#include <string.h>

#define STAGE_WIDTH 32U
#define STAGE_HEIGHT 32U
#define STAGE_PIXELS (32U * 32U + 16U * 16U + 8U * 8U + 4U * 4U)
#define STAGE_LEVELS 4U
#define STAGE_PAYLOAD_BYTES (STAGE_PIXELS * 2U)
#define STAGE_PAYLOAD_CAPACITY (STAGE_PAYLOAD_BYTES + 16U)
#define STAGE_WORD_COUNT 680U
#define STAGE_WORD_CAPACITY (STAGE_WORD_COUNT + 8U)
#define STAGE_BANK_BYTES 0x100000U
#define STAGE_PREFIX_BYTES 172032U
#define STAGE_STORAGE_BYTES 2720U

typedef union {
    uint32_t alignment;
    uint8_t bytes[sizeof(texture_t) + STAGE_PIXELS];
} stage_texture_storage_t;

static stage_texture_storage_t stage_texture_storage;
static nq_tex_palette_t stage_palette;
static r_native_texture_workspace_t stage_workspace;
static uint8_t stage_payload[STAGE_PAYLOAD_CAPACITY];
static uint8_t stage_expected_payload[STAGE_PAYLOAD_BYTES];
static uint32_t stage_words[STAGE_WORD_CAPACITY];
static uint32_t stage_expected_words[STAGE_WORD_COUNT];
static nq_sst_download_t stage_download_plan;
static nq_sst_download_t stage_download_packed;
static nq_sst_storage_t stage_storage;
static nq_sst_placement_t stage_placement;
static nq_sst_arena_t stage_arena;
static nq_sst_allocation_t stage_slots[2];
static nq_sst_handle_t stage_handles[2];
static nq_sst_allocation_t stage_allocation;
static uint32_t stage_checks;

#define STAGE_CHECK(condition) do { \
    if (!(condition)) { \
        printf("BSP_TEXTURE_STAGE_FAIL=LINE%u\n", (unsigned)__LINE__); \
        return 0; \
    } \
    ++stage_checks; \
} while (0)

static uint32_t stage_make_texture(int masked)
{
    texture_t *texture = (texture_t *)stage_texture_storage.bytes;
    uint32_t width = STAGE_WIDTH, height = STAGE_HEIGHT;
    uint32_t offset = (uint32_t)sizeof(*texture), level, x, y;

    memset(stage_texture_storage.bytes, 0, sizeof(stage_texture_storage.bytes));
    memset(texture->name, 0, sizeof(texture->name));
    if (masked) memcpy(texture->name, "{stage", 7U);
    else memcpy(texture->name, "stage", 6U);
    texture->width = STAGE_WIDTH;
    texture->height = STAGE_HEIGHT;
    for (level = 0U; level < STAGE_LEVELS; ++level) {
        texture->offsets[level] = (int)offset;
        for (y = 0U; y < height; ++y) {
            for (x = 0U; x < width; ++x) {
                uint32_t index = (17U * x + 7U * y + 31U * level + 5U) % 255U;
                if (masked && x == 0U && y == 0U) index = 255U;
                stage_texture_storage.bytes[offset + y * width + x] = (uint8_t)index;
            }
        }
        offset += width * height;
        width >>= 1;
        height >>= 1;
    }
    return offset;
}

static uint16_t stage_expected_texel(uint8_t index, int masked)
{
    uint32_t r, g, b;
    if (masked && index == 255U) return 0U;
    r = stage_palette.rgb[index][0];
    g = stage_palette.rgb[index][1];
    b = stage_palette.rgb[index][2];
    if (masked)
        return (uint16_t)(0x8000U | ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
    return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static uint16_t stage_read_le16(const uint8_t *source)
{
    return (uint16_t)((uint16_t)source[0] | ((uint16_t)source[1] << 8));
}

static int stage_build_payload_oracle(int masked)
{
    const texture_t *texture = (const texture_t *)stage_texture_storage.bytes;
    uint32_t width = STAGE_WIDTH, height = STAGE_HEIGHT;
    uint32_t output_offset = 0U, level, x, y;

    for (level = 0U; level < STAGE_LEVELS; ++level) {
        const uint8_t *source = stage_texture_storage.bytes + texture->offsets[level];
        for (y = 0U; y < height; ++y) {
            for (x = 0U; x < width; ++x) {
                uint16_t texel = stage_expected_texel(source[y * width + x], masked);
                stage_expected_payload[output_offset++] = (uint8_t)texel;
                stage_expected_payload[output_offset++] = (uint8_t)(texel >> 8);
            }
        }
        width >>= 1;
        height >>= 1;
    }
    return output_offset == STAGE_PAYLOAD_BYTES;
}

static int stage_build_word_oracle(void)
{
    uint32_t width = STAGE_WIDTH, height = STAGE_HEIGHT;
    uint32_t payload_offset = 0U, word_offset = 0U, level, x, y;

    for (level = 0U; level < STAGE_LEVELS; ++level) {
        for (y = 0U; y < height; ++y) {
            for (x = 0U; x < width; x += 2U) {
                uint16_t lo = stage_read_le16(stage_expected_payload + payload_offset);
                uint16_t hi = 0U;
                payload_offset += 2U;
                if (x + 1U < width) {
                    hi = stage_read_le16(stage_expected_payload + payload_offset);
                    payload_offset += 2U;
                }
                stage_expected_words[word_offset++] = (uint32_t)lo | ((uint32_t)hi << 16);
            }
        }
        width >>= 1;
        height >>= 1;
    }
    return payload_offset == STAGE_PAYLOAD_BYTES && word_offset == STAGE_WORD_COUNT;
}

static int stage_prepare_and_check(int masked, uint32_t allocation_index)
{
    static const uint32_t expected_storage_offsets[STAGE_LEVELS] = {0U, 2048U, 2560U, 2688U};
    static const uint32_t expected_storage_bytes[STAGE_LEVELS] = {2048U, 512U, 128U, 32U};
    uint32_t storage_bytes = stage_make_texture(masked);
    uint32_t expected_base, expected_begin, expected_end, encoded_base;
    uint32_t width, height, level, word_cursor;
    const uint32_t first_lod = 3U;

    memset(stage_payload, 0xa5, sizeof(stage_payload));
    STAGE_CHECK(R_NativeTexturePrepare((const texture_t *)stage_texture_storage.bytes,
        storage_bytes, &stage_palette, &stage_workspace, stage_payload,
        sizeof(stage_payload)) == NQ_TEX_OK);
    STAGE_CHECK(stage_workspace.plan.format == (masked ? NQ_TEX_ARGB1555 : NQ_TEX_RGB565));
    STAGE_CHECK(stage_workspace.plan.count == STAGE_LEVELS &&
        stage_workspace.plan.bytes == STAGE_PAYLOAD_BYTES);
    STAGE_CHECK(stage_build_payload_oracle(masked));
    STAGE_CHECK(!memcmp(stage_payload, stage_expected_payload, STAGE_PAYLOAD_BYTES));
    STAGE_CHECK(stage_payload[STAGE_PAYLOAD_BYTES] == 0xa5U &&
        stage_payload[sizeof(stage_payload) - 1U] == 0xa5U);

    memset(&stage_download_plan, 0xa5, sizeof(stage_download_plan));
    STAGE_CHECK(NQ_SST_DownloadPlan16(&stage_workspace.plan, &stage_download_plan) == NQ_TEX_OK);
    STAGE_CHECK(stage_download_plan.count == STAGE_LEVELS &&
        stage_download_plan.words == STAGE_WORD_COUNT &&
        stage_download_plan.first_lod == first_lod &&
        stage_download_plan.width == STAGE_WIDTH && stage_download_plan.height == STAGE_HEIGHT &&
        stage_download_plan.format == (masked ? NQ_TEX_ARGB1555 : NQ_TEX_RGB565));
    width = STAGE_WIDTH;
    height = STAGE_HEIGHT;
    word_cursor = 0U;
    for (level = 0U; level < STAGE_LEVELS; ++level) {
        const nq_sst_download_level_t *download = &stage_download_plan.levels[level];
        uint32_t row_words = width > 1U ? width / 2U : 1U;
        STAGE_CHECK(download->word_offset == word_cursor &&
            download->row_words == row_words && download->rows == height &&
            download->download_offset == ((first_lod + level) << 17));
        word_cursor += row_words * height;
        width >>= 1;
        height >>= 1;
    }
    STAGE_CHECK(word_cursor == STAGE_WORD_COUNT);

    memset(stage_words, 0xc3, sizeof(stage_words));
    memset(&stage_download_packed, 0x5a, sizeof(stage_download_packed));
    STAGE_CHECK(NQ_SST_DownloadPack16(&stage_workspace.plan, stage_payload,
        stage_workspace.plan.bytes, stage_words, STAGE_WORD_CAPACITY,
        &stage_download_packed) == NQ_TEX_OK);
    STAGE_CHECK(stage_build_word_oracle());
    STAGE_CHECK(!memcmp(stage_words, stage_expected_words, sizeof(stage_expected_words)));
    STAGE_CHECK(stage_download_packed.count == stage_download_plan.count &&
        stage_download_packed.words == stage_download_plan.words &&
        stage_download_packed.width == stage_download_plan.width &&
        stage_download_packed.height == stage_download_plan.height &&
        stage_download_packed.first_lod == stage_download_plan.first_lod &&
        stage_download_packed.format == stage_download_plan.format);
    for (level = 0U; level < STAGE_LEVELS; ++level) {
        STAGE_CHECK(stage_download_packed.levels[level].word_offset ==
                stage_download_plan.levels[level].word_offset &&
            stage_download_packed.levels[level].row_words ==
                stage_download_plan.levels[level].row_words &&
            stage_download_packed.levels[level].rows ==
                stage_download_plan.levels[level].rows &&
            stage_download_packed.levels[level].download_offset ==
                stage_download_plan.levels[level].download_offset);
    }
    STAGE_CHECK(stage_words[STAGE_WORD_COUNT] == 0xc3c3c3c3U &&
        stage_words[STAGE_WORD_CAPACITY - 1U] == 0xc3c3c3c3U);

    memset(&stage_storage, 0xa5, sizeof(stage_storage));
    STAGE_CHECK(NQ_SST_StoragePlan16(&stage_workspace.plan, &stage_storage) == NQ_TEX_OK);
    STAGE_CHECK(stage_storage.count == STAGE_LEVELS && stage_storage.bytes == STAGE_STORAGE_BYTES &&
        stage_storage.prefix_bytes == STAGE_PREFIX_BYTES && stage_storage.first_lod == 3U &&
        stage_storage.last_lod == 6U);
    for (level = 0U; level < STAGE_LEVELS; ++level) {
        STAGE_CHECK(stage_storage.levels[level].offset == expected_storage_offsets[level] &&
            stage_storage.levels[level].bytes == expected_storage_bytes[level]);
        STAGE_CHECK(stage_storage.levels[level].offset !=
            stage_download_plan.levels[level].download_offset);
    }

    memset(&stage_placement, 0xa5, sizeof(stage_placement));
    STAGE_CHECK(NQ_SST_PlaceTexture16(&stage_workspace.plan, STAGE_PREFIX_BYTES,
        STAGE_BANK_BYTES, &stage_placement) == NQ_TEX_OK);
    STAGE_CHECK(stage_placement.begin == STAGE_PREFIX_BYTES &&
        stage_placement.end == STAGE_PREFIX_BYTES + STAGE_STORAGE_BYTES &&
        stage_placement.virtual_base_bytes == 0);
    encoded_base = 0xa5a5a5a5U;
    STAGE_CHECK(NQ_SST_TextureBase16(&stage_workspace.plan, STAGE_PREFIX_BYTES,
        STAGE_BANK_BYTES, &encoded_base) == NQ_TEX_OK && encoded_base == 0U);

    expected_begin = STAGE_PREFIX_BYTES + allocation_index * STAGE_STORAGE_BYTES;
    expected_end = expected_begin + STAGE_STORAGE_BYTES;
    expected_base = allocation_index * (STAGE_STORAGE_BYTES / 8U);
    STAGE_CHECK(NQ_SST_ArenaReserve(&stage_arena, &stage_workspace.plan,
        &stage_handles[allocation_index]) == NQ_TEX_OK);
    STAGE_CHECK(stage_handles[allocation_index].owner == &stage_arena &&
        stage_handles[allocation_index].generation == 1U &&
        stage_handles[allocation_index].index == allocation_index);
    memset(&stage_allocation, 0xa5, sizeof(stage_allocation));
    STAGE_CHECK(NQ_SST_ArenaResolve(&stage_arena, &stage_handles[allocation_index],
        &stage_allocation) == NQ_TEX_OK);
    STAGE_CHECK(stage_allocation.begin == expected_begin && stage_allocation.end == expected_end &&
        stage_allocation.base_word == expected_base);

    return 1;
}

int NQ_NativeTextureStageContract(void)
{
    uint32_t i;
    nq_sst_allocation_t unchanged;
    stage_checks = 0U;
    memset(&stage_palette, 0, sizeof(stage_palette));
    for (i = 0U; i < 256U; ++i) {
        stage_palette.rgb[i][0] = (uint8_t)(37U * i + 11U);
        stage_palette.rgb[i][1] = (uint8_t)(73U * i + 19U);
        stage_palette.rgb[i][2] = (uint8_t)(19U * i + 41U);
    }
    memset(&stage_arena, 0, sizeof(stage_arena));
    memset(stage_slots, 0x6d, sizeof(stage_slots));
    memset(stage_handles, 0, sizeof(stage_handles));
    STAGE_CHECK(NQ_SST_ArenaInit(&stage_arena, stage_slots, 2U,
        STAGE_BANK_BYTES) == NQ_TEX_OK);
    STAGE_CHECK(stage_arena.generation == 1U && stage_arena.count == 0U &&
        stage_arena.cursor == 0U && stage_arena.padding == 0U);
    if (!stage_prepare_and_check(0, 0U) || !stage_prepare_and_check(1, 1U)) return 0;

    STAGE_CHECK(stage_arena.count == 2U && stage_arena.cursor ==
        STAGE_PREFIX_BYTES + 2U * STAGE_STORAGE_BYTES &&
        stage_arena.padding == STAGE_PREFIX_BYTES);
    STAGE_CHECK(NQ_SST_ArenaReset(&stage_arena) == NQ_TEX_OK &&
        stage_arena.generation == 2U && stage_arena.count == 0U &&
        stage_arena.cursor == 0U && stage_arena.padding == 0U);
    memset(&stage_allocation, 0x5c, sizeof(stage_allocation));
    unchanged = stage_allocation;
    STAGE_CHECK(NQ_SST_ArenaResolve(&stage_arena, &stage_handles[0],
        &stage_allocation) == NQ_TEX_INVALID &&
        !memcmp(&stage_allocation, &unchanged, sizeof(stage_allocation)));
    STAGE_CHECK(NQ_SST_ArenaResolve(&stage_arena, &stage_handles[1],
        &stage_allocation) == NQ_TEX_INVALID &&
        !memcmp(&stage_allocation, &unchanged, sizeof(stage_allocation)));
    printf("BSP_TEXTURE_STAGE=PASS CHECKS=%u\n", (unsigned)stage_checks);
    return 1;
}

#undef STAGE_CHECK
