/* SPDX-License-Identifier: GPL-2.0-or-later
 * Raw I8 layout oracle: byte payloads, documented native storage and aliases.
 */
#include "nq_sst_arena.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* SST-1 section 8 footprints, in bytes, independently expanded for I8. */
static const uint32_t sizes[4][9] = {
    {65536,16384,4096,1024,256,64,16,4,4},
    {32768,8192,2048,512,128,32,8,4,4},
    {16384,4096,1024,256,64,16,8,4,4},
    {8192,2048,512,128,32,16,8,4,4}
};
static uint8_t bytes[90000];
static uint32_t words[23000], before_words[23000];
static nq_sst_download_t download, before_download;

int main(void)
{
    nq_tex_plan_t host, bad;
    nq_sst_storage_t storage;
    nq_sst_placement_t placed;
    nq_sst_arena_t arena = {0};
    nq_sst_allocation_t slots[4], allocation;
    nq_sst_handle_t handle;
    nq_tex_table_t table, prior_table;
    nq_tex_palette_t palette = {{0}};
    nq_tex_translation_t translation = {{0}};
    nq_tex_source_t source;
    uint32_t w, h, count, levels, maximum, aspect, ratio, lod;
    uint32_t i, x, y, byte, n, prefix, offset, base, cases = 0;
    assert(NQ_TextureBuildTable(NQ_TEX_I8, 0, 0, -1, &table) == NQ_TEX_OK);
    for (i = 0; i < 256; ++i) assert(table.texel[i] == i);
    prior_table = table;
    assert(NQ_TextureBuildTable(NQ_TEX_I8, &palette, 0, -1, &table) == NQ_TEX_INVALID);
    assert(NQ_TextureBuildTable(NQ_TEX_I8, 0, &translation, -1, &table) == NQ_TEX_INVALID);
    assert(!memcmp(&table, &prior_table, sizeof(table)));
    for (w = 1; w <= 256; w *= 2) for (h = 1; h <= 256; h *= 2) {
        if (w > h * 8U || h > w * 8U) continue;
        maximum = w > h ? w : h;
        ratio = maximum / (w < h ? w : h);
        aspect = 0; while (ratio > 1) { ++aspect; ratio /= 2; }
        levels = 1; lod = 8;
        for (i = maximum; i > 1; i /= 2) { ++levels; --lod; }
        prefix = 0; for (i = 0; i < lod; ++i) prefix += sizes[aspect][i];
        for (count = 1; count <= levels; ++count) {
            assert(NQ_TexturePlan(w, h, count, NQ_TEX_I8, &host) == NQ_TEX_OK);
            for (i = 0; i < host.bytes; ++i) bytes[1 + i] = (uint8_t)(i * 73U + i / 7U);
            memset(words, 0x93, sizeof(words));
            assert(NQ_SST_DownloadPack(&host, bytes + 1, host.bytes,
                words + 1, 22999U, &download) == NQ_TEX_OK);
            assert(NQ_SST_StoragePlan(&host, &storage) == NQ_TEX_OK);
            assert(NQ_SST_PlaceTexture(&host, 0x20000U, 0x100000U, &placed) == NQ_TEX_OK);
            assert(NQ_SST_TextureBase(&host, 0x20000U, 0x100000U, &base) == NQ_TEX_OK);
            assert(base * 8U + prefix == 0x20000U + (prefix & 7U));
            assert(placed.virtual_base_bytes == (int32_t)(base * 8U));
            offset = prefix & 7U; n = 0;
            for (i = 0; i < count; ++i) {
                const nq_tex_level_t *p = &host.levels[i];
                const nq_sst_download_level_t *d = &download.levels[i];
                assert(p->bytes == p->width * p->height);
                assert(d->word_offset == n && d->rows == p->height);
                assert(d->download_offset == (lod + i) * 131072U);
                assert(d->row_words == (p->width + 3U) / 4U);
                for (y = 0; y < p->height; ++y) for (x = 0; x < d->row_words; ++x) {
                    uint32_t expected = 0;
                    for (byte = 0; byte < 4U && x * 4U + byte < p->width; ++byte)
                        expected |= (uint32_t)bytes[1 + p->offset + y * p->width + x * 4U + byte] << (byte * 8U);
                    assert(words[1 + n++] == expected);
                }
                assert(storage.levels[i].offset == offset);
                assert(storage.levels[i].bytes == sizes[aspect][lod + i]);
                offset += sizes[aspect][lod + i];
            }
            assert(download.words == n && words[0] == 0x93939393U);
            assert(words[n + 1] == 0x93939393U);
            assert(storage.prefix_bytes == (prefix & ~7U));
            assert(storage.bytes == ((offset + 7U) & ~7U));
            assert(placed.end == 0x20000U + storage.bytes);
            ++cases;
        }
    }
    assert(cases == 295U);
    assert(NQ_TexturePlan(1, 1, 1, NQ_TEX_I8, &host) == NQ_TEX_OK);
    assert(NQ_SST_StoragePlan(&host, &storage) == NQ_TEX_OK);
    assert(storage.prefix_bytes == 87376U && storage.bytes == 8U);
    assert(storage.levels[0].offset == 4U && storage.levels[0].bytes == 4U);
    assert(NQ_SST_ArenaInit(&arena, slots, 4, 0x100000U) == NQ_TEX_OK);
    assert(NQ_SST_ArenaReserve(&arena, &host, &handle) == NQ_TEX_OK);
    assert(NQ_SST_ArenaResolve(&arena, &handle, &allocation) == NQ_TEX_OK);
    assert(allocation.begin == 87376U && allocation.end == 87384U && allocation.base_word == 0);
    assert(NQ_SST_ArenaReserve(&arena, &host, &handle) == NQ_TEX_OK);
    assert(NQ_SST_ArenaResolve(&arena, &handle, &allocation) == NQ_TEX_OK);
    assert(allocation.begin == 87384U && allocation.end == 87392U && allocation.base_word == 1);
    assert(NQ_TexturePlan(8, 1, 4, NQ_TEX_I8, &host) == NQ_TEX_OK);
    assert(NQ_SST_StoragePlan(&host, &storage) == NQ_TEX_OK);
    assert(storage.bytes == 32U && storage.levels[3].offset == 28U);
    /* No row-tail overread and no mutation for short payloads/word arrays. */
    assert(NQ_TexturePlan(8, 8, 1, NQ_TEX_I8, &host) == NQ_TEX_OK);
    memset(words, 0x93, sizeof(words)); before_download = download;
    memcpy(before_words, words, sizeof(words));
    assert(NQ_SST_DownloadPack(&host, bytes, 63, words, 23000, &download) == NQ_TEX_CAPACITY);
    assert(NQ_SST_DownloadPack(&host, bytes, 64, words, 15, &download) == NQ_TEX_CAPACITY);
    assert(NQ_SST_DownloadPack(&host, (uint8_t *)words, 64, words, 23000, &download) == NQ_TEX_OVERLAP);
    assert(!memcmp(words, before_words, sizeof(words)));
    assert(!memcmp(&download, &before_download, sizeof(download)));
    assert(NQ_SST_DownloadPlan16(&host, &download) == NQ_TEX_INVALID);
    assert(NQ_SST_StoragePlan16(&host, &storage) == NQ_TEX_INVALID);
    bad = host; bad.levels[0].offset = 1;
    assert(NQ_SST_DownloadPlan(&bad, &download) == NQ_TEX_INVALID);
    assert(NQ_TexturePlan(8, 8, 1, NQ_TEX_INDEX8, &bad) == NQ_TEX_OK);
    assert(NQ_SST_DownloadPlan(&bad, &download) == NQ_TEX_INVALID);
    source.pixels = bytes; source.stride = 8; source.capacity = 64;
    for (i = 0; i < 64; ++i) bytes[i] = (uint8_t)i;
    assert(NQ_TextureConvert(&host, &source, &table, bytes + 128, 64) == NQ_TEX_OK);
    assert(!memcmp(bytes, bytes + 128, 64));
    table.texel[0] = 9;
    assert(NQ_TextureConvert(&host, &source, &table, bytes + 128, 64) == NQ_TEX_INVALID);
    printf("Intensity texture host PASS: %lu shape/chain oracles, partial-unit storage and raw-byte controls\n", (unsigned long)cases);
    return 0;
}
