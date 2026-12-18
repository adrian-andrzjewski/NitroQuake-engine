/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host oracle for coordinate downloads; no hardware or imported assets.
 */
#include "nq_sst_texture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t payload[180000], before_payload[180000];
static uint32_t words[44000], before_words[44000];
static nq_sst_download_t layout, before_layout;
static uint32_t texel(uint32_t offset)
{
    return payload[offset] + 256U * payload[offset + 1U];
}
static void unchanged(nq_tex_result_t actual, nq_tex_result_t expected)
{
    assert(actual == expected);
    assert(!memcmp(words, before_words, sizeof(words)));
    assert(!memcmp(&layout, &before_layout, sizeof(layout)));
}
int main(void)
{
    nq_tex_plan_t plan, bad;
    uint32_t w, h, f, levels, maximum, available, i, y, x, n, lod, cases = 0;
    for (w = 1; w <= 256; w *= 2) for (h = 1; h <= 256; h *= 2) {
        if (w > h * 8U || h > w * 8U) continue;
        maximum = w > h ? w : h;
        available = 1;
        for (i = maximum; i > 1; i /= 2) ++available;
        for (f = NQ_TEX_RGB565; f <= NQ_TEX_ARGB1555; ++f)
            for (levels = 1; levels <= available; ++levels) {
                nq_sst_download_t packed;
                assert(NQ_TexturePlan(w, h, levels, (nq_tex_format_t)f, &plan) == NQ_TEX_OK);
                memset(payload, 0xe3, sizeof(payload));
                for (i = 0; i < plan.bytes; ++i) payload[i + 1] = (uint8_t)(i * 73U + i / 11U);
                memcpy(before_payload, payload, sizeof(payload));
                memset(words, 0xa5, sizeof(words));
                memset(&layout, 0x39, sizeof(layout));
                assert(NQ_SST_DownloadPlan16(&plan, &layout) == NQ_TEX_OK);
                assert(NQ_SST_DownloadPack16(&plan, payload + 1, plan.bytes,
                    words + 1, 43999, &packed) == NQ_TEX_OK);
                assert(!memcmp(&layout, &packed, sizeof(layout)) && layout.count == levels);
                lod = 8;
                for (i = maximum; i > 1; i /= 2) --lod;
                n = 0;
                for (i = 0; i < levels; ++i) {
                    const nq_tex_level_t *p = &plan.levels[i];
                    const nq_sst_download_level_t *d = &layout.levels[i];
                    assert(d->word_offset == n && d->rows == p->height);
                    assert(d->row_words == (p->width + 1U) / 2U);
                    for (y = 0; y < p->height; ++y) for (x = 0; x < d->row_words; ++x) {
                        uint32_t s = 1 + p->offset + 2U * (y * p->width + 2U * x);
                        uint32_t value = texel(s);
                        uint32_t address = ((lod + i) << 17) | (y << 9) | (x << 2);
                        if (p->width > 1) value += 65536U * texel(s + 2U);
                        assert(words[1 + n] == value);
                        assert(d->download_offset + y * NQ_SST_DOWNLOAD_ROW_STRIDE + x * 4U == address);
                        assert(address < 0x200000UL);
                        ++n;
                    }
                }
                assert(layout.words == n && words[0] == 0xa5a5a5a5UL);
                for (i = n + 1; i < 44000; ++i) assert(words[i] == 0xa5a5a5a5UL);
                for (i = levels; i < NQ_TEX_MAX_LEVELS; ++i) {
                    const nq_sst_download_level_t *d = &layout.levels[i];
                    assert(!d->word_offset && !d->row_words && !d->rows && !d->download_offset);
                }
                assert(!memcmp(payload, before_payload, sizeof(payload)));
                ++cases;
            }
    }
    assert(cases == 590);
    assert(!NQ_TexturePlan(256, 256, 9, NQ_TEX_RGB565, &plan));
    assert(!NQ_SST_DownloadPlan16(&plan, &layout) && layout.words == 43691);
    memset(words, 0x93, sizeof(words)); memcpy(before_words, words, sizeof(words));
    memset(&layout, 0x17, sizeof(layout)); before_layout = layout;
    unchanged(NQ_SST_DownloadPlan16(0, &layout), NQ_TEX_INVALID);
    unchanged(NQ_SST_DownloadPlan16(&plan, 0), NQ_TEX_INVALID);
    unchanged(NQ_SST_DownloadPack16(&plan, payload, plan.bytes - 1, words, 44000, &layout), NQ_TEX_CAPACITY);
    unchanged(NQ_SST_DownloadPack16(&plan, payload, plan.bytes, words, 43690, &layout), NQ_TEX_CAPACITY);
    unchanged(NQ_SST_DownloadPack16(&plan, 0, plan.bytes, words, 44000, &layout), NQ_TEX_INVALID);
    unchanged(NQ_SST_DownloadPack16(&plan, payload, plan.bytes, 0, 44000, &layout), NQ_TEX_INVALID);
    unchanged(NQ_SST_DownloadPack16(&plan, payload, plan.bytes,
        (uint32_t *)((uint8_t *)words + 1), 44000, &layout), NQ_TEX_INVALID);
    unchanged(NQ_SST_DownloadPack16(&plan, (const uint8_t *)(UINTPTR_MAX - 3U),
        plan.bytes, words, 44000, &layout), NQ_TEX_INVALID);
    unchanged(NQ_SST_DownloadPack16(&plan, payload, plan.bytes,
        (uint32_t *)(UINTPTR_MAX - 3U), 44000, &layout), NQ_TEX_INVALID);
    for (i = 0; i < plan.count; ++i) {
        bad = plan; ++bad.levels[i].offset;
        unchanged(NQ_SST_DownloadPlan16(&bad, &layout), NQ_TEX_INVALID);
        unchanged(NQ_SST_DownloadPack16(&bad, payload, plan.bytes, words, 44000, &layout), NQ_TEX_INVALID);
        bad = plan; ++bad.levels[i].width;
        unchanged(NQ_SST_DownloadPlan16(&bad, &layout), NQ_TEX_INVALID);
        bad = plan; ++bad.levels[i].height;
        unchanged(NQ_SST_DownloadPlan16(&bad, &layout), NQ_TEX_INVALID);
        bad = plan; ++bad.levels[i].bytes;
        unchanged(NQ_SST_DownloadPlan16(&bad, &layout), NQ_TEX_INVALID);
    }
    bad = plan; bad.format = NQ_TEX_INDEX8;
    unchanged(NQ_SST_DownloadPack16(&bad, payload, plan.bytes, words, 44000, &layout), NQ_TEX_INVALID);
    bad = plan; bad.count = 0xffffffffUL;
    unchanged(NQ_SST_DownloadPlan16(&bad, &layout), NQ_TEX_INVALID);
    bad = plan; bad.bytes = 0xffffffffUL;
    unchanged(NQ_SST_DownloadPlan16(&bad, &layout), NQ_TEX_INVALID);
    /* Exercise every output/input overlap class, with no prefix modifications. */
    unchanged(NQ_SST_DownloadPack16(&plan, (uint8_t *)words, plan.bytes,
        words, 44000, &layout), NQ_TEX_OVERLAP);
    unchanged(NQ_SST_DownloadPack16(&plan, payload, plan.bytes,
        words, 44000, (nq_sst_download_t *)(words + 2)), NQ_TEX_OVERLAP);
    unchanged(NQ_SST_DownloadPack16(&plan, (uint8_t *)&layout, plan.bytes,
        words, 44000, &layout), NQ_TEX_OVERLAP);
    bad = plan;
    assert(NQ_SST_DownloadPlan16(&bad, (nq_sst_download_t *)&bad) == NQ_TEX_OVERLAP);
    assert(!memcmp(&plan, &bad, sizeof(plan)));
    assert(NQ_SST_DownloadPack16(&bad, payload, plan.bytes,
        (uint32_t *)&bad, 44000, &layout) == NQ_TEX_OVERLAP);
    assert(!memcmp(&plan, &bad, sizeof(plan)));
    assert(NQ_SST_DownloadPack16(&bad, payload, plan.bytes,
        words, 44000, (nq_sst_download_t *)&bad) == NQ_TEX_OVERLAP);
    assert(!memcmp(&plan, &bad, sizeof(plan)));
    printf("Download16 host PASS: %lu shape/format/chain oracles, complete words/addresses, tail/alias/wrap/failure controls\n",
        (unsigned long)cases);
    return 0;
}
