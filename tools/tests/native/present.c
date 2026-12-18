/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host swap-state oracle. No physical or emulator GPU access.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, reads, writes, fail_at, front, queued, post_reads, latency;
    uint32_t swaps, nops, swap_value, glitch_at, stale, pre_status, last_reg, last_value, lfb_mode, fbz_mode, busy, late_busy, identity_glitch;
} mock_t;

static int rd(void *context, uint32_t offset, uint32_t *value)
{
    mock_t *m = context;
    assert(offset == 0);
    ++m->ops; ++m->reads;
    if (m->ops == m->fail_at) return -1;
    *value = 63U | (m->front << 10);
    if (!m->queued) {
        *value |= m->pre_status;
        if (m->busy || (m->late_busy && m->reads == 7)) *value |= 0x100U;
    }
    else {
        ++m->post_reads;
        if (m->post_reads <= m->latency) *value |= 1U << 28; /* idle but swap pending */
        else if (!m->stale) *value = 63U | ((m->front ^ 1U) << 10);
        if (m->post_reads == m->glitch_at) *value |= 0x100U;
        if (m->post_reads == m->identity_glitch) *value = 63U | (m->front << 10);
    }
    return 0;
}
static int wr(void *context, uint32_t offset, uint32_t value)
{
    mock_t *m = context;
    ++m->ops; ++m->writes;
    if (m->ops == m->fail_at) return -1;
    m->last_reg = offset; m->last_value = value;
    if (offset == 0x114U) m->lfb_mode = value;
    if (offset == 0x110U) m->fbz_mode = value;
    if (offset == 0x120U) { assert(value == 0); ++m->nops; }
    if (offset == 0x128U) {
        assert(!m->queued && value <= 1U);
        m->queued = 1; ++m->swaps; m->swap_value = value;
    }
    return 0;
}
static void reset(nq_sst_device_t *d, mock_t *m)
{
    memset(d, 0, sizeof(*d)); memset(m, 0, sizeof(*m));
    d->io.context = m; d->io.read32 = rd; d->io.write32 = wr;
    d->state = NQ_SST_MODE_READY; d->owns_control = 1; d->depth_ready = 1;
    d->read_budget = 16; d->draw_buffer = NQ_SST_BUFFER_BACK;
}

int main(void)
{
    nq_sst_device_t d;
    mock_t m;
    uint32_t used, i, count, before;
    int sync;
    for (sync = 0; sync <= 1; ++sync) for (i = 0; i < 2; ++i) {
        reset(&d, &m); m.front = i;
        d.depth_encoding = i ? NQ_SST_DEPTH_ENCODING_W : NQ_SST_DEPTH_ENCODING_Z;
        assert(NQ_SST_Present(&d, sync, 12, &used) == 0);
        assert(used == 12 && m.reads == 12 && m.swaps == 1 && m.nops == 2);
        assert(m.swap_value == (uint32_t)sync && d.state == NQ_SST_MODE_READY && d.depth_ready);
        assert(d.depth_encoding == (i ? NQ_SST_DEPTH_ENCODING_W : NQ_SST_DEPTH_ENCODING_Z));
    }
    reset(&d, &m); m.latency = 3;
    assert(NQ_SST_Present(&d, 1, 20, &used) == 0 && used == 15 && m.post_reads == 8);
    count = m.ops;
    for (i = 1; i <= count; ++i) {
        reset(&d, &m); m.latency = 3; m.fail_at = i;
        d.depth_encoding = NQ_SST_DEPTH_ENCODING_W;
        assert(NQ_SST_Present(&d, 1, 20, &used) == NQ_SST_IO_ERROR);
        assert(d.state == NQ_SST_FAULT && d.owns_control && !d.depth_ready);
        assert(d.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
        assert(m.ops == i && used == m.reads && used <= 20);
        before = m.ops;
        assert(NQ_SST_Present(&d, 1, 20, &used) == NQ_SST_STATE_ERROR && !used && before == m.ops);
    }
    reset(&d, &m); m.glitch_at = 4;
    assert(NQ_SST_Present(&d, 0, 20, &used) == 0 && used == 16 && m.post_reads == 9);
    reset(&d, &m); m.latency = 100;
    assert(NQ_SST_Present(&d, 1, 20, &used) == NQ_SST_TIMEOUT && used == 20 && m.swaps == 1);
    reset(&d, &m); m.stale = 1;
    assert(NQ_SST_Present(&d, 0, 20, &used) == NQ_SST_TIMEOUT && used == 20);
    for (i = 0; i < 2; ++i) {
        reset(&d, &m); m.pre_status = i ? 0x800U : 0x10000000U;
        assert(NQ_SST_Present(&d, 0, 20, &used) == NQ_SST_STATE_ERROR);
        assert(used == 7 && !m.swaps && d.state == NQ_SST_FAULT);
    }
    reset(&d, &m);
    assert(NQ_SST_Present(&d, 0, 11, &used) == NQ_SST_INVALID && !used && !m.ops);
    assert(NQ_SST_Present(&d, 0, 1000001, &used) == NQ_SST_INVALID && !used && !m.ops);
    assert(NQ_SST_Present(&d, 2, 20, &used) == NQ_SST_INVALID && !used && !m.ops);
    assert(NQ_SST_Present(0, 0, 20, &used) == NQ_SST_INVALID && !used);
    assert(NQ_SST_SelectDrawBuffer(&d, NQ_SST_BUFFER_FRONT) == 0 && !m.ops);
    assert(NQ_SST_Present(&d, 0, 20, &used) == NQ_SST_STATE_ERROR && !used && !m.ops);
    assert(NQ_SST_SelectDrawBuffer(&d, NQ_SST_BUFFER_DEPTH) == NQ_SST_INVALID && !m.ops);
    for (i = 0; i < 3; ++i) {
        assert(NQ_SST_SelectReadBuffer(&d, (nq_sst_buffer_t)i) == 0);
        assert(m.last_reg == 0x120U && m.nops == 2U*(i+1U) && m.lfb_mode == i*64U);
    }
    before = m.ops;
    assert(NQ_SST_SelectReadBuffer(&d, (nq_sst_buffer_t)3) == NQ_SST_INVALID && m.ops == before);
    reset(&d, &m);
    assert(NQ_SST_SelectDrawBuffer(&d, NQ_SST_BUFFER_BACK) == 0);
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0) == 0);
    assert(m.fbz_mode == 0x4201U);
    assert(NQ_SST_SelectDrawBuffer(&d, NQ_SST_BUFFER_FRONT) == 0);
    assert(NQ_SST_FillRect(&d, 0, 0, 640, 480, 0) == 0 && m.fbz_mode == 0x201U);
    reset(&d, &m); m.identity_glitch = 4;
    assert(NQ_SST_Present(&d, 0, 20, &used) == 0 && used == 16);
    reset(&d, &m); m.busy = 1;
    assert(NQ_SST_Present(&d, 0, 20, &used) == NQ_SST_TIMEOUT && used <= 20 && !m.swaps);
    reset(&d, &m); m.late_busy = 1;
    assert(NQ_SST_Present(&d, 0, 20, &used) == NQ_SST_STATE_ERROR && used == 7 && !m.swaps);
    reset(&d, &m);
    assert(NQ_SST_SelectReadBuffer(&d, NQ_SST_BUFFER_BACK) == 0);
    before = m.ops;
    for (i = 1; i <= before; ++i) {
        reset(&d, &m); m.fail_at = i;
        assert(NQ_SST_SelectReadBuffer(&d, NQ_SST_BUFFER_BACK) == NQ_SST_IO_ERROR);
        assert(d.state == NQ_SST_FAULT && d.owns_control && !d.depth_ready && m.ops == i);
    }
    printf("Native presentation host PASS: sync request encodings, both physical-buffer indices, pending/identity/stability, %lu IO faults\n", (unsigned long)count);
    return 0;
}
