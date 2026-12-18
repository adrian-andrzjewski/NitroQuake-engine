/* SPDX-License-Identifier: GPL-2.0-only
 * Voodoo1 control adaptation of Linux sstfb.c, Copyright (c) 2000-2002
 * Ghozlane Toumi <gtoumi@laposte.net> and contributors. Full upstream source,
 * notice and GPLv2 are in tools/native-reference/linux/ (see manifest.json).
 *
 * NitroQuake changes (2026): owned DOS-neutral transport, bounded waits and DAC
 * retries, propagated errors, VGA kept visible, conservative PCI settings,
 * fixed clocks/mode, and best-effort cleanup on every partial initialization failure.
 * No Linux, vendor SDK, framebuffer probing or TMU setup.
 */
#include "nq_sst.h"
#include "nq_sst_regs.h"

#define TRY(call) do { nq_sst_result_t r_ = (call); if (r_ != NQ_SST_OK) return r_; } while (0)
#define INIT_TRY(call) do { result = (call); if (result != NQ_SST_OK) goto failed; } while (0)

static nq_sst_result_t read32(nq_sst_device_t *d, uint32_t reg, uint32_t *value)
{
    return d->io.read32(d->io.context, reg, value) ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t write32(nq_sst_device_t *d, uint32_t reg, uint32_t value)
{
    return d->io.write32(d->io.context, reg, value) ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t config(nq_sst_device_t *d, uint32_t flags)
{
    uint32_t value = (d->saved_init_enable & ~7U) | flags;
    return d->io.pci_write32(d->io.context, NQ_SST_PCI_INIT_ENABLE, value) ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t modify(nq_sst_device_t *d, uint32_t reg, uint32_t clear, uint32_t set)
{
    uint32_t value;
    TRY(read32(d, reg, &value));
    return write32(d, reg, (value & ~clear) | set);
}

static nq_sst_result_t idle(nq_sst_device_t *d)
{
    return NQ_SST_WaitIdle(&d->io, d->read_budget, 0);
}

static nq_sst_result_t delay(nq_sst_device_t *d)
{
    return d->io.delay_us(d->io.context, 300U) ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

static nq_sst_result_t dac_write(nq_sst_device_t *d, uint32_t reg, uint32_t value)
{
    TRY(write32(d, NQ_SST_DAC_DATA, ((reg & 7U) << 8) | (value & 255U)));
    return idle(d);
}

static nq_sst_result_t dac_read(nq_sst_device_t *d, uint32_t reg, uint32_t *value)
{
    uint32_t raw;
    TRY(write32(d, NQ_SST_DAC_DATA, ((reg & 7U) << 8) | NQ_SST_DAC_READ_CMD));
    TRY(idle(d));
    TRY(read32(d, NQ_SST_DAC_READ, &raw));
    *value = raw & 255U;
    return NQ_SST_OK;
}

static nq_sst_result_t indexed_write(nq_sst_device_t *d, uint32_t reg, uint32_t value)
{
    TRY(dac_write(d, 0, reg));
    return dac_write(d, 2, value);
}

static nq_sst_result_t indexed_read(nq_sst_device_t *d, uint32_t reg, uint32_t *value)
{
    TRY(dac_write(d, 0, reg));
    return dac_read(d, 2, value);
}

static nq_sst_result_t detect_att_ti(nq_sst_device_t *d, uint32_t manufacturer)
{
    uint32_t attempt, i, value, mir, dir;
    for (attempt = 0; attempt < 3; ++attempt) {
        TRY(dac_write(d, 0, 0));
        for (i = 0; i < 5; ++i)
            TRY(dac_read(d, 2, &value));
        TRY(dac_read(d, 2, &mir));
        TRY(dac_read(d, 2, &dir));
        if (mir == manufacturer && dir == 9U)
            return NQ_SST_OK;
    }
    return NQ_SST_NO_DAC;
}

static nq_sst_result_t detect_ics(nq_sst_device_t *d)
{
    uint32_t attempt, m1, m7, mb, unused;
    for (attempt = 0; attempt < 5; ++attempt) {
        TRY(dac_write(d, 7, 1));
        TRY(dac_read(d, 5, &m1));
        TRY(dac_read(d, 5, &unused));
        TRY(dac_write(d, 7, 7));
        TRY(dac_read(d, 5, &m7));
        TRY(dac_read(d, 5, &unused));
        TRY(dac_write(d, 7, 11));
        TRY(dac_read(d, 5, &mb));
        TRY(dac_read(d, 5, &unused));
        if (m1 == 0x55U && m7 == 0x71U && mb == 0x79U)
            return NQ_SST_OK;
    }
    return NQ_SST_NO_DAC;
}

static nq_sst_result_t detect_dac(nq_sst_device_t *d)
{
    nq_sst_result_t result = detect_att_ti(d, 0x97U);
    if (result == NQ_SST_OK) { d->dac = NQ_SST_DAC_TI; return result; }
    if (result != NQ_SST_NO_DAC) return result;
    result = detect_att_ti(d, 0x84U);
    if (result == NQ_SST_OK) { d->dac = NQ_SST_DAC_ATT; return result; }
    if (result != NQ_SST_NO_DAC) return result;
    result = detect_ics(d);
    if (result == NQ_SST_OK) d->dac = NQ_SST_DAC_ICS;
    return result;
}

static nq_sst_result_t set_clock_rate(nq_sst_device_t *d, int video, uint32_t khz)
{
    nq_sst_pll_t pll;
    uint32_t i, cr0 = 0, cc, channel;
    nq_sst_result_t result;
    TRY(NQ_SST_CalcPLL(khz, &pll));
    if (d->dac == NQ_SST_DAC_ICS) {
        TRY(dac_write(d, 7, 14));
        TRY(dac_read(d, 5, &cc));
        TRY(dac_write(d, 4, video ? 0U : 10U));
        TRY(dac_write(d, 5, pll.m));
        TRY(dac_write(d, 5, (pll.p << 5) | pll.n));
        TRY(dac_write(d, 4, 14));
        TRY(dac_write(d, 5, video ? ((cc & 0xd8U) | 0x20U) : (cc & 0xefU)));
        return delay(d);
    }
    if (d->dac != NQ_SST_DAC_TI && d->dac != NQ_SST_DAC_ATT)
        return NQ_SST_NO_DAC;
    TRY(dac_write(d, 0, 0));
    for (i = 0; i < 5; ++i) {
        TRY(dac_read(d, 2, &cr0));
        if (!i) d->saved_dac_mask = cr0;
    }
    TRY(dac_write(d, 0, 0));
    for (i = 0; i < 4; ++i)
        TRY(dac_read(d, 2, &cc));
    d->saved_dac_mode = cr0 & ~9U;
    /* Mark before the write: a timeout can follow an already-issued command. */
    d->dac_indexed_maybe = 1;
    TRY(dac_write(d, 2, (cr0 & 0xf0U) | 0x03U));
    TRY(delay(d));
    channel = video ? NQ_SST_DAC_INDEX_AD0 : NQ_SST_DAC_INDEX_BD0;
    TRY(indexed_write(d, channel, pll.m));
    TRY(indexed_write(d, channel + 1U,
                      (pll.p << NQ_SST_DAC_PLL_P_SHIFT) | pll.n));
    TRY(indexed_write(d, channel + 2U,
                      (pll.l << NQ_SST_DAC_PLL_L_SHIFT) | pll.ib));
    TRY(indexed_read(d, NQ_SST_DAC_INDEX_CC, &cc));
    /* Preserve other clock-control fields, as the vendor indexed-DAC path
     * does when selecting AD for video and BD for graphics. */
    TRY(indexed_write(d, NQ_SST_DAC_INDEX_CC,
                      cc | (video ? NQ_SST_DAC_CC_ACLK_SELECT :
                                     NQ_SST_DAC_CC_BCLK_SELECT)));
    TRY(delay(d));
    result = indexed_write(d, 1, d->saved_dac_mode);
    if (result == NQ_SST_OK) d->dac_indexed_maybe = 0;
    return result;
}

static nq_sst_result_t set_clock(nq_sst_device_t *d, int video)
{
    return set_clock_rate(d, video, video ? 25175U : 50000U);
}

nq_sst_result_t NQ_SST_SetGraphicsClock(nq_sst_device_t *d, uint32_t khz)
{
    if (!d || !d->owns_control ||
        (d->state != NQ_SST_CONTROL_READY && d->state != NQ_SST_MODE_READY))
        return NQ_SST_STATE_ERROR;
    return set_clock_rate(d, 0, khz);
}

nq_sst_result_t NQ_SST_InstallTmuLink(nq_sst_device_t *d, uint32_t fbi3_full)
{
    if (!d || !d->owns_control) return NQ_SST_STATE_ERROR;
    if (fbi3_full & NQ_SST_FBI3_RESERVED) return NQ_SST_INVALID;
    d->tmu_fbi3_full = fbi3_full;
    d->tmu_link_owned = fbi3_full != 0U;
    return NQ_SST_OK;
}

static void remember_cleanup(nq_sst_device_t *d, nq_sst_result_t result)
{
    if (result != NQ_SST_OK && d->cleanup_error == NQ_SST_OK)
        d->cleanup_error = result;
}

nq_sst_result_t NQ_SST_ControlShutdown(nq_sst_device_t *d)
{
    nq_sst_result_t writable;
    if (!d) return NQ_SST_INVALID;
    if (d->state == NQ_SST_EMPTY || d->state == NQ_SST_CLOSED) return NQ_SST_OK;
    if (!d->owns_control) return NQ_SST_STATE_ERROR;
    d->depth_ready = 0;
    d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    d->tmu_fbi3_full = 0U;
    d->tmu_link_owned = 0;
    d->cleanup_error = NQ_SST_OK;
    /* Only normalize a DAC mode this instance may have entered. This bounded
     * restore is safe in normal mode too (it just writes the pixel mask).
     * Continue independent reset/pass-through operations if it fails.
     */
    if (d->dac_indexed_maybe) {
        writable = config(d, NQ_SST_INIT_WRITE | NQ_SST_DAC_REMAP);
        remember_cleanup(d, writable);
        if (writable == NQ_SST_OK) {
            writable = indexed_write(d, 1, d->saved_dac_mode);
            remember_cleanup(d, writable);
            if (writable == NQ_SST_OK) {
                writable = dac_write(d, 2, d->saved_dac_mask);
                remember_cleanup(d, writable);
                if (writable == NQ_SST_OK) d->dac_indexed_maybe = 0;
            }
        }
    }
    writable = config(d, NQ_SST_INIT_WRITE);
    remember_cleanup(d, writable);
    /* An error can leave init-write permission and DAC remapping unknown.
     * Keep the fault/ownership and retry later; only independent PCI stop
     * requests are safe to attempt without the successful access grant.
     */
    if (writable == NQ_SST_OK) {
        remember_cleanup(d, modify(d, NQ_SST_FBIINIT1, 0, NQ_SST_VIDEO_RESET | NQ_SST_VIDEO_BLANK));
        remember_cleanup(d, modify(d, NQ_SST_FBIINIT0, NQ_SST_DISABLE_PASSTHROUGH, NQ_SST_FBI_RESET | NQ_SST_FIFO_RESET));
        /* Never interpret a remapped DAC-read value as DRAM configuration. */
        remember_cleanup(d, modify(d, NQ_SST_FBIINIT2, 0, NQ_SST_DRAM_REFRESH));
    }
    remember_cleanup(d, d->io.pci_write32(d->io.context, NQ_SST_PCI_VCLK_DISABLE, 0) ? NQ_SST_IO_ERROR : NQ_SST_OK);
    remember_cleanup(d, config(d, 0));
    d->state = d->cleanup_error == NQ_SST_OK ? NQ_SST_CLOSED : NQ_SST_FAULT;
    if (d->state == NQ_SST_CLOSED) d->owns_control = 0;
    return d->cleanup_error;
}

nq_sst_result_t NQ_SST_ControlInit(nq_sst_device_t *d, const nq_sst_io_t *io, uint32_t read_budget)
{
    nq_sst_result_t result;
    if (!d || !io || !io->read32 || !io->write32 || !io->pci_read32 || !io->pci_write32 || !io->delay_us ||
        read_budget < 5U || read_budget > NQ_SST_MAX_READ_BUDGET)
        return NQ_SST_INVALID;
    if (d->state != NQ_SST_EMPTY && d->state != NQ_SST_CLOSED)
        return NQ_SST_STATE_ERROR;
    d->io = *io;
    d->read_budget = read_budget;
    d->dac = NQ_SST_DAC_NONE;
    d->last_error = d->cleanup_error = NQ_SST_OK;
    d->owns_control = 0;
    d->depth_ready = 0;
    d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    d->draw_buffer = NQ_SST_BUFFER_FRONT;
    d->dac_indexed_maybe = 0;
    d->saved_dac_mode = 0;
    d->saved_dac_mask = 255U;
    d->tmu_fbi3_full = 0U;
    d->tmu_link_owned = 0;
    d->state = NQ_SST_INITIALIZING;
    if (d->io.pci_read32(d->io.context, NQ_SST_PCI_INIT_ENABLE, &d->saved_init_enable)) {
        d->state = NQ_SST_CLOSED;
        return d->last_error = NQ_SST_IO_ERROR;
    }
    d->owns_control = 1;
    INIT_TRY(config(d, NQ_SST_INIT_WRITE));
    if (d->io.pci_write32(d->io.context, NQ_SST_PCI_VCLK_DISABLE, 0)) {
        result = NQ_SST_IO_ERROR; goto failed;
    }
    INIT_TRY(modify(d, NQ_SST_FBIINIT1, 0, NQ_SST_VIDEO_RESET));
    INIT_TRY(idle(d));
    INIT_TRY(modify(d, NQ_SST_FBIINIT0, NQ_SST_DISABLE_PASSTHROUGH, NQ_SST_FBI_RESET | NQ_SST_FIFO_RESET));
    INIT_TRY(idle(d));
    INIT_TRY(modify(d, NQ_SST_FBIINIT2, NQ_SST_DRAM_REFRESH, 0));
    INIT_TRY(idle(d));
    INIT_TRY(config(d, NQ_SST_INIT_WRITE | NQ_SST_DAC_REMAP));
    INIT_TRY(detect_dac(d));
    INIT_TRY(set_clock(d, 0));
    INIT_TRY(config(d, NQ_SST_INIT_WRITE | NQ_SST_FIFO_WRITE));
    INIT_TRY(modify(d, NQ_SST_FBIINIT0, NQ_SST_FIFO_RESET, 0));
    INIT_TRY(idle(d));
    INIT_TRY(modify(d, NQ_SST_FBIINIT0, NQ_SST_FBI_RESET, 0));
    INIT_TRY(idle(d));
    INIT_TRY(write32(d, NQ_SST_FBIINIT0, 0));
    INIT_TRY(idle(d));
    INIT_TRY(write32(d, NQ_SST_FBIINIT1, NQ_SST_INIT1_DEFAULT));
    INIT_TRY(idle(d));
    INIT_TRY(write32(d, NQ_SST_FBIINIT2, NQ_SST_INIT2_DEFAULT));
    INIT_TRY(idle(d));
    INIT_TRY(write32(d, NQ_SST_FBIINIT3, NQ_SST_INIT3_DEFAULT));
    INIT_TRY(idle(d));
    INIT_TRY(write32(d, NQ_SST_FBIINIT4, NQ_SST_INIT4_DEFAULT));
    INIT_TRY(idle(d));
    INIT_TRY(config(d, NQ_SST_FIFO_WRITE));
    if (d->io.pci_write32(d->io.context, NQ_SST_PCI_VCLK_ENABLE, 0)) {
        result = NQ_SST_IO_ERROR; goto failed;
    }
    d->state = NQ_SST_CONTROL_READY;
    return NQ_SST_OK;
failed:
    d->last_error = result;
    NQ_SST_ControlShutdown(d);
    return result;
}

/* Fixed-mode path adapted from the admitted sstfb mode/DAC operations.
 * No prior arbitrary video configuration is restored. Video stays on VGA
 * until the owned mode and initial black clear both complete successfully.
 */
static nq_sst_result_t set_rgb565(nq_sst_device_t *d)
{
    uint32_t i, cr0 = 0, unused;
    if (d->dac == NQ_SST_DAC_ICS) return dac_write(d, 6, 0x50U);
    if (d->dac != NQ_SST_DAC_TI && d->dac != NQ_SST_DAC_ATT) return NQ_SST_NO_DAC;
    TRY(dac_write(d, 0, 0));
    for (i = 0; i < 5; ++i) TRY(dac_read(d, 2, &cr0));
    TRY(dac_write(d, 0, 0));
    for (i = 0; i < 4; ++i) TRY(dac_read(d, 2, &unused));
    return dac_write(d, 2, (cr0 & 0x0fU) | 0x30U);
}

nq_sst_result_t NQ_SST_FillRect(nq_sst_device_t *d, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb)
{
    nq_sst_result_t result;
    if (!d) return NQ_SST_INVALID;
    if (d->state != NQ_SST_MODE_READY || !d->owns_control) return NQ_SST_STATE_ERROR;
    if (d->draw_buffer != NQ_SST_BUFFER_FRONT && d->draw_buffer != NQ_SST_BUFFER_BACK) return NQ_SST_INVALID;
    if (left >= right || right > 640U || top >= bottom || bottom > 480U || rgb > 0xffffffUL)
        return NQ_SST_INVALID;
    /* An empty FIFO reserves this small fixed burst without per-write polling.
     * This is a synchronous diagnostic primitive, not the future batch API.
     */
    INIT_TRY(NQ_SST_Drain(&d->io, d->read_budget, 0));
    INIT_TRY(write32(d, NQ_SST_LFBMODE, 0));
    INIT_TRY(write32(d, NQ_SST_FBZMODE, 0x201U | ((uint32_t)d->draw_buffer << 14))); /* clip, selected RGB, no depth/dither */
    INIT_TRY(write32(d, NQ_SST_CLIP_LR, (left << 16) | right));
    INIT_TRY(write32(d, NQ_SST_CLIP_Y, (top << 16) | bottom));
    INIT_TRY(write32(d, NQ_SST_COLOR1, rgb));
    INIT_TRY(write32(d, NQ_SST_FASTFILL, 0));
    INIT_TRY(NQ_SST_Drain(&d->io, d->read_budget, 0));
    return NQ_SST_OK;
failed:
    d->depth_ready = 0;
    d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    d->state = NQ_SST_FAULT;
    return d->last_error = result;
}

nq_sst_result_t NQ_SST_Mode640(nq_sst_device_t *d)
{
    nq_sst_result_t result;
    uint32_t i, c;
    const uint32_t init1 = NQ_SST_INIT1_DEFAULT | (15U << 13);
    const uint32_t init2 = NQ_SST_INIT2_DEFAULT | (150U << 11);
    if (!d) return NQ_SST_INVALID;
    if (d->state != NQ_SST_CONTROL_READY || !d->owns_control) return NQ_SST_STATE_ERROR;
    if (d->read_budget < 6U) return NQ_SST_INVALID;
    INIT_TRY(NQ_SST_Drain(&d->io, d->read_budget, 0));
    INIT_TRY(config(d, NQ_SST_INIT_WRITE));
    INIT_TRY(write32(d, NQ_SST_FBIINIT1, init1 | NQ_SST_VIDEO_BLANK));
    INIT_TRY(write32(d, NQ_SST_FBIINIT0, NQ_SST_FBI_RESET | NQ_SST_FIFO_RESET));
    INIT_TRY(write32(d, NQ_SST_FBIINIT2, init2 & ~NQ_SST_DRAM_REFRESH));
    INIT_TRY(idle(d));
    INIT_TRY(write32(d, NQ_SST_BACKPORCH, (33U << 16) | 46U));
    INIT_TRY(write32(d, NQ_SST_VIDEODIM, (480U << 16) | 639U));
    INIT_TRY(write32(d, NQ_SST_HSYNC, (703U << 16) | 95U));
    INIT_TRY(write32(d, NQ_SST_VSYNC, (523U << 16) | 2U));
    INIT_TRY(config(d, NQ_SST_INIT_WRITE | NQ_SST_DAC_REMAP));
    INIT_TRY(set_rgb565(d));
    INIT_TRY(set_clock(d, 1));
    INIT_TRY(config(d, NQ_SST_INIT_WRITE));
    /* Known owned values, never read back strap pins as writable init state. */
    INIT_TRY(write32(d, NQ_SST_FBIINIT2, init2 & ~NQ_SST_DRAM_REFRESH));
    /* Preserve the TMU/link owner bits installed by startup; the untextured
     * default would clear texture enable and both link controls. */
    INIT_TRY(write32(d, NQ_SST_FBIINIT3,
                     d->tmu_link_owned ? d->tmu_fbi3_full : NQ_SST_INIT3_DEFAULT));
    INIT_TRY(write32(d, NQ_SST_FBIINIT1, (init1 & ~NQ_SST_VIDEO_RESET) | NQ_SST_VIDEO_BLANK));
    /* CLUT writes are ignored in video reset. Outputs remain blanked here. */
    for (i = 0; i <= 32U; ++i) {
        c = i == 32U ? 255U : i * 8U;
        INIT_TRY(write32(d, NQ_SST_CLUT, (i << 24) | (c << 16) | (c << 8) | c));
    }
    INIT_TRY(write32(d, NQ_SST_FBIINIT0, 0));
    INIT_TRY(write32(d, NQ_SST_FBIINIT2, init2));
    INIT_TRY(config(d, NQ_SST_FIFO_WRITE));
    d->depth_ready = 0;
    d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    d->state = NQ_SST_MODE_READY;
    d->draw_buffer = NQ_SST_BUFFER_BACK;
    INIT_TRY(NQ_SST_FillRect(d, 0, 0, 640, 480, 0));
    d->draw_buffer = NQ_SST_BUFFER_FRONT;
    INIT_TRY(NQ_SST_FillRect(d, 0, 0, 640, 480, 0));
    INIT_TRY(config(d, NQ_SST_INIT_WRITE));
    INIT_TRY(write32(d, NQ_SST_FBIINIT1, init1 & ~NQ_SST_VIDEO_RESET));
    INIT_TRY(write32(d, NQ_SST_FBIINIT0, NQ_SST_DISABLE_PASSTHROUGH));
    INIT_TRY(config(d, NQ_SST_FIFO_WRITE));
    return NQ_SST_OK;
failed:
    d->last_error = result;
    /* A live TMU depends on this control owner. Its caller must stop TMU
     * first, then control, before releasing the transport. Keep the failure
     * quarantined rather than silently destroying that ordering capability. */
    if (d->tmu_link_owned) {
        d->state = NQ_SST_FAULT;
        d->depth_ready = 0;
        d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    } else NQ_SST_ControlShutdown(d);
    return result;
}
