/* SPDX-License-Identifier: GPL-2.0-or-later
 * Deterministic host model of rendered TMU observation. No GPU or DOS.
 * Validates control flow, decoding, tri-state outcomes and full restoration.
 */
#include "nq_sst_identity.h"
#include "nq_sst_regs.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define REGS 0x1000
#define SCRATCH_WORDS ((NQ_SST_ID_SCRATCH_W * NQ_SST_ID_SCRATCH_H) / 2U)

typedef struct {
    uint32_t regs[REGS], lfb[2048], tmu[4];
    uint32_t ops, fail_at, value, texbase, trex0, trex1, config_value;
    uint32_t sentinel, sense_active, triangles, config_iteration;
    uint32_t saved_snapshot[128], snapshot_n;
    nq_sst_device_t device;
} mock_t;

static uint32_t scratch_offset(uint32_t x, uint32_t y)
{
    return (NQ_SST_ID_SCRATCH_Y + y) * 2048U + (NQ_SST_ID_SCRATCH_X + x) * 2U;
}

static int step(mock_t *m)
{
    if (++m->ops >= 100000U) return -1;
    return m->fail_at && m->ops == m->fail_at;
}

static int mmio_read(void *ctx, uint32_t reg, uint32_t *value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    *value = m->regs[reg & (REGS - 1U)];
    return 0;
}

static int mmio_write(void *ctx, uint32_t reg, uint32_t value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    reg &= REGS - 1U;
    m->regs[reg] = value;
    if (reg == 0x148U) m->value = value & 0xffffffU;
    if (reg == 0x30cU) m->texbase = value;
    if (reg == 0xb1cU) m->trex0 = value;
    if (reg == 0xb20U) m->trex1 = value;
    if (reg == 0x300U) m->sense_active = (value & 0xe00U) == 0xa00U;
    if (reg == 0x080U) {
        ++m->triangles;
        if ((m->regs[0x104U] & (1U << 27)) && (m->trex1 & (1U << 18))) {
            m->value = m->config_value;
            m->sense_active = 0;
        } else if ((m->regs[0x104U] & (1U << 27)) && m->sense_active) {
            uint32_t g = (m->trex0 & 0x7000U) >> 12;
            if (m->texbase == (0x200000U >> 3) && g == 5U) m->sentinel = 0xbadbeef1U;
            else if (m->texbase == (0x100000U >> 3) && g == 2U) m->sentinel = 0xf2a916b5U;
            else if (m->texbase == 0U && g == 2U) m->sentinel = 0xbadbeef1U;
            else m->sentinel = 0U;
        }
    }
    return 0;
}

static uint32_t component_level(uint32_t value, uint32_t pixel)
{
    if (value <= 16U) return pixel < value ? 1U : 0U;
    return value / 16U + (pixel < (value % 16U) ? 1U : 0U);
}

static uint32_t pixel_word(mock_t *m, uint32_t pixel)
{
    uint32_t r = component_level((m->value >> 16) & 255U, pixel);
    uint32_t g = component_level((m->value >> 8) & 255U, pixel);
    uint32_t b = component_level(m->value & 255U, pixel);
    if (r > 31U) r = 31U;
    if (g > 63U) g = 63U;
    if (b > 31U) b = 31U;
    return (r << 11) | (g << 5) | b;
}

static int lfb_read(void *ctx, uint32_t offset, uint32_t *value)
{
    mock_t *m = ctx;
    uint32_t index, pixel;
    if (step(m)) return -1;
    if (m->sense_active && offset == scratch_offset(0U, 0U)) {
        *value = m->sentinel;
        return 0;
    }
    if (offset < scratch_offset(0U, 0U) ||
        offset > scratch_offset(NQ_SST_ID_SCRATCH_W - 2U, NQ_SST_ID_SCRATCH_H - 1U)) {
        *value = 0U;
        return 0;
    }
    index = offset - scratch_offset(0U, 0U);
    if (index % 2048U <= 8U && index / 2048U < 4U)
        pixel = (index / 2048U) * 4U + ((index % 2048U) / 4U) * 2U;
    else
        pixel = (index / 2048U) * NQ_SST_ID_SCRATCH_W + (index % 2048U) / 2U;
    *value = pixel_word(m, pixel) | (pixel_word(m, pixel + 1U) << 16);
    return 0;
}

static int lfb_write(void *ctx, uint32_t offset, uint32_t value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    if (offset < 2048U) m->lfb[offset / 4U] = value;
    return 0;
}

static int tmu_write(void *ctx, uint32_t offset, uint32_t value)
{
    mock_t *m = ctx;
    if (step(m)) return -1;
    if (offset == 0U) m->tmu[0] = value;
    return 0;
}

static int delay_us(void *ctx, uint32_t microseconds)
{
    mock_t *m = ctx;
    (void)microseconds;
    return step(m);
}

static int drain(void *ctx)
{
    mock_t *m = ctx;
    return step(m);
}

static nq_sst_identity_io_t bus(mock_t *m)
{
    nq_sst_identity_io_t io;
    io.context = m;
    io.mmio_read = mmio_read;
    io.mmio_write = mmio_write;
    io.lfb_read = lfb_read;
    io.lfb_write = lfb_write;
    io.tmu_write = tmu_write;
    io.delay_us = delay_us;
    io.drain = drain;
    return io;
}

static void reset(mock_t *m, nq_sst_tmu_t *t)
{
    memset(m, 0, sizeof(*m));
    memset(t, 0, sizeof(*t));
    m->config_value = 0x01U;
    m->regs[0x31cU] = 0x5441U;
    m->regs[0xb1cU] = 0x5441U;
    m->regs[0x320U] = 0x5420U;
    m->regs[0xb20U] = 0x5420U;
    m->regs[0x104U] = 0x4110U;
    m->regs[0x110U] = 0x201U;
    m->regs[0x114U] = 0U;
    m->device.state = NQ_SST_CONTROL_READY;
    m->device.owns_control = 1;
    m->device.tmu_link_owned = 1;
    t->owns_tmu = 1;
    t->ready = 1;
    t->phase = 8U;
    t->device = &m->device;
    t->trex_init0 = 0x5441U;
    t->trex_init1 = 0x5420U;
    t->fbi3_link = 0x10a000U;
}

static void snapshot(mock_t *m)
{
    m->snapshot_n = 0;
    m->saved_snapshot[m->snapshot_n++] = m->regs[0xb20U];
    m->saved_snapshot[m->snapshot_n++] = m->regs[0xb1cU];
    m->saved_snapshot[m->snapshot_n++] = m->regs[0x104U];
    m->saved_snapshot[m->snapshot_n++] = m->regs[0x110U];
    m->saved_snapshot[m->snapshot_n++] = m->regs[0x300U];
    m->saved_snapshot[m->snapshot_n++] = m->regs[0x30cU];
}

static void check_restored(mock_t *m)
{
    assert(m->regs[0xb20U] == 0x5420U);
    assert(m->regs[0xb1cU] == 0x5441U);
    assert(m->regs[0x104U] == 0x4110U);
    assert(m->regs[0x110U] == 0x201U);
    assert(m->regs[0x300U] == 0U);
    assert(m->regs[0x30cU] == 0U);
}

static void success(void)
{
    mock_t m;
    nq_sst_tmu_t t;
    nq_sst_identity_io_t io;
    nq_sst_identity_result_t out;
    reset(&m, &t);
    io = bus(&m);
    snapshot(&m);
    {
        nq_sst_result_t r = NQ_SST_ObserveTMU(&io, &t, &out);
        if (r != NQ_SST_OK) { printf("phase=%u state=%u result=%d\n", out.failure_phase, (unsigned)out.state, (int)r); fflush(stdout); }
        assert(r == NQ_SST_OK);
    }
    printf("state=%u phase=%u cfg=%lu rev=%lu count=%lu bytes=%lu\n", (unsigned)out.state, out.failure_phase, (unsigned long)out.tmu_config_raw, (unsigned long)out.tmu_revision, (unsigned long)out.tmu_count, (unsigned long)out.tmu_bytes); fflush(stdout);
    assert(out.state == NQ_SST_ID_OBSERVED_SUPPORTED);
    assert(out.tmu_config_raw == 1U && out.tmu_revision == 1U);
    assert(out.tmu_count == 1U && out.tmu_bytes == 2U);
    check_restored(&m);
}

static void variants(void)
{
    mock_t m;
    nq_sst_tmu_t t;
    nq_sst_identity_io_t io;
    nq_sst_identity_result_t out;
    reset(&m, &t);
    m.config_value = 0xc1U;
    io = bus(&m);
    assert(NQ_SST_ObserveTMU(&io, &t, &out) == NQ_SST_OK);
    assert(out.state == NQ_SST_ID_OBSERVED_UNSUPPORTED);
    assert(out.tmu_count == 2U);
    check_restored(&m);

    reset(&m, &t);
    m.config_value = 0x81U;
    io = bus(&m);
    assert(NQ_SST_ObserveTMU(&io, &t, &out) == NQ_SST_OK);
    assert(out.state == NQ_SST_ID_OBSERVED_SUPPORTED);
    check_restored(&m);

    reset(&m, &t);
    io = bus(&m);
    assert(NQ_SST_ObserveTMU(&io, 0, &out) == NQ_SST_STATE_ERROR);
    assert(out.state == NQ_SST_ID_UNOBSERVED);
}

static void failures(void)
{
    mock_t m;
    nq_sst_tmu_t t;
    nq_sst_identity_io_t io;
    nq_sst_identity_result_t out;
    uint32_t total, fault;
    reset(&m, &t);
    io = bus(&m);
    assert(NQ_SST_ObserveTMU(&io, &t, &out) == NQ_SST_OK);
    total = m.ops;
    for (fault = 1; fault <= total; ++fault) {
        reset(&m, &t);
        m.fail_at = fault;
        io = bus(&m);
        assert(NQ_SST_ObserveTMU(&io, &t, &out) == NQ_SST_IO_ERROR);
        assert(out.state == NQ_SST_ID_UNOBSERVED);
        assert(out.failure_phase != 0U);
    }
}

int main(void)
{
    success();
    variants();
    failures();
    printf("TMU identity host PASS: observation, variants, injected failures\n");
    return 0;
}
