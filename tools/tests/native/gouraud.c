/* SPDX-License-Identifier: GPL-2.0-or-later
 * Rational RGB-plane and register protocol oracle; no device pixels implied.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, busy, busy_after_command, queued, maximum, commands, coords, gradients, starts;
    uint32_t regs[256];
} mock_t;
static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m=context;
    assert(!reg && ++m->ops<10000);
    if(m->ops==m->fail_at) return -1;
    m->queued=0; *value=(m->busy || (m->busy_after_command && m->commands))?0x3bfU:63U;
    return 0;
}
static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m=context;
    assert(!(reg&3) && reg<1024 && ++m->ops<10000);
    if(m->ops==m->fail_at) return -1;
    assert(++m->queued<=63);
    if(m->queued>m->maximum) m->maximum=m->queued;
    m->regs[reg/4]=value;
    if(reg==0x104) m->coords=m->gradients=m->starts=0;
    if(reg==8) m->coords|=1;
    if(reg==12) m->coords|=2;
    if(reg>=0x40 && reg<=0x48) m->gradients|=1U<<((reg-0x40)/4);
    if(reg>=0x60 && reg<=0x68) m->gradients|=1U<<(3+(reg-0x60)/4);
    if(reg>=0x20 && reg<=0x28) {
        assert(m->coords==3 && m->gradients==63);
        m->starts|=1U<<((reg-0x20)/4);
    }
    if(reg==0x80) {
        if(m->regs[0x104/4]==0x4004100U) assert(m->starts==7);
        ++m->commands;
    }
    return 0;
}
static void reset(nq_sst_device_t *d,mock_t *m)
{
    memset(d,0,sizeof(*d)); memset(m,0,sizeof(*m));
    d->io.context=m; d->io.read32=read32; d->io.write32=write32;
    d->state=NQ_SST_MODE_READY; d->owns_control=1; d->read_budget=16;
}
static int oracle(const nq_sst_point_t v[3],const uint32_t color[3],int32_t dx[3],int32_t dy[3])
{
    int64_t area=(int64_t)(v[1].x-v[0].x)*(v[2].y-v[0].y)-(int64_t)(v[2].x-v[0].x)*(v[1].y-v[0].y);
    unsigned c;
    if(!area) return 0;
    for(c=0;c<3;++c) {
        int64_t a=(color[0]>>(16-8*c))&255U,b=(color[1]>>(16-8*c))&255U,e=(color[2]>>(16-8*c))&255U;
        int64_t nx=((b-a)*(v[2].y-v[0].y)-(e-a)*(v[1].y-v[0].y))*65536;
        int64_t ny=((v[1].x-v[0].x)*(e-a)-(v[2].x-v[0].x)*(b-a))*65536;
        int64_t den=area;
        if(den<0) {den=-den; nx=-nx; ny=-ny;}
        if(nx<-8388608LL*den || nx>8388607LL*den || ny<-8388608LL*den || ny>8388607LL*den) return -1;
        dx[c]=(int32_t)(nx/den); dy[c]=(int32_t)(ny/den);
    }
    return 1;
}
static void check(mock_t *m,const nq_sst_point_t v[3],const uint32_t color[3],
    const uint32_t z[3],int w,nq_sst_depth_t test)
{
    int32_t dx[3],dy[3];
    uint32_t compare=test==NQ_SST_DEPTH_LEQUAL?3U:
        test==NQ_SST_DEPTH_GREATER?4U:test==NQ_SST_DEPTH_GEQUAL?6U:0U;
    unsigned i,c;
    assert(oracle(v,color,dx,dy)==1 && m->commands==1 && m->maximum<=27);
    assert(m->regs[0x104/4]==0x4004100U && !(m->regs[0x110/4]&0x100U));
    assert((m->regs[0x110/4]&(7U<<5))==(compare<<5));
    assert(!m->regs[0x108/4] && !m->regs[0x10c/4]);
    for(i=0;i<3;++i) if((uint32_t)v[i].x==m->regs[2] && (uint32_t)v[i].y==m->regs[3]) break;
    assert(i<3 && m->regs[(w?0x3c:0x2c)/4]==(w?z[i]:z[i]<<12));
    for(c=0;c<3;++c) {
        assert((int32_t)m->regs[(0x40+c*4)/4]==dx[c]);
        assert((int32_t)m->regs[(0x60+c*4)/4]==dy[c]);
        assert(m->regs[(0x20+c*4)/4]==(((color[i]>>(16-8*c))&255U)<<12));
    }
}
int main(void)
{
    static const unsigned order[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    static const nq_sst_point_t points[3]={{132,132},{900,132},{132,900}};
    static const uint32_t colors[3]={0x203040,0x807050,0x6080c0};
    nq_sst_point_t v[3]; uint32_t rgb[3],z[3],i,j,w,seed=113,faults;
    nq_sst_device_t d; mock_t m;
    for(w=0;w<2;++w) for(i=0;i<6;++i) {
        nq_sst_depth_t test=i%3U==0U?NQ_SST_DEPTH_GREATER:
            i%3U==1U?NQ_SST_DEPTH_LEQUAL:NQ_SST_DEPTH_GEQUAL;
        reset(&d,&m); d.depth_ready=1; d.draw_buffer=NQ_SST_BUFFER_BACK;
        for(j=0;j<3;++j) {v[j]=points[order[i][j]]; rgb[j]=colors[order[i][j]]; z[j]=w?0x30000000U-order[i][j]*0x10000000U:1000U+order[i][j]*256U;}
        assert((w?NQ_SST_TriangleGouraudW(&d,v,z,rgb,test):
            NQ_SST_TriangleGouraud(&d,v,z,rgb,test))==0);
        check(&m,v,rgb,z,(int)w,test); assert(m.regs[0x110/4]&(1U<<14));
    }
    for(i=0;i<5000;++i) {
        int32_t dx[3],dy[3]; int expected; nq_sst_result_t result;
        reset(&d,&m);
        for(j=0;j<3;++j) {
            seed=seed*1664525U+1013904223U; v[j].x=(int32_t)(seed%10241U);
            seed=seed*1664525U+1013904223U; v[j].y=(int32_t)(seed%7681U);
            seed=seed*1664525U+1013904223U; rgb[j]=seed&0xffffffU;
            z[j]=(i&1)?0x20000000U:1234U;
        }
        expected=oracle(v,rgb,dx,dy);
        result=(i&1)?NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF):NQ_SST_TriangleGouraud(&d,v,z,rgb,NQ_SST_DEPTH_OFF);
        if(expected<0) assert(result==NQ_SST_INVALID && !m.ops && d.state==NQ_SST_MODE_READY);
        else if(!expected) assert(!result && !m.ops);
        else {assert(!result); check(&m,v,rgb,z,(int)(i&1),NQ_SST_DEPTH_OFF);}
    }
    reset(&d,&m);
    v[0]=(nq_sst_point_t){0,0}; v[1]=(nq_sst_point_t){1,0}; v[2]=(nq_sst_point_t){0,1};
    z[0]=z[1]=z[2]=0; rgb[0]=rgb[2]=0x800000; rgb[1]=0;
    assert(!NQ_SST_TriangleGouraud(&d,v,z,rgb,NQ_SST_DEPTH_OFF) && m.regs[0x40/4]==0xff800000U);
    reset(&d,&m); rgb[0]=rgb[2]=0; rgb[1]=0x800000;
    assert(NQ_SST_TriangleGouraud(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    rgb[1]=0; rgb[2]=128;
    assert(NQ_SST_TriangleGouraud(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    memcpy(v,points,sizeof(v)); memcpy(rgb,colors,sizeof(rgb)); z[0]=z[1]=z[2]=0x20000000U;
    reset(&d,&m); d.depth_ready=1;
    assert(!NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_GEQUAL)); faults=m.ops;
    for(i=1;i<=faults;++i) {
        reset(&d,&m); d.depth_ready=1; m.fail_at=i;
        assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_GEQUAL)==NQ_SST_IO_ERROR);
        assert(m.ops==i && d.state==NQ_SST_FAULT && !d.depth_ready && d.owns_control);
    }
    reset(&d,&m);
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_LEQUAL)==NQ_SST_STATE_ERROR && !m.ops);
    assert(NQ_SST_TriangleGouraudW(&d,v,z,0,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    assert(NQ_SST_TriangleGouraudW(&d,0,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    assert(NQ_SST_TriangleGouraudW(&d,v,0,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    rgb[2]=0x1000000;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    memcpy(rgb,colors,sizeof(rgb)); z[2]=0;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    z[2]=0x20000000U; m.busy=1;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_TIMEOUT && d.state==NQ_SST_FAULT && !m.commands);
    reset(&d,&m); d.depth_ready=1; m.busy_after_command=1;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_LEQUAL)==NQ_SST_TIMEOUT &&
        d.state==NQ_SST_FAULT && m.commands==1 && !d.depth_ready && d.owns_control);
    reset(&d,&m); v[0]=v[1]=v[2]=(nq_sst_point_t){1,1};
    assert(!NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF) && !m.ops);
    memcpy(v,points,sizeof(v)); v[2].x=-1;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    v[2]=points[2]; v[2].y=7681;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    memcpy(v,points,sizeof(v));
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,(nq_sst_depth_t)4)==NQ_SST_INVALID && !m.ops);
    assert(NQ_SST_TriangleGouraud(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID && !m.ops);
    d.state=NQ_SST_CLOSED;
    assert(NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_OFF)==NQ_SST_STATE_ERROR && !m.ops);
    reset(&d,&m); d.depth_ready=1;
    assert(!NQ_SST_TriangleGouraudW(&d,v,z,rgb,NQ_SST_DEPTH_GEQUAL));
    assert(!NQ_SST_TriangleFlat(&d,v,0x123456,1,NQ_SST_DEPTH_OFF));
    assert(m.regs[0x104/4]==0x4110U && m.regs[0x144/4]==0x123456);
    printf("Gouraud host PASS: 5012 RGB/Z/W vertex cases, exact rational planes, 24-bit limits, start order, %lu IO faults and flat-state restoration\n",(unsigned long)faults);
    return 0;
}
