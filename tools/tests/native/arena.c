/* SPDX-License-Identifier: GPL-2.0-or-later
 * Logical reservation oracle; no device/TMU/hardware assumptions.
 */
#include "nq_sst_arena.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static nq_sst_allocation_t slots[256],saved_slots[256],other_slots[8];
static nq_sst_handle_t handles[256];
static uint32_t random_value=486;
static uint32_t next(void) { random_value=random_value*1664525U+1013904223U;return random_value; }
static void sizes(uint32_t w,uint32_t h,uint32_t n,uint32_t *prefix,uint32_t *bytes)
{
    uint32_t rw,rh,i,maximum=w>h?w:h;
    rw=w==h?256U:w>h?256U:128U;rh=w==h?256U:w>h?128U:256U;
    *prefix=*bytes=0;
    for (i=256;i>maximum;i/=2) { uint32_t b=rw*rh*2U;*prefix+=b<8U?8U:b;rw=rw>1?rw/2:1;rh=rh>1?rh/2:1; }
    for (i=0;i<n;++i) { uint32_t b=w*h*2U;*bytes+=b<8U?8U:b;w=w>1?w/2:1;h=h>1?h/2:1; }
}
int main(void)
{
    nq_sst_arena_t a={0},before,other={0};
    nq_sst_handle_t handle,old_handle,unchanged;
    nq_sst_allocation_t value,sentinel;
    nq_tex_plan_t plan;
    union { nq_tex_plan_t plan; nq_sst_handle_t handle; } overlap_value;
    uint32_t bank,limit,i,j,cursor,padding,count,generation,prefix,bytes,w,h,n,maximum,start;
    uint32_t accepted=0,capacity=0,resets=0;
    memset(slots,0x5a,sizeof(slots));memcpy(saved_slots,slots,sizeof(slots));
    assert(!NQ_SST_ArenaInit(&other,other_slots,8,0x100000U));
    assert(!NQ_TexturePlan(16,16,1,NQ_TEX_RGB565,&plan));
    assert(!NQ_SST_ArenaReserve(&other,&plan,&handle));
    for (bank=0x100000U;bank<=0x200000U;bank*=2) for (limit=1;limit<=256;limit*=4) {
        memset(&a,0,sizeof(a));
        assert(!NQ_SST_ArenaInit(&a,slots,limit,bank));
        assert(!memcmp(slots,saved_slots,sizeof(slots)));
        cursor=padding=count=0;generation=1;
        for (i=0;i<4000U;++i) {
            w=1U<<(next()%9U);h=w;
            if (w>1U && (next()&1U)) h=w/2U;
            if (next()&1U) {uint32_t swap=w;w=h;h=swap;}
            maximum=w>h?w:h;n=1;
            for (j=maximum;j>1;j/=2) ++n;
            n=1U+next()%n;
            assert(!NQ_TexturePlan(w,h,n,(next()&1U)?NQ_TEX_RGB565:NQ_TEX_ARGB1555,&plan));
            sizes(w,h,n,&prefix,&bytes);start=cursor>prefix?cursor:prefix;
            before=a;memcpy(saved_slots,slots,sizeof(slots));
            handle.owner=0;handle.generation=0x12345678U;handle.index=0x98765432U;unchanged=handle;
            if (count==limit || start+bytes>bank) {
                assert(NQ_SST_ArenaReserve(&a,&plan,&handle)==NQ_TEX_CAPACITY);
                assert(!memcmp(&a,&before,sizeof(a)) && !memcmp(slots,saved_slots,sizeof(slots)) && !memcmp(&handle,&unchanged,sizeof(handle)));
                ++capacity;
            } else {
                assert(!NQ_SST_ArenaReserve(&a,&plan,&handle));
                assert(handle.owner==&a && handle.generation==generation && handle.index==count);
                assert(!NQ_SST_ArenaResolve(&a,&handle,&value));
                assert(value.begin==start && value.end==start+bytes && value.base_word==(start-prefix)/8U);
                handles[count]=handle;padding+=start-cursor;cursor=start+bytes;++count;++accepted;
                assert(a.cursor==cursor && a.padding==padding && a.count==count && a.generation==generation);
                for (j=0;j<count;++j) {
                    assert(!NQ_SST_ArenaResolve(&a,&handles[j],&value));
                    assert(value.end<=cursor && value.begin<value.end && (!j || value.begin>=slots[j-1U].end));
                }
                memset(&sentinel,0x6d,sizeof(sentinel));value=sentinel;
                assert(NQ_SST_ArenaResolve(&other,&handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
            }
            if (i%97U==96U || count==limit || start+bytes>bank) {
                old_handle=handles[0];memcpy(saved_slots,slots,sizeof(slots));
                assert(!NQ_SST_ArenaReset(&a));++generation;++resets;
                assert(!a.cursor && !a.count && !a.padding && a.generation==generation && !memcmp(slots,saved_slots,sizeof(slots)));
                value=sentinel;
                assert(NQ_SST_ArenaResolve(&a,&old_handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
                cursor=padding=count=0;
            }
        }
        memcpy(saved_slots,slots,sizeof(slots));
    }
    /* Exact bank fit, and stale/foreign handles with otherwise LIVE indices. */
    memset(&a,0,sizeof(a));assert(!NQ_SST_ArenaInit(&a,slots,256,0x100000U));
    assert(!NQ_TexturePlan(256,256,1,NQ_TEX_RGB565,&plan));
    for (i=0;i<8U;++i) {
        assert(!NQ_SST_ArenaReserve(&a,&plan,&handle));
        if (!i) old_handle=handle;
    }
    assert(a.cursor==0x100000U && a.count==8U && !a.padding);
    before=a;unchanged=handle;memcpy(saved_slots,slots,sizeof(slots));
    assert(NQ_SST_ArenaReserve(&a,&plan,&handle)==NQ_TEX_CAPACITY && !memcmp(&handle,&unchanged,sizeof(handle)) &&
        !memcmp(&a,&before,sizeof(a)) && !memcmp(slots,saved_slots,sizeof(slots)));
    value=sentinel;
    assert(NQ_SST_ArenaResolve(&other,&old_handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
    assert(!NQ_SST_ArenaReset(&a) && !NQ_SST_ArenaReserve(&a,&plan,&handle));
    assert(handle.index==old_handle.index && handle.generation!=old_handle.generation);
    assert(NQ_SST_ArenaResolve(&a,&old_handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
    /* Atomic invalid/overlap/state/span rejection. */
    memset(&a,0,sizeof(a));assert(!NQ_SST_ArenaInit(&a,slots,256,0x100000U));
    assert(!NQ_TexturePlan(16,16,5,NQ_TEX_RGB565,&plan));
    assert(!NQ_SST_ArenaReserve(&a,&plan,&handle));before=a;old_handle=handle;
    memcpy(saved_slots,slots,sizeof(slots));memset(&sentinel,0x3c,sizeof(sentinel));
    assert(NQ_SST_ArenaInit(&a,slots,256,0x100000U)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaReserve(&a,&plan,(nq_sst_handle_t *)slots)==NQ_TEX_OVERLAP);
    assert(NQ_SST_ArenaReserve(&a,(nq_tex_plan_t *)slots,&handle)==NQ_TEX_OVERLAP);
    overlap_value.plan=plan;
    assert(NQ_SST_ArenaReserve(&a,&overlap_value.plan,&overlap_value.handle)==NQ_TEX_OVERLAP);
    assert(NQ_SST_ArenaResolve(&a,&handle,slots)==NQ_TEX_OVERLAP);
    assert(NQ_SST_ArenaResolve(&a,(nq_sst_handle_t *)slots,&value)==NQ_TEX_OVERLAP);
    assert(NQ_SST_ArenaReserve(&a,0,&handle)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaReserve(&a,&plan,(nq_sst_handle_t *)(UINTPTR_MAX&~(uintptr_t)3U))==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaReserve((nq_sst_arena_t *)(UINTPTR_MAX&~(uintptr_t)15U),&plan,&handle)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaReset(0)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaReset((nq_sst_arena_t *)((uint8_t *)&a+1))==NQ_TEX_INVALID);
    assert(!memcmp(&a,&before,sizeof(a)) && !memcmp(slots,saved_slots,sizeof(slots)) && !memcmp(&handle,&old_handle,sizeof(handle)));
    ++plan.levels[4].bytes;
    assert(NQ_SST_ArenaReserve(&a,&plan,&handle)==NQ_TEX_INVALID);
    --plan.levels[4].bytes;
    assert(NQ_TexturePlan(16,1,1,NQ_TEX_RGB565,&plan)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaReserve(&a,&plan,&handle)==NQ_TEX_INVALID);
    assert(!NQ_TexturePlan(16,16,1,NQ_TEX_INDEX8,&plan));
    assert(NQ_SST_ArenaReserve(&a,&plan,&handle)==NQ_TEX_INVALID);
    assert(!memcmp(&a,&before,sizeof(a)) && !memcmp(slots,saved_slots,sizeof(slots)) && !memcmp(&handle,&old_handle,sizeof(handle)));
    handle.owner=&other;value=sentinel;
    assert(NQ_SST_ArenaResolve(&a,&handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
    handle=old_handle;++handle.generation;
    assert(NQ_SST_ArenaResolve(&a,&handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
    handle=old_handle;handle.index=a.count;
    assert(NQ_SST_ArenaResolve(&a,&handle,&value)==NQ_TEX_INVALID && !memcmp(&value,&sentinel,sizeof(value)));
    a.generation=UINT32_MAX;before=a;
    assert(NQ_SST_ArenaReset(&a)==NQ_TEX_INVALID && !memcmp(&a,&before,sizeof(a)));
    a=before;a.count=a.slot_capacity+1U;before=a;
    assert(NQ_SST_ArenaReset(&a)==NQ_TEX_INVALID && !memcmp(&a,&before,sizeof(a)));
    memset(&a,0,sizeof(a));before=a;
    assert(NQ_SST_ArenaInit(&a,slots,0,0x100000U)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaInit(&a,slots,UINT32_MAX,0x100000U)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaInit(&a,slots,256,0x400000U)==NQ_TEX_INVALID);
    assert(NQ_SST_ArenaInit(&a,(nq_sst_allocation_t *)&a,1,0x100000U)==NQ_TEX_OVERLAP);
    assert(NQ_SST_ArenaInit(&a,(nq_sst_allocation_t *)((uint8_t *)slots+1),256,0x100000U)==NQ_TEX_INVALID);
    assert(!memcmp(&a,&before,sizeof(a)) && !memcmp(slots,saved_slots,sizeof(slots)));
    printf("Arena host PASS: 40000 requests, %lu accepted, %lu capacity rejects, %lu resets; ownership/generation/alias/atomic controls\n",
        (unsigned long)accepted,(unsigned long)capacity,(unsigned long)resets);
    return 0;
}
