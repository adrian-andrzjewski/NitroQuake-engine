/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party monotonic logical texture arena using the existing owned plans.
 */
#include "nq_sst_arena.h"
#include <stddef.h>
#define ALIGNOF(type) offsetof(struct { char byte; type value; },value)

static int span(const void *p,uint32_t n,uint32_t alignment)
{
    return p && n && (uintptr_t)p%alignment==0 && (uintptr_t)n<=UINTPTR_MAX-(uintptr_t)p;
}
static int overlap(const void *a,uint32_t an,const void *b,uint32_t bn)
{
    return (uintptr_t)a<(uintptr_t)b+bn && (uintptr_t)b<(uintptr_t)a+an;
}
static nq_tex_result_t checked(const nq_sst_arena_t *a,uint32_t *bytes)
{
    if (!span(a,sizeof(*a),ALIGNOF(nq_sst_arena_t)) || !a->generation ||
        (a->capacity!=0x100000U && a->capacity!=0x200000U) || !a->slot_capacity ||
        a->slot_capacity>a->capacity/8U || a->count>a->slot_capacity ||
        a->cursor>a->capacity || (a->cursor&7U) || a->padding>a->cursor ||
        (!a->count && (a->cursor || a->padding))) return NQ_TEX_INVALID;
    *bytes=a->slot_capacity*(uint32_t)sizeof(*a->slots);
    if (!span(a->slots,*bytes,ALIGNOF(nq_sst_allocation_t))) return NQ_TEX_INVALID;
    if (overlap(a,sizeof(*a),a->slots,*bytes)) return NQ_TEX_OVERLAP;
    return NQ_TEX_OK;
}
static int owned_overlap(const nq_sst_arena_t *a,uint32_t bytes,const void *p,uint32_t n)
{
    return overlap(a,sizeof(*a),p,n) || overlap(a->slots,bytes,p,n);
}
nq_tex_result_t NQ_SST_ArenaInit(nq_sst_arena_t *a,nq_sst_allocation_t *slots,
    uint32_t slot_capacity,uint32_t capacity)
{
    nq_sst_arena_t initialized;
    uint32_t bytes;
    if (!span(a,sizeof(*a),ALIGNOF(nq_sst_arena_t)) || a->generation ||
        (capacity!=0x100000U && capacity!=0x200000U) || !slot_capacity ||
        slot_capacity>capacity/8U) return NQ_TEX_INVALID;
    bytes=slot_capacity*(uint32_t)sizeof(*slots);
    if (!span(slots,bytes,ALIGNOF(nq_sst_allocation_t))) return NQ_TEX_INVALID;
    if (overlap(a,sizeof(*a),slots,bytes)) return NQ_TEX_OVERLAP;
    initialized.slots=slots;initialized.capacity=capacity;initialized.slot_capacity=slot_capacity;
    initialized.count=initialized.cursor=initialized.padding=0;initialized.generation=1;
    *a=initialized;
    return NQ_TEX_OK;
}
nq_tex_result_t NQ_SST_ArenaReserve(nq_sst_arena_t *a,const nq_tex_plan_t *plan,nq_sst_handle_t *output)
{
    nq_sst_storage_t storage;
    nq_sst_allocation_t allocation;
    nq_sst_handle_t handle;
    uint32_t bytes,begin;
    nq_tex_result_t result=checked(a,&bytes);
    if (result) return result;
    if (!span(plan,sizeof(*plan),ALIGNOF(nq_tex_plan_t)) ||
        !span(output,sizeof(*output),ALIGNOF(nq_sst_handle_t))) return NQ_TEX_INVALID;
    if (owned_overlap(a,bytes,plan,sizeof(*plan)) || owned_overlap(a,bytes,output,sizeof(*output)) ||
        overlap(plan,sizeof(*plan),output,sizeof(*output))) return NQ_TEX_OVERLAP;
    result=NQ_SST_StoragePlan(plan,&storage);
    if (result) return result;
    if (a->count==a->slot_capacity) return NQ_TEX_CAPACITY;
    begin=a->cursor>storage.prefix_bytes?a->cursor:storage.prefix_bytes;
    result=NQ_SST_TextureBase(plan,begin,a->capacity,&allocation.base_word);
    if (result) return result;
    allocation.begin=begin;allocation.end=begin+storage.bytes;
    handle.owner=a;handle.generation=a->generation;handle.index=a->count;
    /* No mutation until every plan/span/base/capacity check has succeeded. */
    a->slots[a->count]=allocation;
    a->padding+=begin-a->cursor;a->cursor=allocation.end;++a->count;
    *output=handle;
    return NQ_TEX_OK;
}
nq_tex_result_t NQ_SST_ArenaResolve(const nq_sst_arena_t *a,const nq_sst_handle_t *handle,
    nq_sst_allocation_t *output)
{
    nq_sst_allocation_t value;
    uint32_t bytes;
    nq_tex_result_t result=checked(a,&bytes);
    if (result) return result;
    if (!span(handle,sizeof(*handle),ALIGNOF(nq_sst_handle_t)) ||
        !span(output,sizeof(*output),ALIGNOF(nq_sst_allocation_t))) return NQ_TEX_INVALID;
    if (owned_overlap(a,bytes,handle,sizeof(*handle)) || owned_overlap(a,bytes,output,sizeof(*output)) ||
        overlap(handle,sizeof(*handle),output,sizeof(*output))) return NQ_TEX_OVERLAP;
    if (handle->owner!=a || handle->generation!=a->generation || handle->index>=a->count)
        return NQ_TEX_INVALID;
    value=a->slots[handle->index];
    if (value.begin>=value.end || (value.begin&7U) || (value.end&7U) || value.end>a->cursor ||
        value.base_word>value.begin/8U) return NQ_TEX_INVALID;
    *output=value;
    return NQ_TEX_OK;
}
nq_tex_result_t NQ_SST_ArenaReset(nq_sst_arena_t *a)
{
    uint32_t bytes;
    nq_tex_result_t result=checked(a,&bytes);
    if (result) return result;
    if (a->generation==UINT32_MAX) return NQ_TEX_INVALID;
    a->count=a->cursor=a->padding=0;++a->generation;
    return NQ_TEX_OK;
}
