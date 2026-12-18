/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned CPU reservation bookkeeping. No device access or detected capability.
 */
#ifndef NQ_SST_ARENA_H
#define NQ_SST_ARENA_H
#include "nq_sst_texture.h"

typedef struct { uint32_t begin,end,base_word; } nq_sst_allocation_t;
typedef struct nq_sst_arena_s {
    nq_sst_allocation_t *slots;
    uint32_t capacity,slot_capacity,count,cursor,padding,generation;
} nq_sst_arena_t;
typedef struct {
    const nq_sst_arena_t *owner;
    uint32_t generation,index;
} nq_sst_handle_t;

/* Initialize a ZEROED, persistent owner and caller-owned table. One logical
 * 1/2 MiB bank, at most bank_bytes/8 slots. Table bytes are left untouched.
 * The caller must establish real capacity before using these results on a
 * device. No probe, heap, texture data, GPU reservation or TMU readiness.
 * Owner/table/handles/plans/results must have valid, aligned, stable backing
 * storage and be disjoint. Library owns owner/table mutations until destruction.
 * Init rejects reinitialization; never zero/copy/move a live owner. All handles
 * must be discarded when its lifetime ends, including reuse of its address.
 */
nq_tex_result_t NQ_SST_ArenaInit(nq_sst_arena_t *arena,nq_sst_allocation_t *slots,
    uint32_t slot_capacity,uint32_t bank_bytes);

/* Monotonic reservation of the agreed square/2:1 RGB565/ARGB1555 profile.
 * Uses existing storage/base validation. Begin is max(cursor,virtual prefix),
 * preserving the common NONNEGATIVE base subset. Prefix holes count as padding.
 * No individual free, compaction, implicit reset, eviction or per-texel work.
 * Capacity/invalid/alias failures leave arena, table and output unchanged.
 */
nq_tex_result_t NQ_SST_ArenaReserve(nq_sst_arena_t *arena,const nq_tex_plan_t *plan,
    nq_sst_handle_t *output);

/* O(1) lookup of an active handle belonging to this exact owner/lifetime.
 * Reset makes all older generations INVALID, even when an index is reused.
 * No pointer into the table escapes; output is a copy, unchanged on failure.
 * Handles are process-local and must not be serialized or manufactured.
 */
nq_tex_result_t NQ_SST_ArenaResolve(const nq_sst_arena_t *arena,
    const nq_sst_handle_t *handle,nq_sst_allocation_t *output);

/* Whole-arena logical reset, O(1), table bytes unchanged. Increments generation
 * without wrapping; UINT32_MAX rejects unchanged. Before a future GPU-backed
 * reset, the caller MUST drain all use and release engine/hunk references.
 * This CPU API supplies no fence, in-flight eviction or engine rewind hook.
 */
nq_tex_result_t NQ_SST_ArenaReset(nq_sst_arena_t *arena);
#endif
