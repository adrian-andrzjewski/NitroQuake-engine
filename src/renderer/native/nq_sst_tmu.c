/* SPDX-License-Identifier: GPL-2.0-or-later
 * Native SST1 TMU cold-start sequence.
 *
 * Every register value and ordering edge here is a functional fact transcribed
 * from the pinned Glide 2.x SST1 initializer (V1 in
 * docs/3dfx/tmu-hardware-contract.md): 16 MHz bootstrap, 50 MHz final clock,
 * refresh count 0x20, FT/TF delay codes and VIDEO-before-GRX reset order.
 * No vendor code, routine, default table or header is copied or translated.
 *
 * Physical board identity and the TREX refresh time conversion remain
 * unqualified hardware behavior, outside the active DOSBox-X release gate.
 * Success here means the owned sequence completed with its bounded software
 * predicates; it is not physical DRAM or board qualification.
 */
#include "nq_sst_tmu.h"
#include "nq_sst_regs.h"

#define PH_UNCLAIMED 0u
#define PH_VALIDATED 1u
#define PH_BOOT_GUARD 2u
#define PH_RESET 3u
#define PH_UNRESET 4u
#define PH_TREX 5u
#define PH_SENSE 6u
#define PH_FINAL 7u
#define PH_READY 8u
#define PH_QUARANTINE 9u
#define PH_STOPPED 10u

#define TREX_BUSY (1u << 8)

#define MARK(p) do { t->last_issued_phase = (p); } while (0)
#define TRY_TMU(call) do { status = (call); if (status != NQ_SST_OK) goto failed; } while (0)

nq_sst_result_t NQ_SST_TMU_ConfigDefault(nq_sst_tmu_config_t *c)
{
    if (!c) return NQ_SST_INVALID;
    c->refresh_count = NQ_SST_TMU_REFRESH_VENDOR;
    c->ft_bootstrap = NQ_SST_TMU_FT_BOOTSTRAP;
    c->ft_final = NQ_SST_TMU_FT_FINAL;
    c->tf_bootstrap = NQ_SST_TMU_TF_BOOTSTRAP;
    c->tf_final = NQ_SST_TMU_TF_FINAL;
    c->fifo_threshold = NQ_SST_TMU_TF_FIFO_THRESH;
    c->palette_bootstrap = NQ_SST_TMU_PALETTE_BOOTSTRAP;
    c->bootstrap_khz = NQ_SST_TMU_BOOTSTRAP_KHZ;
    c->final_khz = NQ_SST_TMU_FINAL_KHZ;
    return NQ_SST_OK;
}

static nq_sst_result_t check_config(const nq_sst_tmu_config_t *c)
{
    if (!c) return NQ_SST_INVALID;
    if (c->refresh_count < 1U || c->refresh_count > 0x1ffU) return NQ_SST_INVALID;
    if (c->ft_bootstrap > 0xfU || c->ft_final > 0xfU) return NQ_SST_INVALID;
    if (c->tf_bootstrap > 0xfU || c->tf_final > 0xfU) return NQ_SST_INVALID;
    if (c->fifo_threshold > 0x1fU || c->palette_bootstrap > 3U) return NQ_SST_INVALID;
    if (c->bootstrap_khz < 16000U || c->bootstrap_khz > 80000U) return NQ_SST_INVALID;
    if (c->final_khz < 16000U || c->final_khz > 80000U) return NQ_SST_INVALID;
    if (c->refresh_count != NQ_SST_TMU_REFRESH_VENDOR ||
        c->ft_bootstrap != NQ_SST_TMU_FT_BOOTSTRAP ||
        c->ft_final != NQ_SST_TMU_FT_FINAL ||
        c->tf_bootstrap != NQ_SST_TMU_TF_BOOTSTRAP ||
        c->tf_final != NQ_SST_TMU_TF_FINAL ||
        c->fifo_threshold != NQ_SST_TMU_TF_FIFO_THRESH ||
        c->palette_bootstrap != NQ_SST_TMU_PALETTE_BOOTSTRAP ||
        c->bootstrap_khz != NQ_SST_TMU_BOOTSTRAP_KHZ ||
        c->final_khz != NQ_SST_TMU_FINAL_KHZ)
        return NQ_SST_UNSUPPORTED;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_TMU_ValidateProfile(const nq_sst_io_t *io,
                                           const nq_sst_tmu_config_t *config)
{
    uint32_t id, revision, result;
    nq_sst_result_t status = check_config(config);
    if (status != NQ_SST_OK) return status;
    if (!io || !io->pci_read32) return NQ_SST_INVALID;
    if (io->pci_read32(io->context, 0U, &id)) return NQ_SST_IO_ERROR;
    if (id != 0x0001121aU) return NQ_SST_UNSUPPORTED;
    if (io->pci_read32(io->context, 8U, &revision)) return NQ_SST_IO_ERROR;
    result = revision & 0xffU;
    if (result != 2U) return NQ_SST_UNSUPPORTED;
    return NQ_SST_OK;
}

static nq_sst_result_t config_write(nq_sst_tmu_t *t, uint32_t flags)
{
    const nq_sst_io_t *io = &t->device->io;
    uint32_t value = (t->device->saved_init_enable & ~7U) | flags;
    return io->pci_write32(io->context, NQ_SST_PCI_INIT_ENABLE, value)
        ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t reg_read(nq_sst_tmu_t *t, uint32_t reg, uint32_t *value)
{
    const nq_sst_io_t *io = &t->device->io;
    return io->read32(io->context, reg, value) ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t reg_write(nq_sst_tmu_t *t, uint32_t reg, uint32_t value)
{
    const nq_sst_io_t *io = &t->device->io;
    return io->write32(io->context, reg, value) ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t stall(nq_sst_tmu_t *t)
{
    nq_sst_result_t status;
    uint32_t i, value, used = 0;
    for (i = 0; i < 3U; ++i) {
        if (used++ >= t->read_budget) return NQ_SST_TIMEOUT;
        TRY_TMU(reg_read(t, 0U, &value));
    }
    return NQ_SST_OK;
failed:
    return NQ_SST_IO_ERROR;
}

static nq_sst_result_t idle(nq_sst_tmu_t *t)
{
    return NQ_SST_WaitIdle(&t->device->io, t->read_budget, 0);
}

static uint32_t fbi3_link(uint32_t current, const nq_sst_tmu_config_t *c, uint32_t ft)
{
    uint32_t value = current & ~NQ_SST_FBI3_LINK_OWNER;
    value |= (ft << NQ_SST_FT_CLK_DEL_SHIFT) & NQ_SST_FT_CLK_DEL_MASK;
    value |= (c->fifo_threshold << NQ_SST_TF_FIFO_THRESH_SHIFT) &
             NQ_SST_TF_FIFO_THRESH_MASK;
    return value;
}

static uint32_t trex0_word(const nq_sst_tmu_config_t *c)
{
    return NQ_SST_TEX_REFRESH_EN |
           ((c->refresh_count << NQ_SST_TEX_REFRESH_COUNT_SHIFT) &
            NQ_SST_TEX_REFRESH_COUNT_MASK) |
           (1U << NQ_SST_TEX_PAGE_SIZE_SHIFT) |
           (1U << NQ_SST_TEX_SECOND_RAS_BIT_SHIFT) |
           NQ_SST_TEX_SECOND_RAS_EN;
}

static uint32_t trex1_word(uint32_t tf, uint32_t palette)
{
    return (8U << NQ_SST_TEX_FT_FIFO_SIL_SHIFT) |
           (8U << NQ_SST_TEX_TT_FIFO_SIL_SHIFT) |
           ((tf << NQ_SST_TEX_TF_CLK_DEL_SHIFT) & NQ_SST_TEX_TF_CLK_DEL_MASK) |
           ((palette << NQ_SST_TEX_PALETTE_DEL_SHIFT) & NQ_SST_TEX_PALETTE_DEL_MASK);
}

static nq_sst_result_t check_trex_idle(nq_sst_tmu_t *t)
{
    nq_sst_result_t status;
    uint32_t value;
    TRY_TMU(reg_read(t, 0U, &value));
    if (value & TREX_BUSY) return NQ_SST_TIMEOUT;
    return NQ_SST_OK;
failed:
    return NQ_SST_IO_ERROR;
}

static nq_sst_result_t stop_sequence(nq_sst_tmu_t *t, uint32_t from_phase)
{
    nq_sst_result_t result = NQ_SST_OK, current;
    uint32_t value;
    if (from_phase < PH_BOOT_GUARD) return NQ_SST_OK;
    current = config_write(t, NQ_SST_INIT_WRITE);
    if (current != NQ_SST_OK) return current;
    if (reg_read(t, NQ_SST_FBIINIT1, &value) == NQ_SST_OK) {
        value |= NQ_SST_VIDEO_RESET | NQ_SST_VIDEO_BLANK;
        result = reg_write(t, NQ_SST_FBIINIT1, value);
    } else result = NQ_SST_IO_ERROR;
    if (reg_read(t, NQ_SST_FBIINIT0, &value) == NQ_SST_OK) {
        value &= ~NQ_SST_DISABLE_PASSTHROUGH;
        value |= NQ_SST_FBI_RESET | NQ_SST_FIFO_RESET;
        current = reg_write(t, NQ_SST_FBIINIT0, value);
        if (result == NQ_SST_OK) result = current;
    } else if (result == NQ_SST_OK) result = NQ_SST_IO_ERROR;
    if (reg_read(t, NQ_SST_FBIINIT2, &value) == NQ_SST_OK) {
        value &= ~NQ_SST_DRAM_REFRESH;
        current = reg_write(t, NQ_SST_FBIINIT2, value);
        if (result == NQ_SST_OK) result = current;
    } else if (result == NQ_SST_OK) result = NQ_SST_IO_ERROR;
    current = t->device->io.pci_write32(t->device->io.context,
                                        NQ_SST_PCI_VCLK_DISABLE, 0)
        ? NQ_SST_IO_ERROR : NQ_SST_OK;
    if (result == NQ_SST_OK) result = current;
    current = config_write(t, 0u);
    if (result == NQ_SST_OK) result = current;
    return result;
}

nq_sst_result_t NQ_SST_TMU_Startup(nq_sst_tmu_t *t, nq_sst_device_t *device,
                                   const nq_sst_tmu_config_t *config,
                                   uint32_t read_budget)
{
    nq_sst_result_t status;
    uint32_t value, fbi3;
    if (!t || !device || !config) return NQ_SST_INVALID;
    if (t->owns_tmu) return NQ_SST_STATE_ERROR;
    if (!device->owns_control ||
        (device->state != NQ_SST_CONTROL_READY && device->state != NQ_SST_MODE_READY))
        return NQ_SST_STATE_ERROR;
    status = check_config(config);
    if (status != NQ_SST_OK) return status;
    if (read_budget < 5U || read_budget > NQ_SST_MAX_READ_BUDGET) return NQ_SST_INVALID;
    /* Keep the pre-write profile guard inside the API as well as in callers.
     * A direct caller must not reach reset or TREX writes on another PCI
     * device or unsupported FBI revision. It does not identify TREX silicon;
     * physical TREX revision behavior is unqualified and outside the active
     * DOSBox-X-only acceptance scope. */
    status = NQ_SST_TMU_ValidateProfile(&device->io, config);
    if (status != NQ_SST_OK) return status;

    t->device = device;
    t->read_budget = read_budget;
    t->operational_error = t->cleanup_error = NQ_SST_OK;
    t->ready = 0;
    t->owns_tmu = 1;
    t->trex_init0 = t->trex_init1 = t->fbi3_link = 0;
    t->last_issued_phase = PH_UNCLAIMED;
    t->phase = PH_VALIDATED;

    MARK(PH_BOOT_GUARD);
    TRY_TMU(config_write(t, NQ_SST_INIT_WRITE));
    TRY_TMU(device->io.pci_write32(device->io.context, NQ_SST_PCI_VCLK_DISABLE, 0)
            ? NQ_SST_IO_ERROR : NQ_SST_OK);
    TRY_TMU(stall(t));

    MARK(PH_RESET);
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT3, &fbi3));
    t->fbi3_link = fbi3_link(fbi3, config, config->ft_bootstrap);
    TRY_TMU(reg_write(t, NQ_SST_FBIINIT3, t->fbi3_link));
    TRY_TMU(stall(t));
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT1, &value));
    value |= NQ_SST_VIDEO_RESET;
    TRY_TMU(reg_write(t, NQ_SST_FBIINIT1, value));
    TRY_TMU(stall(t));
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT0, &value));
    value &= ~NQ_SST_DISABLE_PASSTHROUGH;
    value |= NQ_SST_FBI_RESET | NQ_SST_FIFO_RESET;
    TRY_TMU(reg_write(t, NQ_SST_FBIINIT0, value));
    TRY_TMU(idle(t));

    MARK(PH_UNRESET);
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT0, &value));
    value &= ~NQ_SST_FIFO_RESET;
    TRY_TMU(reg_write(t, NQ_SST_FBIINIT0, value));
    TRY_TMU(idle(t));
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT0, &value));
    value &= ~NQ_SST_FBI_RESET;
    TRY_TMU(reg_write(t, NQ_SST_FBIINIT0, value));
    TRY_TMU(idle(t));

    MARK(PH_TREX);
    TRY_TMU(config_write(t, NQ_SST_INIT_WRITE | NQ_SST_FIFO_WRITE));
    t->trex_init0 = trex0_word(config);
    t->trex_init1 = trex1_word(config->tf_bootstrap, config->palette_bootstrap);
    TRY_TMU(reg_write(t, NQ_SST_TREX0_INIT0, t->trex_init0));
    TRY_TMU(idle(t));
    TRY_TMU(reg_write(t, NQ_SST_TREX0_INIT1, t->trex_init1));
    TRY_TMU(idle(t));

    MARK(PH_SENSE);
    TRY_TMU(NQ_SST_SetGraphicsClock(device, config->bootstrap_khz));
    TRY_TMU(check_trex_idle(t));
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT2, &value));
    if (!(value & NQ_SST_DRAM_REFRESH)) {
        value |= NQ_SST_DRAM_REFRESH;
        TRY_TMU(reg_write(t, NQ_SST_FBIINIT2, value));
    }
    TRY_TMU(idle(t));

    MARK(PH_FINAL);
    TRY_TMU(NQ_SST_SetGraphicsClock(device, config->final_khz));
    TRY_TMU(check_trex_idle(t));
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT3, &fbi3));
    t->fbi3_link = fbi3_link(fbi3, config, config->ft_final);
    TRY_TMU(reg_write(t, NQ_SST_FBIINIT3, t->fbi3_link));
    TRY_TMU(stall(t));
    t->trex_init1 = trex1_word(config->tf_final, 0u);
    TRY_TMU(reg_write(t, NQ_SST_TREX0_INIT1, t->trex_init1));
    TRY_TMU(stall(t));

    MARK(PH_READY);
    TRY_TMU(reg_read(t, NQ_SST_FBIINIT3, &value));
    if ((value & NQ_SST_FBI3_LINK_OWNER) != t->fbi3_link) {
        status = NQ_SST_STATE_ERROR;
        goto failed;
    }
    TRY_TMU(NQ_SST_InstallTmuLink(device, t->fbi3_link));
    TRY_TMU(device->io.pci_write32(device->io.context, NQ_SST_PCI_VCLK_ENABLE, 0)
            ? NQ_SST_IO_ERROR : NQ_SST_OK);
    TRY_TMU(config_write(t, NQ_SST_FIFO_WRITE));
    t->phase = PH_READY;
    t->ready = 1;
    return NQ_SST_OK;

failed:
    t->operational_error = status;
    t->ready = 0;
    (void)NQ_SST_InstallTmuLink(device, 0U);
    if (t->last_issued_phase >= PH_TREX) {
        t->cleanup_error = stop_sequence(t, t->last_issued_phase);
        t->phase = PH_QUARANTINE;
        return status;
    }
    t->cleanup_error = stop_sequence(t, t->last_issued_phase);
    if (t->cleanup_error == NQ_SST_OK) {
        t->phase = PH_STOPPED;
        t->owns_tmu = 0;
    } else {
        t->phase = PH_QUARANTINE;
    }
    return status;
}

nq_sst_result_t NQ_SST_TMU_Shutdown(nq_sst_tmu_t *t)
{
    nq_sst_result_t cleanup;
    if (!t || !t->device) return NQ_SST_INVALID;
    if (!t->owns_tmu) return NQ_SST_OK;
    t->ready = 0;
    (void)NQ_SST_InstallTmuLink(t->device, 0U);
    if (t->phase == PH_READY)
        NQ_SST_Drain(&t->device->io, t->read_budget, 0);
    t->last_issued_phase = t->phase;
    cleanup = stop_sequence(t, t->phase);
    t->cleanup_error = cleanup;
    if (cleanup == NQ_SST_OK) {
        t->phase = PH_STOPPED;
        t->owns_tmu = 0;
    } else {
        t->phase = PH_QUARANTINE;
    }
    return cleanup;
}

int NQ_SST_TMU_Ready(const nq_sst_tmu_t *t)
{
    return t && t->device && t->owns_tmu && t->ready && t->phase == PH_READY &&
        t->device->owns_control && t->device->tmu_link_owned &&
        (t->device->state == NQ_SST_CONTROL_READY ||
         t->device->state == NQ_SST_MODE_READY);
}

nq_sst_result_t NQ_SST_TMU_PostCheck(const nq_sst_tmu_t *t,
                                     nq_sst_tmu_postcheck_t *out)
{
    const nq_sst_io_t *io;
    uint32_t fbi3;
    if (!out) return NQ_SST_INVALID;
    {
        unsigned char *bytes = (unsigned char *)out;
        uint32_t i;
        for (i = 0; i < sizeof(*out); ++i) bytes[i] = 0;
    }
    if (!NQ_SST_TMU_Ready(t)) return NQ_SST_STATE_ERROR;
    io = &t->device->io;
    if (io->pci_read32(io->context, 0U, &out->pci_device_id)) return NQ_SST_IO_ERROR;
    if (io->pci_read32(io->context, 8U, &out->fbi_revision)) return NQ_SST_IO_ERROR;
    out->fbi_revision &= 0xffU;
    if (io->read32(io->context, NQ_SST_FBIINIT3, &fbi3)) return NQ_SST_IO_ERROR;
    if (io->read32(io->context, 0U, &out->status)) return NQ_SST_IO_ERROR;
    out->fbi_memory_code = (fbi3 >> NQ_SST_FBI_MEM_TYPE_SHIFT) & 7U;
    out->link_verified = (fbi3 & NQ_SST_FBI3_LINK_OWNER) ==
                         (t->fbi3_link & NQ_SST_FBI3_LINK_OWNER);
    out->tmu_ready = 1;
    if (!out->link_verified) return NQ_SST_STATE_ERROR;
    return NQ_SST_OK;
}
