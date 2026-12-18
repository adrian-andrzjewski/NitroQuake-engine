/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host geometric-series oracle and placement boundaries. No GPU or assets.
 */
#include "nq_sst_texture.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static nq_sst_storage_t storage, before_storage;
static nq_sst_placement_t placed, before_placed;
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
static void reset_outputs(void)
{
    memset(&storage, 0x6d, sizeof(storage)); before_storage = storage;
    memset(&placed, 0x93, sizeof(placed)); before_placed = placed;
}
static void unchanged(nq_tex_result_t result, nq_tex_result_t expected)
{
    assert(result == expected && !memcmp(&storage, &before_storage, sizeof(storage)) &&
        !memcmp(&placed, &before_placed, sizeof(placed)));
}
int main(void)
{
    nq_tex_plan_t plan, bad;
    uint32_t w,h,f,n,i,maximum,available,first,aspect,total,count=0,wider=0,capacity;
    for(w=1;w<=256;w*=2) for(h=1;h<=256;h*=2) {
        if(w>8*h || h>8*w) continue;
        maximum=w>h?w:h; available=1; first=8;
        for(i=maximum;i>1;i/=2) {++available; --first;}
        for(f=NQ_TEX_RGB565;f<=NQ_TEX_ARGB1555;++f) for(n=1;n<=available;++n) {
            assert(!NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&plan));
            assert(!NQ_SST_StoragePlan16(&plan,&storage));
            aspect=oracle_aspect(w,h); total=0;
            assert(storage.count==n && storage.first_lod==first && storage.last_lod==first+n-1);
            {
                uint32_t prefix=0;
                for(i=0;i<first;++i) prefix+=oracle_mip_bytes(aspect,i);
                assert(storage.prefix_bytes==prefix);
            }
            for(i=0;i<n;++i) {
                uint32_t bytes=oracle_mip_bytes(aspect,first+i);
                assert(storage.levels[i].offset==total && storage.levels[i].bytes==bytes);
                total+=bytes;
            }
            for(i=n;i<NQ_TEX_MAX_LEVELS;++i)
                assert(!storage.levels[i].offset && !storage.levels[i].bytes);
            assert(storage.bytes==total);
            for(capacity=0x100000;capacity<=0x200000;capacity*=2) {
                uint32_t starts[7]={0,8,capacity-total,capacity-total+8,capacity,capacity+8,0xfffffff8UL};
                for(i=0;i<7;++i) {
                    if(i<3) {
                        assert(!NQ_SST_PlaceTexture16(&plan,starts[i],capacity,&placed));
                        assert(placed.begin==starts[i] && placed.end==starts[i]+total);
                        assert((int64_t)placed.virtual_base_bytes+storage.prefix_bytes==starts[i]);
                    } else {
                        before_placed=placed;
                        assert(NQ_SST_PlaceTexture16(&plan,starts[i],capacity,&placed)==NQ_TEX_CAPACITY);
                        assert(!memcmp(&placed,&before_placed,sizeof(placed)));
                    }
                }
            }
            if(w>2U*h || h>2U*w) ++wider;
            ++count;
        }
    }
    assert(count==590 && wider==324);
    assert(!NQ_TexturePlan(256,256,9,NQ_TEX_RGB565,&plan));
    assert(!NQ_SST_StoragePlan16(&plan,&storage) && storage.bytes==174768 && !storage.prefix_bytes);
    assert(!NQ_TexturePlan(1,1,1,NQ_TEX_ARGB1555,&plan));
    assert(!NQ_SST_StoragePlan16(&plan,&storage) && storage.bytes==8 && storage.prefix_bytes==174760);
    assert(!NQ_SST_PlaceTexture16(&plan,0,0x100000,&placed) && placed.virtual_base_bytes==-174760);
    assert(!NQ_TexturePlan(64,8,4,NQ_TEX_RGB565,&plan));
    assert(!NQ_SST_StoragePlan16(&plan,&storage) && storage.first_lod==2 &&
        storage.prefix_bytes==20480 && storage.bytes==1376 && storage.levels[3].bytes==32);
    assert(!NQ_TexturePlan(32,8,4,NQ_TEX_RGB565,&plan));
    assert(!NQ_SST_StoragePlan16(&plan,&storage) && storage.first_lod==3 &&
        storage.prefix_bytes==43008 && storage.bytes==688 && storage.levels[3].bytes==16);
    assert(!NQ_TexturePlan(16,8,5,NQ_TEX_RGB565,&plan));
    reset_outputs();
    unchanged(NQ_SST_StoragePlan16(0,&storage),NQ_TEX_INVALID);
    unchanged(NQ_SST_StoragePlan16(&plan,0),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(0,0,0x100000,&placed),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(&plan,0,0x100000,0),NQ_TEX_INVALID);
    unchanged(NQ_SST_StoragePlan16((const nq_tex_plan_t *)(UINTPTR_MAX-7),&storage),NQ_TEX_INVALID);
    unchanged(NQ_SST_StoragePlan16(&plan,(nq_sst_storage_t *)(UINTPTR_MAX-7)),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(&plan,0,0x100000,(nq_sst_placement_t *)(UINTPTR_MAX-7)),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(&plan,1,0x100000,&placed),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(&plan,0,0,&placed),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(&plan,0,0x400000,&placed),NQ_TEX_INVALID);
    unchanged(NQ_SST_PlaceTexture16(&plan,0,0xffffffffUL,&placed),NQ_TEX_INVALID);
    for(i=0;i<plan.count;++i) {
        bad=plan; ++bad.levels[i].bytes;
        unchanged(NQ_SST_StoragePlan16(&bad,&storage),NQ_TEX_INVALID);
        unchanged(NQ_SST_PlaceTexture16(&bad,0,0x100000,&placed),NQ_TEX_INVALID);
        bad=plan; ++bad.levels[i].offset;
        unchanged(NQ_SST_StoragePlan16(&bad,&storage),NQ_TEX_INVALID);
        bad=plan; ++bad.levels[i].width;
        unchanged(NQ_SST_StoragePlan16(&bad,&storage),NQ_TEX_INVALID);
        bad=plan; ++bad.levels[i].height;
        unchanged(NQ_SST_StoragePlan16(&bad,&storage),NQ_TEX_INVALID);
    }
    bad=plan; bad.count=0xffffffffUL;
    unchanged(NQ_SST_StoragePlan16(&bad,&storage),NQ_TEX_INVALID);
    bad=plan; bad.format=NQ_TEX_INDEX8;
    unchanged(NQ_SST_StoragePlan16(&bad,&storage),NQ_TEX_INVALID);
    bad=plan;
    assert(NQ_SST_StoragePlan16(&bad,(nq_sst_storage_t *)&bad)==NQ_TEX_OVERLAP);
    assert(!memcmp(&plan,&bad,sizeof(plan)));
    assert(NQ_SST_PlaceTexture16(&bad,0,0x100000,(nq_sst_placement_t *)((uint8_t *)&bad+4))==NQ_TEX_OVERLAP);
    assert(!memcmp(&plan,&bad,sizeof(plan)));
    printf("Storage16 host PASS: %lu SST-1 layouts (%lu wider), spec-table prefix oracle, exact-fit/capacity/alias/wrap controls\n",
        (unsigned long)count,(unsigned long)wider);
    return 0;
}
