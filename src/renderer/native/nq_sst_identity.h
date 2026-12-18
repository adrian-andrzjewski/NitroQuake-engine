/* SPDX-License-Identifier: GPL-2.0-or-later
 * Post-startup TMU identity observation. Uses the documented rendered
 * configuration-forwarding and capacity-sense mechanism; no value is assumed.
 * Functional facts: SST1 rev1.61 sections 4/5 and the pinned Glide 2.x SST1
 * initializer. No vendor code, table or header is copied.
 */
#ifndef NQ_SST_IDENTITY_H
#define NQ_SST_IDENTITY_H

#include "nq_sst.h"
#include "nq_sst_tmu.h"

/* Scratch rectangle used for every rendered observation. Bounded, owned and
 * saved/restored byte-for-byte; it never touches the visible frame edges. */
#define NQ_SST_ID_SCRATCH_X 8U
#define NQ_SST_ID_SCRATCH_Y 8U
#define NQ_SST_ID_SCRATCH_W 40U
#define NQ_SST_ID_SCRATCH_H 40U
#define NQ_SST_ID_TRIANGLE_SIZE 36U

typedef struct {
    void *context;
    int (*mmio_read)(void *context, uint32_t offset, uint32_t *value);
    int (*mmio_write)(void *context, uint32_t offset, uint32_t value);
    int (*lfb_read)(void *context, uint32_t byte_offset, uint32_t *value);
    int (*lfb_write)(void *context, uint32_t byte_offset, uint32_t value);
    int (*tmu_write)(void *context, uint32_t byte_offset, uint32_t value);
    int (*delay_us)(void *context, uint32_t microseconds);
    int (*drain)(void *context);
} nq_sst_identity_io_t;

typedef enum {
    NQ_SST_ID_UNOBSERVED = 0,
    NQ_SST_ID_OBSERVED_SUPPORTED,
    NQ_SST_ID_OBSERVED_UNSUPPORTED
} nq_sst_identity_state_t;

typedef struct {
    nq_sst_identity_state_t state;
    uint32_t tmu_config_raw;
    uint32_t tmu_revision;
    uint32_t tmu_count;
    uint32_t tmu_bytes;
    uint32_t failure_phase;
    int no_tmu;
} nq_sst_identity_result_t;

nq_sst_result_t NQ_SST_ObserveTMU(const nq_sst_identity_io_t *io,
                                  const nq_sst_tmu_t *tmu,
                                  nq_sst_identity_result_t *out);

#endif
