/* SPDX-License-Identifier: GPL-2.0-or-later
 * Constant-Z rectangle submission oracle. Pixel/depth acceptance is separate.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, busy, busy_after_command, queued, maximum, commands;
    uint32_t regs[256], coords[2][6], depth[2], sign[2], burst[24], count;
} mock_t;
static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    assert(!reg && ++m->ops < 10000U);
    if (m->ops == m->fail_at) return -1;
    m->queued = 0;
    *value = m->busy || (m->busy_after_command && m->commands) ? 0x3bfU : 63U;
    return 0;
}
static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    assert(!(reg & 3U) && reg < 1024U && ++m->ops < 10000U);
    if (m->ops == m->fail_at) return -1;
    assert(++m->queued <= 63U);
    if (m->queued > m->maximum) m->maximum = m->queued;
    m->regs[reg/4] = value;
    if (reg != 0x120U && m->count < 24U) m->burst[m->count++] = reg;
    if (reg == 0x80U) {
        if (m->commands < 2U) {
            memcpy(m->coords[m->commands],m->regs+2,sizeof(m->coords[0]));
            m->depth[m->commands] = m->regs[0x2c/4];
            m->sign[m->commands] = value;
        }
        ++m->commands;
    }
    return 0;
}
static void reset(nq_sst_device_t *d, mock_t *m)
{
    uint32_t i;
    memset(d,0,sizeof(*d)); memset(m,0,sizeof(*m));
    for (i=0;i<256U;++i) m->regs[i]=0xdeadbeefUL;
    d->io.context=m; d->io.read32=read32; d->io.write32=write32;
    d->state=NQ_SST_MODE_READY; d->owns_control=d->depth_ready=1; d->read_budget=16;
}
static void check(mock_t *m,uint32_t l,uint32_t t,uint32_t r,uint32_t b,
    uint32_t rgb,uint32_t depth,uint32_t buffer,nq_sst_depth_t test)
{
    const uint32_t first[6]={l*16U,t*16U,r*16U,t*16U,l*16U,b*16U};
    const uint32_t second[6]={r*16U,t*16U,l*16U,b*16U,r*16U,b*16U};
    static const uint32_t order[24]={0x114,0x110,0x104,0x108,0x10c,0x144,0x4c,0x6c,
        8,12,16,20,24,28,0x2c,0x80,8,12,16,20,24,28,0x2c,0x80};
    assert(m->commands==2U && m->maximum==24U && m->count==24U);
    assert(!memcmp(m->burst,order,sizeof(order)));
    assert(!memcmp(m->coords[0],first,sizeof(first)) && !memcmp(m->coords[1],second,sizeof(second)));
    assert(!m->sign[0] && m->sign[1]==0x80000000UL);
    assert(m->depth[0]==depth*4096U && m->depth[1]==depth*4096U);
    assert(m->regs[0x110/4]==((test==NQ_SST_DEPTH_LEQUAL?0x670U:
        test==NQ_SST_DEPTH_GREATER?0x690U:0x6d0U)|(buffer<<14)));
    assert(m->regs[0x104/4]==0x4110U && m->regs[0x144/4]==(rgb|0xff000000UL));
    assert(!m->regs[0x114/4] && !m->regs[0x108/4] && !m->regs[0x10c/4]);
    assert(!m->regs[0x4c/4] && !m->regs[0x6c/4]);
    assert(m->regs[0x118/4]==0xdeadbeefUL && m->regs[0x11c/4]==0xdeadbeefUL);
    assert(m->regs[0x140/4]==0xdeadbeefUL); /* neither scissor nor stipple is used */
}
int main(void)
{
    nq_sst_device_t d, before; mock_t m;
    uint32_t i,seed=163U,l,t,r,b,rgb,z,faults,success_ops;
    for (i=0;i<1004U;++i) {
        nq_sst_depth_t test=(i%3U)==0U?NQ_SST_DEPTH_LEQUAL:
            (i%3U)==1U?NQ_SST_DEPTH_GREATER:NQ_SST_DEPTH_GEQUAL;
        reset(&d,&m); d.draw_buffer=(nq_sst_buffer_t)(i&1U);
        seed=seed*1664525U+1013904223U; l=seed%640U;
        seed=seed*1664525U+1013904223U; t=seed%480U;
        seed=seed*1664525U+1013904223U; r=l+1U+seed%(640U-l);
        seed=seed*1664525U+1013904223U; b=t+1U+seed%(480U-t);
        rgb=seed&0xffffffUL; z=seed&65535U;
        if (i<2U) {l=t=0;r=640;b=480;z=i?65535U:0U;}
        if (i==2U) {l=639;t=479;r=640;b=480;}
        if (i==3U) {l=t=0;r=b=1;}
        before=d; before.depth_encoding=NQ_SST_DEPTH_ENCODING_Z;
        assert(!NQ_SST_RectDepth(&d,l,t,r,b,rgb,z,test));
        check(&m,l,t,r,b,rgb,z,i&1U,test);
        assert(!memcmp(&d,&before,sizeof(d)));
    }
    success_ops=m.ops; faults=0;
    for (i=1;i<=success_ops;++i) {
        reset(&d,&m);m.fail_at=i;
        assert(NQ_SST_RectDepth(&d,0,0,640,480,0,1234,NQ_SST_DEPTH_GEQUAL)==NQ_SST_IO_ERROR);
        assert(m.ops==i && d.state==NQ_SST_FAULT && d.last_error==NQ_SST_IO_ERROR &&
            !d.depth_ready && d.owns_control);
        ++faults;
    }
    reset(&d,&m);m.busy=1;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_TIMEOUT && !m.commands);
    reset(&d,&m);m.busy_after_command=1;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_TIMEOUT && m.commands==2U);
    assert(d.state==NQ_SST_FAULT && !d.depth_ready && d.owns_control);
    reset(&d,&m);before=d;
#define REJECT(l,t,r,b,c,z,k) assert(NQ_SST_RectDepth(&d,l,t,r,b,c,z,k)==NQ_SST_INVALID && !m.ops && !memcmp(&d,&before,sizeof(d)))
    REJECT(1,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(2,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,1,1,1,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,2,1,1,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,0,641,1,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,0,1,481,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0xffffffffUL,0,640,1,0,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,0,1,1,0x1000000UL,0,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,0,1,1,0,65536U,NQ_SST_DEPTH_LEQUAL);
    REJECT(0,0,1,1,0,0,NQ_SST_DEPTH_OFF);
    REJECT(0,0,1,1,0,0,(nq_sst_depth_t)-1);
#undef REJECT
    assert(NQ_SST_RectDepth(0,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID);
    d.depth_ready=0;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_STATE_ERROR && !m.ops);
    d.depth_ready=1;d.draw_buffer=NQ_SST_BUFFER_DEPTH;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m);d.io.read32=0;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m);d.io.write32=0;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m);d.read_budget=5;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID && !m.ops);
    d.read_budget=NQ_SST_MAX_READ_BUDGET+1U;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID && !m.ops);
    reset(&d,&m);d.owns_control=0;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_STATE_ERROR && !m.ops);
    reset(&d,&m);d.state=NQ_SST_FAULT;
    assert(NQ_SST_RectDepth(&d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_STATE_ERROR && !m.ops);
    printf("Depth rectangle host PASS: 1004 rectangles, three compares/targets, exact burst and %lu IO faults\n",(unsigned long)faults);
    return 0;
}
