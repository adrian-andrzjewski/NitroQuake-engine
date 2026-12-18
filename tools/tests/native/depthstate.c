/* SPDX-License-Identifier: GPL-2.0-or-later
 * Shared auxiliary-depth ownership transitions, rejection and fault recovery.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t ops,fail,commands; int busy,post_busy; } mock_t;
static int rd(void *context,uint32_t reg,uint32_t *value)
{
    mock_t *m=context;
    assert(!reg);
    if (++m->ops==m->fail) return -1;
    *value=m->busy || (m->post_busy && m->commands)?0x3bfU:63U;
    return 0;
}
static int wr(void *context,uint32_t reg,uint32_t value)
{
    mock_t *m=context;
    (void)value;
    if (++m->ops==m->fail) return -1;
    if (reg==0x80U || reg==0x124U) ++m->commands;
    return 0;
}
static void reset(nq_sst_device_t *d,mock_t *m)
{
    memset(d,0,sizeof(*d));memset(m,0,sizeof(*m));
    d->io.context=m;d->io.read32=rd;d->io.write32=wr;
    d->state=NQ_SST_MODE_READY;d->owns_control=1;d->read_budget=16;
}
static nq_sst_result_t draw(nq_sst_device_t *d,uint32_t which,nq_sst_depth_t test,int degenerate)
{
    nq_sst_point_t v[3]={{128,128},{896,128},{128,896}};
    const uint32_t z[3]={1234,2345,3456},w[3]={0x20000000U,0x10000000U,0x30000000U};
    const uint32_t rgb[3]={0x204060U,0x406080U,0x6080a0U};
    if (degenerate) v[1]=v[0];
    switch (which) {
    case 0: return NQ_SST_TriangleFlat(d,v,0x204060U,1234,test);
    case 1: return NQ_SST_TriangleDepth(d,v,z,0x204060U,test);
    case 2: return NQ_SST_TriangleGouraud(d,v,z,rgb,test);
    case 3: return NQ_SST_RectDepth(d,5,7,59,57,0x204060U,1234,test);
    case 4: return NQ_SST_TriangleW(d,v,w,0x204060U,test);
    case 5: return NQ_SST_TriangleGouraudW(d,v,w,rgb,test);
    default: assert(0);return NQ_SST_INVALID;
    }
}
static nq_sst_result_t operation(nq_sst_device_t *d,uint32_t which)
{
    const uint32_t clut[33]={0};
    if (which<6U) return draw(d,which,NQ_SST_DEPTH_LEQUAL,0);
    switch (which) {
    case 6: return NQ_SST_ClearDepth(d,65535U);
    case 7: return NQ_SST_FillRect(d,0,0,640,480,0);
    case 8: return NQ_SST_FadeRect(d,0,0,640,480,0);
    case 9: return NQ_SST_BlendRect(d,0,0,640,480,0xffffffU,83);
    case 10: return NQ_SST_SetCLUT(d,clut);
    case 11: return NQ_SST_SelectReadBuffer(d,NQ_SST_BUFFER_DEPTH);
    default: assert(0);return NQ_SST_INVALID;
    }
}
int main(void)
{
    nq_sst_device_t d,before;mock_t m;
    uint32_t a,b,c,t,target,ops,i,faults=0,cases=0;
    for (a=0;a<6U;++a) for (b=0;b<6U;++b) for (t=1;t<=3U;++t) for (target=0;target<2U;++target) {
        nq_sst_depth_encoding_t encoding=a<4U?NQ_SST_DEPTH_ENCODING_Z:NQ_SST_DEPTH_ENCODING_W;
        reset(&d,&m);d.draw_buffer=(nq_sst_buffer_t)target;
        before=d;
        assert(draw(&d,a,(nq_sst_depth_t)t,0)==NQ_SST_STATE_ERROR && !m.ops && !memcmp(&d,&before,sizeof(d)));
        assert(!NQ_SST_ClearDepth(&d,65535U) && d.depth_ready && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
        assert(!draw(&d,a,(nq_sst_depth_t)t,0) && d.depth_encoding==encoding);
        assert(!NQ_SST_SelectDrawBuffer(&d,(nq_sst_buffer_t)(target^1U)) && d.depth_encoding==encoding);
        ops=m.ops;before=d;
        if ((a<4U)==(b<4U)) assert(!draw(&d,b,(nq_sst_depth_t)t,0) && m.ops>ops);
        else assert(draw(&d,b,(nq_sst_depth_t)t,0)==NQ_SST_STATE_ERROR && m.ops==ops);
        assert(!memcmp(&d,&before,sizeof(d)));
        /* Color-only and degenerate draws cannot rebind the auxiliary plane. */
        for (c=0;c<6U;++c) if (c!=3U) {
            ops=m.ops;
            assert(!draw(&d,c,NQ_SST_DEPTH_OFF,0) && m.ops>ops && d.depth_encoding==encoding);
            ops=m.ops;
            assert(!draw(&d,c,(nq_sst_depth_t)t,1) && m.ops==ops && d.depth_encoding==encoding);
        }
        for (c=7;c<12U;++c) assert(!operation(&d,c) && d.depth_ready && d.depth_encoding==encoding);
        ops=m.ops;before=d;
        assert(NQ_SST_ClearDepth(&d,65536U)==NQ_SST_INVALID && m.ops==ops && !memcmp(&d,&before,sizeof(d)));
        assert(!NQ_SST_ClearDepth(&d,0) && d.depth_ready && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
        assert(!draw(&d,b,(nq_sst_depth_t)t,0) &&
            d.depth_encoding==(b<4U?NQ_SST_DEPTH_ENCODING_Z:NQ_SST_DEPTH_ENCODING_W));
        ++cases;
    }
    /* No-op or invalid work after a fresh clear must not choose a format. */
    for (a=0;a<6U;++a) {
        reset(&d,&m);assert(!NQ_SST_ClearDepth(&d,0));
        if (a!=3U) {
            assert(!draw(&d,a,NQ_SST_DEPTH_OFF,0) && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
            assert(!draw(&d,a,NQ_SST_DEPTH_LEQUAL,1) && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
        }
        ops=m.ops;before=d;
        assert(draw(&d,a,(nq_sst_depth_t)99,0)==NQ_SST_INVALID && m.ops==ops && !memcmp(&d,&before,sizeof(d)));
        d.depth_encoding=(nq_sst_depth_encoding_t)99;ops=m.ops;before=d;
        assert(draw(&d,a,NQ_SST_DEPTH_LEQUAL,0)==NQ_SST_STATE_ERROR && m.ops==ops && !memcmp(&d,&before,sizeof(d)));
        assert(!NQ_SST_ClearDepth(&d,1234) && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
    }
    for (a=0;a<12U;++a) {
        reset(&d,&m);d.depth_ready=1;
        assert(!operation(&d,a));ops=m.ops;
        for (i=1;i<=ops;++i) {
            reset(&d,&m);d.depth_ready=1;
            d.depth_encoding=a<4U?NQ_SST_DEPTH_ENCODING_Z:NQ_SST_DEPTH_ENCODING_W;
            m.fail=i;
            assert(operation(&d,a)==NQ_SST_IO_ERROR && m.ops==i && d.state==NQ_SST_FAULT &&
                d.owns_control && !d.depth_ready && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
            ++faults;
        }
        if (a<10U) for (b=0;b<2U;++b) {
            reset(&d,&m);d.depth_ready=1;d.depth_encoding=a<4U?NQ_SST_DEPTH_ENCODING_Z:NQ_SST_DEPTH_ENCODING_W;
            m.busy=!b;m.post_busy=(int)b;
            assert(operation(&d,a)==NQ_SST_TIMEOUT && d.state==NQ_SST_FAULT &&
                d.owns_control && !d.depth_ready && d.depth_encoding==NQ_SST_DEPTH_ENCODING_UNSET);
        }
    }
    printf("Depth encoding host PASS: %lu pair/three-compare/target cases, six draw paths, color/no-op preservation, %lu IO faults and 20 timeouts\n",
        (unsigned long)cases,(unsigned long)faults);
    return 0;
}
