/* SPDX-License-Identifier: GPL-2.0-or-later
 * Quake fade coverage and bounded submission controls; not GPU pixel evidence.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, busy, busy_after_command, queued, maximum, commands;
    uint32_t regs[256], coords[2][6], sign[2];
} mock_t;
static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    assert(!reg && ++m->ops < 10000);
    if (m->ops == m->fail_at) return -1;
    m->queued = 0;
    *value = m->busy || (m->busy_after_command && m->commands) ? 0x3bfU : 63U;
    return 0;
}
static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    assert(!(reg & 3) && reg < 1024 && ++m->ops < 10000);
    if (m->ops == m->fail_at) return -1;
    assert(++m->queued <= 63);
    if (m->queued > m->maximum) m->maximum = m->queued;
    m->regs[reg/4] = value;
    if (reg == 0x80) {
        if (m->commands < 2) {
            memcpy(m->coords[m->commands], m->regs+2, sizeof(m->coords[0]));
            m->sign[m->commands] = value;
        }
        ++m->commands;
    }
    return 0;
}
static void reset(nq_sst_device_t *d, mock_t *m)
{
    memset(d, 0, sizeof(*d)); memset(m, 0, sizeof(*m));
    d->io.context = m; d->io.read32 = read32; d->io.write32 = write32;
    d->state = NQ_SST_MODE_READY; d->owns_control = 1; d->read_budget = 16;
}
static void check(mock_t *m, uint32_t l, uint32_t t, uint32_t r, uint32_t b,
    uint32_t color, uint32_t buffer)
{
    uint32_t x, y;
    const uint32_t first[6] = {l*16,t*16,r*16,t*16,l*16,b*16};
    const uint32_t second[6] = {r*16,t*16,l*16,b*16,r*16,b*16};
    assert(m->commands == 2 && m->maximum == 21);
    assert(!memcmp(m->coords[0], first, sizeof(first)));
    assert(!memcmp(m->coords[1], second, sizeof(second)));
    assert(m->sign[0] == 0 && m->sign[1] == 0x80000000UL);
    assert(m->regs[0x110/4] == (0x1204U | (buffer << 14)));
    assert(m->regs[0x104/4] == 0x4110U && !m->regs[0x108/4] && !m->regs[0x10c/4]);
    assert(!m->regs[0x118/4] && !m->regs[0x11c/4]); /* no scissor dependency */
    assert(m->regs[0x144/4] == color);
    /* Independently express the original indexed Draw_FadeScreen predicate. */
    for (y = 0; y < 4; ++y) for (x = 0; x < 8; ++x)
        assert(((m->regs[0x140/4] >> (8*y+7-x)) & 1U) ==
            ((x % 4) != ((y % 2) * 2)));
}
int main(void)
{
    nq_sst_device_t d; mock_t m;
    uint32_t i, seed = 73, l, t, r, b, color, faults;
    static const nq_sst_point_t v[3] = {{0,0},{160,0},{0,160}};
    for (i = 0; i < 504; ++i) {
        reset(&d, &m); d.draw_buffer = (nq_sst_buffer_t)(i & 1); d.depth_ready = i & 1;
        seed = seed*1664525U+1013904223U; l = seed % 640;
        seed = seed*1664525U+1013904223U; t = seed % 480;
        seed = seed*1664525U+1013904223U; r = l+1+seed % (640-l);
        seed = seed*1664525U+1013904223U; b = t+1+seed % (480-t);
        color = seed & 0xffffffU;
        if (i < 2) { l = t = 0; r = 640; b = 480; }
        if (i == 2) { l = 639; t = 479; r = 640; b = 480; }
        if (i == 3) { l = t = 0; r = b = 1; }
        assert(!NQ_SST_FadeRect(&d,l,t,r,b,color));
        check(&m,l,t,r,b,color,i & 1);
        assert(d.depth_ready == (int)(i & 1) && d.state == NQ_SST_MODE_READY);
    }
    faults = m.ops;
    for (i = 1; i <= faults; ++i) {
        reset(&d, &m); d.depth_ready = 1; m.fail_at = i;
        assert(NQ_SST_FadeRect(&d,0,0,640,480,0) == NQ_SST_IO_ERROR);
        assert(m.ops == i && d.state == NQ_SST_FAULT && !d.depth_ready && d.owns_control);
    }
    reset(&d,&m); m.busy = 1;
    assert(NQ_SST_FadeRect(&d,0,0,640,480,0) == NQ_SST_TIMEOUT && !m.commands);
    reset(&d,&m); m.busy_after_command = 1; d.depth_ready = 1;
    assert(NQ_SST_FadeRect(&d,0,0,640,480,0) == NQ_SST_TIMEOUT && m.commands == 2 && !d.depth_ready);
    reset(&d,&m);
    assert(NQ_SST_FadeRect(0,0,0,1,1,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,1,0,1,1,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,2,0,1,1,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,0,1,1,1,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,0,2,1,1,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,0,0,641,1,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,0,0,1,481,0) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0x1000000U) == NQ_SST_INVALID);
    assert(NQ_SST_FadeRect(&d,0xffffffffU,0,640,1,0) == NQ_SST_INVALID);
    assert(!m.ops);
    d.draw_buffer = NQ_SST_BUFFER_DEPTH;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.io.read32 = 0;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.io.write32 = 0;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.read_budget = 5;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_INVALID && !m.ops);
    d.read_budget = NQ_SST_MAX_READ_BUDGET+1U;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.owns_control = 0;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_STATE_ERROR && !m.ops);
    reset(&d,&m); d.state = NQ_SST_FAULT;
    assert(NQ_SST_FadeRect(&d,0,0,1,1,0) == NQ_SST_STATE_ERROR && !m.ops);
    reset(&d,&m); d.depth_ready = 1;
    assert(!NQ_SST_FadeRect(&d,0,0,640,480,0));
    assert(!NQ_SST_TriangleFlat(&d,v,0x123456,123,NQ_SST_DEPTH_LEQUAL));
    assert(m.regs[0x110/4] == 0x671U); /* stipple disabled, depth reenabled */
    assert(!NQ_SST_FadeRect(&d,0,0,640,480,0));
    assert(!NQ_SST_FillRect(&d,1,1,2,2,0xabcdefU) && m.regs[0x110/4] == 0x201U);
    assert(!NQ_SST_FadeRect(&d,0,0,640,480,0));
    assert(!NQ_SST_ClearDepth(&d,0x1234U) && m.regs[0x110/4] == 0x401U);
    printf("Fade host PASS: 504 rectangles, all 32 pattern cells, state transitions, bounds and %lu IO faults\n",(unsigned long)faults);
    return 0;
}
