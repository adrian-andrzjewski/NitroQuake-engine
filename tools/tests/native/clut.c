/* SPDX-License-Identifier: GPL-2.0-or-later
 * CLUT wire/ownership contract. No display-gamma acceptance is implied.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, busy, busy_after, queued, maximum, count, words[33];
    uint32_t *mutate;
} mock_t;
static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m=context;
    assert(!reg && ++m->ops<10000U);
    if (m->ops==m->fail_at) return -1;
    if (m->mutate) { memset(m->mutate,0,33*sizeof(uint32_t)); m->mutate=0; }
    m->queued=0;
    *value=m->busy || (m->busy_after && m->count==33U) ? 0x3bfU : 63U;
    return 0;
}
static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m=context;
    assert(++m->ops<10000U);
    if (m->ops==m->fail_at) return -1;
    assert(++m->queued<=63);
    if (m->queued>m->maximum) m->maximum=m->queued;
    if (reg==0x120U) assert(!value);
    else { assert(reg==0x228U && m->count<33U); m->words[m->count++]=value; }
    return 0;
}
static void reset(nq_sst_device_t *d, mock_t *m)
{
    memset(d,0,sizeof(*d)); memset(m,0,sizeof(*m));
    d->io.context=m; d->io.read32=read32; d->io.write32=write32;
    d->state=NQ_SST_MODE_READY; d->owns_control=1; d->read_budget=16;
}
int main(void)
{
    nq_sst_device_t d; mock_t m;
    uint32_t rgb[33], saved[33], i,j,seed=47,faults;
    for (i=0;i<514U;++i) {
        reset(&d,&m); d.draw_buffer=(nq_sst_buffer_t)(i&1); d.depth_ready=(int)(i&1);
        for (j=0;j<33U;++j) {
            seed=seed*1664525U+1013904223U;
            rgb[j]=i==0U?((j==32U?255U:j*8U)*0x10101U):i==1U?0xffffffU:seed&0xffffffU;
        }
        memcpy(saved,rgb,sizeof(rgb));
        m.mutate=rgb; /* callback mutation cannot alter an already snapshotted upload */
        assert(!NQ_SST_SetCLUT(&d,rgb) && m.count==33U && m.maximum==33U);
        for (j=0;j<33U;++j) assert(m.words[j]==((j<<24)|saved[j]));
        assert(d.state==NQ_SST_MODE_READY && d.owns_control && d.depth_ready==(int)(i&1));
        assert(d.draw_buffer==(nq_sst_buffer_t)(i&1));
    }
    faults=m.ops;
    for (i=1;i<=faults;++i) {
        reset(&d,&m); m.fail_at=i; d.depth_ready=1;
        assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_IO_ERROR && m.ops==i);
        assert(d.state==NQ_SST_FAULT && d.owns_control && !d.depth_ready);
    }
    for (i=0;i<33U;++i) {
        memcpy(rgb,saved,sizeof(rgb)); rgb[i]=0x1000000U;
        reset(&d,&m);
        assert(NQ_SST_SetCLUT(&d,rgb)==NQ_SST_INVALID && !m.ops);
    }
    reset(&d,&m); m.busy=1;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_TIMEOUT && !m.count);
    reset(&d,&m); m.busy_after=1; d.depth_ready=1;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_TIMEOUT && m.count==33U && !d.depth_ready);
    reset(&d,&m);
    assert(NQ_SST_SetCLUT(0,saved)==NQ_SST_INVALID);
    assert(NQ_SST_SetCLUT(&d,0)==NQ_SST_INVALID && !m.ops);
    d.draw_buffer=NQ_SST_BUFFER_DEPTH;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.io.read32=0;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.io.write32=0;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.read_budget=5;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_INVALID && !m.ops);
    d.read_budget=NQ_SST_MAX_READ_BUDGET+1U;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m); d.owns_control=0;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_STATE_ERROR && !m.ops);
    reset(&d,&m); d.state=NQ_SST_CONTROL_READY;
    assert(NQ_SST_SetCLUT(&d,saved)==NQ_SST_STATE_ERROR && !m.ops);
    printf("CLUT host PASS: 514 complete tables, source snapshot, 33 invalid-entry positions, %lu IO faults and timeout/state controls\n",(unsigned long)faults);
    return 0;
}
