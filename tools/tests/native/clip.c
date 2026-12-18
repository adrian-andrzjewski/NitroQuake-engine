/* SPDX-License-Identifier: GPL-2.0-or-later
 * Independent ray/triangle coverage oracle plus clipping invariants.
 */
#include "nq_sst_clip.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static struct { uint32_t pre; nq_sst_clip_workspace_t w; uint32_t post; } scratch;
static const nq_sst_projection_t view = {1,8,32,32,8,8,0,0,64,64};
static nq_sst_camera_point_t sub(nq_sst_camera_point_t a, nq_sst_camera_point_t b)
{ nq_sst_camera_point_t v={a.x-b.x,a.y-b.y,a.z-b.z}; return v; }
static nq_sst_camera_point_t cross(nq_sst_camera_point_t a, nq_sst_camera_point_t b)
{ nq_sst_camera_point_t v={a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; return v; }
static double dot(nq_sst_camera_point_t a, nq_sst_camera_point_t b)
{ return a.x*b.x+a.y*b.y+a.z*b.z; }
static int ray_hit(const nq_sst_camera_point_t v[3], double x, double y)
{
    nq_sst_camera_point_t ray={(x-32)/8,(32-y)/8,1};
    nq_sst_camera_point_t a=sub(v[1],v[0]), b=sub(v[2],v[0]);
    nq_sst_camera_point_t c=cross(ray,b), t={-v[0].x,-v[0].y,-v[0].z}, q=cross(t,a);
    double determinant=dot(a,c), u, w, z;
    if (fabs(determinant)<1e-10) return -1;
    u=dot(t,c)/determinant; w=dot(ray,q)/determinant; z=dot(b,q)/determinant;
    return u>=0 && w>=0 && u+w<=1 && z>=1 && z<=8;
}
static int polygon_hit(const nq_sst_polygon_t *p, double x, double y)
{
    unsigned i; int positive=0,negative=0;
    if (!p->count) return 0;
    for(i=0;i<p->count;++i) {
        const nq_sst_point_t *a=&p->vertices[i].screen, *b=&p->vertices[(i+1)%p->count].screen;
        double dx=(b->x-a->x)/16.0, dy=(b->y-a->y)/16.0;
        double c=dx*(y-a->y/16.0)-dy*(x-a->x/16.0);
        if (!dx && !dy) continue;
        if (fabs(c)<0.1*(fabs(dx)+fabs(dy))) return -1; /* quantized edge ambiguity */
        positive|=c>0; negative|=c<0;
    }
    return !(positive && negative);
}
static void invariants(const nq_sst_camera_point_t v[3], const nq_sst_polygon_t *p)
{
    unsigned i,j;
    assert(p->count<=NQ_SST_CLIP_VERTICES && (!p->count || p->count>=3));
    for(i=0;i<p->count;++i) {
        const nq_sst_projected_t *o=&p->vertices[i];
        nq_sst_camera_point_t a={0,0,0}; double sum=0;
        for(j=0;j<3;++j) {
            double b=o->barycentric[j];
            assert(b>=-1e-10 && b<=1+1e-10); sum+=b;
            a.x+=b*v[j].x; a.y+=b*v[j].y; a.z+=b*v[j].z;
        }
        assert(fabs(sum-1)<1e-10 && a.z>=1-1e-9 && a.z<=8+1e-9);
        assert(fabs(o->reciprocal_z-1/a.z)<1e-9);
        assert(fabs(o->screen.x/16.0-(32+8*a.x/a.z))<=0.031251);
        assert(fabs(o->screen.y/16.0-(32-8*a.y/a.z))<=0.031251);
        assert(o->screen.x>=0 && o->screen.x<=1024 && o->screen.y>=0 && o->screen.y<=1024);
    }
    assert(scratch.pre==0x12345678 && scratch.post==0x87654321);
}

static unsigned cancellation_cases(void)
{
    const nq_sst_projection_t wide = {1.0/1048576.0,4096,320,240,2048,1,0,0,640,480};
    const nq_sst_camera_point_t sources[2][3] = {
        {{-13890.463806112723,0.0001922468253338267,0.0036540075240092075},
         {2735.5907389154404,-343.2425654548382,12659.10480887648},
         {872730.8911121234,-0.014268851716462097,-9.308569929553348}},
        {{-13890,0.0002,0.004},{2736,-343,12659},{872731,-0.014,-9.3}}
    };
    const unsigned permutations[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    /* Exact rational reduced-source plane/barycentric solution; see the
     * derivation in docs/native-clip-numerics.md. Indexed by far*2+right. */
    const double expected_weights[4][3] = {
        {0.98432279025069591,1.1199360517344792e-5,0.015666010388786775},
        {0.98432279024501734,1.1199360521515753e-5,0.015666010394461093},
        {0.66755267396537976,0.3235705729988575,0.0088767530357627394},
        {0.66610794943326856,0.3235716340502256,0.010320416516505868}
    };
    unsigned source, reflected, perm, i, j, cases=0;
    for (source=0;source<2;++source) for (reflected=0;reflected<4;++reflected) {
        nq_sst_camera_point_t v[3], ordered[3];
        nq_sst_polygon_t reference;
        long double ax,ay,az,bx,by,bz,nx,ny,nz,plane;
        for (i=0;i<3;++i) {
            v[i]=sources[source][i];
            if (reflected&1U) v[i].x=-v[i].x;
            if (reflected&2U) v[i].y=-v[i].y;
        }
        /* Independent ray/triangle-plane equation, not clipping arithmetic. */
        ax=(long double)v[1].x-v[0].x; ay=(long double)v[1].y-v[0].y; az=(long double)v[1].z-v[0].z;
        bx=(long double)v[2].x-v[0].x; by=(long double)v[2].y-v[0].y; bz=(long double)v[2].z-v[0].z;
        nx=ay*bz-az*by; ny=az*bx-ax*bz; nz=ax*by-ay*bx;
        plane=nx*v[0].x+ny*v[0].y+nz*v[0].z;
        assert(plane!=0);
        for (perm=0;perm<6;++perm) {
            nq_sst_polygon_t result;
            unsigned corners=0;
            for (i=0;i<3;++i) ordered[i]=v[permutations[perm][i]];
            assert(NQ_SST_ClipProject(&wide,ordered,&scratch.w,&result)==NQ_SST_OK);
            assert(result.count==4);
            for (i=0;i<result.count;++i) {
                const nq_sst_projected_t *o=&result.vertices[i];
                int far_edge=o->screen.y==240*16;
                unsigned corner;
                double sum=0;
                assert(o->screen.x==0 || o->screen.x==640*16);
                assert(far_edge || o->screen.y==((reflected&2U)?0:480*16));
                corner=(o->screen.x!=0)+2U*(unsigned)far_edge;
                assert(!(corners&(1U<<corner))); corners|=1U<<corner;
                if (far_edge) assert(o->reciprocal_z==1.0/4096.0);
                else {
                    long double ray_x=((long double)o->screen.x/16-320)/2048;
                    long double ray_y=240-(long double)o->screen.y/16;
                    long double expected=(nx*ray_x+ny*ray_y+nz)/plane;
                    assert(expected>0 && fabsl((long double)o->reciprocal_z-expected)<expected*1e-10L);
                }
                for (j=0;j<3;++j) {
                    assert(o->barycentric[j]>=0 && o->barycentric[j]<=1);
                    sum+=o->barycentric[j];
                    if (source==1U) {
                        unsigned original_corner=2U*(unsigned)far_edge+
                            ((o->screen.x!=0)^((reflected&1U)!=0));
                        assert(fabs(o->barycentric[j]-expected_weights[original_corner][permutations[perm][j]])<1e-12);
                    }
                }
                assert(fabs(sum-1)<1e-12);
                if (perm) {
                    for (j=0;j<reference.count;++j)
                        if (!memcmp(&o->screen,&reference.vertices[j].screen,sizeof(o->screen))) break;
                    assert(j<reference.count);
                    assert(!memcmp(&o->reciprocal_z,&reference.vertices[j].reciprocal_z,sizeof(double)));
                }
            }
            assert(corners==15U && scratch.pre==0x12345678 && scratch.post==0x87654321);
            if (!perm) reference=result;
            ++cases;
        }
    }
    return cases;
}

static void fan_case(const nq_sst_camera_point_t *ring,
    const unsigned *counts, size_t triangles, int contained)
{
    nq_sst_clip_fan_t fan;
    size_t i;
    for (i = 0; i < triangles; ++i) {
        const nq_sst_camera_point_t input[3] = {ring[0], ring[i + 1], ring[i + 2]};
        nq_sst_polygon_t reference;
        nq_sst_result_t expected, result;
        expected = NQ_SST_ClipProject(&view, input, &scratch.w, &reference);
        result = NQ_SST_ClipProjectFan(&view, input, &scratch.w, &fan, i != 0, contained);
        assert(result == expected);
        assert(fan.polygon.count == counts[i] && fan.polygon.count == reference.count);
        assert(fan.polygon.unclipped == reference.unclipped);
        assert(!memcmp(fan.polygon.vertices, reference.vertices,
                       reference.count * sizeof(reference.vertices[0])));
        if (result != NQ_SST_OK) assert(i + 1 == triangles);
    }
}

static void fan_cases(void)
{
    const nq_sst_camera_point_t inside[] = {
        {0, 0, 2}, {-2, 0, 2}, {-2, 2, 2}, {0, 2, 2}, {2, 2, 2}
    };
    const unsigned inside_counts[] = {3, 3, 3};
    /* Reuse, clipping, and reuse resuming with fresh projected corners. */
    const nq_sst_camera_point_t mixed[] = {
        {0, 0, 2}, {-2, 0, 2}, {-2, 2, 2}, {0, 2, 2},
        {12, 2, 2}, {2, 0, 2}, {2, -2, 2}, {0, -2, 2},
        {0, 0, NQ_SST_CLIP_LIMIT + 1.0}
    };
    const unsigned mixed_counts[] = {3, 3, 4, 4, 3, 3, 0};
    /* A completely rejected triangle still contributes two source outcodes
     * to the next triangle, which crosses the left edge. */
    const nq_sst_camera_point_t rejected[] = {
        {-12, -1, 2}, {-12, 0, 2}, {-12, 1, 2}, {0, 2, 2}
    };
    const unsigned rejected_counts[] = {0, 3};
    fan_case(inside, inside_counts, sizeof(inside_counts) / sizeof(inside_counts[0]), 1);
    fan_case(mixed, mixed_counts, sizeof(mixed_counts) / sizeof(mixed_counts[0]), 0);
    fan_case(rejected, rejected_counts, sizeof(rejected_counts) / sizeof(rejected_counts[0]), 0);
}

int main(void)
{
    nq_sst_polygon_t p, reverse;
    nq_sst_camera_point_t v[3]={{-1,1,2},{1,1,2},{0,-1,2}}, reversed[3];
    nq_sst_projection_t bad;
    uint32_t seed=0x3df0486U, count=0, samples=0, max=0;
    unsigned i,j,n, cancellation_count=0;
    scratch.pre=0x12345678; scratch.post=0x87654321;
    memset(&scratch.w, 0xa5, sizeof(scratch.w));
    assert(!NQ_SST_ClipProject(&view,v,&scratch.w,&p) && p.count==3 && p.unclipped);
    assert(p.vertices[0].screen.x==448 && p.vertices[0].screen.y==448);
    for (i = 0; i < sizeof(scratch.w); ++i)
        assert(((const unsigned char *)&scratch.w)[i] == 0xa5);
    for(i=0;i<1000;++i) {
        for(j=0;j<3;++j) {
            double *values[3]={&v[j].x,&v[j].y,&v[j].z};
            for(n=0;n<3;++n) { seed=seed*1664525U+1013904223U; *values[n]=((int)(seed%4097)-2048)/128.0; }
        }
        assert(!NQ_SST_ClipProject(&view,v,&scratch.w,&p)); invariants(v,&p);
        if(p.count>max) max=p.count;
        for(j=0;j<24;++j) {
            double x=(j*23%64)+0.375, y=(j*41%64)+0.375;
            int a=ray_hit(v,x,y), b=polygon_hit(&p,x,y);
            if(a<0 || b<0) continue;
            assert(a==b); ++samples;
        }
        ++count;
    }
    assert(max>=7 && samples>20000);
    /* Opposite traversal of a shared edge crossing near/left planes. */
    v[0]=(nq_sst_camera_point_t){-7,0,0.25}; v[1]=(nq_sst_camera_point_t){7,0,7};
    v[2]=(nq_sst_camera_point_t){0,3,3};
    reversed[0]=v[1]; reversed[1]=v[0]; reversed[2]=(nq_sst_camera_point_t){0,-3,3};
    assert(!NQ_SST_ClipProject(&view,v,&scratch.w,&p));
    assert(!NQ_SST_ClipProject(&view,reversed,&scratch.w,&reverse));
    assert(!p.unclipped && !reverse.unclipped);
    n=0;
    for(i=0;i<p.count;++i) if(p.vertices[i].barycentric[2]==0) {
        for(j=0;j<reverse.count;++j) if(reverse.vertices[j].barycentric[2]==0 &&
            !memcmp(&p.vertices[i].screen,&reverse.vertices[j].screen,sizeof(nq_sst_point_t)) &&
            !memcmp(&p.vertices[i].reciprocal_z,&reverse.vertices[j].reciprocal_z,sizeof(double))) break;
        assert(j<reverse.count); ++n;
    }
    assert(n==2);
    /* Explicit viewport origin and exact near/far endpoints. */
    bad=view; bad.left=16; bad.right=48; bad.top=8; bad.bottom=56;
    for(i=0;i<2;++i) {
        double z=i ? 8 : 1;
        v[0]=(nq_sst_camera_point_t){-z,z,z}; v[1]=(nq_sst_camera_point_t){z,z,z};
        v[2]=(nq_sst_camera_point_t){0,-z,z};
        assert(!NQ_SST_ClipProject(&bad,v,&scratch.w,&p) && p.count==3 && p.unclipped);
        assert(p.vertices[0].screen.x==384 && p.vertices[0].screen.y==384);
        assert(p.vertices[0].reciprocal_z==1/z);
    }
    for(i=0;i<6;++i) {
        for(j=0;j<3;++j) v[j]=(nq_sst_camera_point_t){0,0,2};
        for(j=0;j<3;++j) {
            if(i==0) v[j].z=-1;
            if(i==1) v[j].z=9;
            if(i==2) v[j].x=-20;
            if(i==3) v[j].x=20;
            if(i==4) v[j].y=20;
            if(i==5) v[j].y=-20;
        }
        assert(!NQ_SST_ClipProject(&view,v,&scratch.w,&p) && !p.count && !p.unclipped);
    }
    for(i=0;i<9;++i) {
        bad=view;
        switch(i) {
        case 0: bad.near_z=0; break; case 1: bad.far_z=1; break;
        case 2: bad.scale_x=NAN; break; case 3: bad.scale_y=INFINITY; break;
        case 4: bad.right=641; break; case 5: bad.top=bad.bottom; break;
        case 6: bad.center_x=-1; break; case 7: bad.near_z=NAN; break;
        default: bad.scale_y=0; break;
        }
        p.count=9; assert(NQ_SST_ClipProject(&bad,v,&scratch.w,&p)==NQ_SST_INVALID && !p.count);
    }
    v[0].z=NAN; p.count=9;
    assert(NQ_SST_ClipProject(&view,v,&scratch.w,&p)==NQ_SST_INVALID && !p.count);
    v[0].z=2; v[1].x=INFINITY;
    assert(NQ_SST_ClipProject(&view,v,&scratch.w,&p)==NQ_SST_INVALID && !p.count);
    v[1].x=0; v[2].y=NQ_SST_CLIP_LIMIT+1;
    assert(NQ_SST_ClipProject(&view,v,&scratch.w,&p)==NQ_SST_INVALID && !p.count);
    assert(NQ_SST_ClipProject(0,v,&scratch.w,&p)==NQ_SST_INVALID && !p.count);
    assert(NQ_SST_ClipProject(&view,0,&scratch.w,&p)==NQ_SST_INVALID && !p.count);
    assert(NQ_SST_ClipProject(&view,v,0,&p)==NQ_SST_INVALID && !p.count);
    assert(NQ_SST_ClipProject(&view,v,&scratch.w,0)==NQ_SST_INVALID);
    {
        uint16_t saved,active,actual;
        __asm__ volatile("fnstcw %0" : "=m"(saved) : : "memory");
        for (i=2;i<=3;++i) {
            active=(uint16_t)((saved&~0xf00U)|(i<<8));
            __asm__ volatile("fldcw %0" : : "m"(active) : "memory");
            cancellation_count+=cancellation_cases();
            fan_cases();
            __asm__ volatile("fnstcw %0" : "=m"(actual) : : "memory");
            assert(actual==active);
        }
        __asm__ volatile("fldcw %0" : : "m"(saved) : "memory");
    }
    printf("Native clip/project host PASS: %lu triangles, %lu ray samples, max %lu vertices, shared edges/bounds\n",
        (unsigned long)count,(unsigned long)samples,(unsigned long)max);
    printf("Clip cancellation regressions PASS: %u cases, PC53/64 nearest, reflections/permutations and plane oracle\n",cancellation_count);
    return 0;
}
