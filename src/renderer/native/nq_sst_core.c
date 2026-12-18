/* SPDX-License-Identifier: GPL-2.0-only
 * Adapted from Linux sstfb.c, Copyright (c) 2000-2002 Ghozlane Toumi
 * <gtoumi@laposte.net> and contributors. Upstream identity and full GPLv2:
 * tools/native-reference/manifest.json and linux/GPL-2.0 in that directory.
 *
 * NitroQuake changes (2026): owned interface, fixed-width integer arithmetic,
 * checked clock limits, bounded polling and explicit failure results. No Linux
 * runtime, CPU probes, allocation or floating-point work. The later whole-SST
 * drain explicitly issues one NOP; the PLL and FBI wait remain write-free.
 */
#include "nq_sst.h"

#define NQ_SST_DAC_FREF_KHZ 14318U
/* Glide's SST-1 solver searches the 120-240 MHz pre-divider VCO range,
 * N+2 values 3..31, and M+2 values below 129. */
#define NQ_SST_VCO_MAX_KHZ 240000U
#define NQ_SST_STATUS_OFFSET 0U
#define NQ_SST_FBI_BUSY 0x80U

nq_sst_result_t NQ_SST_CalcPLL(uint32_t khz, nq_sst_pll_t *result)
{
    uint32_t p, scale = 0, scaled_khz, n_plus_two, m_plus_two;
    uint32_t error_num, best_error_num = 0, best_n_plus_two = 0;
    uint32_t best_m_plus_two = 0, actual, l, ib;
    if (!result || !khz || khz > NQ_SST_VCO_MAX_KHZ)
        return NQ_SST_INVALID;
    /* Glide tests each legal post-divider from 0 through 3 and retains the
     * last match, so shared boundaries (30/60/120 MHz) use the larger scale. */
    for (p = 0; p <= 3U; ++p) {
        uint32_t candidate_scale = 1U << p;
        uint32_t candidate_khz = khz * candidate_scale;
        if (candidate_khz >= 120000U && candidate_khz <= 240000U)
            scale = candidate_scale;
    }
    if (!scale)
        return NQ_SST_CLOCK_RANGE;
    scaled_khz = khz * scale;
    /* Glide rounds M+2 independently for each N+2, then chooses the ratio
     * with the smallest absolute fractional error. Compare the rational
     * errors exactly; bounds keep the cross products below UINT32_MAX. */
    for (n_plus_two = 3U; n_plus_two < 32U; ++n_plus_two) {
        uint32_t numerator = n_plus_two * scaled_khz;
        uint32_t denominator = NQ_SST_DAC_FREF_KHZ;
        uint32_t actual_num, target_num;
        m_plus_two = (numerator + denominator / 2U) / denominator;
        if (m_plus_two < 2U || m_plus_two - 2U >= 127U)
            continue;
        actual_num = m_plus_two * denominator;
        target_num = numerator;
        error_num = actual_num > target_num ? actual_num - target_num :
                                              target_num - actual_num;
        if (!best_n_plus_two ||
            error_num * best_n_plus_two < best_error_num * n_plus_two) {
            best_error_num = error_num;
            best_n_plus_two = n_plus_two;
            best_m_plus_two = m_plus_two;
        }
    }
    if (!best_n_plus_two)
        return NQ_SST_CLOCK_RANGE;
    /* ATT/TI indexed PLLs require the Glide-defined L/IB band in addition to
     * the shared integer M/N/P solution. Frequencies are expressed in kHz. */
    if (khz < 37000U) { l = 0x0aU; ib = 0x06U; }
    else if (khz < 45000U) { l = 0x0cU; ib = 0x04U; }
    else if (khz < 58000U) { l = 0x08U; ib = 0x04U; }
    else if (khz < 66000U) { l = 0x0aU; ib = 0x06U; }
    else { l = 0x0aU; ib = 0x08U; }
    result->m = best_m_plus_two - 2U;
    result->n = best_n_plus_two - 2U;
    result->p = 0U;
    while ((1U << result->p) != scale)
        ++result->p;
    result->l = l;
    result->ib = ib;
    actual = NQ_SST_DAC_FREF_KHZ * best_m_plus_two /
             (scale * best_n_plus_two);
    result->actual_khz = actual;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_WaitIdle(const nq_sst_io_t *io, uint32_t read_budget,
                               uint32_t *reads_used)
{
    uint32_t read, status, consecutive = 0;
    if (reads_used)
        *reads_used = 0;
    if (!io || !io->read32 || read_budget < 5U || read_budget > NQ_SST_MAX_READ_BUDGET)
        return NQ_SST_INVALID;
    for (read = 0; read < read_budget; ++read) {
        if (reads_used)
            *reads_used = read + 1U;
        if (io->read32(io->context, NQ_SST_STATUS_OFFSET, &status))
            return NQ_SST_IO_ERROR;
        consecutive = (status & NQ_SST_FBI_BUSY) ? 0U : consecutive + 1U;
        if (consecutive == 5U)
            return NQ_SST_OK;
    }
    return NQ_SST_TIMEOUT;
}

nq_sst_result_t NQ_SST_Drain(const nq_sst_io_t *io, uint32_t read_budget,
                            uint32_t *reads_used)
{
    uint32_t read, status, consecutive = 0;
    int queued = 0;
    if (reads_used) *reads_used = 0;
    if (!io || !io->read32 || !io->write32 || read_budget < 6U ||
        read_budget > NQ_SST_MAX_READ_BUDGET)
        return NQ_SST_INVALID;
    for (read = 0; read < read_budget; ++read) {
        if (reads_used) *reads_used = read + 1U;
        if (io->read32(io->context, 0, &status)) return NQ_SST_IO_ERROR;
        if (!queued) {
            if (!(status & 63U)) continue;
            /* A pre-NOP sample cannot establish completion of the command. */
            if (read_budget - read - 1U < 5U) return NQ_SST_TIMEOUT;
            if (io->write32(io->context, 0x120U, 0)) return NQ_SST_IO_ERROR;
            queued = 1;
            continue;
        }
        /* The FBI-only bit excludes FIFOs and texture units. Do not accept
         * that predicate as completion of arbitrary graphics/LFB operations.
         */
        consecutive = ((status & 0x380U) || (status & 63U) != 63U) ? 0U : consecutive + 1U;
        if (consecutive == 5U) return NQ_SST_OK;
    }
    return NQ_SST_TIMEOUT;
}
