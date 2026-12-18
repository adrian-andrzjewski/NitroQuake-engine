/* SPDX-License-Identifier: GPL-2.0-or-later
 * Deterministic register-level host model of the TMU cold-start sequence.
 * No DOS, GPU or physical hardware. Verifies writes, masks, rejection and
 * fault/quarantine behavior against the owned sequence, not against hardware.
 */
#include "nq_sst_tmu.h"
#include "nq_sst_regs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define OPS_MAX 512

typedef struct {
    uint32_t ops, fail_at, config, init[5], pending, trex0, trex1;
    uint32_t status, clock_enabled, config_writes, nops, log_n, mark_op;
    uint32_t pci_id, pci_revision;
    uint32_t log_reg[OPS_MAX], log_value[OPS_MAX];
} mock_t;

static int step(mock_t *m)
{
    if (++m->ops >= 10000) return -1;
    return m->fail_at && m->ops == m->fail_at;
}

static int read32(void *ctx, uint32_t reg, uint32_t *value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    if (!reg) { *value = m->status; return 0; }
    if (reg == 0x218U && (m->pending & 0x800U)) { *value = 0x79U; return 0; }
    if (reg == 0x200U) { *value = m->init[4]; return 0; }
    assert(reg >= 0x210U && reg <= 0x21cU && !(reg & 3U));
    *value = m->init[(reg - 0x210U) / 4U];
    return 0;
}

static int write32(void *ctx, uint32_t reg, uint32_t value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    if (reg < 0x200U) assert(m->config & NQ_SST_FIFO_WRITE);
    else assert(m->config & NQ_SST_INIT_WRITE);
    if (m->log_n < OPS_MAX) {
        m->log_reg[m->log_n] = reg;
        m->log_value[m->log_n] = value;
        ++m->log_n;
    }
    if (reg == 0x120U) { ++m->nops; return 0; }
    if (reg == 0x22cU) { m->pending = value; return 0; }
    if (reg == 0x200U) { m->init[4] = value; return 0; }
    if (reg >= 0x210U && reg <= 0x21cU) {
        m->init[(reg - 0x210U) / 4U] = value;
        return 0;
    }
    assert(reg == 0xb1cU || reg == 0xb20U);
    if (reg == 0xb1cU) m->trex0 = value; else m->trex1 = value;
    return 0;
}

static int pci_read(void *ctx, uint32_t reg, uint32_t *value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    if (reg == 0x40U) { *value = m->config; return 0; }
    if (reg == 0U) { *value = m->pci_id; return 0; }
    assert(reg == 8U);
    *value = m->pci_revision;
    return 0;
}

static int pci_write(void *ctx, uint32_t reg, uint32_t value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    if (reg == 0x40U) {
        m->config = value;
        ++m->config_writes;
        if ((value & 3U) == 3U) m->mark_op = m->ops;
        if (m->log_n < OPS_MAX) {
            m->log_reg[m->log_n] = reg;
            m->log_value[m->log_n] = value;
            ++m->log_n;
        }
        return 0;
    }
    assert(reg == 0xc0U || reg == 0xe0U);
    m->clock_enabled = reg == 0xc0U ? 1U : 0U;
    return 0;
}

static int delay_us(void *ctx, uint32_t microseconds)
{
    mock_t *m = ctx;
    (void)microseconds;
    return step(m);
}

static nq_sst_io_t bus(mock_t *m)
{
    nq_sst_io_t io = {m, read32, write32, pci_read, pci_write, delay_us};
    return io;
}

static void reset(mock_t *m, nq_sst_device_t *d)
{
    memset(m, 0, sizeof(*m));
    m->config = 0x80U;
    m->pci_id = 0x0001121aU;
    m->pci_revision = 2U;
    m->status = 63U;
    m->init[0] = 0x00000410U;
    m->init[1] = 0x00201102U;
    m->init[2] = 0x80000040U;
    m->init[3] = 0x001E4000U;
    m->init[4] = 0x00000001U;
    memset(d, 0, sizeof(*d));
    d->io = bus(m);
    d->read_budget = 64U;
    d->saved_init_enable = 0x80U;
    d->dac = NQ_SST_DAC_ICS;
    d->owns_control = 1;
    d->state = NQ_SST_CONTROL_READY;
}

static uint32_t find_write(const mock_t *m, uint32_t reg)
{
    uint32_t i;
    for (i = 0; i < m->log_n; ++i)
        if (m->log_reg[i] == reg) return i;
    return 0xffffffffU;
}


static void success(void)
{
    mock_t m;
    nq_sst_device_t d;
    nq_sst_tmu_t t;
    nq_sst_tmu_config_t c;
    uint32_t link_expected, i, first_trex;
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    assert(NQ_SST_TMU_ConfigDefault(&c) == NQ_SST_OK);
    assert(NQ_SST_TMU_ValidateProfile(&d.io, &c) == NQ_SST_OK);
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_OK);
    assert(NQ_SST_TMU_Ready(&t) && t.owns_tmu && t.phase == 8U);
    d.state = NQ_SST_FAULT;
    assert(!NQ_SST_TMU_Ready(&t));
    d.state = NQ_SST_CONTROL_READY;
    assert(NQ_SST_TMU_Ready(&t));
    assert(m.trex0 == 0x5441U);
    assert(m.trex1 == 0x5420U);
    link_expected = (0x001E4000U & ~NQ_SST_FBI3_LINK_OWNER) |
                    ((NQ_SST_TMU_FT_FINAL << NQ_SST_FT_CLK_DEL_SHIFT) &
                     NQ_SST_FT_CLK_DEL_MASK) |
                    ((NQ_SST_TMU_TF_FIFO_THRESH << NQ_SST_TF_FIFO_THRESH_SHIFT) &
                     NQ_SST_TF_FIFO_THRESH_MASK);
    assert((m.init[3] & NQ_SST_FBI3_LINK_OWNER) ==
           (link_expected & NQ_SST_FBI3_LINK_OWNER));
    assert(d.tmu_link_owned == 1 && d.tmu_fbi3_full == m.init[3]);
    {
        nq_sst_tmu_postcheck_t post;
        assert(NQ_SST_TMU_PostCheck(&t, &post) == NQ_SST_OK);
        assert(post.pci_device_id == 0x0001121aU && post.fbi_revision == 2U);
        assert(post.tmu_ready && post.link_verified);
        assert(post.fbi_memory_code == ((m.init[3] >> NQ_SST_FBI_MEM_TYPE_SHIFT) & 7U));
    }
    assert(m.config == 0x82U);
    assert(m.clock_enabled == 1U);
    first_trex = find_write(&m, 0xb1cU);
    assert(first_trex != 0xffffffffU);
    for (i = 0; i < first_trex; ++i)
        assert(m.log_reg[i] != 0xb1cU && m.log_reg[i] != 0xb20U);
    assert(find_write(&m, 0xb20U) > first_trex);
    assert(NQ_SST_TMU_Shutdown(&t) == NQ_SST_OK);
    assert(!NQ_SST_TMU_Ready(&t) && !t.owns_tmu && t.phase == 10U);
    assert(!d.tmu_link_owned && d.tmu_fbi3_full == 0U);
    assert(m.config == 0x80U && m.clock_enabled == 0U);
    assert(m.nops != 0U);
    assert((m.init[0] & 6U) == 6U);
    assert(!(m.init[2] & NQ_SST_DRAM_REFRESH));
}

static void rejection(void)
{
    mock_t m;
    nq_sst_device_t d;
    nq_sst_tmu_t t;
    nq_sst_tmu_config_t c;
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    assert(NQ_SST_TMU_ConfigDefault(&c) == NQ_SST_OK);
    c.refresh_count = 0x21U;
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_UNSUPPORTED);
    assert(!t.owns_tmu && m.ops == 0 && m.log_n == 0);
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    assert(NQ_SST_TMU_ConfigDefault(&c) == NQ_SST_OK);
    m.pci_revision = 1U;
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_UNSUPPORTED);
    assert(!t.owns_tmu && !t.ready && m.config_writes == 0U && m.log_n == 0U);
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    m.pci_id = 0x0002121aU;
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_UNSUPPORTED);
    assert(!t.owns_tmu && !t.ready && m.config_writes == 0U && m.log_n == 0U);
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    m.fail_at = 1U;
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_IO_ERROR);
    assert(!t.owns_tmu && !t.ready && m.config_writes == 0U && m.log_n == 0U);
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    assert(NQ_SST_TMU_ConfigDefault(&c) == NQ_SST_OK);
    assert(NQ_SST_TMU_ValidateProfile(&d.io, &c) == NQ_SST_OK);
    d.state = NQ_SST_EMPTY;
    m.ops = 0;
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_STATE_ERROR);
    assert(m.ops == 0);
}

static void faults(void)
{
    mock_t m;
    nq_sst_device_t d;
    nq_sst_tmu_t t;
    nq_sst_tmu_config_t c;
    uint32_t total, first_trex, fault;
    reset(&m, &d);
    memset(&t, 0, sizeof(t));
    assert(NQ_SST_TMU_ConfigDefault(&c) == NQ_SST_OK);
    assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_OK);
    total = m.ops;
    first_trex = m.mark_op;
    for (fault = 1; fault <= total; ++fault) {
        reset(&m, &d);
        memset(&t, 0, sizeof(t));
        m.fail_at = fault;
        assert(NQ_SST_TMU_Startup(&t, &d, &c, 64U) == NQ_SST_IO_ERROR);
        if (fault <= 2U) {
            assert(!t.owns_tmu && !t.ready && m.config_writes == 0U && m.log_n == 0U);
            continue;
        }
        assert(t.operational_error == NQ_SST_IO_ERROR);
        assert(!NQ_SST_TMU_Ready(&t));
        assert((uint32_t)t.owns_tmu == (fault >= first_trex ? 1U : 0U));
    }
}

int main(void)
{
    success();
    rejection();
    faults();
    printf("TMU startup host PASS: sequence, rejection, fault injection\n");
    return 0;
}

