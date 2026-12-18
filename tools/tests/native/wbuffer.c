/* SPDX-License-Identifier: GPL-2.0-or-later
 * Independent rational setup oracle. No GPU/emulator implementation copied.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t ops, fail, regs[96], mask, triangles; } mock_t;
static int rd(void *p, uint32_t reg, uint32_t *value)
{
    mock_t *m = p;
    assert(reg == 0);
    if (++m->ops == m->fail) return -1;
    *value = 63;
    return 0;
}
static int wr(void *p, uint32_t reg, uint32_t value)
{
    mock_t *m = p;
    assert(!(reg & 3U) && reg < sizeof(m->regs));
    if (++m->ops == m->fail) return -1;
    m->regs[reg/4] = value;
    if (reg == 0x104) m->mask = 0;
    if (reg == 8) m->mask |= 1;
    if (reg == 12) m->mask |= 2;
    if (reg == 0x5c) m->mask |= 4;
    if (reg == 0x7c) m->mask |= 8;
    if (reg == 0x3c) assert(m->mask == 15);
    if (reg == 0x80) ++m->triangles;
    return 0;
}
static void reset(nq_sst_device_t *d, mock_t *m)
{
    memset(d,0,sizeof(*d)); memset(m,0,sizeof(*m));
    d->io.context=m; d->io.read32=rd; d->io.write32=wr;
    d->state=NQ_SST_MODE_READY; d->owns_control=1; d->depth_ready=1; d->read_budget=16;
}
static int64_t cross(int64_t ax, int64_t ay, int64_t bx, int64_t by) { return ax*by-ay*bx; }
static void check(mock_t *m, const nq_sst_point_t v[3], const uint32_t q[3])
{
    int64_t area=cross(v[1].x-v[0].x,v[1].y-v[0].y,v[2].x-v[0].x,v[2].y-v[0].y);
    int64_t dx=16*cross((int64_t)q[1]-q[0],v[1].y-v[0].y,(int64_t)q[2]-q[0],v[2].y-v[0].y)/area;
    int64_t dy=16*cross(v[1].x-v[0].x,(int64_t)q[1]-q[0],v[2].x-v[0].x,(int64_t)q[2]-q[0])/area;
    unsigned i;
    assert(llabs((int32_t)m->regs[0x5c/4]-dx)<=1);
    assert(llabs((int32_t)m->regs[0x7c/4]-dy)<=1);
    for(i=0;i<3;++i) if(m->regs[2]==(uint32_t)v[i].x && m->regs[3]==(uint32_t)v[i].y) break;
    assert(i<3 && m->regs[0x3c/4]==q[i]);
    assert(m->regs[0x104/4]==0x4004110U && m->regs[0x110/4]==0x679U);
    assert(m->triangles==1 && m->regs[0x2c/4]==0 && m->regs[0x4c/4]==0 && m->regs[0x6c/4]==0);
}
int main(void)
{
    static const unsigned order[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    const nq_sst_point_t base[3]={{132,132},{900,132},{132,900}};
    const uint32_t values[3]={0x40000000U,0x20000000U,0x10000000U};
    nq_sst_device_t d; mock_t m;
    nq_sst_point_t v[3]; uint32_t q[3], i,j,k,count,seed=0x3df0486U;
    for(i=0;i<6;++i) {
        for(j=0;j<3;++j) { k=order[i][j]; v[j]=base[k]; q[j]=values[k]; }
        reset(&d,&m); assert(!NQ_SST_TriangleW(&d,v,q,0xffffff,NQ_SST_DEPTH_LEQUAL)); check(&m,v,q);
    }
    count=m.ops;
    for(i=1;i<=count;++i) {
        reset(&d,&m); m.fail=i;
        assert(NQ_SST_TriangleW(&d,v,q,0xffffff,NQ_SST_DEPTH_LEQUAL)==NQ_SST_IO_ERROR);
        assert(d.state==NQ_SST_FAULT && d.owns_control && !d.depth_ready && m.ops==i);
    }
    for(i=0;i<5000;++i) {
        /* Large right triangles keep slopes representable; exact integer
         * rational arithmetic above is independent of target floating setup. */
        for(j=0;j<3;++j) {
            seed=seed*1664525U+1013904223U;
            v[j]=base[j]; q[j]=1U+(seed&0x3fffffffU);
        }
        reset(&d,&m); assert(!NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_LEQUAL)); check(&m,v,q);
    }
    for(i=0;i<2;++i) {
        for(j=0;j<3;++j) q[j]=i ? 0x40000000U : 1;
        reset(&d,&m); assert(!NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_LEQUAL)); check(&m,v,q);
    }
    reset(&d,&m); d.draw_buffer=NQ_SST_BUFFER_BACK;
    assert(!NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_GEQUAL) && m.regs[0x110/4]==0x46d9U);
    reset(&d,&m); q[0]=0;
    assert(NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    q[0]=0x40000001U;
    assert(NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    q[0]=1; v[1]=v[0];
    assert(!NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_OFF) && !m.ops);
    v[0]=(nq_sst_point_t){0,0}; v[1]=(nq_sst_point_t){1,0}; v[2]=(nq_sst_point_t){0,1};
    q[0]=1; q[1]=0x40000000U; q[2]=1;
    assert(NQ_SST_TriangleW(&d,v,q,1,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID && !m.ops);
    printf("Native W-buffer host PASS: 5008 rational/permutation cases, ordering, bounds, %lu faults\n",(unsigned long)count);
    return 0;
}
