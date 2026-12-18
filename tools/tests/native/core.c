/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host/DOS mock tests: these callbacks never access physical hardware.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "nq_sst.h"

/* Independent rational oracle for Glide's selected ratio: the highest legal
 * post-divider, nearest M+2 per N+2, then minimum absolute ratio error. */
static unsigned char expected_valid[240001];
static unsigned char expected_m[240001], expected_n[240001], expected_p[240001];
static void build_clock_oracle(void)
{
    uint32_t khz, p, scale, scaled_khz, n_plus_two;
    uint32_t best_error_num, best_n_plus_two, best_m_plus_two;
    for (khz = 1; khz <= 240000U; ++khz) {
        scale = 0;
        p = 0;
        for (p = 0; p <= 3U; ++p) {
            uint32_t candidate = khz * (1U << p);
            if (candidate >= 120000U && candidate <= 240000U)
                scale = 1U << p;
        }
        if (!scale) continue;
        scaled_khz = khz * scale;
        best_error_num = best_n_plus_two = best_m_plus_two = 0;
        for (n_plus_two = 3U; n_plus_two < 32U; ++n_plus_two) {
            uint32_t numerator = n_plus_two * scaled_khz;
            uint32_t candidate_m_plus_two = (numerator + 7159U) / 14318U;
            uint32_t actual_num, error_num;
            if (candidate_m_plus_two < 2U || candidate_m_plus_two - 2U >= 127U)
                continue;
            actual_num = candidate_m_plus_two * 14318U;
            error_num = actual_num > numerator ? actual_num - numerator :
                                                  numerator - actual_num;
            if (!best_n_plus_two ||
                error_num * best_n_plus_two < best_error_num * n_plus_two) {
                best_error_num = error_num;
                best_n_plus_two = n_plus_two;
                best_m_plus_two = candidate_m_plus_two;
            }
        }
        if (best_n_plus_two) {
            uint32_t expected_post = 0;
            while ((1U << expected_post) != scale) ++expected_post;
            expected_valid[khz] = 1U;
            expected_m[khz] = (unsigned char)(best_m_plus_two - 2U);
            expected_n[khz] = (unsigned char)(best_n_plus_two - 2U);
            expected_p[khz] = (unsigned char)expected_post;
        }
    }
}

static void check_clock(uint32_t khz)
{
    nq_sst_pll_t pll = {999, 999, 999, 999, 999, 999};
    uint32_t expected_l, expected_ib;
    nq_sst_result_t result = NQ_SST_CalcPLL(khz, &pll);
    if ((result == NQ_SST_OK) != expected_valid[khz])
        fprintf(stderr, "PLL oracle mismatch: %lu kHz, result %d, expected %u\n",
                (unsigned long)khz, result, expected_valid[khz]);
    assert((result == NQ_SST_OK) == expected_valid[khz]);
    if (result != NQ_SST_OK) {
        assert(pll.m == 999 && pll.n == 999 && pll.p == 999 && pll.l == 999 &&
               pll.ib == 999 && pll.actual_khz == 999);
        return;
    }
    assert(pll.m == expected_m[khz] && pll.n == expected_n[khz] &&
           pll.p == expected_p[khz]);
    assert(pll.m <= 126U && pll.n >= 1U && pll.n <= 29U && pll.p <= 3U);
    assert(pll.actual_khz == 14318U * (pll.m + 2U) / ((1U << pll.p) * (pll.n + 2U)));
    if (khz < 37000U) { expected_l = 0x0aU; expected_ib = 0x06U; }
    else if (khz < 45000U) { expected_l = 0x0cU; expected_ib = 0x04U; }
    else if (khz < 58000U) { expected_l = 0x08U; expected_ib = 0x04U; }
    else if (khz < 66000U) { expected_l = 0x0aU; expected_ib = 0x06U; }
    else { expected_l = 0x0aU; expected_ib = 0x08U; }
    assert(pll.l == expected_l && pll.ib == expected_ib);
}

typedef struct {
    uint32_t reads, fail_at, busy_until, busy_at;
} mock_t;

typedef struct {
    const uint32_t *sequence;
    uint32_t length, reads, writes, fail_read, fail_write, idle_status;
} drain_mock_t;

static int drain_read(void *context, uint32_t reg, uint32_t *value)
{
    drain_mock_t *m = context;
    assert(reg == 0);
    ++m->reads;
    if (m->reads == m->fail_read) return -1;
    *value = m->reads <= m->length ? m->sequence[m->reads - 1] : m->idle_status;
    return 0;
}

static int drain_write(void *context, uint32_t reg, uint32_t value)
{
    drain_mock_t *m = context;
    assert(reg == 0x120 && value == 0);
    ++m->writes;
    return m->fail_write ? -1 : 0;
}

static void check_drain(void)
{
    static const uint32_t sequence[] = {1, 0x13f, 0x23f, 0xbf, 0x3e,
        63, 63, 63, 63, 0x23f, 63, 63, 63, 63, 63};
    static const uint32_t late[] = {0, 0, 0, 0, 0, 63};
    drain_mock_t m = {0};
    nq_sst_io_t io = {0};
    uint32_t used;
    io.context = &m; io.read32 = drain_read; io.write32 = drain_write;
    m.idle_status = 63;
    assert(NQ_SST_Drain(&io, 6, &used) == NQ_SST_OK && used == 6 && m.writes == 1);
    m = (drain_mock_t){0}; m.sequence = sequence; m.length = 15; m.idle_status = 63;
    assert(NQ_SST_Drain(&io, 15, &used) == 0 && used == 15 && m.writes == 1);
    m.reads = m.writes = 0;
    assert(NQ_SST_Drain(&io, 14, &used) == NQ_SST_TIMEOUT && used == 14 && m.writes == 1);
    m = (drain_mock_t){0};
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_TIMEOUT && used == 12 && m.writes == 0);
    m = (drain_mock_t){0}; m.idle_status = 0x13f;
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_TIMEOUT && used == 12 && m.writes == 1);
    m = (drain_mock_t){0}; m.idle_status = 63; m.fail_read = 1;
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_IO_ERROR && used == 1 && !m.writes);
    m.reads = 0; m.fail_read = 3;
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_IO_ERROR && used == 3 && m.writes == 1);
    m = (drain_mock_t){0}; m.idle_status = 63; m.fail_write = 1;
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_IO_ERROR && used == 1 && m.writes == 1);
    m = (drain_mock_t){0}; m.sequence = late; m.length = 6;
    /* FIFO space appears too late to leave five post-NOP samples. */
    assert(NQ_SST_Drain(&io, 6, &used) == NQ_SST_TIMEOUT && used == 6 && !m.writes);
    m = (drain_mock_t){0}; m.idle_status = 63;
    assert(NQ_SST_Drain(&io, 5, &used) == NQ_SST_INVALID && used == 0 && !m.reads);
    assert(NQ_SST_Drain(&io, UINT32_MAX, &used) == NQ_SST_INVALID && used == 0 && !m.reads);
    io.write32 = 0;
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_INVALID && !m.reads);
    io.write32 = drain_write; io.read32 = 0;
    assert(NQ_SST_Drain(&io, 12, &used) == NQ_SST_INVALID && !m.reads);
    assert(NQ_SST_Drain(0, 12, &used) == NQ_SST_INVALID && used == 0);
}

static int mock_read(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *mock = context;
    assert(reg == 0);
    ++mock->reads;
    if (mock->reads == mock->fail_at)
        return -1;
    *value = (mock->reads <= mock->busy_until || mock->reads == mock->busy_at) ? 0x80U : 0;
    return 0;
}

int main(void)
{
    uint32_t khz, used;
    nq_sst_pll_t pll = {999, 999, 999, 999, 999, 999};
    mock_t mock = {0, 0, 0, 0};
    nq_sst_io_t io = {0};
    io.context = &mock;
    io.read32 = mock_read;
    assert(NQ_SST_CalcPLL(0, &pll) == NQ_SST_INVALID);
    assert(NQ_SST_CalcPLL(UINT32_MAX, &pll) == NQ_SST_INVALID);
    assert(NQ_SST_CalcPLL(260001, &pll) == NQ_SST_INVALID);
    assert(NQ_SST_CalcPLL(50000, 0) == NQ_SST_INVALID);
    assert(pll.m == 999 && pll.n == 999 && pll.p == 999 && pll.l == 999 &&
           pll.ib == 999 && pll.actual_khz == 999);
    assert(NQ_SST_CalcPLL(20000, &pll) == NQ_SST_OK);
    assert(NQ_SST_CalcPLL(25175, &pll) == NQ_SST_OK);
    assert(NQ_SST_CalcPLL(50000, &pll) == NQ_SST_OK);
    build_clock_oracle();
    for (khz = 1; khz <= 240000; ++khz)
        check_clock(khz);

    assert(NQ_SST_WaitIdle(&io, 5, &used) == NQ_SST_OK && used == 5 && mock.reads == 5);
    mock.reads = 0; mock.busy_at = 5;
    assert(NQ_SST_WaitIdle(&io, 10, &used) == NQ_SST_OK && used == 10 && mock.reads == 10);
    mock.reads = 0;
    assert(NQ_SST_WaitIdle(&io, 9, &used) == NQ_SST_TIMEOUT && used == 9 && mock.reads == 9);
    mock.reads = 0; mock.busy_at = 0; mock.busy_until = UINT32_MAX;
    assert(NQ_SST_WaitIdle(&io, 10, &used) == NQ_SST_TIMEOUT && used == 10 && mock.reads == 10);
    mock.reads = 0; mock.fail_at = 3;
    assert(NQ_SST_WaitIdle(&io, 10, &used) == NQ_SST_IO_ERROR && used == 3 && mock.reads == 3);
    mock.reads = 0; mock.fail_at = 0; mock.busy_until = 0;
    assert(NQ_SST_WaitIdle(&io, 5, 0) == NQ_SST_OK && mock.reads == 5);
    mock.reads = 0;
    assert(NQ_SST_WaitIdle(&io, 4, &used) == NQ_SST_INVALID && used == 0 && mock.reads == 0);
    assert(NQ_SST_WaitIdle(&io, UINT32_MAX, &used) == NQ_SST_INVALID && used == 0 && mock.reads == 0);
    assert(NQ_SST_WaitIdle(0, 10, &used) == NQ_SST_INVALID && used == 0);
    io.read32 = 0;
    assert(NQ_SST_WaitIdle(&io, 10, &used) == NQ_SST_INVALID && used == 0);
    check_drain();
    puts("Native core PASS: PLL oracle, bounded FBI wait and NOP/whole-SST/FIFO drain (mock I/O)");
    return 0;
}
