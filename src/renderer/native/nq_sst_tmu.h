/* SPDX-License-Identifier: GPL-2.0-or-later
 * Native SST1 TMU startup contract. Values are V-observed Glide 2.x SST1
 * initializer facts; physical DRAM timing and board identity remain gated.
 * Architecture record: docs/3dfx/tmu-hardware-contract.md.
 */
#ifndef NQ_SST_TMU_H
#define NQ_SST_TMU_H

#include "nq_sst.h"

typedef enum {
    NQ_SST_TMU_PROFILE_SST1_V1 = 0
} nq_sst_tmu_profile_t;

typedef struct {
    uint32_t refresh_count;
    uint32_t ft_bootstrap;
    uint32_t ft_final;
    uint32_t tf_bootstrap;
    uint32_t tf_final;
    uint32_t fifo_threshold;
    uint32_t palette_bootstrap;
    uint32_t bootstrap_khz;
    uint32_t final_khz;
} nq_sst_tmu_config_t;

typedef struct {
    uint32_t pci_device_id, fbi_revision, fbi_memory_code, status;
    int tmu_ready, link_verified;
} nq_sst_tmu_postcheck_t;

typedef struct {
    nq_sst_device_t *device;
    uint32_t read_budget;
    uint32_t phase;
    uint32_t last_issued_phase;
    nq_sst_result_t operational_error;
    nq_sst_result_t cleanup_error;
    int owns_tmu;
    int ready;
    uint32_t trex_init0;
    uint32_t trex_init1;
    uint32_t fbi3_link;
} nq_sst_tmu_t;

nq_sst_result_t NQ_SST_TMU_ConfigDefault(nq_sst_tmu_config_t *config);
nq_sst_result_t NQ_SST_TMU_ValidateProfile(const nq_sst_io_t *io,
                                           const nq_sst_tmu_config_t *config);
nq_sst_result_t NQ_SST_TMU_Startup(nq_sst_tmu_t *tmu, nq_sst_device_t *device,
                                   const nq_sst_tmu_config_t *config,
                                   uint32_t read_budget);
nq_sst_result_t NQ_SST_TMU_Shutdown(nq_sst_tmu_t *tmu);
int NQ_SST_TMU_Ready(const nq_sst_tmu_t *tmu);
/* Non-destructive post-startup observation. Reports only PCI identity, FBI
 * revision/memory-code, raw status and link-shadow agreement. TMU revision,
 * TMU count and installed capacity are deliberately absent: they require the
 * rendered forwarding confirmation, which is not admitted here. */
nq_sst_result_t NQ_SST_TMU_PostCheck(const nq_sst_tmu_t *tmu,
                                     nq_sst_tmu_postcheck_t *out);

#endif
