/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private single-threaded state shared only by owned frame-provider modules.
 */
#ifndef R_NATIVE_SST_DEVICE_H
#define R_NATIVE_SST_DEVICE_H
#include "native/nq_sst_dos.h"
#include "native/nq_sst_tmu.h"

typedef struct {
    nq_sst_dos_t transport;
    nq_sst_device_t gpu;
    nq_sst_tmu_t tmu;
    int initialized, selected, window_open, error, lfb_locked;
    /* Post-startup TMU identity observation (0 until observed). bank_bytes
     * is the operating download bank: detected capacity clamped to the
     * 2 MiB TMU0 window, or the declared 2 MiB default when unobserved. */
    uint32_t bank_bytes;
    uint32_t observed_tmu_count, observed_tmu_mib, observed_tmu_rev;
    int tmu_observed;
    uint32_t boards_found;
    /* Set by a board query that found an SST-2 (121a:0002) first device:
     * clean unavailable (no sticky error), reported for the engine log. */
    int unsupported_card_seen;
} rnb_device_t;

/* Persistent owner: never zero/copy/discard a live or parked transport.
 * Other provider modules may submit only after RequireMode succeeds. Error
 * quarantines submissions but retains every release capability for Shutdown.
 * Errors are SST result codes, or 0x100 + DOS transport result codes.
 */
rnb_device_t *RNB_DeviceContext(void);
int RNB_DeviceRequireMode(void);
int RNB_DeviceFail(int error);
int RNB_DeviceWriteRasterPacket(const nq_sst_dos_mmio_write_t *writes, uint32_t count);
#endif
