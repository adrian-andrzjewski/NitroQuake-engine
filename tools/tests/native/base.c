/* SPDX-License-Identifier: GPL-2.0-or-later
 * CPU address reconstruction under both disputed field widths. No MMIO.
 */
#include "nq_sst_texture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint32_t encoded;
static const uint8_t oracle_lod_units_log2[4][9] = {
    {14U,12U,10U,8U,6U,4U,2U,0U,0U},
    {13U,11U,9U,7U,5U,3U,1U,0U,0U},
    {12U,10U,8U,6U,4U,2U,1U,0U,0U},
    {11U,9U,7U,5U,3U,2U,1U,0U,0U}
};
static uint32_t oracle_aspect(uint32_t w, uint32_t h)
{
    uint32_t ratio = (w > h ? w : h) / (w > h ? h : w), aspect = 0U;
    while (ratio > 1U) { assert(!(ratio & 1U)); ratio >>= 1; ++aspect; }
    return aspect;
}
static uint32_t oracle_mip_bytes(uint32_t aspect, uint32_t lod)
{
    return 8U << oracle_lod_units_log2[aspect][lod];
}
static void rejected(const nq_tex_plan_t *plan, uint32_t begin, uint32_t capacity,
    nq_tex_result_t expected)
{
    encoded = 0x93a56d7bU;
    assert(NQ_SST_TextureBase16(plan, begin, capacity, &encoded) == expected);
    assert(encoded == 0x93a56d7bU);
}

int main(void)
{
    nq_tex_plan_t plan, before, bad;
    uint32_t w,h,n,f,i,first,levels,capacity,layouts=0,wider=0,checks=0;
    for (w=1;w<=256;w*=2) for (h=1;h<=256;h*=2) {
        uint32_t maximum=w>h?w:h, aspect=oracle_aspect(w,h);
        if (w>8*h || h>8*w) continue;
        first=8; levels=1;
        for (i=maximum;i>1;i/=2) { --first; ++levels; }
        for (f=NQ_TEX_RGB565;f<=NQ_TEX_ARGB1555;++f) for (n=1;n<=levels;++n) {
            uint32_t prefix=0,total=0,offsets[9],sizes[9];
            assert(!NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&plan)); before=plan;
            for (i=0;i<first;++i) prefix+=oracle_mip_bytes(aspect,i);
            for (i=0;i<n;++i) {
                sizes[i]=oracle_mip_bytes(aspect,first+i); offsets[i]=total; total+=sizes[i];
            }
            for (capacity=0x100000U;capacity<=0x200000U;capacity*=2) {
                uint32_t starts[4]={prefix,prefix+8U,capacity-total,0};
                uint32_t s,mask;
                for (s=0;s<4;++s) {
                    if (starts[s]<prefix) { rejected(&plan,starts[s],capacity,NQ_TEX_INVALID); continue; }
                    assert(!NQ_SST_TextureBase16(&plan,starts[s],capacity,&encoded));
                    assert(encoded<0x40000U && (uint64_t)encoded*8U+prefix==starts[s]);
                    for (mask=0x7ffffU;mask<=0xfffffU;mask=mask*2U+1U) for (i=0;i<n;++i) {
                        uint64_t address=((uint64_t)(encoded&mask)*8U+prefix+offsets[i]);
                        assert(address==starts[s]+offsets[i]);
                        assert(address+sizes[i]<=capacity);
                        ++checks;
                    }
                }
                if (prefix) rejected(&plan,prefix-8U,capacity,NQ_TEX_INVALID);
                rejected(&plan,capacity-total+8U,capacity,NQ_TEX_CAPACITY);
                rejected(&plan,0xfffffff8U,capacity,NQ_TEX_CAPACITY);
            }
            assert(!memcmp(&plan,&before,sizeof(plan)));
            if(w>2U*h || h>2U*w) ++wider;
            ++layouts;
        }
    }
    assert(layouts==590 && wider==324);
    /* Every aligned base fitting a 256-square LOD0 image in the largest bank.
     * LOD0 has zero prefix, so this oracle does not call the storage planner. */
    assert(!NQ_TexturePlan(256,256,1,NQ_TEX_RGB565,&plan));
    for (i=0;i<=0x200000U-131072U;i+=8U) {
        assert(!NQ_SST_TextureBase16(&plan,i,0x200000U,&encoded));
        assert((uint64_t)encoded*8U==i);
    }
    rejected(&plan,0x200000U-131072U+8U,0x200000U,NQ_TEX_CAPACITY);
    rejected(&plan,0,0,NQ_TEX_INVALID);
    rejected(&plan,0,0x400000U,NQ_TEX_INVALID);
    rejected(&plan,1,0x200000U,NQ_TEX_INVALID);
    rejected(0,0,0x200000U,NQ_TEX_INVALID);
    rejected((const nq_tex_plan_t *)(UINTPTR_MAX-3U),0,0x200000U,NQ_TEX_INVALID);
    assert(NQ_SST_TextureBase16(&plan,0,0x200000U,0)==NQ_TEX_INVALID);
    assert(NQ_SST_TextureBase16(&plan,0,0x200000U,(uint32_t *)(UINTPTR_MAX-3U))==NQ_TEX_INVALID);
    {
        uint32_t words[2]={0x12345678U,0xabcdef01U};
        assert(NQ_SST_TextureBase16(&plan,0,0x200000U,(uint32_t *)((uint8_t *)words+1))==NQ_TEX_INVALID);
        assert(words[0]==0x12345678U && words[1]==0xabcdef01U);
    }
    before=plan;
    assert(NQ_SST_TextureBase16(&plan,0,0x200000U,(uint32_t *)((uint8_t *)&plan+4))==NQ_TEX_OVERLAP);
    assert(!memcmp(&plan,&before,sizeof(plan)));
    bad=plan; ++bad.levels[0].bytes;
    rejected(&bad,0,0x200000U,NQ_TEX_INVALID);
    bad=plan; bad.count=UINT32_MAX;
    rejected(&bad,0,0x200000U,NQ_TEX_INVALID);
    bad=plan; bad.format=NQ_TEX_INDEX8;
    rejected(&bad,0,0x200000U,NQ_TEX_INVALID);
    printf("Base16 host PASS: %lu SST-1 layouts (%lu wider), %lu mip/mask reconstructions, 245761 aligned bases, unchanged-output controls\n",
        (unsigned long)layouts,(unsigned long)wider,(unsigned long)checks);
    return 0;
}
