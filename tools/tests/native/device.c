/* SPDX-License-Identifier: GPL-2.0-or-later
 * Control-protocol model and fault injection. No hardware access.
 * Constants model the admitted device protocol independently of private headers.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "nq_sst.h"

typedef struct {
    uint32_t reg, value;
} init_write_t;

typedef struct {
    uint32_t ops, fail_at, fail_from, fail_after, after_failures, busy, busy_on_index;
    uint32_t busy_reads_left, last_busy_op, busy_on_delay;
    uint32_t config, clock, init[5], pending;
    uint32_t mask_reads, cr0, mask, index, indexed[256];
    uint32_t cr0_indexed_entries, cr0_sleep_entries;
    uint32_t pll_read, pll_write, read_part, write_part, pll[16][2];
    uint32_t registers[256], clut_count, draws, samples[5];
    init_write_t init_writes[64];
    uint32_t init_write_count;
    int allow_mode;
    nq_sst_dac_t kind;
} mock_t;

static int step(mock_t *m)
{
    ++m->ops;
    assert(m->ops < 10000U); /* Fails rather than hanging on a lost bound. */
    return m->ops == m->fail_at || (m->fail_from && m->ops >= m->fail_from);
}

/* A callback error need not mean its command or read side effect was absent. */
static int finish(mock_t *m)
{
    if (m->ops != m->fail_after) return 0;
    ++m->after_failures;
    return -1;
}

static void reset(mock_t *m, nq_sst_dac_t kind)
{
    memset(m, 0, sizeof(*m));
    m->kind = kind;
    m->config = 0x80U; /* An unrelated PCI bit must survive control writes. */
    m->mask = 255U;
    m->pll[1][0] = 0x55U;
    m->pll[7][0] = 0x71U;
    m->pll[11][0] = 0x79U;
    m->indexed[6] = 0xa5U;
    m->pll[14][0] = 0xb9U;
}

static uint32_t dac_read(mock_t *m, uint32_t reg)
{
    if (m->kind == NQ_SST_DAC_ICS && reg == 5U) {
        uint32_t value = m->pll[m->pll_read][m->read_part];
        m->read_part ^= 1U;
        return value;
    }
    if (reg != 2U) return 0;
    if ((m->kind == NQ_SST_DAC_TI || m->kind == NQ_SST_DAC_ATT) && (m->cr0 & 1U))
        return m->indexed[m->index];
    ++m->mask_reads;
    if (m->mask_reads <= 4U) return m->mask;
    if (m->mask_reads == 5U) return m->cr0;
    if (m->mask_reads == 6U)
        return m->kind == NQ_SST_DAC_TI ? 0x97U : m->kind == NQ_SST_DAC_ATT ? 0x84U : 0;
    if (m->mask_reads == 7U)
        return m->kind == NQ_SST_DAC_TI || m->kind == NQ_SST_DAC_ATT ? 9U : 0;
    return 0;
}

static void dac_write(mock_t *m, uint32_t reg, uint32_t value)
{
    if (reg == 0U) { m->index = value; m->mask_reads = 0; }
    if (reg == 2U && (m->kind == NQ_SST_DAC_TI || m->kind == NQ_SST_DAC_ATT)) {
        if (m->cr0 & 1U) {
            m->indexed[m->index] = value;
            if (m->index == 1U) m->cr0 = value;
        } else if (m->mask_reads == 4U) {
            m->cr0 = value;
            m->indexed[1] = value;
            if ((value & 3U) == 3U) ++m->cr0_indexed_entries;
            if (value & 8U) ++m->cr0_sleep_entries;
            if (m->busy_on_index && (value & 1U)) m->busy = 1;
        } else m->mask = value;
    }
    if (m->kind == NQ_SST_DAC_ICS) {
        if (reg == 7U) { m->pll_read = value; m->read_part = 0; }
        if (reg == 4U) { m->pll_write = value; m->write_part = 0; }
        if (reg == 5U) {
            assert(m->pll_write < 16U);
            m->pll[m->pll_write][m->write_part] = value;
            m->write_part ^= 1U;
        }
    }
}

static int slot(uint32_t reg)
{
    if (reg == 0x200U) return 4;
    assert(reg >= 0x210U && reg <= 0x21cU && !(reg & 3U));
    return (int)((reg - 0x210U) / 4U);
}

static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    if (step(m)) return -1;
    if (!reg) {
        *value = m->busy ? 0x80U : 63U;
        if (m->busy) {
            m->last_busy_op = m->ops;
            /* Become idle after returning the final budgeted busy sample. */
            if (m->busy_reads_left && !--m->busy_reads_left) m->busy = 0;
        }
        return finish(m);
    }
    if (reg == 0x218U && (m->config & 4U)) {
        assert(m->pending & 0x800U);
        *value = dac_read(m, (m->pending >> 8) & 7U);
    } else *value = m->init[slot(reg)];
    return finish(m);
}

static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    if (step(m)) return -1;
    if (reg < 0x200U) {
        assert(m->config & 2U);
        if (reg == 0x120U) return finish(m);
        assert(m->allow_mode);
        m->registers[reg / 4] = value;
        if (reg == 0x124U) {
            static const uint32_t x[] = {0, 100, 639, 10, 11}, y[] = {0, 100, 479, 10, 11};
            uint32_t i, lr = m->registers[0x118 / 4], tb = m->registers[0x11c / 4];
            uint32_t c = m->registers[0x148 / 4];
            uint32_t rgb = ((c >> 8) & 0xf800U) | ((c >> 5) & 0x7e0U) | ((c >> 3) & 31U);
            assert((m->registers[0x110 / 4] & ~0x4000U) == 0x201U && m->registers[0x114 / 4] == 0);
            for (i = 0; i < 5; ++i)
                if (!(m->registers[0x110 / 4] & 0x4000U) && x[i] >= (lr >> 16) && x[i] < (lr & 0xffffU) &&
                    y[i] >= (tb >> 16) && y[i] < (tb & 0xffffU)) m->samples[i] = rgb;
            ++m->draws;
        }
        return finish(m);
    }
    assert(m->config & 1U);
    if (reg == 0x22cU) {
        assert(m->config & 4U);
        m->pending = value;
        if (!(value & 0x800U)) dac_write(m, (value >> 8) & 7U, value & 255U);
    } else {
        if (reg == 0x208U || reg == 0x20cU || reg == 0x220U || reg == 0x224U) {
            assert(m->allow_mode && (m->init[1] & 0x100U));
            m->registers[reg / 4] = value;
            return finish(m);
        }
        if (reg == 0x228U) {
            assert(m->allow_mode && !(m->init[1] & 0x100U));
            assert((value >> 24) == m->clut_count++);
            return finish(m);
        }
        if (reg == 0x210U || reg == 0x214U) {
            assert(m->init_write_count < sizeof(m->init_writes) / sizeof(m->init_writes[0]));
            m->init_writes[m->init_write_count].reg = reg;
            m->init_writes[m->init_write_count].value = value;
            ++m->init_write_count;
        }
        if (reg == 0x210U && (value & 1U))
            assert(m->allow_mode && m->draws >= 2U && m->clut_count == 33U);
        m->init[slot(reg)] = value;
    }
    return finish(m);
}

static int pci_read(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    assert(reg == 0x40U);
    if (step(m)) return -1;
    *value = m->config;
    return finish(m);
}

static int pci_write(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    if (step(m)) return -1;
    assert(reg == 0x40U || reg == 0xc0U || reg == 0xe0U);
    if (reg == 0x40U) {
        assert((value & ~7U) == 0x80U);
        m->config = value;
    } else { assert(value == 0); m->clock = reg == 0xc0U; }
    return finish(m);
}

static int delay(void *context, uint32_t us)
{
    mock_t *m = context;
    assert(us == 300U);
    if (step(m)) return -1;
    if (m->busy_on_delay) m->busy = 1;
    return finish(m);
}

static nq_sst_io_t bus(mock_t *m)
{
    nq_sst_io_t io = {m, read32, write32, pci_read, pci_write, delay};
    return io;
}

static void check_closed(const nq_sst_device_t *d, const mock_t *m)
{
    assert(d->state == NQ_SST_CLOSED && !d->owns_control && d->cleanup_error == NQ_SST_OK);
    assert(!d->depth_ready && d->depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
    assert(m->config == 0x80U && !m->clock && !(m->init[0] & 1U));
    assert((m->init[0] & 6U) == 6U && (m->init[1] & 0x1100U) == 0x1100U);
    assert(m->init[2] & (1U << 22));
}

static uint32_t success(nq_sst_dac_t kind)
{
    mock_t m;
    nq_sst_device_t d = {0};
    nq_sst_io_t io;
    uint32_t operations, before, a, b, clock, i;
    uint32_t video_assert = UINT32_MAX, graphics_fifo_assert = UINT32_MAX;
    uint32_t fifo_release = UINT32_MAX, graphics_release = UINT32_MAX;
    reset(&m, kind); io = bus(&m);
    assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK);
    assert(d.state == NQ_SST_CONTROL_READY && d.dac == kind && d.owns_control);
    for (i = 0; i < m.init_write_count; ++i) {
        const init_write_t *write = &m.init_writes[i];
        if (write->reg == 0x214U && (write->value & 0x100U) &&
            video_assert == UINT32_MAX)
            video_assert = i;
        if (write->reg == 0x210U && (write->value & 6U) == 6U &&
            graphics_fifo_assert == UINT32_MAX)
            graphics_fifo_assert = i;
        if (write->reg == 0x210U && (write->value & 6U) == 2U &&
            fifo_release == UINT32_MAX)
            fifo_release = i;
        if (write->reg == 0x210U && (write->value & 6U) == 0U &&
            graphics_release == UINT32_MAX)
            graphics_release = i;
    }
    assert(video_assert < graphics_fifo_assert &&
           graphics_fifo_assert < fifo_release && fifo_release < graphics_release);
    assert(!d.depth_ready && d.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
    assert(m.config == 0x82U && m.clock && (m.init[1] & 0x100U));
    assert((m.init[3] & 0x40U) && (m.init[2] & (1U << 22)));
    assert((m.init[1] & 2U) && (m.init[4] & 1U));
    if (kind == NQ_SST_DAC_ICS) {
        assert(m.pll[14][0] == 0xa9U); /* Preserve unrelated video-clock bits. */
        a = m.pll[10][0]; b = m.pll[10][1];
        clock = 14318U * (a + 2U) / ((1U << (b >> 5)) * ((b & 31U) + 2U));
    } else {
        assert(!(m.cr0 & 1U) && m.mask == 255U);
        assert(m.cr0_indexed_entries != 0U && m.cr0_sleep_entries == 0U);
        assert(m.indexed[0x48] == 0U && m.indexed[0x49] == 0U &&
               m.indexed[0x4a] == 0U);
        assert(m.indexed[0x6e] == 0x84U);
        assert((m.indexed[6] & 0x0fU) == 0x0fU);
        a = m.indexed[0x6c]; b = m.indexed[0x6d];
        clock = 14318U * (a + 2U) / ((1U << (b >> 6)) * ((b & 63U) + 2U));
    }
    assert(clock >= 49750U && clock <= 50250U);
    operations = m.ops;
    assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_STATE_ERROR && m.ops == operations);
    assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
    check_closed(&d, &m);
    before = m.ops;
    assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK && m.ops == before);
    assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK);
    assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
    return operations;
}


static uint32_t mode_success(nq_sst_dac_t kind)
{
    mock_t m;
    nq_sst_device_t d = {0};
    nq_sst_io_t io;
    uint32_t start, count, a, b, khz;
    reset(&m, kind); io = bus(&m);
    assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
    m.allow_mode = 1; start = m.ops;
    assert(NQ_SST_Mode640(&d) == 0 && d.state == NQ_SST_MODE_READY && d.owns_control);
    assert(!d.depth_ready && d.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
    count = m.ops - start;
    assert(m.init[0] == 1 && !(m.init[1] & 0x1100U));
    assert(((m.init[1] >> 4) & 15U) == 10U && ((m.init[2] >> 11) & 511U) == 150U);
    assert(m.registers[0x208 / 4] == 0x0021002eU && m.registers[0x20c / 4] == 0x01e0027fU);
    assert(m.registers[0x220 / 4] == 0x02bf005fU && m.registers[0x224 / 4] == 0x020b0002U);
    if (kind == NQ_SST_DAC_ICS) {
        assert(m.pll[14][0] == 0xa8U);
        a = m.pll[0][0]; b = m.pll[0][1];
        khz = 14318U * (a + 2U) / ((1U << (b >> 5)) * ((b & 31U) + 2U));
    } else {
        nq_sst_pll_t grx, video;
        assert(m.cr0 == 0x30U && m.mask == 255U && m.indexed[6] == 0xbfU);
        assert(m.cr0_indexed_entries != 0U && m.cr0_sleep_entries == 0U);
        assert(NQ_SST_CalcPLL(50000U, &grx) == NQ_SST_OK);
        assert(NQ_SST_CalcPLL(25175U, &video) == NQ_SST_OK);
        assert(m.indexed[0x6c] == grx.m &&
               m.indexed[0x6d] == ((grx.p << 6) | grx.n) &&
               m.indexed[0x6e] == ((grx.l << 4) | grx.ib));
        assert(m.indexed[0x4c] == video.m &&
               m.indexed[0x4d] == ((video.p << 6) | video.n) &&
               m.indexed[0x4e] == ((video.l << 4) | video.ib));
        assert(m.indexed[0x48] == 0U && m.indexed[0x49] == 0U &&
               m.indexed[0x4a] == 0U);
        a = m.indexed[0x4c]; b = m.indexed[0x4d];
        khz = 14318U * (a + 2U) / ((1U << (b >> 6)) * ((b & 63U) + 2U));
    }
    assert(khz >= 25049U && khz <= 25301U);
    assert(m.draws == 2 && !m.samples[0] && !m.samples[2]);
    start = m.ops;
    assert(NQ_SST_Mode640(&d) == NQ_SST_STATE_ERROR && m.ops == start);
    assert(NQ_SST_FillRect(&d, 0, 0, 641, 480, 0) == NQ_SST_INVALID);
    assert(NQ_SST_FillRect(&d, 1, 0, 1, 480, 0) == NQ_SST_INVALID);
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 481, 0) == NQ_SST_INVALID);
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 0, 0) == NQ_SST_INVALID);
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0x1000000U) == NQ_SST_INVALID && m.ops == start);
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0xff0000U) == 0);
    assert(m.samples[0] == 0xf800U && m.samples[2] == 0xf800U);
    assert(NQ_SST_FillRect(&d, 10, 10, 11, 11, 0x00ff00U) == 0);
    assert(m.samples[3] == 0x07e0U && m.samples[4] == 0xf800U && m.samples[0] == 0xf800U);
    /* Model an already-bound auxiliary plane at the lifecycle boundary. */
    d.depth_ready = 1; d.depth_encoding = NQ_SST_DEPTH_ENCODING_W;
    assert(NQ_SST_ControlShutdown(&d) == 0);
    check_closed(&d, &m);
    start = m.ops;
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0) == NQ_SST_STATE_ERROR && m.ops == start);
    return count;
}

static void check_mode(void)
{
    nq_sst_dac_t kind;
    uint32_t count, fault, total = 0;
    assert(NQ_SST_Mode640(0) == NQ_SST_INVALID);
    assert(NQ_SST_FillRect(0, 0, 0, 1, 1, 0) == NQ_SST_INVALID);
    for (kind = NQ_SST_DAC_TI; kind <= NQ_SST_DAC_ICS; ++kind) {
        count = mode_success(kind);
        for (fault = 1; fault <= count; ++fault) {
            mock_t m;
            nq_sst_device_t d = {0};
            nq_sst_io_t io;
            reset(&m, kind); io = bus(&m);
            assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
            m.allow_mode = 1; m.fail_at = m.ops + fault;
            assert(NQ_SST_Mode640(&d) == NQ_SST_IO_ERROR && d.last_error == NQ_SST_IO_ERROR);
            check_closed(&d, &m);
            m.fail_at = 0; m.clut_count = m.draws = 0;
            assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
            assert(NQ_SST_Mode640(&d) == 0);
            assert(NQ_SST_ControlShutdown(&d) == 0);
            check_closed(&d, &m);
            ++total;
        }
    }
    for (kind = NQ_SST_DAC_TI; kind <= NQ_SST_DAC_ICS; ++kind) {
        uint32_t fill_ops;
        mock_t m;
        nq_sst_device_t d = {0};
        nq_sst_io_t io;
        reset(&m, kind); io = bus(&m);
        assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
        m.allow_mode = 1;
        assert(NQ_SST_Mode640(&d) == 0);
        count = m.ops;
        assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0xffffffU) == 0);
        fill_ops = m.ops - count;
        assert(NQ_SST_ControlShutdown(&d) == 0);
        for (fault = 1; fault <= fill_ops; ++fault) {
            d = (nq_sst_device_t){0};
            reset(&m, kind); io = bus(&m);
            assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
            m.allow_mode = 1;
            assert(NQ_SST_Mode640(&d) == 0);
            m.fail_at = m.ops + fault;
            assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0xffffffU) == NQ_SST_IO_ERROR);
            assert(d.state == NQ_SST_FAULT && d.owns_control && d.last_error == NQ_SST_IO_ERROR);
            m.fail_at = 0;
            assert(NQ_SST_ControlShutdown(&d) == 0);
            check_closed(&d, &m);
        }
        d = (nq_sst_device_t){0};
        reset(&m, kind); io = bus(&m);
        assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
        m.allow_mode = 1; m.busy = 1;
        assert(NQ_SST_Mode640(&d) == NQ_SST_TIMEOUT);
        check_closed(&d, &m);
        m.busy = 0;
        assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
        m.fail_from = m.ops + 8;
        assert(NQ_SST_Mode640(&d) == NQ_SST_IO_ERROR && d.state == NQ_SST_FAULT && d.owns_control);
        m.fail_from = 0;
        assert(NQ_SST_ControlShutdown(&d) == 0);
        check_closed(&d, &m);
    }
    assert(NQ_SST_Mode640(0) == NQ_SST_INVALID);
    assert(NQ_SST_FillRect(0, 0, 0, 640, 480, 0) == NQ_SST_INVALID);
    {
        mock_t m;
        nq_sst_device_t d = {0};
        nq_sst_io_t io;
        reset(&m, NQ_SST_DAC_TI); io = bus(&m);
        assert(NQ_SST_ControlInit(&d, &io, 5) == 0);
        count = m.ops;
        assert(NQ_SST_Mode640(&d) == NQ_SST_INVALID && m.ops == count);
        d.read_budget = 16; m.allow_mode = 1; m.busy = 1;
        assert(NQ_SST_Mode640(&d) == NQ_SST_TIMEOUT);
        check_closed(&d, &m);
        m.busy = 0;
        assert(NQ_SST_ControlInit(&d, &io, 16) == 0);
        assert(NQ_SST_Mode640(&d) == 0);
        m.fail_from = m.ops + 1;
        assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0) == NQ_SST_IO_ERROR);
        assert(NQ_SST_ControlShutdown(&d) == NQ_SST_IO_ERROR && d.owns_control && d.state == NQ_SST_FAULT);
        m.fail_from = 0;
        assert(NQ_SST_ControlShutdown(&d) == 0);
        check_closed(&d, &m);
    }
    printf("Native fixed-mode host PASS: three DACs, timing/CLUT, GPU fill/clip model, %u setup failures/retries\n", total);
}

static void prepare_phase(mock_t *m, nq_sst_device_t *d, nq_sst_io_t *io,
    nq_sst_dac_t kind, uint32_t phase)
{
    *d = (nq_sst_device_t){0};
    reset(m, kind); *io = bus(m);
    if (phase) assert(NQ_SST_ControlInit(d, io, 16) == NQ_SST_OK);
    if (phase) m->allow_mode = 1;
    if (phase == 2U) assert(NQ_SST_Mode640(d) == NQ_SST_OK);
}

static nq_sst_result_t run_phase(nq_sst_device_t *d, const nq_sst_io_t *io, uint32_t phase)
{
    if (!phase) return NQ_SST_ControlInit(d, io, 16);
    if (phase == 1U) return NQ_SST_Mode640(d);
    return NQ_SST_ControlShutdown(d);
}

static void check_post_effect_errors(void)
{
    nq_sst_dac_t kind;
    uint32_t phase, fault, counts[3] = {0,0,0};
    for (kind = NQ_SST_DAC_TI; kind <= NQ_SST_DAC_ICS; ++kind) {
        for (phase = 0; phase < 3U; ++phase) {
            mock_t m;
            nq_sst_device_t d;
            nq_sst_io_t io;
            uint32_t start, count;
            prepare_phase(&m, &d, &io, kind, phase);
            start = m.ops;
            assert(run_phase(&d, &io, phase) == NQ_SST_OK);
            count = m.ops - start;
            for (fault = 1; fault <= count; ++fault) {
                prepare_phase(&m, &d, &io, kind, phase);
                m.fail_after = m.ops + fault;
                assert(run_phase(&d, &io, phase) == NQ_SST_IO_ERROR);
                assert(m.after_failures == 1U);
                if (phase == 2U) {
                    /* Even an effective final stop cannot erase reported failure. */
                    assert(d.state == NQ_SST_FAULT && d.owns_control);
                    assert(d.last_error == NQ_SST_OK && d.cleanup_error == NQ_SST_IO_ERROR);
                    start = m.ops;
                    assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_STATE_ERROR);
                    assert(NQ_SST_Mode640(&d) == NQ_SST_STATE_ERROR);
                    assert(NQ_SST_FillRect(&d, 0, 0, 1, 1, 0) == NQ_SST_STATE_ERROR);
                    assert(m.ops == start);
                    assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
                } else {
                    assert(d.last_error == NQ_SST_IO_ERROR && d.cleanup_error == NQ_SST_OK);
                }
                assert(d.state == NQ_SST_CLOSED && !d.owns_control);
                /* A failed initial PCI read owns nothing and issues no stop. */
                if (phase || fault > 1U) {
                    check_closed(&d, &m);
                    if (kind != NQ_SST_DAC_ICS) assert(!(m.cr0 & 1U) && m.mask == 255U);
                } else assert(m.ops == 1U && m.config == 0x80U);
                m.fail_after = 0;
                /* Reset lifetime counters only, retaining the modeled board state. */
                m.clut_count = m.draws = 0;
                assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK);
                if (phase) assert(NQ_SST_Mode640(&d) == NQ_SST_OK);
                assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
                check_closed(&d, &m);
                ++counts[phase];
            }
        }
    }
    printf("Native post-effect errors PASS: startup=%u mode=%u shutdown=%u; cleanup, no-IO quarantine and reentry\n",
        counts[0], counts[1], counts[2]);
}

static void prepare_timeout(mock_t *m, nq_sst_device_t *d, nq_sst_io_t *io,
    nq_sst_dac_t kind, uint32_t phase)
{
    prepare_phase(m, d, io, kind, phase);
    m->busy_reads_left = 16U;
    /* TI/AT&T fail while possibly indexed; ICS fails after its PLL delay. */
    m->busy_on_index = kind != NQ_SST_DAC_ICS;
    m->busy_on_delay = kind == NQ_SST_DAC_ICS;
}

static void check_operational_and_cleanup_errors(void)
{
    nq_sst_dac_t kind;
    uint32_t phase, after, fault, cases = 0;
    for (kind = NQ_SST_DAC_TI; kind <= NQ_SST_DAC_ICS; ++kind) {
        for (phase = 0; phase < 2U; ++phase) {
            mock_t m;
            nq_sst_device_t d;
            nq_sst_io_t io;
            uint32_t cleanup_start, cleanup_count;
            prepare_timeout(&m, &d, &io, kind, phase);
            assert(run_phase(&d, &io, phase) == NQ_SST_TIMEOUT);
            assert(!m.busy && !m.busy_reads_left && m.last_busy_op);
            check_closed(&d, &m);
            assert(d.last_error == NQ_SST_TIMEOUT);
            cleanup_start = m.last_busy_op;
            cleanup_count = m.ops - cleanup_start;
            assert(cleanup_count);
            for (after = 0; after < 2U; ++after) for (fault = 1; fault <= cleanup_count; ++fault) {
                uint32_t start;
                prepare_timeout(&m, &d, &io, kind, phase);
                if (after) m.fail_after = cleanup_start + fault;
                else m.fail_at = cleanup_start + fault;
                assert(run_phase(&d, &io, phase) == NQ_SST_TIMEOUT);
                assert(m.last_busy_op == cleanup_start && !m.busy && !m.busy_reads_left);
                assert(m.after_failures == after);
                assert(d.last_error == NQ_SST_TIMEOUT && d.cleanup_error == NQ_SST_IO_ERROR);
                assert(d.state == NQ_SST_FAULT && d.owns_control && !d.depth_ready);
                assert(d.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
                start = m.ops;
                assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_STATE_ERROR);
                assert(NQ_SST_Mode640(&d) == NQ_SST_STATE_ERROR);
                assert(NQ_SST_FillRect(&d, 0, 0, 1, 1, 0) == NQ_SST_STATE_ERROR);
                assert(m.ops == start && d.last_error == NQ_SST_TIMEOUT);
                /* A second failed cleanup attempt must not release ownership
                 * or overwrite the first operational cause with a cleanup IO error. */
                m.fail_at = m.fail_after = 0;
                if (after) m.fail_after = m.ops + 1U;
                else m.fail_at = m.ops + 1U;
                assert(NQ_SST_ControlShutdown(&d) == NQ_SST_IO_ERROR);
                assert(d.state == NQ_SST_FAULT && d.owns_control);
                assert(d.last_error == NQ_SST_TIMEOUT && d.cleanup_error == NQ_SST_IO_ERROR);
                m.fail_at = m.fail_after = m.busy_on_index = m.busy_on_delay = 0;
                assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
                check_closed(&d, &m);
                assert(d.last_error == NQ_SST_TIMEOUT && d.cleanup_error == NQ_SST_OK);
                if (kind != NQ_SST_DAC_ICS) assert(!(m.cr0 & 1U) && m.mask == 255U);
                start = m.ops;
                assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK && m.ops == start);
                m.clut_count = m.draws = 0;
                assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK && d.last_error == NQ_SST_OK);
                if (phase) assert(NQ_SST_Mode640(&d) == NQ_SST_OK);
                assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
                check_closed(&d, &m);
                ++cases;
            }
        }
    }
    printf("Native combined errors PASS: %u timeout/cleanup pairs, before/after effects, failed retry, retained original cause and reentry\n", cases);
}

static void check_linked_mode_failure(void)
{
    nq_sst_dac_t kind;
    uint32_t count, fault, after, cases = 0;
    for (kind = NQ_SST_DAC_TI; kind <= NQ_SST_DAC_ICS; ++kind) {
        count = mode_success(kind);
        for (after = 0; after < 2U; ++after) for (fault = 1; fault <= count; ++fault) {
            mock_t m;
            nq_sst_device_t d = {0};
            nq_sst_io_t io;
            uint32_t first;
            reset(&m, kind); io = bus(&m);
            assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK);
            assert(NQ_SST_InstallTmuLink(&d, 0x00020000U) == NQ_SST_OK);
            m.allow_mode = 1; first = m.ops;
            if (after) m.fail_after = first + fault;
            else m.fail_at = first + fault;
            assert(NQ_SST_Mode640(&d) == NQ_SST_IO_ERROR);
            assert(m.ops == first + fault && d.state == NQ_SST_FAULT && d.owns_control &&
                   d.tmu_link_owned && !d.depth_ready &&
                   d.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET &&
                   d.last_error == NQ_SST_IO_ERROR);
            first = m.ops;
            assert(NQ_SST_Mode640(&d) == NQ_SST_STATE_ERROR && m.ops == first);
            m.fail_at = m.fail_after = 0;
            /* This fixture owns only the installed software link; the TMU
             * startup suite covers the real TMU owner. Release it first. */
            assert(NQ_SST_InstallTmuLink(&d, 0) == NQ_SST_OK);
            assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
            check_closed(&d, &m);
            ++cases;
        }
    }
    printf("Linked mode failure host PASS: %lu before/after-effect cases retain control for ordered TMU cleanup\n",
           (unsigned long)cases);
}

int main(void)
{
    nq_sst_dac_t kind;
    uint32_t total_faults = 0, count, fault;
    for (kind = NQ_SST_DAC_TI; kind <= NQ_SST_DAC_ICS; ++kind) {
        count = success(kind);
        for (fault = 1; fault <= count; ++fault) {
            mock_t m;
            nq_sst_device_t d = {0};
            nq_sst_io_t io;
            reset(&m, kind); io = bus(&m); m.fail_at = fault;
            assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_IO_ERROR);
            assert(d.last_error == NQ_SST_IO_ERROR && d.state == NQ_SST_CLOSED);
            m.fail_at = 0;
            assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK);
            assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
            check_closed(&d, &m);
            if (fault > 1) check_closed(&d, &m);
            /* One-shot failures must not strand a TI/AT&T DAC in indexed mode. */
            assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_OK);
            assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
            ++total_faults;
        }
    }
    {
        mock_t m;
        nq_sst_device_t d = {0};
        nq_sst_io_t io;
        reset(&m, NQ_SST_DAC_NONE); io = bus(&m);
        assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_NO_DAC);
        check_closed(&d, &m);
        reset(&m, NQ_SST_DAC_TI); m.busy = 1;
        assert(NQ_SST_ControlInit(&d, &io, 8) == NQ_SST_TIMEOUT);
        check_closed(&d, &m);
        reset(&m, NQ_SST_DAC_TI); m.fail_from = 2;
        assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_IO_ERROR);
        assert(d.state == NQ_SST_FAULT && d.owns_control && d.cleanup_error == NQ_SST_IO_ERROR);
        count = m.ops;
        assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_STATE_ERROR && m.ops == count);
        m.fail_from = 0;
        assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
        check_closed(&d, &m);
        reset(&m, NQ_SST_DAC_TI); m.busy_on_index = 1;
        assert(NQ_SST_ControlInit(&d, &io, 8) == NQ_SST_TIMEOUT);
        assert(d.state == NQ_SST_FAULT && d.cleanup_error == NQ_SST_TIMEOUT);
        assert(!(m.init[0] & 1U) && !m.clock && m.config == 0x80U);
        m.busy = m.busy_on_index = 0;
        assert(NQ_SST_ControlShutdown(&d) == NQ_SST_OK);
        assert(!(m.cr0 & 1U) && m.mask == 255U);
        check_closed(&d, &m);
        count = m.ops; io.delay_us = 0;
        assert(NQ_SST_ControlInit(&d, &io, 16) == NQ_SST_INVALID && m.ops == count);
    }
    printf("Native control PASS: three DAC models, %lu injected I/O failures/retries, cleanup and timeout cases\n",
           (unsigned long)total_faults);
    check_mode();
    check_post_effect_errors();
    check_operational_and_cleanup_errors();
    check_linked_mode_failure();
    return 0;
}
