/* SPDX-License-Identifier: GPL-2.0-or-later
 * Diagnostic-only raw observations, shared with its fault fixture.
 * Caller exclusively owns an open transport. No control initialization.
 */
#ifndef NQ_DIAGNOSTIC_IDENTITY_READ_H
#define NQ_DIAGNOSTIC_IDENTITY_READ_H
#include "nq_sst.h"
#include "nq_sst_regs.h"

typedef struct {
    uint32_t pci_class_revision, init_enable, fbi_init3, status;
    uint32_t fbi_init3_valid;
} nq_identity_observation_t;

/* At most four read callbacks. Output is unchanged on any failure. When
 * DAC/checksum remapping is active, 0x21c is not an FBI-init observation.
 * Callback bounds do not bound a BIOS/PCI transaction that never returns.
 */
static nq_sst_result_t identity_read(const nq_sst_io_t *io,
                                    nq_identity_observation_t *output)
{
    nq_identity_observation_t value = {0};
    if (!io || !output || !io->read32 || !io->pci_read32)
        return NQ_SST_INVALID;
    if (io->pci_read32(io->context, 8U, &value.pci_class_revision) ||
        io->pci_read32(io->context, NQ_SST_PCI_INIT_ENABLE, &value.init_enable))
        return NQ_SST_IO_ERROR;
    if (!(value.init_enable & NQ_SST_DAC_REMAP)) {
        if (io->read32(io->context, NQ_SST_FBIINIT3, &value.fbi_init3))
            return NQ_SST_IO_ERROR;
        value.fbi_init3_valid = 1;
    }
    if (io->read32(io->context, 0U, &value.status)) return NQ_SST_IO_ERROR;
    *output = value;
    return NQ_SST_OK;
}
#endif
