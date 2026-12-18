/* SPDX-License-Identifier: GPL-2.0-or-later
 * Standalone native DOS transport diagnostic. No Quake game loop or software fallback.
 */
#include "nq_sst_dos.h"
#include "nq_sst_tmu.h"
#include "nq_sst_sampling.h"
#include "nq_sst_regs.h"
#include "tests/native/identity-read.h"
#include "nq_sst_clip.h"
#include "nq_texture.h"
#include "nq_sst_texture.h"
#include "nq_sst_arena.h"
#include "nq_bsp.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Actual engine-layout observer; not linked into either software product. */
#define NQ_BRUSH_OBSERVER
#include "tests/native/brush.c"
#undef NQ_BRUSH_OBSERVER
#include "renderer/r_native_sst_texture.h"
#include "renderer/r_native_sst_backend.h"
#include "renderer/r_native_sst_device.h"
#include "renderer/r_native_sst_resources.h"

/* These patterns use GPU fastfill only. LFB access is read-only. */
static uint16_t expected_pixel(uint32_t x, uint32_t y)
{
    if (x < 8U || x >= 632U || y < 8U || y >= 472U) return 0;
    if (y < 240U) return x < 320U ? 0xf800U : 0x07e0U;
    return x < 320U ? 0x001fU : 0xffffU;
}

static int display_test(nq_sst_dos_t *dos, nq_sst_device_t *device, int capture)
{
    static const uint32_t colors[] = {0xff0000U, 0x00ff00U, 0x0000ffU, 0xffffffU, 0};
    static const uint16_t pixels[] = {0xf800U, 0x07e0U, 0x001fU, 0xffffU, 0};
    static const uint32_t xs[] = {0, 318, 638}, ys[] = {0, 240, 479};
    uint32_t i, j, k, x, y, pair = 0;
    uint16_t row[640];
    FILE *file = 0;
    nq_sst_result_t result = NQ_SST_Mode640(device);
    printf("MODE640=%u STATE=%u\n", (unsigned)result, (unsigned)device->state);
    if (result != NQ_SST_OK) return 0;
    for (i = 0; i < 5U; ++i) {
        if (NQ_SST_FillRect(device, 0, 0, 640, 480, colors[i]) != NQ_SST_OK) return 0;
        for (j = 0; j < 3U; ++j) for (k = 0; k < 3U; ++k) {
            if (NQ_SST_DOS_ReadLFB32(dos, ys[j] * 2048U + xs[k] * 2U, &pair) != NQ_SST_DOS_OK ||
                pair != ((uint32_t)pixels[i] * 0x10001UL)) {
                printf("SOLID_MISMATCH=%lu X=%lu Y=%lu VALUE=%08lx\n",
                    (unsigned long)i, (unsigned long)xs[k], (unsigned long)ys[j], (unsigned long)pair);
                return 0;
            }
        }
    }
    puts("GPU_SOLIDS=PASS SAMPLES=45");
    if (NQ_SST_FillRect(device, 8, 8, 320, 240, 0xff0000U) ||
        NQ_SST_FillRect(device, 320, 8, 632, 240, 0x00ff00U) ||
        NQ_SST_FillRect(device, 8, 240, 320, 472, 0x0000ffU) ||
        NQ_SST_FillRect(device, 320, 240, 632, 472, 0xffffffU)) return 0;
    if (capture) {
        file = fopen("NQFRAME.RAW", "wb");
        if (!file) return 0;
    }
    for (y = 0; y < 480U; ++y) {
        for (x = 0; x < 640U; x += 2U) {
            if (NQ_SST_DOS_ReadLFB32(dos, y * 2048U + x * 2U, &pair) != NQ_SST_DOS_OK) goto failed;
            row[x] = (uint16_t)pair; row[x + 1U] = (uint16_t)(pair >> 16);
            if (row[x] != expected_pixel(x, y) || row[x + 1U] != expected_pixel(x + 1U, y)) {
                printf("PATTERN_MISMATCH X=%lu Y=%lu VALUE=%08lx\n",
                    (unsigned long)x, (unsigned long)y, (unsigned long)pair);
                goto failed;
            }
        }
        if (file && fwrite(row, sizeof(row), 1, file) != 1) goto failed;
    }
    if (file && fclose(file)) return 0;
    puts("GPU_PATTERN=PASS PIXELS=307200");
    if (capture) puts("CAPTURE_BYTES=614400");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

static nq_sst_result_t triangle_rect(nq_sst_device_t *d, uint32_t lo, uint32_t hi,
    uint32_t rgb, uint32_t z, nq_sst_depth_t test, unsigned permutation)
{
    static const unsigned order[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    nq_sst_point_t v[4] = {{(int32_t)lo*16,(int32_t)lo*16},{(int32_t)hi*16,(int32_t)lo*16},
        {(int32_t)hi*16,(int32_t)hi*16},{(int32_t)lo*16,(int32_t)hi*16}};
    nq_sst_point_t a[3], b[3];
    unsigned i;
    nq_sst_result_t result;
    for (i = 0; i < 3; ++i) {
        unsigned n = order[permutation % 6U][i];
        a[i] = v[n == 2U ? 3U : n];
        b[i] = v[n + 1U];
    }
    result = NQ_SST_TriangleFlat(d, a, rgb, z, test);
    if (result != NQ_SST_OK) return result;
    return NQ_SST_TriangleFlat(d, b, rgb, z, test);
}

static int raster_test(nq_sst_dos_t *dos, nq_sst_device_t *device, int capture)
{
    uint32_t direction, plane, x, y, pair = 0, permutation;
    uint16_t row[64];
    FILE *file = 0;
    nq_sst_result_t result = NQ_SST_Mode640(device);
    printf("MODE640=%u STATE=%u\n", (unsigned)result, (unsigned)device->state);
    if (result != NQ_SST_OK) return 0;
    for (direction = 0; direction < 2U; ++direction) {
        nq_sst_depth_t test = direction ? NQ_SST_DEPTH_GEQUAL : NQ_SST_DEPTH_LEQUAL;
        uint32_t back = direction ? 200U : 400U, rejected = direction ? 100U : 500U;
        if (NQ_SST_FillRect(device, 0, 0, 640, 480, 0) ||
            NQ_SST_ClearDepth(device, direction ? 0U : 65535U)) return 0;
        for (permutation = 0; permutation < 6U; ++permutation)
            if (triangle_rect(device, 8, 56, 0xff0000U, back, test, permutation)) return 0;
        if (triangle_rect(device, 8, 56, 0x00ff00U, rejected, test, 0) ||
            triangle_rect(device, 24, 40, 0x0000ffU, 300, test, 3) ||
            triangle_rect(device, 24, 40, 0xffffffU, 300, test, 5)) return 0;
        for (plane = 0; plane < 2U; ++plane) {
            if (dos->io.write32(dos, 0x114U, plane ? 0x80U : 0) ||
                NQ_SST_Drain(&dos->io, NQ_SST_DEFAULT_READ_BUDGET, 0)) return 0;
            if (capture && direction) {
                file = fopen(plane ? "NQDEPTH.RAW" : "NQTRI.RAW", "wb");
                if (!file) return 0;
            }
            for (y = 0; y < 64U; ++y) {
                for (x = 0; x < 64U; x += 2U) {
                    unsigned i;
                    if (NQ_SST_DOS_ReadLFB32(dos, y * 2048U + x * 2U, &pair)) goto failed;
                    row[x] = (uint16_t)pair; row[x+1U] = (uint16_t)(pair >> 16);
                    for (i = 0; i < 2U; ++i) {
                        uint32_t u = x + i;
                        int inside = u >= 8U && u < 56U && y >= 8U && y < 56U;
                        int near = u >= 24U && u < 40U && y >= 24U && y < 40U;
                        uint16_t expected = plane ? (uint16_t)(near ? 300U : inside ? back : direction ? 0U : 65535U) :
                            (uint16_t)(near ? 0xffffU : inside ? 0xf800U : 0U);
                        if (row[u] != expected) {
                            printf("RASTER_MISMATCH DIR=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                                (unsigned long)direction, (unsigned long)plane, (unsigned long)u,
                                (unsigned long)y, row[u], expected);
                            goto failed;
                        }
                    }
                }
                if (file && fwrite(row, sizeof(row), 1, file) != 1) goto failed;
            }
            if (file && fclose(file)) return 0;
            file = 0;
        }
        puts(direction ? "GEQUAL=PASS COLOR_DEPTH_PIXELS=4096" : "LEQUAL=PASS COLOR_DEPTH_PIXELS=4096");
    }
    puts("TRIANGLE_PERMUTATIONS=6");
    if (capture) puts("RASTER_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

static nq_sst_result_t gradient_rect(nq_sst_device_t *d, unsigned negative, unsigned permutation,
    nq_sst_depth_t test, uint32_t rgb)
{
    static const unsigned order[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    const nq_sst_point_t corners[4] = {{132,132},{900,132},{900,900},{132,900}};
    nq_sst_point_t v[3];
    uint32_t depth[3], face, i;
    nq_sst_result_t result;
    for (face = 0; face < 2; ++face) {
        for (i = 0; i < 3; ++i) {
            unsigned n = order[permutation][i];
            v[i] = corners[face ? n + 1U : n == 2U ? 3U : n];
            depth[i] = negative ? 2000U - (8U * v[i].x + 4U * v[i].y) / 16U :
                1000U + (8U * v[i].x + 4U * v[i].y) / 16U;
        }
        result = NQ_SST_TriangleDepth(d, v, depth, rgb, test);
        if (result != NQ_SST_OK) return result;
    }
    return NQ_SST_OK;
}

static int gradient_test(nq_sst_dos_t *dos, nq_sst_device_t *device, int capture)
{
    uint32_t negative, direction, reverse, plane, x, y, pair;
    uint16_t row[64];
    FILE *file = 0;
    nq_sst_result_t result = NQ_SST_Mode640(device);
    printf("MODE640=%u STATE=%u\n", (unsigned)result, (unsigned)device->state);
    if (result != NQ_SST_OK) return 0;
    for (negative = 0; negative < 2U; ++negative) for (direction = 0; direction < 2U; ++direction)
    for (reverse = 0; reverse < 2U; ++reverse) {
        nq_sst_depth_t test = direction ? NQ_SST_DEPTH_GEQUAL : NQ_SST_DEPTH_LEQUAL;
        uint32_t constant = negative ? 1700U : 1300U, permutation;
        if (NQ_SST_FillRect(device, 0, 0, 640, 480, 0) ||
            NQ_SST_ClearDepth(device, direction ? 0U : 65535U)) return 0;
        if (reverse && triangle_rect(device, 8, 56, 0x00ff00U, constant, test, 1)) return 0;
        for (permutation = 0; permutation < 6U; ++permutation)
            if (gradient_rect(device, negative, permutation, test, 0xff0000U)) return 0;
        if (gradient_rect(device, negative, 5, test, 0xffffffU)) return 0;
        if (!reverse && triangle_rect(device, 8, 56, 0x00ff00U, constant, test, 4)) return 0;
        for (plane = 0; plane < 2U; ++plane) {
            if (dos->io.write32(dos, 0x114U, plane ? 0x80U : 0) ||
                NQ_SST_Drain(&dos->io, NQ_SST_DEFAULT_READ_BUDGET, 0)) return 0;
            if (capture && negative && direction && reverse) {
                file = fopen(plane ? "NQGDEP.RAW" : "NQGRAD.RAW", "wb");
                if (!file) return 0;
            }
            for (y = 0; y < 64U; ++y) {
                for (x = 0; x < 64U; x += 2U) {
                    unsigned i;
                    if (NQ_SST_DOS_ReadLFB32(dos, y * 2048U + x * 2U, &pair)) goto failed;
                    row[x] = (uint16_t)pair; row[x+1U] = (uint16_t)(pair >> 16);
                    for (i = 0; i < 2U; ++i) {
                        uint32_t u = x + i;
                        int inside = u >= 8U && u < 56U && y >= 8U && y < 56U;
                        uint32_t z = negative ? 2000U - (8U*u+4U*y+6U) : 1000U+(8U*u+4U*y+6U);
                        int red = z == constant ? reverse : direction ? z > constant : z < constant;
                        uint16_t expected = plane ? (uint16_t)(inside ? (red ? z : constant) : direction ? 0U : 65535U) :
                            (uint16_t)(inside ? (red ? 0xffffU : 0x07e0U) : 0);
                        if (row[u] != expected) {
                            printf("GRADIENT_MISMATCH NEG=%lu DIR=%lu REVERSE=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                                (unsigned long)negative, (unsigned long)direction, (unsigned long)reverse,
                                (unsigned long)plane, (unsigned long)u, (unsigned long)y, row[u], expected);
                            goto failed;
                        }
                    }
                }
                if (file && fwrite(row, sizeof(row), 1, file) != 1) goto failed;
            }
            if (file && fclose(file)) return 0;
            file = 0;
        }
    }
    puts("GRADIENT=PASS CASES=8 COLOR_DEPTH_PIXELS=4096 PERMUTATIONS=6");
    if (capture) puts("GRADIENT_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

static nq_sst_result_t gouraud_rect(nq_sst_device_t *d, unsigned w, unsigned negative,
    unsigned permutation, nq_sst_depth_t test, int solid)
{
    static const unsigned order[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    static const nq_sst_point_t corners[4]={{132,132},{900,132},{900,900},{132,900}};
    nq_sst_point_t v[3];
    uint32_t z[3],rgb[3],face,i;
    nq_sst_result_t result;
    for(face=0;face<2;++face) {
        for(i=0;i<3;++i) {
            unsigned n=order[permutation][i];
            uint32_t r,g,b;
            v[i]=corners[face?n+1U:n==2U?3U:n];
            r=(uint32_t)v[i].x/4U; g=(uint32_t)v[i].y/4U;
            b=256U-(uint32_t)(v[i].x+v[i].y)/8U;
            if(negative) {r=256U-r; g=256U-g; b=256U-b;}
            rgb[i]=(r<<16)|(g<<8)|b;
            z[i]=solid ? (w?0x20000000U:1300U) : w ?
                0x40000000U-(uint32_t)v[i].x*524288U-(uint32_t)v[i].y*262144U :
                1000U+(uint32_t)v[i].x/2U+(uint32_t)v[i].y/4U;
        }
        if(solid) result=w?NQ_SST_TriangleW(d,v,z,0x00ff00U,test):NQ_SST_TriangleFlat(d,v,0x00ff00U,1300U,test);
        else result=w?NQ_SST_TriangleGouraudW(d,v,z,rgb,test):NQ_SST_TriangleGouraud(d,v,z,rgb,test);
        if(result!=NQ_SST_OK) return result;
    }
    return NQ_SST_OK;
}

static uint32_t gouraud_depth(unsigned w,uint32_t x,uint32_t y)
{
    uint32_t q,e=0;
    if(!w) return 1006U+8U*x+4U*y;
    q=0x40000000U-(2U*x+1U)*4194304U-(2U*y+1U)*2097152U;
    while(q<0x20000000U) {q*=2U; ++e;}
    return e*4096U+(0x40000000U-q+131071U)/131072U;
}

static int gouraud_test(nq_sst_dos_t *dos,nq_sst_device_t *device,int round)
{
    uint32_t w,negative,direction,reverse,plane,x,y,pair,permutation;
    uint16_t row[64];
    FILE *file=0;
    nq_sst_buffer_t buffer=(round&1)?NQ_SST_BUFFER_BACK:NQ_SST_BUFFER_FRONT;
    nq_sst_result_t result=NQ_SST_Mode640(device);
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)device->state);
    if(result!=NQ_SST_OK || NQ_SST_SelectDrawBuffer(device,buffer)) return 0;
    printf("GOURAUD_DRAW_BUFFER=%u\n",(unsigned)buffer);
    for(w=0;w<2;++w) for(negative=0;negative<2;++negative)
    for(direction=0;direction<2;++direction) for(reverse=0;reverse<2;++reverse) {
        nq_sst_depth_t test=direction?NQ_SST_DEPTH_GEQUAL:NQ_SST_DEPTH_LEQUAL;
        uint32_t constant=w?4096U:1300U;
        if(NQ_SST_FillRect(device,0,0,640,480,0) || NQ_SST_ClearDepth(device,direction?0U:65535U)) return 0;
        if(reverse && gouraud_rect(device,w,negative,0,test,1)) return 0;
        for(permutation=0;permutation<6;++permutation)
            if(gouraud_rect(device,w,negative,permutation,test,0)) return 0;
        if(!reverse && gouraud_rect(device,w,negative,5,test,1)) return 0;
        for(plane=0;plane<2;++plane) {
            if(NQ_SST_SelectReadBuffer(device,plane?NQ_SST_BUFFER_DEPTH:buffer)) return 0;
            if(round==4 && w && negative && direction && reverse) {
                file=fopen(plane?"NQSHDEP.RAW":"NQSHADE.RAW","wb");
                if(!file) return 0;
            }
            for(y=0;y<64;++y) {
                for(x=0;x<64;x+=2) {
                    unsigned i;
                    if(NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x]=(uint16_t)pair; row[x+1]=(uint16_t)(pair>>16);
                    for(i=0;i<2;++i) {
                        uint32_t u=x+i,z=0,expected=plane?(direction?0U:65535U):0;
                        if(u>=8 && u<56 && y>=8 && y<56) {
                            uint32_t r,g,b;
                            int colored;
                            z=gouraud_depth(w,u,y);
                            colored=direction?z>=constant:z<=constant;
                            r=negative?254U-4U*u:4U*u+2U;
                            g=negative?254U-4U*y:4U*y+2U;
                            b=negative?2U*u+2U*y+2U:254U-2U*u-2U*y;
                            expected=plane?(colored?z:constant):colored?((r/8U)<<11)|((g/4U)<<5)|(b/8U):0x07e0U;
                        }
                        if(row[u]!=expected) {
                            printf("GOURAUD_MISMATCH W=%lu NEG=%lu DIR=%lu ORDER=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04lx\n",
                                (unsigned long)w,(unsigned long)negative,(unsigned long)direction,(unsigned long)reverse,
                                (unsigned long)plane,(unsigned long)u,(unsigned long)y,row[u],(unsigned long)expected);
                            goto failed;
                        }
                    }
                }
                if(file && fwrite(row,sizeof(row),1,file)!=1) goto failed;
            }
            if(file && fclose(file)) return 0;
            file=0;
        }
    }
    puts("GOURAUD=PASS CASES=16 COLOR_DEPTH_PIXELS=4096 PERMUTATIONS=6");
    if(round==4) puts("GOURAUD_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192");
    return 1;
failed:
    if(file) fclose(file);
    return 0;
}

static uint16_t fade_expected(uint32_t c, uint32_t plane, uint32_t x, uint32_t y)
{
    int stippled = (x % 4U) != (y % 2U) * 2U;
    int rectangle = x >= 5U && x < 59U && y >= 7U && y < 57U;
    int triangle = x >= 8U && x < 56U && y >= 8U && y < 56U;
    int fill = x >= 11U && x < 43U && y >= 13U && y < 49U;
    uint16_t rgb = 0x220cU, z = c == 4U ? 0x4567U : 0x2222U;
    if (plane == 2U) return 0x8518U; /* unselected color buffer */
    if (stippled && (c == 0U || c == 7U || (c < 5U && rectangle) ||
        (c == 5U && x == 13U && y == 15U))) rgb = c ? 0x8204U : 0;
    if ((c == 2U || c == 7U) && triangle) { rgb = 0xf800U; z = 1000U; }
    if ((c == 3U || c == 7U) && fill) rgb = 0x07e0U;
    if (c == 7U && rectangle && stippled) rgb = 0;
    return plane ? z : rgb;
}

static int raster_checkpoint(const char *name, int round, uint32_t c, uint32_t stage)
{
    FILE *file = fopen(name,"w");
    int written;
    if (!file) return 0;
    written = fprintf(file,"ROUND=%d CASE=%lu STAGE=%lu\n",round,(unsigned long)c,(unsigned long)stage);
    return fclose(file) == 0 && written > 0;
}

static int fade_test(nq_sst_dos_t *dos, nq_sst_device_t *device, int round)
{
    static const nq_sst_point_t v[3] = {{128,128},{896,128},{128,896}};
    static const uint32_t rgb[3] = {0x204060U,0x204060U,0x204060U};
    static const uint32_t w[3] = {0x40000000U,0x30000000U,0x20000000U};
    static const char *names[3] = {"NQFADE.RAW","NQFADEP.RAW","NQFADEO.RAW"};
    uint32_t c, plane, x, y, pair, pass;
    uint16_t row[640];
    FILE *file = 0;
    nq_sst_buffer_t buffer = (round & 1) ? NQ_SST_BUFFER_BACK : NQ_SST_BUFFER_FRONT;
    nq_sst_buffer_t other = buffer == NQ_SST_BUFFER_FRONT ? NQ_SST_BUFFER_BACK : NQ_SST_BUFFER_FRONT;
    nq_sst_result_t result = NQ_SST_Mode640(device);
    printf("MODE640=%u STATE=%u\n", (unsigned)result, (unsigned)device->state);
    if (result != NQ_SST_OK) return 0;
    printf("FADE_DRAW_BUFFER=%u\n", (unsigned)buffer);
    for (c = 0; c < 8U; ++c) {
        uint32_t width = c == 0U || c == 7U ? 640U : 64U;
        uint32_t height = c == 0U || c == 7U ? 480U : 64U;
        int full_frame = (c == 0U && round < 2) || (c == 7U && round == 4);
        uint32_t l = c == 0U || c == 7U ? 0U : c == 5U ? 13U : c == 6U ? 14U : 5U;
        uint32_t t = c == 0U || c == 7U ? 0U : c == 5U || c == 6U ? 15U : 7U;
        uint32_t r = c == 0U || c == 7U ? 640U : c == 5U || c == 6U ? l+1U : 59U;
        uint32_t b = c == 0U || c == 7U ? 480U : c == 5U || c == 6U ? t+1U : 57U;
        if (!raster_checkpoint("NQFSTEP.TXT",round,c,0)) return 0;
        if (NQ_SST_SelectDrawBuffer(device,other) || NQ_SST_FillRect(device,0,0,640,480,0x80a0c0U) ||
            NQ_SST_SelectDrawBuffer(device,buffer) || NQ_SST_FillRect(device,0,0,640,480,0x204060U) ||
            NQ_SST_ClearDepth(device,0x2222U) ||
            NQ_SST_TriangleGouraudW(device,v,w,rgb,NQ_SST_DEPTH_OFF)) return 0;
        for (pass = 0; pass < (c ? 2U : 1U); ++pass)
            if (NQ_SST_FadeRect(device,l,t,r,b,c ? 0x804020U : 0)) return 0;
        if ((c == 2U || c == 7U) && triangle_rect(device,8,56,0xff0000U,1000U,NQ_SST_DEPTH_LEQUAL,(unsigned)round)) return 0;
        if ((c == 3U || c == 7U) && NQ_SST_FillRect(device,11,13,43,49,0x00ff00U)) return 0;
        if (c == 4U && NQ_SST_ClearDepth(device,0x4567U)) return 0;
        if (c == 7U) for (pass = 0; pass < 2U; ++pass)
            if (NQ_SST_FadeRect(device,5,7,59,57,0)) return 0;
        if (!device->depth_ready) return 0;
        if (!raster_checkpoint("NQFSTEP.TXT",round,c,1)) return 0;
        for (plane = 0; plane < 3U; ++plane) {
            if (NQ_SST_SelectReadBuffer(device,plane == 2U ? other : plane ? NQ_SST_BUFFER_DEPTH : buffer)) return 0;
            if (round == 4 && c == 7U) { file = fopen(names[plane],"wb"); if (!file) return 0; }
            for (y = 0; y < height; ++y) {
                for (x = 0; x < width; x += 2U) {
                    uint32_t i;
                    /* Full front/back and final composite planes, otherwise
                     * the entire test region plus all screen-border pairs.
                     * Readbacks are outside any performance measurement.
                     */
                    if (!full_frame && !(x < 64U && y < 64U) && x != 0U && x != width-2U &&
                        y != 0U && y != height-1U) continue;
                    if (NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x] = (uint16_t)pair; row[x+1U] = (uint16_t)(pair >> 16);
                    for (i = 0; i < 2U; ++i) if (row[x+i] != fade_expected(c,plane,x+i,y)) {
                        printf("FADE_MISMATCH CASE=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                            (unsigned long)c,(unsigned long)plane,(unsigned long)(x+i),(unsigned long)y,
                            row[x+i],fade_expected(c,plane,x+i,y));
                        goto failed;
                    }
                }
                if (file && fwrite(row,width*sizeof(row[0]),1,file) != 1) goto failed;
            }
            if (file && fclose(file)) return 0;
            file = 0;
            if (!raster_checkpoint("NQFSTEP.TXT",round,c,plane+2U)) return 0;
        }
        printf("FADE_CASE=%lu WIDTH=%lu HEIGHT=%lu PLANES=3 FULL_FRAME=%d PASS\n",(unsigned long)c,(unsigned long)width,(unsigned long)height,full_frame);
        if (fflush(stdout)) return 0;
    }
    puts("FADE=PASS CASES=8 FULL_SCREEN_CASES=2 PLANES=3 ODD_ORIGIN=1 REPEATED=1 SINGLE_PIXEL_CASES=2 STATE_TRANSITIONS=3");
    if (round == 4) puts("FADE_CAPTURE_BYTES=614400 DEPTH_CAPTURE_BYTES=614400 OTHER_CAPTURE_BYTES=614400");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

static uint16_t overlay_pack(uint32_t rgb)
{
    return (uint16_t)(((rgb >> 8) & 0xf800U) | ((rgb >> 5) & 0x7e0U) | ((rgb >> 3) & 31U));
}

/* DOSBox-X v2026.08.31 arithmetic oracle only. Native submission performs no
 * CPU blend. Physical SST1 precision is a separate acceptance question.
 */
static uint16_t overlay_mix(uint16_t dst, uint32_t rgb, uint32_t alpha)
{
    uint32_t shift, out = 0;
    if (!alpha) return dst;
    if (alpha == 255U) return overlay_pack(rgb);
    for (shift = 0; shift < 3U; ++shift) {
        uint32_t source = (rgb >> (16U-8U*shift)) & 255U;
        uint32_t old = shift == 0U ? (dst >> 8) & 248U : shift == 1U ? (dst >> 3) & 252U : (dst << 3) & 248U;
        uint32_t value = source*(alpha+1U)/256U + old*(256U-alpha)/256U;
        if (value > 255U) value = 255U;
        out |= value << (16U-8U*shift);
    }
    return overlay_pack(out);
}

static uint32_t overlay_source(uint32_t a)
{
    return (((a*73U+19U)&255U)<<16) | (((a*151U+43U)&255U)<<8) | ((a*199U+101U)&255U);
}

static const uint32_t overlay_background[8] = {
    0,0xffffffU,0x204060U,0x80a0c0U,0xff0017U,0x17f35cU,0x012345U,0x07f9feU
};

static uint16_t overlay_expected(uint32_t c, uint32_t plane, uint32_t x, uint32_t y)
{
    uint16_t pixel;
    if (plane == 2U) return 0x8518U;
    if (plane == 1U) return c == 3U ? 0x4567U : c == 4U && x >= 8U && x < 56U && y >= 8U && y < 56U ? 1000U : 0x2345U;
    if (c < 4U) {
        uint32_t a = (y/4U)*16U+x/4U, rgb = overlay_source(a);
        pixel = overlay_pack(overlay_background[a%8U]);
        if (c == 3U) pixel = overlay_mix(pixel,rgb^0xffffffU,255U-a);
        pixel = overlay_mix(pixel,rgb,a);
        if (c == 1U) pixel = overlay_mix(pixel,rgb,a);
        if (c == 2U) pixel = overlay_mix(pixel,rgb^0xffffffU,255U-a);
        if (c == 3U) {
            if (!x && !y) pixel = overlay_mix(pixel,0xa31b67U,83);
            if ((x%4U) != (y%2U)*2U) pixel = 0;
        }
        return pixel;
    }
    pixel = overlay_mix(overlay_mix(0x220cU,0xc57b29U,109),0xc57b29U,109);
    if (x >= 5U && x < 59U && y >= 7U && y < 57U) pixel = overlay_mix(pixel,0x136bd7U,181);
    if (x >= 8U && x < 56U && y >= 8U && y < 56U) pixel = 0xf800U;
    if (x >= 28U && x < 61U && y >= 4U && y < 55U) pixel = overlay_mix(pixel,0xd37f31U,73);
    if (x >= 11U && x < 43U && y >= 13U && y < 49U) pixel = 0x07e0U;
    if (!x && !y) pixel = overlay_mix(pixel,0xffffffU,127);
    if (x == 639U && y == 479U) pixel = overlay_mix(pixel,0x080301U,231);
    return pixel;
}

static int overlay_test(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    static const nq_sst_point_t v[3] = {{128,128},{896,128},{128,896}};
    static const uint32_t rgb[3] = {0x204060U,0x204060U,0x204060U};
    static const uint32_t w[3] = {0x40000000U,0x30000000U,0x20000000U};
    static const char *names[3] = {"NQBLEND.RAW","NQBLDEP.RAW","NQBLOTH.RAW"};
    nq_sst_buffer_t buffer = (round&1) ? NQ_SST_BUFFER_BACK : NQ_SST_BUFFER_FRONT;
    nq_sst_buffer_t other = (round&1) ? NQ_SST_BUFFER_FRONT : NQ_SST_BUFFER_BACK;
    nq_sst_result_t result = NQ_SST_Mode640(d);
    uint32_t c,plane,x,y,a,pair;
    uint16_t row[640];
    FILE *file = 0;
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)d->state);
    if (result != NQ_SST_OK) return 0;
    printf("BLEND_DRAW_BUFFER=%u\n",(unsigned)buffer);
    for (c = 0; c < 5U; ++c) {
        uint32_t width = c == 4U ? 640U : 64U, height = c == 4U ? 480U : 64U;
        int full = c == 4U && round == 4;
        if (!raster_checkpoint("NQOSTEP.TXT",round,c,0)) return 0;
        if (NQ_SST_SelectDrawBuffer(d,other) || NQ_SST_FillRect(d,0,0,640,480,0x80a0c0U) ||
            NQ_SST_SelectDrawBuffer(d,buffer) || NQ_SST_FillRect(d,0,0,640,480,0x204060U) ||
            NQ_SST_ClearDepth(d,0x2345U) || NQ_SST_TriangleGouraudW(d,v,w,rgb,NQ_SST_DEPTH_OFF)) return 0;
        if (c < 4U) {
            for (a = 0; a < 256U; ++a) {
                uint32_t l = (a%16U)*4U, t = (a/16U)*4U, color = overlay_source(a);
                if (NQ_SST_FillRect(d,l,t,l+4U,t+4U,overlay_background[a%8U])) return 0;
                if (c == 3U && NQ_SST_BlendRect(d,l,t,l+4U,t+4U,color^0xffffffU,255U-a)) return 0;
                if (NQ_SST_BlendRect(d,l,t,l+4U,t+4U,color,a)) return 0;
                if (c == 1U && NQ_SST_BlendRect(d,l,t,l+4U,t+4U,color,a)) return 0;
                if (c == 2U && NQ_SST_BlendRect(d,l,t,l+4U,t+4U,color^0xffffffU,255U-a)) return 0;
            }
            if (c == 3U && (NQ_SST_BlendRect(d,0,0,1,1,0xa31b67U,83) ||
                NQ_SST_ClearDepth(d,0x4567U) || NQ_SST_FadeRect(d,0,0,64,64,0))) return 0;
        } else if (NQ_SST_BlendRect(d,0,0,640,480,0xc57b29U,109) ||
            NQ_SST_BlendRect(d,0,0,640,480,0xc57b29U,109) ||
            NQ_SST_BlendRect(d,5,7,59,57,0x136bd7U,181) ||
            triangle_rect(d,8,56,0xff0000U,1000U,NQ_SST_DEPTH_LEQUAL,(unsigned)round) ||
            NQ_SST_BlendRect(d,28,4,61,55,0xd37f31U,73) ||
            NQ_SST_FillRect(d,11,13,43,49,0x00ff00U) ||
            NQ_SST_BlendRect(d,0,0,1,1,0xffffffU,127) ||
            NQ_SST_BlendRect(d,639,479,640,480,0x080301U,231)) return 0;
        if (!d->depth_ready || !raster_checkpoint("NQOSTEP.TXT",round,c,1)) return 0;
        for (plane = 0; plane < 3U; ++plane) {
            if (NQ_SST_SelectReadBuffer(d,plane == 2U ? other : plane ? NQ_SST_BUFFER_DEPTH : buffer)) return 0;
            if (full) { file = fopen(names[plane],"wb"); if (!file) return 0; }
            for (y = 0; y < height; ++y) {
                for (x = 0; x < width; x += 2U) {
                    uint32_t i;
                    if (!full && !(x < 64U && y < 64U) && x != 0U && x != width-2U && y != 0U && y != height-1U) continue;
                    if (NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x]=(uint16_t)pair; row[x+1U]=(uint16_t)(pair>>16);
                    for (i = 0; i < 2U; ++i) if (row[x+i] != overlay_expected(c,plane,x+i,y)) {
                        printf("BLEND_MISMATCH CASE=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                            (unsigned long)c,(unsigned long)plane,(unsigned long)(x+i),(unsigned long)y,
                            row[x+i],overlay_expected(c,plane,x+i,y));
                        goto failed;
                    }
                }
                if (file && fwrite(row,width*sizeof(row[0]),1,file) != 1) goto failed;
            }
            if (file && fclose(file)) return 0;
            file = 0;
            if (!raster_checkpoint("NQOSTEP.TXT",round,c,plane+2U)) return 0;
        }
        printf("BLEND_CASE=%lu WIDTH=%lu HEIGHT=%lu PLANES=3 FULL_FRAME=%d PASS\n",(unsigned long)c,(unsigned long)width,(unsigned long)height,full);
    }
    puts("BLEND=PASS CASES=5 ALPHA_SWEEPS=4 ALPHAS_PER_SWEEP=256 PLANES=3");
    if (round == 4) puts("BLEND_CAPTURE_BYTES=614400 DEPTH_CAPTURE_BYTES=614400 OTHER_CAPTURE_BYTES=614400");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

static int overlay_with_environment(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    uint16_t original,active,after_render,after_reject,restored;
    nq_sst_result_t rejected;
    int render,ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    active=(uint16_t)((original&~0x0f00U)|0x0200U|((round&3)<<10));
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    render=overlay_test(dos,d,round);
    __asm__ volatile("fnstcw %0":"=m"(after_render)::"memory");
    rejected=render?NQ_SST_BlendRect(d,0,0,640,480,0,256):NQ_SST_STATE_ERROR;
    __asm__ volatile("fnstcw %0":"=m"(after_reject)::"memory");
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=render && rejected==NQ_SST_INVALID && after_render==active && after_reject==active && restored==original;
    printf("BLEND_X87=%s IN=%04x ACTIVE=%04x RENDER=%04x REJECT=%04x OUT=%04x\n",
        ok?"PASS":"FAIL",original,active,after_render,after_reject,restored);
    return ok;
}

typedef struct {
    nq_sst_io_t original;
    uint32_t words[33], count, nops, reads;
    int unexpected;
} clut_trace_t;

static int clut_trace_read(void *context, uint32_t reg, uint32_t *value)
{
    clut_trace_t *t=context;
    if (reg) { t->unexpected=1; return -1; }
    ++t->reads;
    return t->original.read32(t->original.context,reg,value);
}
static int clut_trace_write(void *context, uint32_t reg, uint32_t value)
{
    clut_trace_t *t=context;
    if ((reg!=0x228U && reg!=0x120U) || (reg==0x120U && value) ||
        (reg==0x228U && t->count>=33U)) { t->unexpected=1; return -1; }
    if (t->original.write32(t->original.context,reg,value)) return -1;
    if (reg==0x228U) t->words[t->count++]=value; else ++t->nops;
    return 0;
}
static int clut_trace_pci_read(void *context, uint32_t reg, uint32_t *value)
{
    clut_trace_t *t=context;
    (void)reg; (void)value; t->unexpected=1; return -1;
}
static int clut_trace_pci_write(void *context, uint32_t reg, uint32_t value)
{
    clut_trace_t *t=context;
    (void)reg; (void)value; t->unexpected=1; return -1;
}
static int clut_trace_delay(void *context, uint32_t us)
{
    clut_trace_t *t=context;
    (void)us; t->unexpected=1; return -1;
}
static nq_sst_result_t clut_forward(nq_sst_device_t *d, const uint32_t rgb[33], clut_trace_t *t)
{
    nq_sst_result_t result;
    memset(t,0,sizeof(*t)); t->original=d->io;
    d->io.context=t; d->io.read32=clut_trace_read; d->io.write32=clut_trace_write;
    d->io.pci_read32=clut_trace_pci_read; d->io.pci_write32=clut_trace_pci_write;
    d->io.delay_us=clut_trace_delay;
    result=NQ_SST_SetCLUT(d,rgb);
    d->io=t->original; /* also restored on failure, before caller shutdown */
    return result;
}
static uint32_t clut_color(uint32_t table, uint32_t index)
{
    uint32_t c=index==32U?255U:index*8U;
    if (table==1U) c=255U-c;
    return table==2U?(c<<16)|(255U-c):c*0x10101U;
}
static uint16_t clut_scene(uint32_t plane, uint32_t x, uint32_t y)
{
    if (plane) return 0x2345U;
    if (!x && !y) return 0x8cf5U;
    if (x<8U || x>=56U || y<8U || y>=56U) return 0x220cU;
    return y<32U?(x<32U?0xf800U:0x07e0U):(x<32U?0x001fU:0xffffU);
}
static int clut_test(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    uint32_t table,i,plane,x,y,pair,rgb[33];
    uint16_t row[64];
    FILE *file=0, *trace_file=0;
    clut_trace_t trace;
    nq_sst_buffer_t buffer=(round&1)?NQ_SST_BUFFER_BACK:NQ_SST_BUFFER_FRONT;
    nq_sst_result_t result=NQ_SST_Mode640(d);
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)d->state);
    if (result || NQ_SST_SelectDrawBuffer(d,buffer) || NQ_SST_FillRect(d,0,0,640,480,0x204060U) ||
        NQ_SST_FillRect(d,8,8,32,32,0xff0000U) || NQ_SST_FillRect(d,32,8,56,32,0x00ff00U) ||
        NQ_SST_FillRect(d,8,32,32,56,0x0000ffU) || NQ_SST_FillRect(d,32,32,56,56,0xffffffU) ||
        NQ_SST_ClearDepth(d,0x2345U) || NQ_SST_BlendRect(d,0,0,1,1,0xffffffU,127)) return 0;
    printf("CLUT_DRAW_BUFFER=%u\n",(unsigned)buffer);
    if (round==4) { trace_file=fopen("NQCLUT.TXT","wb"); if (!trace_file) return 0; }
    for (table=0;table<4U;++table) {
        if (!raster_checkpoint("NQCSTEP.TXT",round,table,0)) goto failed;
        for (i=0;i<33U;++i) rgb[i]=clut_color(table,i);
        result=clut_forward(d,rgb,&trace);
        if (result || trace.unexpected || trace.count!=33U || trace.nops!=2U ||
            trace.reads<12U || trace.reads>2U*d->read_budget ||
            !d->depth_ready || d->draw_buffer!=buffer || d->state!=NQ_SST_MODE_READY) goto failed;
        if (trace_file && fprintf(trace_file,"TABLE=%lu\n",(unsigned long)table)<0) goto failed;
        for (i=0;i<33U;++i) {
            if (trace.words[i]!=((i<<24)|rgb[i])) goto failed;
            if (trace_file && fprintf(trace_file,"WORD=%08lx\n",(unsigned long)trace.words[i])<0) goto failed;
        }
        if (!raster_checkpoint("NQCSTEP.TXT",round,table,1)) goto failed;
        for (plane=0;plane<2U;++plane) {
            if (NQ_SST_SelectReadBuffer(d,plane?NQ_SST_BUFFER_DEPTH:buffer)) goto failed;
            if (round==4 && table==3U) {
                file=fopen(plane?"NQCLDEP.RAW":"NQCLRGB.RAW","wb"); if (!file) goto failed;
            }
            for (y=0;y<64U;++y) {
                for (x=0;x<64U;x+=2U) {
                    if (NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x]=(uint16_t)pair; row[x+1U]=(uint16_t)(pair>>16);
                    if (row[x]!=clut_scene(plane,x,y) || row[x+1U]!=clut_scene(plane,x+1U,y)) {
                        printf("CLUT_LFB_MISMATCH TABLE=%lu PLANE=%lu X=%lu Y=%lu\n",
                            (unsigned long)table,(unsigned long)plane,(unsigned long)x,(unsigned long)y);
                        goto failed;
                    }
                }
                if (file && fwrite(row,sizeof(row),1,file)!=1) goto failed;
            }
            if (file && fclose(file)) { file=0; goto failed; }
            file=0;
            if (!raster_checkpoint("NQCSTEP.TXT",round,table,plane+2U)) goto failed;
        }
        printf("CLUT_TABLE=%lu WORDS=33 NOPS=2 READS=%lu GPU_COLOR_DEPTH_PIXELS=4096 PASS\n",
            (unsigned long)table,(unsigned long)trace.reads);
    }
    if (trace_file && fclose(trace_file)) return 0;
    puts("CLUT_UPLOAD=PASS TABLES=4 WORDS=132");
    if (round==4) puts("CLUT_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192");
    return 1;
failed:
    if (file) fclose(file);
    if (trace_file) fclose(trace_file);
    return 0;
}
static int clut_with_environment(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    uint32_t invalid[33]={0}; clut_trace_t trace;
    uint16_t original,active,rendered,rejected,restored;
    int render,ok; nq_sst_result_t result;
    invalid[32]=0x1000000U;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    active=(uint16_t)((original&~0x0f00U)|0x0200U|((round&3)<<10));
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    render=clut_test(dos,d,round);
    __asm__ volatile("fnstcw %0":"=m"(rendered)::"memory");
    result=clut_forward(d,invalid,&trace);
    __asm__ volatile("fnstcw %0":"=m"(rejected)::"memory");
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=render && result==NQ_SST_INVALID && !trace.unexpected && !trace.count && !trace.nops && !trace.reads &&
        active==rendered && active==rejected && original==restored;
    printf("CLUT_X87=%s IN=%04x ACTIVE=%04x RENDER=%04x REJECT=%04x OUT=%04x NO_IO=%d\n",
        ok?"PASS":"FAIL",original,active,rendered,rejected,restored,!trace.count && !trace.nops && !trace.reads);
    return ok;
}

typedef struct { uint32_t l,t,r,b,rgb,z; } depthrect_t;

/* Integer scene descriptions, not triangle setup. Every small rectangle has
 * an independently tested exclusive pixel predicate in the readback oracle.
 */
static uint32_t depthrect_scene(uint32_t c, depthrect_t scene[27])
{
    uint32_t i,n=0,ge=c==2U || c==3U;
    uint32_t base=c==1U?65535U:c==3U?0U:c==4U?40000U:ge?1000U:60000U;
    depthrect_t a={5,7,53,49,0xff0000U,ge?50000U:10000U};
    depthrect_t b={13,11,61,57,0x00ff00U,ge?20000U:40000U};
    scene[n++]=(depthrect_t){0,0,640,480,0x204060U,base};
    scene[n++]=(c&1U)?b:a; scene[n++]=(c&1U)?a:b;
    scene[n++]=(depthrect_t){9,9,17,17,0x0000ffU,a.z}; /* equality */
    scene[n++]=(depthrect_t){0,0,64,64,0xffffffU,ge?0U:65535U};
    for (i=0;i<16U;++i) {
        uint32_t l=3U+(i%4U)*15U,t=3U+(i/4U)*15U;
        scene[n++]=(depthrect_t){l,t,l+1U+i%4U,t+(1U+i%4U)*(1U+(i/4U)%2U),
            (i*0x193b57U+0x13ab67U)&0xffffffU,(i*7919U)&65535U};
    }
    scene[n++]=(depthrect_t){639,3,640,477,0x13579bU,32768U};
    scene[n++]=(depthrect_t){3,479,637,480,0xabcdefU,32768U};
    scene[n++]=(depthrect_t){0,0,1,1,0xffff00U,ge?65535U:0U};
    scene[n++]=(depthrect_t){639,0,640,1,0xff00ffU,ge?65535U:0U};
    scene[n++]=(depthrect_t){0,479,1,480,0x00ffffU,ge?65535U:0U};
    scene[n++]=(depthrect_t){639,479,640,480,0xffffffU,ge?65535U:0U};
    return n;
}

static uint16_t depthrect_expected(const depthrect_t scene[27], int ge,
    uint32_t plane, uint32_t x, uint32_t y)
{
    uint32_t i=1,z=scene[0].z,rgb=scene[0].rgb;
    if (plane==2U) return overlay_pack(0x80a0c0U);
    /* Only the final six shapes extend outside the 64-square region. */
    if (x>=64U || y>=64U) i=21;
    for (;i<27U;++i) {
        const depthrect_t *s=&scene[i];
        if (x>=s->l && x<s->r && y>=s->t && y<s->b &&
            (ge?s->z>=z:s->z<=z)) { z=s->z; rgb=s->rgb; }
    }
    return plane?(uint16_t)z:overlay_pack(rgb);
}

/* One-pixel readback verifies the strict/equal boundary on the real device:
 * equal Z keeps the first color with GREATER and replaces it with GEQUAL.
 */
static int depthrect_greater_equality(nq_sst_dos_t *dos,nq_sst_device_t *d,
    nq_sst_buffer_t target,nq_sst_buffer_t other)
{
    uint32_t pair;
    uint16_t strict_pixel,gequal_pixel;
    if (NQ_SST_ClearDepth(d,0U) ||
        NQ_SST_RectDepth(d,8,8,16,16,0xff0000U,1000U,NQ_SST_DEPTH_GREATER) ||
        NQ_SST_RectDepth(d,8,8,16,16,0x0000ffU,1000U,NQ_SST_DEPTH_GREATER) ||
        NQ_SST_SelectReadBuffer(d,target) ||
        NQ_SST_DOS_ReadLFB32(dos,9U*2048U+8U*2U,&pair)) return 0;
    strict_pixel=(uint16_t)(pair>>16);
    if (strict_pixel!=overlay_pack(0xff0000U) || NQ_SST_ClearDepth(d,0U) ||
        NQ_SST_RectDepth(d,24,8,32,16,0xff0000U,1000U,NQ_SST_DEPTH_GEQUAL) ||
        NQ_SST_RectDepth(d,24,8,32,16,0x0000ffU,1000U,NQ_SST_DEPTH_GEQUAL) ||
        /* RectDepth resets lfbMode to FRONT; select the target again for BACK. */
        NQ_SST_SelectReadBuffer(d,target) ||
        NQ_SST_DOS_ReadLFB32(dos,9U*2048U+24U*2U,&pair)) return 0;
    gequal_pixel=(uint16_t)(pair>>16);
    if (NQ_SST_SelectReadBuffer(d,other)) return 0;
    return gequal_pixel==overlay_pack(0x0000ffU);
}

static int depthrect_test(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    static const nq_sst_point_t v[3]={{128,128},{896,128},{128,896}};
    static const uint32_t z[3]={2000,4000,3000},w[3]={0x40000000U,0x30000000U,0x20000000U};
    static const uint32_t rgb[3]={0xff0000U,0x00ff00U,0x0000ffU};
    static const char *names[3]={"NQDRGB.RAW","NQDDEP.RAW","NQDOTH.RAW"};
    nq_sst_buffer_t buffer=(round&1)?NQ_SST_BUFFER_BACK:NQ_SST_BUFFER_FRONT;
    nq_sst_buffer_t other=(round&1)?NQ_SST_BUFFER_FRONT:NQ_SST_BUFFER_BACK;
    uint32_t c,plane,x,y,i,pair;
    uint16_t row[640];
    depthrect_t scene[27];
    FILE *file=0;
    nq_sst_result_t result=NQ_SST_Mode640(d);
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)d->state);
    if (result) return 0;
    printf("DEPTHRECT_DRAW_BUFFER=%u\n",(unsigned)buffer);
    for (c=0;c<5U;++c) {
        int ge=c==2U || c==3U,full=round==4 && c==4U;
        nq_sst_depth_t test=ge?NQ_SST_DEPTH_GEQUAL:NQ_SST_DEPTH_LEQUAL;
        if (depthrect_scene(c,scene)!=27U || !raster_checkpoint("NQDSTEP.TXT",round,c,0)) return 0;
        if (NQ_SST_SelectDrawBuffer(d,other) || NQ_SST_FillRect(d,0,0,640,480,0x80a0c0U) ||
            NQ_SST_SelectDrawBuffer(d,buffer) || NQ_SST_FillRect(d,0,0,640,480,0x012345U) ||
            NQ_SST_ClearDepth(d,65535U)) return 0;
        /* Poison varying Z or W/RGB iterators, then blend/stipple state. Clear
         * before changing W/Z interpretation. The full-screen depth rectangle
         * must replace every selected pixel, not inherit this seed state.
         */
        if (c&1U) {
            if (NQ_SST_TriangleGouraudW(d,v,w,rgb,NQ_SST_DEPTH_OFF) ||
                NQ_SST_BlendRect(d,0,0,64,64,0xffffffU,83)) return 0;
        } else if (NQ_SST_TriangleDepth(d,v,z,0xff0000U,NQ_SST_DEPTH_OFF) ||
            NQ_SST_FadeRect(d,0,0,64,64,0)) return 0;
        if (NQ_SST_ClearDepth(d,ge?0U:65535U)) return 0;
        for (i=0;i<27U;++i) {
            const depthrect_t *s=&scene[i];
            if (NQ_SST_RectDepth(d,s->l,s->t,s->r,s->b,s->rgb,s->z,test)) return 0;
        }
        if (!d->depth_ready || d->draw_buffer!=buffer || d->state!=NQ_SST_MODE_READY ||
            !raster_checkpoint("NQDSTEP.TXT",round,c,1)) return 0;
        for (plane=0;plane<3U;++plane) {
            if (NQ_SST_SelectReadBuffer(d,plane==2U?other:plane?NQ_SST_BUFFER_DEPTH:buffer)) return 0;
            if (full) { file=fopen(names[plane],"wb"); if (!file) return 0; }
            for (y=0;y<480U;++y) {
                for (x=0;x<640U;x+=2U) {
                    /* Complete final planes, otherwise ROI and full perimeter.
                     * Every rectangle edge and all four corners are inspected.
                     */
                    if (!full && !(x<64U && y<64U) && x!=0U && x!=638U && y!=0U && y!=479U) continue;
                    if (NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x]=(uint16_t)pair; row[x+1U]=(uint16_t)(pair>>16);
                    for (i=0;i<2U;++i) if (row[x+i]!=depthrect_expected(scene,ge,plane,x+i,y)) {
                        printf("DEPTHRECT_MISMATCH CASE=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                            (unsigned long)c,(unsigned long)plane,(unsigned long)(x+i),(unsigned long)y,
                            row[x+i],depthrect_expected(scene,ge,plane,x+i,y));
                        goto failed;
                    }
                }
                if (file && fwrite(row,sizeof(row),1,file)!=1) goto failed;
            }
            if (file && fclose(file)) return 0;
            file=0;
            if (!raster_checkpoint("NQDSTEP.TXT",round,c,plane+2U)) return 0;
        }
        printf("DEPTHRECT_CASE=%lu SHAPES=27 PLANES=3 FULL_FRAME=%d PASS\n",(unsigned long)c,full);
        if (fflush(stdout)) return 0;
    }
    if (!depthrect_greater_equality(dos,d,buffer,other)) return 0;
    puts("DEPTHRECT_GREATER_EQUALITY=PASS STRICT=KEEP_EQUAL GEQUAL=REPLACE_EQUAL");
    puts("DEPTHRECT=PASS CASES=5 SHAPES=135 COMPARES=2 PLANES=3");
    if (round==4) puts("DEPTHRECT_CAPTURE_BYTES=614400 DEPTH_CAPTURE_BYTES=614400 OTHER_CAPTURE_BYTES=614400");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

/* Feed rounded depths from the actual engine BSP bridge into the GPU's
 * screen-linear Z triangle path. The diagnostic fixture uses near=1/far=16
 * and a 20,20 -> 24,20 -> 20,26 triangle so its independent pixel oracle is
 * small, exact, and away from sample centers on the edges.
 */
static int b7_prepare_triangle(unsigned scale, nq_sst_point_t points[3], uint32_t depths[3])
{
    static const float position[3][3] = {
        {-1.5f, 1.5f, 2.0f}, {-2.0f, 3.0f, 4.0f}, {-6.0f, 3.0f, 8.0f}
    };
    static const nq_sst_point_t expected_points[3] = {{320,320},{384,320},{320,416}};
    static const uint32_t expected_depth[2][3] = {{30583U,13107U,4369U},{13107U,4369U,0U}};
    uint16_t original, active, rendered, restored;
    uint32_t i,j,emitted=0;
    nq_bsp_result_t result;
    int ok=1;
    if ((scale!=1U && scale!=2U) || !render_fixture()) return 0;
    brush_model.numvertexes=3; brush_model.numedges=3; brush_model.numsurfedges=3;
    brush_surfaces[3].firstedge=0; brush_surfaces[3].numedges=3;
    for(i=0;i<3U;++i) {
        brush_edges[i].v[0]=(uint16_t)i;
        brush_edges[i].v[1]=(uint16_t)((i+1U)%3U);
        brush_refs[i]=(int)i;
        for(j=0;j<3U;++j) brush_vertices[i].position[j]=position[i][j]*(float)scale;
    }
    render_camera.projection.near_z=1.0; render_camera.projection.far_z=16.0;
    render_camera.projection.center_x=32.0; render_camera.projection.center_y=32.0;
    render_camera.projection.scale_x=16.0; render_camera.projection.scale_y=16.0;
    render_camera.projection.left=0; render_camera.projection.top=0;
    render_camera.projection.right=640; render_camera.projection.bottom=480;
    render_count=0; render_stop_after=UINT32_MAX;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    /* Match r_native_frame.c:53-bit precision and round-to-nearest only while
     * the engine face producer runs, then restore the caller's exact word.
     */
    active=(uint16_t)((original&~0x0f00U)|0x0200U);
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    result=R_NativeBSP_VisitTexturedFace(&brush_model,3,0,&render_camera,
        &render_workspace,render_capture,0,&emitted);
    __asm__ volatile("fnstcw %0":"=m"(rendered)::"memory");
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=result==NQ_BSP_OK && emitted==1U && render_count==1U &&
        active==rendered && original==restored;
    for(i=0;ok && i<3U;++i) {
        points[i]=render_triangles[0][i].raster.screen;
        depths[i]=render_triangles[0][i].raster.depth_z;
        if(points[i].x!=expected_points[i].x || points[i].y!=expected_points[i].y ||
            depths[i]!=expected_depth[scale-1U][i]) ok=0;
    }
    if(ok && scale==1U) printf("B7_X87=PASS IN=%04x ACTIVE=%04x OUT=%04x PC=53 RC=NEAREST\n",
        original,active,restored);
    if(!ok) printf("B7_BSP_FAIL SCALE=%lu RESULT=%u EMITTED=%lu COUNT=%lu CW=%04x/%04x/%04x\n",
        (unsigned long)scale,(unsigned)result,(unsigned long)emitted,(unsigned long)render_count,
        original,rendered,restored);
    return ok;
}

static uint16_t b7_expected(uint32_t plane,uint32_t x,uint32_t y)
{
    int inside=x>=20U && y>=20U && 3U*x+2U*y<=109U;
    if(plane==2U) return overlay_pack(0x80a0c0U);
    if(!inside) return 0;
    return plane==0U?overlay_pack(0xff0000U):
        (uint16_t)(30583U-4369U*(x+y-39U));
}

static int b7_read_pixel(nq_sst_dos_t *dos,uint32_t x,uint32_t y,uint16_t *pixel)
{
    uint32_t pair;
    if(x>=640U || y>=480U || !pixel ||
        NQ_SST_DOS_ReadLFB32(dos,y*2048U+(x&~1U)*2U,&pair)) return 0;
    *pixel=(uint16_t)((x&1U)?pair>>16:pair);
    return 1;
}

static int b7_capture(nq_sst_dos_t *dos,nq_sst_device_t *d,
    nq_sst_buffer_t target,nq_sst_buffer_t other,int capture)
{
    static const char *names[3]={"NQB7RGB.RAW","NQB7DEP.RAW","NQB7OTH.RAW"};
    static const uint32_t samples[][2]={{20,20},{21,20},{22,21},{20,24},{19,20},{20,19},{24,20},{20,26}};
    uint16_t row[64];
    uint32_t plane,x,y,i,pair;
    FILE *file=0;
    for(plane=0;plane<3U;++plane) {
        nq_sst_buffer_t read=plane==0U?target:plane==1U?NQ_SST_BUFFER_DEPTH:other;
        if(NQ_SST_SelectReadBuffer(d,read)) return 0;
        if(!capture) {
            for(i=0;i<sizeof(samples)/sizeof(samples[0]);++i) {
                x=samples[i][0]; y=samples[i][1];
                if(!b7_read_pixel(dos,x,y,&row[0]) || row[0]!=b7_expected(plane,x,y)) {
                    printf("B7_SAMPLE_MISMATCH PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                        (unsigned long)plane,(unsigned long)x,(unsigned long)y,row[0],
                        b7_expected(plane,x,y));
                    return 0;
                }
            }
            continue;
        }
        file=fopen(names[plane],"wb");
        if(!file) return 0;
        for(y=0;y<64U;++y) {
            for(x=0;x<64U;x+=2U) {
                if(NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                row[x]=(uint16_t)pair; row[x+1U]=(uint16_t)(pair>>16);
                for(i=0;i<2U;++i) if(row[x+i]!=b7_expected(plane,x+i,y)) {
                    printf("B7_MISMATCH PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                        (unsigned long)plane,(unsigned long)(x+i),(unsigned long)y,
                        row[x+i],b7_expected(plane,x+i,y));
                    goto failed;
                }
            }
            if(fwrite(row,sizeof(row),1,file)!=1) goto failed;
        }
        if(fclose(file)) return 0;
        file=0;
    }
    return NQ_SST_SelectReadBuffer(d,target)==NQ_SST_OK;
failed:
    if(file) fclose(file);
    return 0;
}

static int b7_depth_test(nq_sst_dos_t *dos,nq_sst_device_t *d,int round)
{
    nq_sst_buffer_t target=(round&1)?NQ_SST_BUFFER_BACK:NQ_SST_BUFFER_FRONT;
    nq_sst_buffer_t other=(round&1)?NQ_SST_BUFFER_FRONT:NQ_SST_BUFFER_BACK;
    nq_sst_point_t near_points[3],far_points[3];
    uint32_t near_depth[3],far_depth[3];
    uint16_t color_a,color_b,depth_a,depth_b,other_pixel;
    int capture=round==4;
    if(NQ_SST_SelectDrawBuffer(d,other) || NQ_SST_FillRect(d,0,0,640,480,0x80a0c0U) ||
        NQ_SST_SelectDrawBuffer(d,target) || NQ_SST_FillRect(d,0,0,640,480,0) ||
        NQ_SST_ClearDepth(d,0U) || !b7_prepare_triangle(2U,far_points,far_depth) ||
        NQ_SST_TriangleDepth(d,far_points,far_depth,0x0000ffU,NQ_SST_DEPTH_GREATER) ||
        NQ_SST_SelectReadBuffer(d,target) || !b7_read_pixel(dos,21,20,&color_a) ||
        !b7_read_pixel(dos,22,21,&color_b) || color_a!=overlay_pack(0x0000ffU) ||
        color_b!=overlay_pack(0x0000ffU) || NQ_SST_SelectReadBuffer(d,NQ_SST_BUFFER_DEPTH) ||
        !b7_read_pixel(dos,21,20,&depth_a) || !b7_read_pixel(dos,22,21,&depth_b) ||
        depth_a!=8738U || depth_b!=4369U || NQ_SST_SelectReadBuffer(d,other) ||
        !b7_read_pixel(dos,21,20,&other_pixel) || other_pixel!=overlay_pack(0x80a0c0U) ||
        !b7_prepare_triangle(1U,near_points,near_depth)) return 0;
    if(memcmp(far_points,near_points,sizeof(far_points)) ||
        NQ_SST_TriangleDepth(d,near_points,near_depth,0xff0000U,NQ_SST_DEPTH_GREATER) ||
        NQ_SST_TriangleDepth(d,near_points,near_depth,0x00ff00U,NQ_SST_DEPTH_GREATER) ||
        NQ_SST_TriangleDepth(d,far_points,far_depth,0x0000ffU,NQ_SST_DEPTH_GREATER) ||
        !b7_capture(dos,d,target,other,capture)) return 0;
    printf("B7_DEPTH=PASS DRAW_BUFFER=%u NEAR=30583,13107,4369 FAR=13107,4369,0 FAR_SAMPLES=001f:8738,001f:4369 EQUAL_REJECT=1 FAR_REJECT=1 PIXELS=4096\n",
        (unsigned)target);
    if(capture) puts("B7_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192 OTHER_CAPTURE_BYTES=8192");
    return 1;
}

static int depthrect_rejects(nq_sst_device_t *d)
{
    nq_sst_device_t saved=*d;
    clut_trace_t trace;
    int ok;
    memset(&trace,0,sizeof(trace)); trace.original=d->io;
    d->io.context=&trace; d->io.read32=clut_trace_read; d->io.write32=clut_trace_write;
    d->io.pci_read32=clut_trace_pci_read; d->io.pci_write32=clut_trace_pci_write;
    d->io.delay_us=clut_trace_delay;
    ok=NQ_SST_RectDepth(d,0,0,641,480,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID &&
        NQ_SST_RectDepth(d,0,0,1,1,0,65536U,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID &&
        NQ_SST_RectDepth(d,0,0,1,1,0x1000000U,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID &&
        NQ_SST_RectDepth(d,0,0,1,1,0,0,NQ_SST_DEPTH_OFF)==NQ_SST_INVALID &&
        NQ_SST_RectDepth(d,0,0,1,1,0,0,(nq_sst_depth_t)-1)==NQ_SST_INVALID &&
        NQ_SST_RectDepth(d,1,0,1,1,0,0,NQ_SST_DEPTH_GEQUAL)==NQ_SST_INVALID &&
        NQ_SST_RectDepth(0,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_INVALID;
    d->depth_ready=0;
    ok=ok && NQ_SST_RectDepth(d,0,0,1,1,0,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_STATE_ERROR &&
        NQ_SST_RectDepth(d,0,0,1,1,0,0,NQ_SST_DEPTH_GREATER)==NQ_SST_STATE_ERROR;
    d->depth_ready=saved.depth_ready; d->io=trace.original;
    return ok && !trace.unexpected && !trace.count && !trace.nops && !trace.reads && !memcmp(d,&saved,sizeof(saved));
}

static int depthrect_with_environment(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    uint16_t original,active,rendered,rejected,restored;
    uint32_t p,r,pair;
    int ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    ok=depthrect_test(dos,d,round);
    __asm__ volatile("fnstcw %0":"=m"(rendered)::"memory");
    ok=ok && rendered==original;
    for (p=0;ok && p<3U;++p) for (r=0;ok && r<4U;++r) {
        uint32_t pc=p?p+1U:0U;
        active=(uint16_t)((original&~0x0f00U)|(pc<<8)|(r<<10));
        __asm__ volatile("fldcw %0"::"m"(active):"memory");
        ok=NQ_SST_RectDepth(d,0,0,1,1,0xffff00U,0,NQ_SST_DEPTH_LEQUAL)==NQ_SST_OK;
        __asm__ volatile("fnstcw %0":"=m"(rendered)::"memory");
        ok=ok && depthrect_rejects(d);
        __asm__ volatile("fnstcw %0":"=m"(rejected)::"memory");
        ok=ok && rendered==active && rejected==active;
        printf("DEPTHRECT_ENV=PC%lu RC%lu ACTIVE=%04x RENDER=%04x REJECT=%04x %s\n",
            (unsigned long)pc,(unsigned long)r,active,rendered,rejected,ok?"PASS":"FAIL");
    }
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=ok && restored==original && !NQ_SST_SelectReadBuffer(d,d->draw_buffer) &&
        !NQ_SST_DOS_ReadLFB32(dos,0,&pair) && (pair&65535U)==0xffe0U;
    printf("DEPTHRECT_X87=%s IN=%04x OUT=%04x ENVIRONMENTS=12 NO_IO_REJECTS=96\n",
        ok?"PASS":"FAIL",original,restored);
    return ok;
}

static int fade_with_environment(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    uint16_t original, active, after_render, after_reject, restored;
    nq_sst_result_t rejected;
    int render, ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    active = (uint16_t)((original & ~0x0f00U) | 0x0200U | ((round & 3) << 10));
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    render = fade_test(dos,d,round);
    __asm__ volatile("fnstcw %0":"=m"(after_render)::"memory");
    rejected = render ? NQ_SST_FadeRect(d,0,0,641,480,0) : NQ_SST_STATE_ERROR;
    __asm__ volatile("fnstcw %0":"=m"(after_reject)::"memory");
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok = render && rejected == NQ_SST_INVALID && after_render == active && after_reject == active && restored == original;
    printf("FADE_X87=%s IN=%04x ACTIVE=%04x RENDER=%04x REJECT=%04x OUT=%04x\n",
        ok ? "PASS" : "FAIL",original,active,after_render,after_reject,restored);
    return ok;
}

static int gouraud_with_environment(nq_sst_dos_t *dos,nq_sst_device_t *d,int round)
{
    const nq_sst_point_t v[3]={{0,0},{1,0},{0,1}};
    const uint32_t colors[3]={0,0x800000U,0},z[3]={0,0,0};
    uint16_t original,active,after_render,after_reject,restored;
    nq_sst_result_t rejected;
    int render,ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    active=(uint16_t)((original&~0x0f00U)|0x0200U|((round&3)<<10));
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    render=gouraud_test(dos,d,round);
    __asm__ volatile("fnstcw %0":"=m"(after_render)::"memory");
    rejected=render?NQ_SST_TriangleGouraud(d,v,z,colors,NQ_SST_DEPTH_OFF):NQ_SST_STATE_ERROR;
    __asm__ volatile("fnstcw %0":"=m"(after_reject)::"memory");
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=render && rejected==NQ_SST_INVALID && after_render==active && after_reject==active && restored==original;
    printf("GOURAUD_X87=%s IN=%04x ACTIVE=%04x RENDER=%04x REJECT=%04x OUT=%04x\n",
        ok?"PASS":"FAIL",original,active,after_render,after_reject,restored);
    return ok;
}

static int check_buffer(nq_sst_dos_t *dos, nq_sst_device_t *d, nq_sst_buffer_t buffer,
    uint16_t expected, const char *capture)
{
    static const uint32_t xs[] = {0,318,638,32}, ys[] = {0,240,479,32};
    uint32_t i, j, x, y, pair;
    FILE *file;
    uint16_t row[64];
    if (NQ_SST_SelectReadBuffer(d, buffer)) return 0;
    for (j = 0; j < 4; ++j) for (i = 0; i < 4; ++i)
        if (NQ_SST_DOS_ReadLFB32(dos, ys[j]*2048U+xs[i]*2U, &pair) ||
            pair != (uint32_t)expected*0x10001UL) {
            printf("BUFFER_MISMATCH BUFFER=%u X=%lu Y=%lu\n", (unsigned)buffer,
                (unsigned long)xs[i], (unsigned long)ys[j]);
            return 0;
        }
    if (!capture) return 1;
    file = fopen(capture, "wb");
    if (!file) return 0;
    for (y = 0; y < 64; ++y) {
        for (x = 0; x < 64; x += 2) {
            if (NQ_SST_DOS_ReadLFB32(dos, y*2048U+x*2U, &pair) ||
                pair != (uint32_t)expected*0x10001UL) goto failed;
            row[x] = (uint16_t)pair; row[x+1] = (uint16_t)(pair >> 16);
        }
        if (fwrite(row, sizeof(row), 1, file) != 1) goto failed;
    }
    return fclose(file) == 0;
failed:
    fclose(file);
    return 0;
}

static int present_test(nq_sst_dos_t *dos, nq_sst_device_t *d, int capture)
{
    static const uint32_t colors[] = {0xff0000U,0x00ff00U,0x0000ffU,0xffffffU};
    static const uint16_t pixels[] = {0xf800U,0x07e0U,0x001fU,0xffffU};
    uint32_t frame, before, after, reads;
    uint16_t old = 0;
    nq_sst_result_t result = NQ_SST_Mode640(d);
    printf("MODE640=%u STATE=%u\n", (unsigned)result, (unsigned)d->state);
    if (result || !check_buffer(dos,d,NQ_SST_BUFFER_FRONT,0,0) ||
        !check_buffer(dos,d,NQ_SST_BUFFER_BACK,0,0)) return 0;
    puts("STARTUP_BUFFERS=PASS");
    if (NQ_SST_SelectDrawBuffer(d,NQ_SST_BUFFER_BACK)) return 0;
    for (frame = 0; frame < 4; ++frame) {
        if (NQ_SST_FillRect(d,0,0,640,480,colors[frame]) ||
            triangle_rect(d,200,400,colors[frame],0,NQ_SST_DEPTH_OFF,frame) ||
            gradient_rect(d,0,frame,NQ_SST_DEPTH_OFF,colors[frame]) ||
            !check_buffer(dos,d,NQ_SST_BUFFER_FRONT,old,0) ||
            !check_buffer(dos,d,NQ_SST_BUFFER_BACK,pixels[frame],0) ||
            dos->io.read32(dos,0,&before)) return 0;
        result = NQ_SST_Present(d,(int)(frame&1U),NQ_SST_MAX_READ_BUDGET,&reads);
        if (dos->io.read32(dos,0,&after)) return 0;
        printf("PRESENT=%u SYNC=%lu READS=%lu BEFORE=%lu AFTER=%lu\n",
            (unsigned)result,(unsigned long)(frame&1U),(unsigned long)reads,
            (unsigned long)((before>>10)&3U),(unsigned long)((after>>10)&3U));
        if (result || ((before>>10)&3U)>1U || (((before^after)>>10)&3U)!=1U ||
            !check_buffer(dos,d,NQ_SST_BUFFER_FRONT,pixels[frame],
                capture && frame==3 ? "NQPRES.RAW" : 0) ||
            !check_buffer(dos,d,NQ_SST_BUFFER_BACK,old,
                capture && frame==3 ? "NQBACK.RAW" : 0)) return 0;
        puts("PRESENT_PIXELS=PASS SAMPLE_PAIRS_PER_BUFFER=16");
        old = pixels[frame];
    }
    if (capture) puts("PRESENT_CAPTURE_BYTES=8192 BACK_CAPTURE_BYTES=8192");
    return 1;
}

/* Independently derived from SST1 5.19 normalization: each binade contributes
 * 4096 depth values. No emulator/vendor implementation is incorporated. */
static uint16_t w_depth(uint32_t q)
{
    uint32_t exponent = 0, value;
    if (q >= 0x40000000U) return 0;
    if (q <= 0x4000U) return 65535U;
    while (q < 0x20000000U) { q *= 2U; ++exponent; }
    value = exponent * 4096U + (0x40000000U - q + 0x1ffffU) / 0x20000U;
    return (uint16_t)(value > 65535U ? 65535U : value);
}

static nq_sst_result_t w_rect(nq_sst_device_t *d, uint32_t q, uint32_t rgb, nq_sst_depth_t test)
{
    const nq_sst_point_t corners[4] = {{132,132},{900,132},{900,900},{132,900}};
    const unsigned indices[2][3] = {{0,1,3},{1,2,3}};
    nq_sst_point_t v[3]; uint32_t depth[3]; unsigned i,j;
    nq_sst_result_t result;
    for (i=0;i<2;++i) {
        for(j=0;j<3;++j) {
            v[j]=corners[indices[i][j]];
            depth[j]=q ? q : 0x30000000U-(uint32_t)(v[j].x-132)*0x80000U-(uint32_t)(v[j].y-132)*0x40000U;
        }
        result=NQ_SST_TriangleW(d,v,depth,rgb,test);
        if(result) return result;
    }
    return NQ_SST_OK;
}

static int w_test(nq_sst_dos_t *dos, nq_sst_device_t *d, int capture)
{
    uint32_t direction,reverse,plane,x,y,pair,k;
    uint16_t row[64]; FILE *file=0;
    nq_sst_result_t result=NQ_SST_Mode640(d);
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)d->state);
    if(result) return 0;
    /* Isolate range/encoding from gradient and visibility tests. Each power of
     * two corresponds to 4096 depth units, with the far endpoint saturated. */
    for(k=0;k<=16;++k) {
        uint32_t q=0x40000000U>>k;
        if(NQ_SST_FillRect(d,0,0,640,480,0) || NQ_SST_ClearDepth(d,65535) ||
            w_rect(d,q,0xff0000,NQ_SST_DEPTH_LEQUAL) ||
            NQ_SST_SelectReadBuffer(d,NQ_SST_BUFFER_DEPTH) ||
            NQ_SST_DOS_ReadLFB32(dos,32U*2048U+32U*2U,&pair) ||
            pair!=(uint32_t)(k==16 ? 65535U : k*4096U)*0x10001UL ||
            NQ_SST_SelectReadBuffer(d,NQ_SST_BUFFER_FRONT) ||
            NQ_SST_DOS_ReadLFB32(dos,32U*2048U+32U*2U,&pair) || pair!=0xf800f800UL) return 0;
    }
    puts("W_RANGE=PASS POWERS=17");
    for(direction=0;direction<2;++direction) for(reverse=0;reverse<2;++reverse) {
        nq_sst_depth_t test=direction ? NQ_SST_DEPTH_GEQUAL : NQ_SST_DEPTH_LEQUAL;
        if(NQ_SST_FillRect(d,0,0,640,480,0) || NQ_SST_ClearDepth(d,direction ? 0 : 65535)) return 0;
        if(reverse && w_rect(d,0x20000000,0x00ff00,test)) return 0;
        if(w_rect(d,0,0xff0000,test) || w_rect(d,0,0xffffff,test)) return 0;
        if(!reverse && w_rect(d,0x20000000,0x00ff00,test)) return 0;
        for(plane=0;plane<2;++plane) {
            if(NQ_SST_SelectReadBuffer(d,plane ? NQ_SST_BUFFER_DEPTH : NQ_SST_BUFFER_FRONT)) return 0;
            if(capture && direction && reverse) {
                file=fopen(plane ? "NQWDEP.RAW" : "NQWBUF.RAW","wb");
                if(!file) return 0;
            }
            for(y=0;y<64;++y) {
                for(x=0;x<64;x+=2) {
                    unsigned i;
                    if(NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x]=(uint16_t)pair; row[x+1]=(uint16_t)(pair>>16);
                    for(i=0;i<2;++i) {
                        uint32_t u=x+i;
                        int inside=u>=8 && u<56 && y>=8 && y<56;
                        uint32_t q=inside ? 0x30000000U-(u*16U+8U-132U)*0x80000U-(y*16U+8U-132U)*0x40000U : 1;
                        uint16_t z=w_depth(q), expected;
                        int gradient=z==4096 ? reverse : direction ? z>4096 : z<4096;
                        expected=plane ? (inside ? (gradient ? z : 4096) : direction ? 0 : 65535) :
                            inside ? (gradient ? 0xffff : 0x07e0) : 0;
                        if(row[u]!=expected) {
                            printf("W_MISMATCH DIR=%lu REVERSE=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                                (unsigned long)direction,(unsigned long)reverse,(unsigned long)plane,
                                (unsigned long)u,(unsigned long)y,row[u],expected);
                            goto failed;
                        }
                    }
                }
                if(file && fwrite(row,sizeof(row),1,file)!=1) goto failed;
            }
            if(file && fclose(file)) return 0;
            file=0;
        }
    }
    puts("W_BUFFER=PASS CASES=4 COLOR_DEPTH_PIXELS=4096");
    if(capture) puts("W_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192");
    return 1;
failed:
    if(file) fclose(file);
    return 0;
}

static nq_sst_clip_workspace_t camera_workspace;
static nq_sst_polygon_t camera_polygon;

/* CPU-only regression within the existing coarse camera x87 scope. The
 * rational source-plane solution is independent of the clipping algorithm. */
static int camera_clip_extreme_cases(void)
{
    static struct { uint32_t pre; nq_sst_clip_workspace_t workspace; uint32_t post; } scratch;
    static struct { uint32_t pre; nq_sst_polygon_t polygon; uint32_t post; } output;
    static const nq_sst_camera_point_t source[3] = {
        {-13890,0.0002,0.004},{2736,-343,12659},{872731,-0.014,-9.3}
    };
    static const unsigned permutations[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    static const double weights[4][3]={
        {0.98432279025069591,1.1199360517344792e-5,0.015666010388786775},
        {0.98432279024501734,1.1199360521515753e-5,0.015666010394461093},
        {0.66755267396537976,0.3235705729988575,0.0088767530357627394},
        {0.66610794943326856,0.3235716340502256,0.010320416516505868}
    };
    static const double reciprocal[2]={62114.369329937304,62114.369305643275};
    const nq_sst_projection_t wide={1.0/1048576.0,4096,320,240,2048,1,0,0,640,480};
    nq_sst_camera_point_t vertices[3];
    nq_sst_projection_t invalid;
    uint16_t saved,active,after;
    unsigned precision,reflection,permutation,i,j,count=0;
    int ok=1;
    scratch.pre=output.pre=0x12345678U; scratch.post=output.post=0x87654321U;
    __asm__ volatile("fnstcw %0":"=m"(saved)::"memory");
    for (precision=2;ok && precision<=3;++precision) {
        active=(uint16_t)((saved&~0xf00U)|(precision<<8));
        __asm__ volatile("fldcw %0"::"m"(active):"memory");
        for (reflection=0;ok && reflection<4;++reflection) for (permutation=0;ok && permutation<6;++permutation) {
            unsigned corners=0;
            for (i=0;i<3;++i) {
                vertices[i]=source[permutations[permutation][i]];
                if (reflection&1U) vertices[i].x=-vertices[i].x;
                if (reflection&2U) vertices[i].y=-vertices[i].y;
            }
            ok=NQ_SST_ClipProject(&wide,vertices,&scratch.workspace,&output.polygon)==NQ_SST_OK &&
                output.polygon.count==4;
            for (i=0;ok && i<output.polygon.count;++i) {
                const nq_sst_projected_t *v=&output.polygon.vertices[i];
                unsigned far_edge=v->screen.y==240*16;
                unsigned right=v->screen.x!=0;
                unsigned corner=right+2U*far_edge;
                unsigned original_corner=(right^((reflection&1U)!=0))+2U*far_edge;
                double expected=far_edge ? 1.0/4096.0 : reciprocal[original_corner];
                double error=v->reciprocal_z-expected,sum=0;
                ok=(v->screen.x==0 || v->screen.x==640*16) &&
                    (far_edge || v->screen.y==((reflection&2U)?0:480*16)) && !(corners&(1U<<corner)) &&
                    error>=-expected*1e-10 && error<=expected*1e-10;
                corners|=1U<<corner;
                for (j=0;ok && j<3;++j) {
                    double difference=v->barycentric[j]-weights[original_corner][permutations[permutation][j]];
                    ok=v->barycentric[j]>=0 && v->barycentric[j]<=1 && difference>=-1e-12 && difference<=1e-12;
                    sum+=v->barycentric[j];
                }
                ok=ok && sum>=1-1e-12 && sum<=1+1e-12;
            }
            ok=ok && corners==15U;
            if (ok) ++count;
        }
        /* Invalid finite input still rejects, clears count and keeps guards. */
        invalid=wide; invalid.near_z=0;
        ok=ok && NQ_SST_ClipProject(&invalid,vertices,&scratch.workspace,&output.polygon)==NQ_SST_INVALID &&
            output.polygon.count==0;
        __asm__ volatile("fnstcw %0":"=m"(after)::"memory");
        ok=ok && after==active;
    }
    __asm__ volatile("fldcw %0"::"m"(saved):"memory");
    __asm__ volatile("fnstcw %0":"=m"(after)::"memory");
    ok=ok && count==48U && after==saved && scratch.pre==0x12345678U && scratch.post==0x87654321U &&
        output.pre==0x12345678U && output.post==0x87654321U;
    printf("CAMERA_CLIP_EXTREME=%s CASES=%u PC=53,64 RC=NEAREST\n",ok?"PASS":"FAIL",count);
    return ok;
}

static int camera_quad(nq_sst_device_t *d, const nq_sst_projection_t *p,
    unsigned object, double scale, uint32_t *submitted)
{
    /* Camera-space planar quads, not preprojected GPU geometry. Their exact
     * ray intersections are independently described by the host oracle. */
    static const nq_sst_camera_point_t objects[3][4] = {
        {{-12,12,8},{12,12,8},{12,-12,8},{-12,-12,8}},
        {{-8,8,4},{1.6,1.6,0.8},{1.6,0,0.8},{-8,0,4}},
        {{-32,16,16},{32.0/3,16.0/3,16.0/3},{32.0/3,-32.0/3,16.0/3},{-32,-32,16}}
    };
    static const uint32_t colors[3] = {0x0000ff,0xff0000,0x00ff00};
    static const unsigned indices[2][3] = {{0,1,3},{1,2,3}};
    nq_sst_camera_point_t v[3]; nq_sst_point_t points[3]; uint32_t q[3];
    unsigned i,j,k;
    for(i=0;i<2;++i) {
        for(j=0;j<3;++j) {
            v[j]=objects[object][indices[i][j]];
            v[j].x*=scale; v[j].y*=scale; v[j].z*=scale;
        }
        if(NQ_SST_ClipProject(p,v,&camera_workspace,&camera_polygon)) return 0;
        for(j=1;j+1<camera_polygon.count;++j) {
            for(k=0;k<3;++k) {
                const nq_sst_projected_t *o=&camera_polygon.vertices[k ? j+k-1 : 0];
                double reciprocal=o->reciprocal_z*scale*1073741824.0;
                if(!(reciprocal>=1 && reciprocal<=1073741824.5)) return 0;
                points[k]=o->screen; q[k]=(uint32_t)(reciprocal+0.5);
            }
            if(NQ_SST_TriangleW(d,points,q,colors[object],NQ_SST_DEPTH_LEQUAL)) return 0;
            ++*submitted;
        }
    }
    return 1;
}

static uint16_t camera_expected(uint32_t x, uint32_t y, int depth)
{
    if(x<8 || x>=56 || y<8 || y>=56) return depth ? 65535 : 0;
    if(x<48 && y<32) return depth ? w_depth((2*x+33)*0x800000U) : 0xf800;
    if(x>=32 && y>=16) return depth ? w_depth((2*x+65)*0x100000U) : 0x07e0;
    return depth ? 12288 : 0x001f;
}

static int camera_test(nq_sst_dos_t *dos, nq_sst_device_t *d, int capture)
{
    nq_sst_projection_t p={1,8,32,32,16,16,8,8,56,56};
    nq_sst_camera_point_t rejected[3];
    uint32_t small,reverse,plane,x,y,pair,submitted;
    uint16_t row[64]; FILE *file=0;
    unsigned i,j;
    nq_sst_result_t result=NQ_SST_Mode640(d);
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)d->state);
    if(result) return 0;
    for(i=0;i<6;++i) {
        for(j=0;j<3;++j) {
            rejected[j]=(nq_sst_camera_point_t){0,0,2};
            if(i==0) rejected[j].z=-1;
            if(i==1) rejected[j].z=9;
            if(i==2) rejected[j].x=-100;
            if(i==3) rejected[j].x=100;
            if(i==4) rejected[j].y=100;
            if(i==5) rejected[j].y=-100;
        }
        if(NQ_SST_ClipProject(&p,rejected,&camera_workspace,&camera_polygon) || camera_polygon.count) return 0;
    }
    for(small=0;small<2;++small) for(reverse=0;reverse<2;++reverse) {
        double scale=small ? 0.01 : 1;
        p.near_z=scale; p.far_z=8*scale; submitted=0;
        if(NQ_SST_FillRect(d,0,0,640,480,0) || NQ_SST_ClearDepth(d,65535)) return 0;
        for(i=0;i<3;++i) if(!camera_quad(d,&p,reverse ? 2-i : i,scale,&submitted)) return 0;
        for(plane=0;plane<2;++plane) {
            if(NQ_SST_SelectReadBuffer(d,plane ? NQ_SST_BUFFER_DEPTH : NQ_SST_BUFFER_FRONT)) return 0;
            if(capture && small && reverse) {
                file=fopen(plane ? "NQCDEP.RAW" : "NQCAM.RAW","wb");
                if(!file) return 0;
            }
            for(y=0;y<64;++y) {
                for(x=0;x<64;x+=2) {
                    if(NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                    row[x]=(uint16_t)pair; row[x+1]=(uint16_t)(pair>>16);
                    for(i=0;i<2;++i) {
                        uint16_t expected=camera_expected(x+i,y,(int)plane);
                        uint16_t color=camera_expected(x+i,y,0);
                        int tolerance=plane && (color==0xf800U || color==0x07e0U) ? 1 : 0;
                        int difference=(int)row[x+i]-(int)expected;
                        if(difference < -tolerance || difference > tolerance) {
                            printf("CAMERA_MISMATCH SCALE=%lu ORDER=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                                (unsigned long)small,(unsigned long)reverse,(unsigned long)plane,
                                (unsigned long)(x+i),(unsigned long)y,row[x+i],expected);
                            goto failed;
                        }
                    }
                }
                if(file && fwrite(row,sizeof(row),1,file)!=1) goto failed;
            }
            if(file && fclose(file)) return 0;
            file=0;
        }
        printf("CAMERA_CASE=PASS SCALE_INDEX=%lu ORDER=%lu TRIANGLES=%lu\n",
            (unsigned long)small,(unsigned long)reverse,(unsigned long)submitted);
    }
    puts("CAMERA=PASS CASES=4 COLOR_DEPTH_PIXELS=4096 CLIPPED_PLANES=6");
    if(capture) puts("CAMERA_CAPTURE_BYTES=8192 DEPTH_CAPTURE_BYTES=8192 DEPTH_TOLERANCE=1");
    return 1;
failed:
    if(file) fclose(file);
    return 0;
}

/* Coarse diagnostic scope: no control-word switches per triangle. The future
 * engine backend must provide the same save/restore boundary around a frame. */
static int camera_scope(nq_sst_dos_t *dos, nq_sst_device_t *d, int capture, int failure)
{
    uint16_t saved,active,observed,restored;
    int ok;
    __asm__ volatile("fnstcw %0" : "=m"(saved) : : "memory");
    active=(uint16_t)((saved&~0x0f00U)|0x0200U);
    __asm__ volatile("fldcw %0" : : "m"(active) : "memory");
    __asm__ volatile("fnstcw %0" : "=m"(observed) : : "memory");
    ok=failure ? 0 : camera_clip_extreme_cases() && camera_test(dos,d,capture);
    __asm__ volatile("fldcw %0" : : "m"(saved) : "memory");
    __asm__ volatile("fnstcw %0" : "=m"(restored) : : "memory");
    printf("CAMERA_X87=%s PATH=%s IN=%04x ACTIVE=%04x OUT=%04x\n",
        restored==saved && observed==active ? "PASS" : "FAIL",failure ? "FAILURE" : "RENDER",saved,observed,restored);
    return restored==saved && observed==active && ok;
}
static int camera_with_environment(nq_sst_dos_t *dos, nq_sst_device_t *d, int round)
{
    static const uint16_t modes[5]={0,0x200,0x300,0xc00,0xf00};
    uint16_t original,incoming,after_render,after_failure;
    int render,failed;
    __asm__ volatile("fnstcw %0" : "=m"(original) : : "memory");
    incoming=(uint16_t)((original&~0xf00U)|modes[round]);
    __asm__ volatile("fldcw %0" : : "m"(incoming) : "memory");
    render=camera_scope(dos,d,round==4,0);
    __asm__ volatile("fnstcw %0" : "=m"(after_render) : : "memory");
    failed=camera_scope(dos,d,0,1);
    __asm__ volatile("fnstcw %0" : "=m"(after_failure) : : "memory");
    __asm__ volatile("fldcw %0" : : "m"(original) : "memory");
    return render && !failed && after_render==incoming && after_failure==incoming;
}

/* Synthetic CPU payload validation. None of these buffers is device memory. */
static nq_tex_palette_t texture_palette;
static nq_tex_translation_t texture_translation;
static nq_tex_table_t texture_table;
static nq_tex_plan_t texture_plan;
static nq_tex_source_t texture_sources[NQ_TEX_MAX_LEVELS];
static uint8_t texture_pixels[90000], texture_original[90000], texture_output[174826];

static int prepare_texture_sources(void)
{
    uint32_t level,offset=0,x,y;
    memset(texture_pixels,0xe3,sizeof(texture_pixels));
    for(level=0;level<texture_plan.count;++level) {
        const nq_tex_level_t *p=&texture_plan.levels[level];
        nq_tex_source_t *s=&texture_sources[level];
        s->stride=p->width+3; s->capacity=(p->height-1)*s->stride+p->width;
        if(s->capacity>sizeof(texture_pixels)-offset || sizeof(texture_pixels)-offset-s->capacity<7) return 0;
        s->pixels=texture_pixels+offset;
        for(y=0;y<p->height;++y) for(x=0;x<p->width;++x)
            texture_pixels[offset+y*s->stride+x]=(uint8_t)(17*x+7*y+13*level);
        offset+=s->capacity+7;
    }
    memcpy(texture_original,texture_pixels,sizeof(texture_pixels));
    return 1;
}
static uint16_t texture_expected(uint32_t original, nq_tex_format_t format, int mask)
{
    uint32_t index=original==1 ? 255 : original==255 ? 1 : 255-original;
    uint32_t r=index,g=255-index,b=(73*index)&255U;
    if(format==NQ_TEX_INDEX8) return (uint16_t)index;
    if(format==NQ_TEX_ARGB1555 && (int)original==mask) return 0;
    if(format==NQ_TEX_RGB565) return (uint16_t)(r/8*2048+g/4*32+b/8);
    return (uint16_t)(32768+r/8*1024+g/8*32+b/8);
}
static int texture_preparation_test(int capture)
{
    static const uint32_t shapes[5][3]={{16,16,4},{256,256,9},{256,32,9},{32,256,9},{1,1,1}};
    static const nq_tex_format_t formats[5]={NQ_TEX_INDEX8,NQ_TEX_RGB565,NQ_TEX_ARGB1555,NQ_TEX_ARGB1555,NQ_TEX_ARGB1555};
    static const int masks[5]={-1,-1,-1,0,255};
    uint32_t shape,setting,i,level,x,y,count=0;
    for(i=0;i<256;++i) {
        texture_palette.rgb[i][0]=(uint8_t)i; texture_palette.rgb[i][1]=(uint8_t)(255-i);
        texture_palette.rgb[i][2]=(uint8_t)(73*i); texture_translation.index[i]=(uint8_t)(255-i);
    }
    texture_translation.index[1]=255; texture_translation.index[255]=1;
    for(shape=0;shape<5;++shape) for(setting=0;setting<5;++setting) {
        uint32_t w=shapes[shape][0],h=shapes[shape][1],bytes=0;
        nq_tex_format_t format=formats[setting];
        if(NQ_TexturePlan(w,h,shapes[shape][2],format,&texture_plan) || !prepare_texture_sources() ||
            NQ_TextureBuildTable(format,&texture_palette,&texture_translation,masks[setting],&texture_table)) return 0;
        memset(texture_output,0xa5,sizeof(texture_output));
        if(NQ_TextureConvert(&texture_plan,texture_sources,&texture_table,texture_output,sizeof(texture_output))) return 0;
        for(level=0;level<shapes[shape][2];++level) {
            for(y=0;y<h;++y) for(x=0;x<w;++x) {
                uint16_t expected=texture_expected((17*x+7*y+13*level)&255U,format,masks[setting]);
                if(texture_output[bytes++]!=(uint8_t)(expected%256U) ||
                    (format!=NQ_TEX_INDEX8 && texture_output[bytes++]!=(uint8_t)(expected/256U))) {
                    printf("TEXTURE_MISMATCH SHAPE=%lu SETTING=%lu LEVEL=%lu X=%lu Y=%lu\n",
                        (unsigned long)shape,(unsigned long)setting,(unsigned long)level,(unsigned long)x,(unsigned long)y);
                    return 0;
                }
            }
            if(w>1) w/=2;
            if(h>1) h/=2;
        }
        if(bytes!=texture_plan.bytes || memcmp(texture_original,texture_pixels,sizeof(texture_pixels))) return 0;
        for(i=bytes;i<sizeof(texture_output);++i) if(texture_output[i]!=0xa5U) return 0;
        if(capture && shape==1 && (setting==0 || setting==1 || setting==4)) {
            const char *name=setting==0 ? "NQIDX.RAW" : setting==1 ? "NQ565.RAW" : "NQ1555.RAW";
            FILE *file=fopen(name,"wb");
            int ok;
            if(!file) return 0;
            ok=fwrite(texture_output,1,bytes,file)==bytes;
            if(fclose(file) || !ok) return 0;
        }
        ++count;
    }
    for(setting=0;setting<4;++setting) {
        nq_tex_result_t result,wanted;
        if(NQ_TexturePlan(16,16,4,NQ_TEX_RGB565,&texture_plan) || !prepare_texture_sources() ||
            NQ_TextureBuildTable(NQ_TEX_RGB565,&texture_palette,0,-1,&texture_table)) return 0;
        memset(texture_output,0x6d,sizeof(texture_output));
        wanted=setting<2 ? NQ_TEX_CAPACITY : setting==2 ? NQ_TEX_INVALID : NQ_TEX_OVERLAP;
        if(setting==1) --texture_sources[3].capacity;
        if(setting==2) texture_sources[0].stride=UINT32_MAX;
        if(setting==3) texture_sources[0].pixels=texture_output;
        result=NQ_TextureConvert(&texture_plan,texture_sources,&texture_table,texture_output,
            setting==0 ? texture_plan.bytes-1 : sizeof(texture_output));
        if(result!=wanted) return 0;
        for(i=0;i<sizeof(texture_output);++i) if(texture_output[i]!=0x6dU) return 0;
    }
    printf("TEXTURE_PREP=PASS CASES=%lu SUPPLIED_LEVELS=160\n",(unsigned long)count);
    puts("TEXTURE_PREFLIGHT=PASS OUTPUT_UNCHANGED=4");
    puts("TEXTURE_INPUTS=PASS PADDING=UNCHANGED");
    puts("TEXTURE_DEVICE_UPLOAD=NOT_IMPLEMENTED");
    if(capture) puts("TEXTURE_CAPTURE_BYTES INDEX8=87381 RGB565=174762 ARGB1555=174762");
    return 1;
}

static uint32_t download_words[43756];
static nq_sst_download_t download_layout;

static int capture_download(const char *raw_name, const char *plan_name)
{
    uint32_t i;
    FILE *f = fopen(raw_name, "wb");
    int ok;
    if (!f) return 0;
    ok = fwrite(download_words, 4, download_layout.words, f) == download_layout.words;
    if (fclose(f) || !ok) return 0;
    f = fopen(plan_name, "wb");
    if (!f) return 0;
    ok = fprintf(f, "COUNT=%lu WORDS=%lu\r\n", (unsigned long)download_layout.count,
        (unsigned long)download_layout.words) > 0;
    for (i = 0; i < download_layout.count; ++i) {
        const nq_sst_download_level_t *p = &download_layout.levels[i];
        if (fprintf(f, "LEVEL=%lu WORD_OFFSET=%lu ROW_WORDS=%lu ROWS=%lu DOWNLOAD_OFFSET=%lu\r\n",
            (unsigned long)i, (unsigned long)p->word_offset, (unsigned long)p->row_words,
            (unsigned long)p->rows, (unsigned long)p->download_offset) < 0) ok = 0;
    }
    if (fclose(f) || !ok) return 0;
    return 1;
}

static int download_preparation_test(int capture)
{
    static const uint32_t shapes[7][3] = {{256,256,9},{32,256,9},{256,32,9},
        {1,8,4},{8,1,4},{16,16,2},{1,1,1}};
    uint32_t shape, setting, i, level, x, y, n, count = 0, supplied = 0;
    for (i = 0; i < 256; ++i) {
        texture_palette.rgb[i][0] = (uint8_t)i;
        texture_palette.rgb[i][1] = (uint8_t)(255-i);
        texture_palette.rgb[i][2] = (uint8_t)(73*i);
        texture_translation.index[i] = (uint8_t)(255-i);
    }
    texture_translation.index[1] = 255; texture_translation.index[255] = 1;
    for (shape = 0; shape < 7; ++shape) for (setting = 0; setting < 2; ++setting) {
        nq_tex_format_t format = setting ? NQ_TEX_ARGB1555 : NQ_TEX_RGB565;
        uint32_t w = shapes[shape][0], h = shapes[shape][1], lod = 8, maximum = w > h ? w : h;
        if (NQ_TexturePlan(w, h, shapes[shape][2], format, &texture_plan) ||
            !prepare_texture_sources() || NQ_TextureBuildTable(format, &texture_palette,
                &texture_translation, setting ? 255 : -1, &texture_table)) return 0;
        memset(texture_output, 0xa5, sizeof(texture_output));
        memset(download_words, 0x93, sizeof(download_words));
        if (NQ_TextureConvert(&texture_plan, texture_sources, &texture_table,
                texture_output + 1, sizeof(texture_output) - 1) ||
            NQ_SST_DownloadPack16(&texture_plan, texture_output + 1, texture_plan.bytes,
                download_words, sizeof(download_words)/4, &download_layout)) return 0;
        for (i = maximum; i > 1; i /= 2) --lod;
        n = 0;
        for (level = 0; level < texture_plan.count; ++level) {
            const nq_sst_download_level_t *p = &download_layout.levels[level];
            if (p->word_offset != n || p->rows != h || p->row_words != (w+1)/2 ||
                p->download_offset != (lod+level)*131072UL) return 0;
            for (y = 0; y < h; ++y) for (x = 0; x < (w+1)/2; ++x) {
                uint32_t value = texture_expected((34*x+7*y+13*level)&255U, format, setting ? 255 : -1);
                uint32_t address = ((lod+level)<<17) | (y<<9) | (x<<2);
                if (w > 1) value += 65536UL * texture_expected((34*x+17+7*y+13*level)&255U,
                    format, setting ? 255 : -1);
                if (download_words[n++] != value ||
                    p->download_offset + y*NQ_SST_DOWNLOAD_ROW_STRIDE + 4*x != address ||
                    address >= 0x200000UL) return 0;
            }
            if (w > 1) w /= 2;
            if (h > 1) h /= 2;
        }
        if (n != download_layout.words || download_layout.count != texture_plan.count ||
            memcmp(texture_original, texture_pixels, sizeof(texture_pixels)) || texture_output[0] != 0xa5) return 0;
        for (i = texture_plan.bytes+1; i < sizeof(texture_output); ++i) if (texture_output[i] != 0xa5) return 0;
        for (i = n; i < sizeof(download_words)/4; ++i) if (download_words[i] != 0x93939393UL) return 0;
        for (i = texture_plan.count; i < NQ_TEX_MAX_LEVELS; ++i) {
            const nq_sst_download_level_t *p = &download_layout.levels[i];
            if (p->word_offset || p->row_words || p->rows || p->download_offset) return 0;
        }
        if (capture && ((shape == 0) || (shape == 3 && setting == 0))) {
            if (!capture_download(shape == 3 ? "DNARROW.RAW" : setting ? "D1555.RAW" : "D565.RAW",
                shape == 3 ? "DNARROW.TXT" : setting ? "D1555.TXT" : "D565.TXT")) return 0;
        }
        supplied += texture_plan.count;
        ++count;
    }
    if (NQ_TexturePlan(16,16,4,NQ_TEX_RGB565,&texture_plan) ||
        NQ_SST_DownloadPlan16(&texture_plan,&download_layout)) return 0;
    n = download_layout.words;
    for (setting = 0; setting < 7; ++setting) {
        nq_sst_download_t prior;
        nq_tex_result_t result, wanted = setting < 2 ? NQ_TEX_CAPACITY :
            setting == 2 || setting == 4 || setting == 6 ? NQ_TEX_INVALID : NQ_TEX_OVERLAP;
        memset(download_words, 0x6d, sizeof(download_words));
        memset(&download_layout, 0x6d, sizeof(download_layout)); prior = download_layout;
        if (setting == 2) ++texture_plan.levels[3].bytes;
        result = NQ_SST_DownloadPack16(&texture_plan,
            setting == 6 ? (const uint8_t *)(UINTPTR_MAX-3U) :
                setting == 3 ? (const uint8_t *)download_words : texture_output,
            setting == 0 ? texture_plan.bytes-1 : sizeof(texture_output),
            setting == 4 ? (uint32_t *)((uint8_t *)download_words+1) : download_words,
            setting == 1 ? n-1 : sizeof(download_words)/4,
            setting == 5 ? (nq_sst_download_t *)download_words : &download_layout);
        if (setting == 2) --texture_plan.levels[3].bytes;
        if (result != wanted || memcmp(&prior, &download_layout, sizeof(prior))) return 0;
        for (i = 0; i < sizeof(download_words)/4; ++i) if (download_words[i] != 0x6d6d6d6dUL) return 0;
    }
    printf("DOWNLOAD_PREP=PASS CASES=%lu SUPPLIED_LEVELS=%lu\n", (unsigned long)count, (unsigned long)supplied);
    puts("DOWNLOAD_PREFLIGHT=PASS OUTPUT_UNCHANGED=7");
    puts("DOWNLOAD_DEVICE_WRITES=DISABLED");
    if (capture) puts("DOWNLOAD_CAPTURES=3 PAYLOAD_AND_PLAN=PASS");
    return 1;
}

static int storage_preparation_test(int capture)
{
    static const uint8_t oracle_lod_units_log2[4][9] = {
        {14U,12U,10U,8U,6U,4U,2U,0U,0U},
        {13U,11U,9U,7U,5U,3U,1U,0U,0U},
        {12U,10U,8U,6U,4U,2U,1U,0U,0U},
        {11U,9U,7U,5U,3U,2U,1U,0U,0U}
    };
    nq_sst_storage_t storage, prior_storage;
    nq_sst_placement_t placed, prior_placed;
    nq_tex_plan_t saved;
    uint32_t w,h,f,n,i,maximum,available,first,aspect,total,prefix,capacity,setting;
    uint32_t count = 0, wider = 0;
    FILE *file = capture ? fopen("NQSTORE.TXT", "wb") : NULL;
    if (capture && !file) return 0;
    for (w=1; w<=256; w*=2) for (h=1; h<=256; h*=2) {
        if (w>8*h || h>8*w) continue;
        maximum=w>h?w:h; available=1; first=8;
        for (i=maximum; i>1; i/=2) {++available; --first;}
        aspect=0;
        for (i=(w>h?w/h:h/w); i>1; i>>=1) ++aspect;
        for (f=NQ_TEX_RGB565; f<=NQ_TEX_ARGB1555; ++f) for (n=1; n<=available; ++n) {
            if (NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&texture_plan)) goto failed;
            if (NQ_SST_StoragePlan16(&texture_plan,&storage)) goto failed;
            prefix=0;
            for (i=0;i<first;++i) prefix+=8U<<oracle_lod_units_log2[aspect][i];
            if (storage.count!=n || storage.first_lod!=first || storage.last_lod!=first+n-1 ||
                storage.prefix_bytes!=prefix) goto failed;
            total=0;
            for (i=0; i<n; ++i) {
                uint32_t bytes=8U<<oracle_lod_units_log2[aspect][first+i];
                if (storage.levels[i].offset!=total || storage.levels[i].bytes!=bytes) goto failed;
                total+=bytes;
            }
            if (storage.bytes!=total) goto failed;
            for (i=n; i<NQ_TEX_MAX_LEVELS; ++i)
                if (storage.levels[i].offset || storage.levels[i].bytes) goto failed;
            if (file) {
                if (fprintf(file,"CASE=%lu FORMAT=%lu WIDTH=%lu HEIGHT=%lu COUNT=%lu FIRST=%lu LAST=%lu BYTES=%lu PREFIX=%lu\r\n",
                    (unsigned long)count,(unsigned long)f,(unsigned long)w,(unsigned long)h,
                    (unsigned long)n,(unsigned long)first,(unsigned long)(first+n-1),
                    (unsigned long)total,(unsigned long)prefix)<0) goto failed;
                for (i=0; i<n; ++i)
                    if (fprintf(file,"LEVEL=%lu OFFSET=%lu BYTES=%lu\r\n",(unsigned long)i,
                        (unsigned long)storage.levels[i].offset,(unsigned long)storage.levels[i].bytes)<0) goto failed;
            }
            for (capacity=0x100000; capacity<=0x200000; capacity*=2) {
                uint32_t starts[7]={0,8,capacity-total,capacity-total+8,capacity,capacity+8,0xfffffff8UL};
                for (i=0; i<7; ++i) {
                    if (i<3) {
                        if (NQ_SST_PlaceTexture16(&texture_plan,starts[i],capacity,&placed) ||
                            placed.begin!=starts[i] || placed.end!=starts[i]+total ||
                            placed.virtual_base_bytes!=(int32_t)starts[i]-(int32_t)prefix) goto failed;
                        if (file && i!=1 && fprintf(file,"CAPACITY=%lu BEGIN=%lu END=%lu VIRTUAL_BASE_BYTES=%ld\r\n",
                            (unsigned long)capacity,(unsigned long)placed.begin,(unsigned long)placed.end,
                            (long)placed.virtual_base_bytes)<0) goto failed;
                    } else {
                        prior_placed=placed;
                        if (NQ_SST_PlaceTexture16(&texture_plan,starts[i],capacity,&placed)!=NQ_TEX_CAPACITY ||
                            memcmp(&placed,&prior_placed,sizeof(placed))) goto failed;
                    }
                }
            }
            if(w>2U*h || h>2U*w) ++wider;
            ++count;
        }
    }
    if (NQ_TexturePlan(16,8,5,NQ_TEX_RGB565,&texture_plan)) goto failed;
    saved=texture_plan;
    for (setting=0; setting<6; ++setting) {
        nq_tex_result_t result, wanted=setting==3 || setting==4 ? NQ_TEX_OVERLAP : NQ_TEX_INVALID;
        memset(&storage,0x6d,sizeof(storage)); prior_storage=storage;
        memset(&placed,0x93,sizeof(placed)); prior_placed=placed;
        if (setting==1) ++texture_plan.levels[4].bytes;
        if (setting<4)
            result=NQ_SST_StoragePlan16(setting==0 ? NULL : setting==2 ?
                (const nq_tex_plan_t *)(UINTPTR_MAX-7U) : &texture_plan,
                setting==3 ? (nq_sst_storage_t *)&texture_plan : &storage);
        else result=NQ_SST_PlaceTexture16(&texture_plan,0,setting==5 ? 0x400000 : 0x100000,
            setting==4 ? (nq_sst_placement_t *)&texture_plan : &placed);
        if (setting==1) --texture_plan.levels[4].bytes;
        if (result!=wanted || memcmp(&texture_plan,&saved,sizeof(saved)) ||
            memcmp(&storage,&prior_storage,sizeof(storage)) || memcmp(&placed,&prior_placed,sizeof(placed))) goto failed;
    }
    if (file && fclose(file)) return 0;
    printf("STORAGE_PREP=PASS CASES=%lu WIDER_ACCEPTED=%lu\n",(unsigned long)count,(unsigned long)wider);
    puts("STORAGE_PLACEMENT=PASS BANKS=2 STARTS=7");
    puts("STORAGE_PREFLIGHT=PASS OUTPUT_UNCHANGED=6");
    puts("STORAGE_DEVICE_WRITES=DISABLED BASE_REGISTER_ENCODING=NONE");
    if (capture) puts("STORAGE_CAPTURE=PASS CASES=590 FILE=NQSTORE.TXT");
    return count==590 && wider==324;
failed:
    if (file) fclose(file);
    return 0;
}

/* CPU encoding only. Bank sizes are synthetic inputs, never device detection. */
static int base_preparation_test(int round)
{
    static const uint8_t oracle_lod_units_log2[4][9] = {
        {14U,12U,10U,8U,6U,4U,2U,0U,0U},
        {13U,11U,9U,7U,5U,3U,1U,0U,0U},
        {12U,10U,8U,6U,4U,2U,1U,0U,0U},
        {11U,9U,7U,5U,3U,2U,1U,0U,0U}
    };
    uint32_t w,h,n,f,i,maximum,available,first,capacity,cases=0,wider=0,placements=0;
    uint32_t word,aspect,prefix,total,setting;
    nq_tex_plan_t saved;
    FILE *file=round==4?fopen("NQBASE.TXT","wb"):0;
    if (round==4 && !file) return 0;
    for (w=1;w<=256;w*=2) for (h=1;h<=256;h*=2) {
        if (w>8*h || h>8*w) continue;
        maximum=w>h?w:h; available=1; first=8;
        for (i=maximum;i>1;i/=2) { ++available; --first; }
        aspect=0;
        for (i=(w>h?w/h:h/w);i>1;i>>=1) ++aspect;
        for (f=NQ_TEX_RGB565;f<=NQ_TEX_ARGB1555;++f) for (n=1;n<=available;++n) {
            if (NQ_TexturePlan(w,h,n,(nq_tex_format_t)f,&texture_plan)) goto failed;
            saved=texture_plan;
            if (!raster_checkpoint("NQBSTEP.TXT",round,cases,0)) goto failed;
            prefix=0;
            for (i=0;i<first;++i) prefix+=8U<<oracle_lod_units_log2[aspect][i];
            total=0;
            for (i=0;i<n;++i) {
                total+=8U<<oracle_lod_units_log2[aspect][first+i];
            }
            for (capacity=0x100000U;capacity<=0x200000U;capacity*=2) {
                uint32_t starts[7]={0,prefix,prefix+8U,capacity-total,capacity-total+8U,capacity,0xfffffff8U};
                for (i=0;i<7U;++i) {
                    nq_tex_result_t expected=i>=4?NQ_TEX_CAPACITY:
                        starts[i]<prefix?NQ_TEX_INVALID:NQ_TEX_OK;
                    nq_tex_result_t result;
                    word=0x93a56d7bU;
                    result=NQ_SST_TextureBase16(&texture_plan,starts[i],capacity,&word);
                    if (result!=expected || (result?word!=0x93a56d7bU:
                        word>=0x40000U || word*8U+prefix!=starts[i]) ||
                        memcmp(&saved,&texture_plan,sizeof(saved))) goto failed;
                    if (file && fprintf(file,"W=%lu H=%lu N=%lu F=%lu CAP=%lu BEGIN=%lu RESULT=%u WORD=%08lx\n",
                        (unsigned long)w,(unsigned long)h,(unsigned long)n,(unsigned long)f,
                        (unsigned long)capacity,(unsigned long)starts[i],(unsigned)result,(unsigned long)word)<0) goto failed;
                    ++placements;
                }
            }
            if (!raster_checkpoint("NQBSTEP.TXT",round,cases,1)) goto failed;
            if(w>2U*h || h>2U*w) ++wider;
            ++cases;
        }
    }
    if (NQ_TexturePlan(16,8,5,NQ_TEX_RGB565,&texture_plan)) goto failed;
    saved=texture_plan;
    for (setting=0;setting<6U;++setting) {
        nq_tex_result_t result,expected=setting==3U?NQ_TEX_OVERLAP:NQ_TEX_INVALID;
        word=0x93a56d7bU;
        if (setting==1U) ++texture_plan.levels[4].bytes;
        result=NQ_SST_TextureBase16(setting==0U?0:setting==2U?
            (const nq_tex_plan_t *)(UINTPTR_MAX-7U):&texture_plan,
            setting==5U?1U:0U,setting==4U?0x400000U:0x100000U,
            setting==3U?(uint32_t *)&texture_plan:&word);
        if (setting==1U) --texture_plan.levels[4].bytes;
        if (result!=expected || word!=0x93a56d7bU || memcmp(&saved,&texture_plan,sizeof(saved))) goto failed;
    }
    if (file && fclose(file)) return 0;
    file=0;
    if (cases!=590U || wider!=324U || placements!=8260U ||
        !raster_checkpoint("NQBSTEP.TXT",round,cases-1U,2)) return 0;
    puts("BASE_PREP=PASS CASES=590 WIDER_ACCEPTED=324 PLACEMENTS=8260");
    puts("BASE_PREFLIGHT=PASS OUTPUT_UNCHANGED=6");
    puts("BASE_DEVICE_WRITES=DISABLED TMU_SAMPLING=NONE");
    if (round==4) puts("BASE_CAPTURE=PASS CASES=590 FILE=NQBASE.TXT");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}

/* Deliberate incompatible calls must never reach any transport callback. */
static int depthstate_no_read(void *context,uint32_t reg,uint32_t *value)
{
    (void)reg;(void)value;++*(uint32_t *)context;return -1;
}
static int depthstate_no_write(void *context,uint32_t reg,uint32_t value)
{
    (void)reg;(void)value;++*(uint32_t *)context;return -1;
}
static int depthstate_no_delay(void *context,uint32_t us)
{
    (void)us;++*(uint32_t *)context;return -1;
}
static int depthstate_reject(nq_sst_device_t *d,nq_sst_depth_t test,uint32_t *count)
{
    const nq_sst_point_t v[3]={{128,128},{896,128},{128,896}};
    const uint32_t z[3]={1234,1234,1234},w[3]={0x20000000U,0x20000000U,0x20000000U};
    const uint32_t rgb[3]={0x0000ffU,0x0000ffU,0x0000ffU};
    nq_sst_device_t saved=*d;
    uint32_t attempts=0,first=d->depth_encoding==NQ_SST_DEPTH_ENCODING_Z?4U:0U,i;
    int ok=d->depth_ready && (d->depth_encoding==NQ_SST_DEPTH_ENCODING_Z ||
                             d->depth_encoding==NQ_SST_DEPTH_ENCODING_W);
    *count=0;
    d->io.context=&attempts;d->io.read32=depthstate_no_read;d->io.write32=depthstate_no_write;
    d->io.pci_read32=depthstate_no_read;d->io.pci_write32=depthstate_no_write;d->io.delay_us=depthstate_no_delay;
    ok=ok && !NQ_SST_SelectDrawBuffer(d,saved.draw_buffer==NQ_SST_BUFFER_FRONT?NQ_SST_BUFFER_BACK:NQ_SST_BUFFER_FRONT);
    for (i=first;i<(first?6U:4U);++i) {
        nq_sst_result_t result;
        switch (i) {
        case 0: result=NQ_SST_TriangleFlat(d,v,0x0000ffU,1234,test);break;
        case 1: result=NQ_SST_TriangleDepth(d,v,z,0x0000ffU,test);break;
        case 2: result=NQ_SST_TriangleGouraud(d,v,z,rgb,test);break;
        case 3: result=NQ_SST_RectDepth(d,8,8,56,56,0x0000ffU,1234,test);break;
        case 4: result=NQ_SST_TriangleW(d,v,w,0x0000ffU,test);break;
        default: result=NQ_SST_TriangleGouraudW(d,v,w,rgb,test);break;
        }
        ok=ok && result==NQ_SST_STATE_ERROR;++*count;
    }
    ok=(!NQ_SST_SelectDrawBuffer(d,saved.draw_buffer)) && ok;
    d->io=saved.io; /* restore even on failure, before caller recovery/shutdown */
    return ok && !attempts && !memcmp(&saved,d,sizeof(saved));
}
static int depthstate_quad(nq_sst_device_t *d,int w,uint32_t lo,uint32_t hi,
    uint32_t rgb,uint32_t value,nq_sst_depth_t test)
{
    const nq_sst_point_t points[4]={{(int32_t)lo*16,(int32_t)lo*16},{(int32_t)hi*16,(int32_t)lo*16},
        {(int32_t)lo*16,(int32_t)hi*16},{(int32_t)hi*16,(int32_t)hi*16}};
    const uint32_t values[3]={value,value,value},colors[3]={rgb,rgb,rgb};
    uint32_t i;
    for (i=0;i<2U;++i) {
        nq_sst_point_t v[3]={points[i],points[i+1U],points[i+2U]};
        if (w?NQ_SST_TriangleGouraudW(d,v,values,colors,test):NQ_SST_TriangleGouraud(d,v,values,colors,test)) return 0;
    }
    return 1;
}
static uint16_t depthstate_expected(uint32_t c,uint32_t phase,uint32_t plane,uint32_t x,uint32_t y)
{
    int large=x>=8U && x<56U && y>=8U && y<56U;
    int medium=x>=16U && x<48U && y>=16U && y<48U;
    int small=x>=24U && x<40U && y>=24U && y<40U;
    if (plane==2U) return 0x8518U;
    if (!plane) return phase && small?0xffe0U:medium?0x07e0U:large?0xf800U:0x220cU;
    if (phase && small) return (c&1U)?2345U:8192U;
    if (!phase && large) return (c&1U)?4096U:1234U;
    return c>=2U?0U:65535U;
}
static int depthstate_test(nq_sst_dos_t *dos,nq_sst_device_t *d,int round)
{
    nq_sst_buffer_t target=(round&1)?NQ_SST_BUFFER_BACK:NQ_SST_BUFFER_FRONT;
    nq_sst_buffer_t other=(round&1)?NQ_SST_BUFFER_FRONT:NQ_SST_BUFFER_BACK;
    uint32_t c,phase,plane,x,y,i,pair,count;
    uint16_t row[64];FILE *file=0;
    nq_sst_result_t result=NQ_SST_Mode640(d);
    printf("MODE640=%u STATE=%u\n",(unsigned)result,(unsigned)d->state);
    if (result || d->depth_ready || d->depth_encoding!=NQ_SST_DEPTH_ENCODING_UNSET) return 0;
    printf("DEPTH_STATE_DRAW_BUFFER=%u\n",(unsigned)target);
    for (c=0;c<4U;++c) {
        int first_w=(int)(c&1U);
        nq_sst_depth_t test=c>=2U?NQ_SST_DEPTH_GEQUAL:NQ_SST_DEPTH_LEQUAL;
        if (!raster_checkpoint("NQSSTEP.TXT",round,c,0) ||
            NQ_SST_SelectDrawBuffer(d,other) || NQ_SST_FillRect(d,0,0,640,480,0x80a0c0U) ||
            NQ_SST_SelectDrawBuffer(d,target) || NQ_SST_FillRect(d,0,0,640,480,0x204060U) ||
            NQ_SST_ClearDepth(d,c>=2U?0U:65535U) || !d->depth_ready ||
            d->depth_encoding!=NQ_SST_DEPTH_ENCODING_UNSET ||
            !depthstate_quad(d,first_w,8,56,0xff0000U,first_w?0x20000000U:1234U,test) ||
            !depthstate_quad(d,!first_w,16,48,0x00ff00U,first_w?2345U:0x10000000U,NQ_SST_DEPTH_OFF)) return 0;
        for (phase=0;phase<2U;++phase) {
            int w=first_w^(int)phase;
            if (phase && (NQ_SST_ClearDepth(d,c>=2U?0U:65535U) || !d->depth_ready ||
                d->depth_encoding!=NQ_SST_DEPTH_ENCODING_UNSET ||
                !depthstate_quad(d,w,24,40,0xffff00U,w?0x10000000U:2345U,test))) return 0;
            if (d->depth_encoding!=(w?NQ_SST_DEPTH_ENCODING_W:NQ_SST_DEPTH_ENCODING_Z) ||
                !depthstate_reject(d,test,&count) || count!=(w?4U:2U) ||
                !raster_checkpoint("NQSSTEP.TXT",round,c,phase*4U+1U)) return 0;
            for (plane=0;plane<3U;++plane) {
                if (NQ_SST_SelectReadBuffer(d,plane==2U?other:plane?NQ_SST_BUFFER_DEPTH:target)) return 0;
                if (round==4) {
                    char name[]="NQS00C.RAW";
                    name[3]=(char)('0'+c);name[4]=(char)('0'+phase);
                    name[5]=plane==2U?'O':plane?'D':'C';
                    file=fopen(name,"wb");if (!file) return 0;
                }
                for (y=0;y<64U;++y) {
                    for (x=0;x<64U;x+=2U) {
                        if (NQ_SST_DOS_ReadLFB32(dos,y*2048U+x*2U,&pair)) goto failed;
                        row[x]=(uint16_t)pair;row[x+1U]=(uint16_t)(pair>>16);
                        for (i=0;i<2U;++i) if (row[x+i]!=depthstate_expected(c,phase,plane,x+i,y)) {
                            printf("DEPTH_STATE_MISMATCH CASE=%lu PHASE=%lu PLANE=%lu X=%lu Y=%lu VALUE=%04x EXPECT=%04x\n",
                                (unsigned long)c,(unsigned long)phase,(unsigned long)plane,(unsigned long)(x+i),(unsigned long)y,
                                row[x+i],depthstate_expected(c,phase,plane,x+i,y));goto failed;
                        }
                    }
                    if (file && fwrite(row,sizeof(row),1,file)!=1) goto failed;
                }
                if (file && fclose(file)) return 0;
                file=0;
                if (!raster_checkpoint("NQSSTEP.TXT",round,c,phase*4U+plane+2U)) return 0;
            }
            printf("DEPTH_STATE_CASE=%lu PHASE=%lu ENCODING=%s COMPARE=%s REJECTED=%lu NO_IO=1 UNCHANGED=1 GPU_PLANES=3 PASS\n",
                (unsigned long)c,(unsigned long)phase,w?"W":"Z",c>=2U?"GEQUAL":"LEQUAL",(unsigned long)count);
            if (fflush(stdout)) return 0;
        }
    }
    puts("DEPTH_STATE=PASS CASES=4 PHASES=2 CLEAR_REBINDS=8 PLANE_PIXELS=4096");
    if (round==4) puts("DEPTH_STATE_CAPTURES=24 BYTES_EACH=8192");
    return 1;
failed:
    if (file) fclose(file);
    return 0;
}
static int depthstate_with_environment(nq_sst_dos_t *dos,nq_sst_device_t *d,int round)
{
    uint16_t original,active,rendered,rejected,restored;
    uint32_t p,r,count,pair;int ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    active=(uint16_t)((original&~0x0f00U)|0x0200U|((round&3)<<10));
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    ok=depthstate_test(dos,d,round);
    __asm__ volatile("fnstcw %0":"=m"(rendered)::"memory");
    ok=ok && active==rendered;
    for (p=0;ok && p<3U;++p) for (r=0;ok && r<4U;++r) {
        uint32_t pc=p?p+1U:0U;
        active=(uint16_t)((original&~0x0f00U)|(pc<<8)|(r<<10));
        __asm__ volatile("fldcw %0"::"m"(active):"memory");
        ok=!NQ_SST_RectDepth(d,0,0,1,1,0x204060U,0,NQ_SST_DEPTH_GEQUAL);
        __asm__ volatile("fnstcw %0":"=m"(rendered)::"memory");
        ok=ok && depthstate_reject(d,NQ_SST_DEPTH_GEQUAL,&count) && count==2U;
        __asm__ volatile("fnstcw %0":"=m"(rejected)::"memory");
        ok=ok && active==rendered && active==rejected;
        printf("DEPTH_STATE_ENV=PC%lu RC%lu ACTIVE=%04x RENDER=%04x REJECT=%04x REJECTED=2 NO_IO=1 %s\n",
            (unsigned long)pc,(unsigned long)r,active,rendered,rejected,ok?"PASS":"FAIL");
    }
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=ok && original==restored && !NQ_SST_SelectReadBuffer(d,d->draw_buffer) &&
        !NQ_SST_DOS_ReadLFB32(dos,0,&pair) && pair==0x220c220cU;
    printf("DEPTH_STATE_X87=%s IN=%04x OUT=%04x ENVIRONMENTS=12\n",ok?"PASS":"FAIL",original,restored);
    return ok;
}

static nq_sst_allocation_t arena_slots[64],arena_prior_slots[64],arena_other_slots[2];
static const uint32_t arena_requests[8][4]={
    {256,256,9,NQ_TEX_RGB565},{128,64,4,NQ_TEX_RGB565},
    {1,1,1,NQ_TEX_RGB565},{256,128,1,NQ_TEX_ARGB1555},
    {64,128,8,NQ_TEX_ARGB1555},{16,4,1,NQ_TEX_RGB565},
    {16,16,5,NQ_TEX_INDEX8},{64,8,4,NQ_TEX_RGB565}
};

static int arena_stream(int round)
{
    char name[]="NQAR0.TXT";
    FILE *file;
    uint32_t setting,step,accepted=0,invalid=0,capacity=0,resets=0,stale=0;
    name[4]=(char)('0'+round);file=fopen(name,"wb");if (!file) return 0;
    if (sizeof(nq_sst_arena_t)!=28U || sizeof(nq_sst_handle_t)!=12U || sizeof(nq_sst_allocation_t)!=12U) goto failed;
    for (setting=0;setting<4U;++setting) {
        nq_sst_arena_t arena={0},before;
        nq_sst_handle_t handle,unchanged,first={0},old={0};
        nq_sst_allocation_t allocation;
        nq_tex_plan_t plan;
        uint32_t bank=setting<2U?0x100000U:0x200000U,limit=(setting&1U)?64U:4U;
        uint32_t seed=0x413486U+setting*99U,has_old=0;
        if (NQ_SST_ArenaInit(&arena,arena_slots,limit,bank) ||
            fprintf(file,"SETTING=%lu BANK=%lu SLOTS=%lu\n",(unsigned long)setting,(unsigned long)bank,(unsigned long)limit)<0) goto failed;
        for (step=0;step<512U;++step) {
            uint32_t request,index=UINT32_MAX,begin=0,end=0,base=0;
            nq_tex_result_t result;
            seed=seed*1664525U+1013904223U;request=(seed>>16)&7U;
            if (!raster_checkpoint("NQASTEP.TXT",round,setting,step) ||
                NQ_TexturePlan(arena_requests[request][0],arena_requests[request][1],arena_requests[request][2],
                    (nq_tex_format_t)arena_requests[request][3],&plan)) goto failed;
            before=arena;memcpy(arena_prior_slots,arena_slots,sizeof(arena_slots));
            handle.owner=0;handle.generation=0xa5a5a5a5U;handle.index=0x5a5a5a5aU;unchanged=handle;
            result=NQ_SST_ArenaReserve(&arena,&plan,&handle);
            if (!result) {
                if (request==6U || handle.owner!=&arena || handle.generation!=arena.generation ||
                    handle.index!=before.count || NQ_SST_ArenaResolve(&arena,&handle,&allocation) ||
                    allocation.begin<before.cursor || allocation.end!=arena.cursor || allocation.end>bank ||
                    arena.count!=before.count+1U ||
                    memcmp(arena_prior_slots,arena_slots,before.count*sizeof(arena_slots[0]))) goto failed;
                if (!before.count) first=handle;
                if (has_old) {
                    nq_sst_allocation_t sentinel={0x93a56d7bU,0x93a56d7bU,0x93a56d7bU},value=sentinel;
                    if (NQ_SST_ArenaResolve(&arena,&old,&value)!=NQ_TEX_INVALID || memcmp(&value,&sentinel,sizeof(value))) goto failed;
                    ++stale;
                }
                index=handle.index;begin=allocation.begin;end=allocation.end;base=allocation.base_word;++accepted;
            } else {
                if (request==6U?result!=NQ_TEX_INVALID:result!=NQ_TEX_CAPACITY) goto failed;
                if (memcmp(&arena,&before,sizeof(arena)) || memcmp(arena_slots,arena_prior_slots,sizeof(arena_slots)) ||
                    memcmp(&handle,&unchanged,sizeof(handle))) goto failed;
                if (result==NQ_TEX_INVALID) ++invalid;else ++capacity;
            }
            if (fprintf(file,"STEP=%lu REQUEST=%lu RESULT=%u GEN=%lu COUNT=%lu CURSOR=%lu PADDING=%lu INDEX=%lu BEGIN=%lu END=%lu BASE=%lu\n",
                (unsigned long)step,(unsigned long)request,(unsigned)result,(unsigned long)arena.generation,(unsigned long)arena.count,
                (unsigned long)arena.cursor,(unsigned long)arena.padding,(unsigned long)index,(unsigned long)begin,(unsigned long)end,(unsigned long)base)<0) goto failed;
            if (result==NQ_TEX_CAPACITY || step%31U==30U) {
                if (arena.count) {old=first;has_old=1;}
                memcpy(arena_prior_slots,arena_slots,sizeof(arena_slots));
                if (NQ_SST_ArenaReset(&arena) || arena.count || arena.cursor || arena.padding ||
                    memcmp(arena_prior_slots,arena_slots,sizeof(arena_slots))) goto failed;
                ++resets;
                if (fprintf(file,"RESET STEP=%lu GEN=%lu\n",(unsigned long)step,(unsigned long)arena.generation)<0) goto failed;
            }
        }
    }
    if (fclose(file)) return 0;
    if (!raster_checkpoint("NQASTEP.TXT",round,3,512)) return 0;
    printf("ARENA_PREP=PASS REQUESTS=2048 ACCEPTED=%lu INVALID=%lu CAPACITY=%lu RESETS=%lu STALE=%lu\n",
        (unsigned long)accepted,(unsigned long)invalid,(unsigned long)capacity,(unsigned long)resets,(unsigned long)stale);
    puts("ARENA_LAYOUT=OWNER28 HANDLE12 RECORD12");
    printf("ARENA_CAPTURE=%s\n",name);
    return 1;
failed:
    fclose(file);return 0;
}

static int arena_controls(void)
{
    nq_sst_arena_t a={0},b={0},before;
    nq_sst_handle_t h,other,new_handle;
    nq_sst_allocation_t sentinel={0x93a56d7bU,0x93a56d7bU,0x93a56d7bU},value;
    nq_tex_plan_t plan;
    if (NQ_TexturePlan(16,16,5,NQ_TEX_RGB565,&plan) || NQ_SST_ArenaInit(&a,arena_slots,64,0x100000U) ||
        NQ_SST_ArenaInit(&b,arena_other_slots,2,0x100000U) || NQ_SST_ArenaReserve(&a,&plan,&h) ||
        NQ_SST_ArenaReserve(&b,&plan,&other)) return 0;
    value=sentinel;
    if (NQ_SST_ArenaResolve(&b,&h,&value)!=NQ_TEX_INVALID || memcmp(&value,&sentinel,sizeof(value))) return 0;
    if (NQ_SST_ArenaReset(&a) || NQ_SST_ArenaReserve(&a,&plan,&new_handle) || new_handle.index!=h.index ||
        new_handle.generation==h.generation || NQ_SST_ArenaResolve(&a,&h,&value)!=NQ_TEX_INVALID ||
        memcmp(&value,&sentinel,sizeof(value))) return 0;
    before=a;memcpy(arena_prior_slots,arena_slots,sizeof(arena_slots));
    if (NQ_SST_ArenaInit(&a,arena_slots,64,0x100000U)!=NQ_TEX_INVALID || memcmp(&a,&before,sizeof(a))) return 0;
    a.generation=UINT32_MAX;before=a;
    if (NQ_SST_ArenaReset(&a)!=NQ_TEX_INVALID || memcmp(&a,&before,sizeof(a))) return 0;
    other=new_handle;
    if (NQ_SST_ArenaReserve(&a,&plan,(nq_sst_handle_t *)arena_slots)!=NQ_TEX_OVERLAP ||
        NQ_SST_ArenaReserve(&a,0,&new_handle)!=NQ_TEX_INVALID || memcmp(&a,&before,sizeof(a)) ||
        memcmp(arena_prior_slots,arena_slots,sizeof(arena_slots)) || memcmp(&new_handle,&other,sizeof(other))) return 0;
    return 1;
}

static int arena_with_environment(int round)
{
    uint16_t original,active,after,restored;
    uint32_t p,r;int ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    ok=arena_stream(round);
    __asm__ volatile("fnstcw %0":"=m"(after)::"memory");
    ok=ok && after==original;
    for (p=0;ok && p<3U;++p) for (r=0;ok && r<4U;++r) {
        uint32_t pc=p?p+1U:0U;
        active=(uint16_t)((original&~0xf00U)|(pc<<8)|(r<<10));
        __asm__ volatile("fldcw %0"::"m"(active):"memory");
        ok=arena_controls();
        __asm__ volatile("fnstcw %0":"=m"(after)::"memory");
        ok=ok && after==active;
        printf("ARENA_ENV=PC%lu RC%lu ACTIVE=%04x AFTER=%04x CONTROLS=6 %s\n",
            (unsigned long)pc,(unsigned long)r,active,after,ok?"PASS":"FAIL");
    }
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=ok && restored==original;
    printf("ARENA_X87=%s IN=%04x OUT=%04x ENVIRONMENTS=12\n",ok?"PASS":"FAIL",original,restored);
    puts("ARENA_DEVICE_WRITES=DISABLED CAPACITY_DETECTED=0 FENCE_VALIDATED=0");
    return ok;
}

/* Asset-free CPU topology qualification. Large fixtures and reusable scratch
 * are static, never the DOS stack. Alias cases have real backing for the full
 * declared writable span even though preflight must reject them unchanged. */
typedef struct { uint16_t v[2]; uint32_t cachededgeoffset; } bsp_edge_t;
static bsp_edge_t bsp_edges[NQ_BSP_MAX_FACE_EDGES+3U],bsp_prior_edges[NQ_BSP_MAX_FACE_EDGES+3U];
static int32_t bsp_refs[NQ_BSP_MAX_FACE_EDGES+8U],bsp_prior_refs[NQ_BSP_MAX_FACE_EDGES+8U];
static uint16_t bsp_ring[NQ_BSP_MAX_FACE_EDGES],bsp_compact[4][2],bsp_prior_compact[4][2];
static union { uint32_t alignment; nq_bsp_triangle_t data[NQ_BSP_MAX_FACE_EDGES+3U]; }
    bsp_triangles,bsp_prior_triangles;
static union { nq_bsp_topology_t topology; uint32_t backing[4096]; } bsp_owner,bsp_prior_owner;
static nq_bsp_workspace_t bsp_workspace;
static unsigned char bsp_prior_workspace[sizeof(nq_bsp_workspace_t)];
static uint32_t bsp_written;

static int bsp_case(uint32_t id,FILE *file,uint16_t *control_word)
{
    static const uint32_t sizes[8]={3,4,5,8,17,33,65,127};
    nq_bsp_topology_t *t=&bsp_owner.topology;
    nq_bsp_workspace_t *scratch=&bsp_workspace;
    nq_bsp_triangle_t *output=bsp_triangles.data;
    uint32_t *count=&bsp_written;
    uint32_t n=5,rotation=0,reverse=0,first=3,capacity,edge_bytes,ref_bytes,out_bytes,i;
    uint32_t record[8];unsigned char prior_count[sizeof(uint32_t)];
    nq_bsp_result_t result,wanted=NQ_BSP_OK;
    int scratch_unchanged=0;
    if (id<32U) {n=sizes[id/4U];rotation=(id&2U)?n/2U:0U;reverse=id&1U;}
    else if (id==32U) n=4;
    else if (id==34U) {n=32767;rotation=17009;reverse=1;}
    else if (id>67U) return 0;
    capacity=n-2U;
    edge_bytes=(n+1U)*(uint32_t)sizeof(bsp_edge_t);
    if (edge_bytes<sizeof(nq_bsp_workspace_t)+64U) edge_bytes=sizeof(nq_bsp_workspace_t)+64U;
    ref_bytes=(n+3U)*(uint32_t)sizeof(int32_t);
    if (ref_bytes<sizeof(nq_bsp_workspace_t)) ref_bytes=sizeof(nq_bsp_workspace_t);
    out_bytes=(n+3U)*(uint32_t)sizeof(nq_bsp_triangle_t);
    memset(bsp_edges,0x6d,edge_bytes);memset(bsp_refs,0x59,ref_bytes);
    memset(bsp_triangles.data,0xa7,out_bytes);memset(&bsp_owner,0x37,sizeof(bsp_owner));
    memset(&bsp_workspace,0xd3,sizeof(bsp_workspace));memset(bsp_compact,0x6d,sizeof(bsp_compact));
    for (i=0;i<n;++i) {
        uint32_t j=reverse?(rotation+n-i)%n:(rotation+i)%n;
        bsp_ring[i]=(uint16_t)(65535U-40503U*j);
    }
    for (i=0;i<=n;++i) bsp_edges[i].cachededgeoffset=0xdead0000U+i;
    for (i=0;i<n;++i) {
        uint32_t side=(i+rotation)&1U;
        bsp_edges[i+1U].v[side]=bsp_ring[i];bsp_edges[i+1U].v[1U-side]=bsp_ring[(i+1U)%n];
        bsp_refs[3U+i]=side?-(int32_t)(i+1U):(int32_t)(i+1U);
    }
    t->edges=bsp_edges;t->edge_count=n+1U;t->edge_stride=sizeof(bsp_edge_t);
    t->surfedges=bsp_refs;t->surfedge_count=n+3U;t->vertex_count=65536U;
    if (id==32U) {
        for (i=0;i<4U;++i) {bsp_ring[i]=(uint16_t)i;bsp_compact[i][0]=(uint16_t)i;
            bsp_compact[i][1]=(uint16_t)((i+1U)%4U);bsp_refs[i]=(int32_t)i;}
        t->edges=bsp_compact;t->edge_count=4;t->edge_stride=4;t->surfedge_count=4;t->vertex_count=4;first=0;
    } else if (id==33U) {
        bsp_edges[0].v[0]=bsp_ring[0];bsp_edges[0].v[1]=bsp_ring[1];bsp_refs[3]=0;
    }
    if (id>=35U) {
        wanted=id==35U?NQ_BSP_CAPACITY:id<55U?NQ_BSP_INVALID:NQ_BSP_OVERLAP;
        scratch_unchanged=id<=38U || id==40U || id>=49U;
        switch (id) {
        case 35: capacity=2;break;
        case 36: first=UINT32_MAX;break;
        case 37: n=2;break;
        case 38: n=32768;break;
        case 39: t->edge_count=5;break;
        case 40: t->surfedge_count=7;break;
        case 41: t->vertex_count=65535;break;
        case 42: bsp_refs[3]=INT32_MIN;break;
        case 43: bsp_refs[3]=INT32_MAX;break;
        case 44: bsp_refs[3]=-6;break;
        case 45: bsp_refs[3]=-bsp_refs[3];break;
        case 46: bsp_edges[1].v[1]=bsp_edges[1].v[0];break;
        case 47: bsp_edges[5].v[1]=123;break;
        case 48: bsp_edges[2].v[0]=bsp_ring[0];bsp_edges[3].v[0]=bsp_ring[0];break;
        case 49: t->edges=0;break;
        case 50: t->surfedges=0;break;
        case 51: t->edge_stride=2;break;
        case 52: t->edge_stride=5;break;
        case 53: t->edge_count=UINT32_MAX;break;
        case 54: t->edge_count=1;t->edge_stride=UINT32_MAX-1U;t->edges=(const void *)(uintptr_t)(UINTPTR_MAX-7U);break;
        case 55: output=(nq_bsp_triangle_t *)t;break;
        case 56: output=(nq_bsp_triangle_t *)bsp_edges;break;
        case 57: output=(nq_bsp_triangle_t *)bsp_refs;break;
        case 58: output=(nq_bsp_triangle_t *)&bsp_workspace;break;
        case 59: count=(uint32_t *)t;break;
        case 60: count=&bsp_edges[5].cachededgeoffset;break;
        case 61: count=(uint32_t *)bsp_triangles.data;break;
        case 62: count=bsp_workspace.seen;break;
        case 63: scratch=(nq_bsp_workspace_t *)bsp_edges;break;
        case 64: scratch=(nq_bsp_workspace_t *)bsp_refs;break;
        case 65: scratch=(nq_bsp_workspace_t *)&bsp_owner;break;
        case 66: output=(nq_bsp_triangle_t *)&bsp_edges[5].cachededgeoffset;break;
        case 67: scratch=(nq_bsp_workspace_t *)&bsp_edges[5].cachededgeoffset;break;
        default: return 0;
        }
    }
    if (id<35U && NQ_BSP_WorkspaceInit(scratch)!=NQ_BSP_OK) return 0;
    bsp_written=0xabcdef12U;
    memcpy(bsp_prior_edges,bsp_edges,edge_bytes);memcpy(bsp_prior_refs,bsp_refs,ref_bytes);
    memcpy(bsp_prior_triangles.data,bsp_triangles.data,out_bytes);bsp_prior_owner=bsp_owner;
    memcpy(bsp_prior_compact,bsp_compact,sizeof(bsp_compact));
    memcpy(bsp_prior_workspace,scratch,sizeof(bsp_prior_workspace));memcpy(prior_count,count,sizeof(prior_count));
    record[0]=id;record[1]=n;record[2]=rotation;record[3]=reverse;record[4]=t->edge_stride;
    result=NQ_BSP_FaceTriangles(t,first,n,scratch,output,capacity,count);
    if (control_word) __asm__ volatile("fnstcw %0":"=m"(*control_word)::"memory");
    if (result!=wanted || memcmp(bsp_prior_edges,bsp_edges,edge_bytes) ||
        memcmp(bsp_prior_refs,bsp_refs,ref_bytes) || memcmp(&bsp_prior_owner,&bsp_owner,sizeof(bsp_owner)) ||
        memcmp(bsp_prior_compact,bsp_compact,sizeof(bsp_compact))) return 0;
    if (!result) {
        if (bsp_written!=n-2U || memcmp(bsp_triangles.data+bsp_written,bsp_prior_triangles.data+bsp_written,
                out_bytes-bsp_written*sizeof(nq_bsp_triangle_t)) ||
            memcmp(scratch->seen,bsp_prior_workspace,sizeof(scratch->seen))) return 0;
        for (i=0;i<bsp_written;++i) if (bsp_triangles.data[i].vertex[0]!=bsp_ring[0] ||
            bsp_triangles.data[i].vertex[1]!=bsp_ring[i+1U] || bsp_triangles.data[i].vertex[2]!=bsp_ring[i+2U]) return 0;
    } else if (bsp_written!=0xabcdef12U || memcmp(prior_count,count,sizeof(prior_count)) ||
        memcmp(bsp_triangles.data,bsp_prior_triangles.data,out_bytes) ||
        (scratch_unchanged && memcmp(scratch,bsp_prior_workspace,sizeof(bsp_prior_workspace)))) return 0;
    record[5]=(uint32_t)result;record[6]=bsp_written;record[7]=result?5U:bsp_written;
    return !file || (fwrite(record,sizeof(uint32_t),8,file)==8U &&
        fwrite(bsp_triangles.data,sizeof(nq_bsp_triangle_t),record[7],file)==record[7]);
}

static int bsp_stream(int round)
{
    char name[]="NQBS0.BIN";
    uint32_t header[9]={68,35,33,33754,sizeof(nq_bsp_topology_t),sizeof(bsp_edge_t),
        sizeof(nq_bsp_triangle_t),sizeof(nq_bsp_workspace_t),sizeof(void *)};
    uint32_t id,accepted=0,invalid=0,capacity=0,overlap=0,triangles=0;
    FILE *file;
    if (sizeof(nq_bsp_topology_t)!=24U || sizeof(bsp_edge_t)!=8U || sizeof(nq_bsp_triangle_t)!=6U ||
        sizeof(nq_bsp_workspace_t)!=12292U || sizeof(void *)!=4U || sizeof(uint32_t)!=4U || sizeof(uint16_t)!=2U ||
        offsetof(bsp_edge_t,cachededgeoffset)!=4U) return 0;
    name[4]=(char)('0'+round);file=fopen(name,"wb");if (!file) return 0;
    if (fwrite("NQBS0002",1,8,file)!=8U || fwrite(header,sizeof(uint32_t),9,file)!=9U) goto failed;
    for (id=0;id<68U;++id) {
        if (!bsp_case(id,file,0)) goto failed;
        if (id<35U) {++accepted;triangles+=bsp_written;}
        else if (id==35U) ++capacity;
        else if (id<55U) ++invalid;
        else ++overlap;
    }
    if (accepted!=35U || invalid!=19U || capacity!=1U || overlap!=13U || triangles!=33754U) goto failed;
    if (fclose(file)) return 0;
    printf("BSP_PREP=PASS CASES=68 ACCEPTED=%lu INVALID=%lu CAPACITY=%lu OVERLAP=%lu TRIANGLES=%lu\n",
        (unsigned long)accepted,(unsigned long)invalid,(unsigned long)capacity,(unsigned long)overlap,(unsigned long)triangles);
    puts("BSP_LAYOUT=TOPOLOGY24 EDGE8 TRIANGLE6 WORKSPACE12292 POINTER4");
    printf("BSP_CAPTURE=%s\n",name);
    return 1;
failed:
    fclose(file);return 0;
}

static int bsp_with_environment(int round)
{
    static const uint32_t controls[6]={0,42,35,66,60,67};
    uint16_t original,stream,active,after[6]={0},restored;
    uint32_t p,r,k;int ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    ok=bsp_stream(round);
    __asm__ volatile("fnstcw %0":"=m"(stream)::"memory");
    ok=ok && original==stream;
    for (p=0;ok && p<3U;++p) for (r=0;ok && r<4U;++r) {
        uint32_t pc=p?p+1U:0U;
        active=(uint16_t)((original&~0xf00U)|(pc<<8)|(r<<10));
        __asm__ volatile("fldcw %0"::"m"(active):"memory");
        for (k=0;ok && k<6U;++k) ok=bsp_case(controls[k],0,&after[k]) && after[k]==active;
        printf("BSP_ENV=PC%lu RC%lu ACTIVE=%04x VALID=%04x INVALID=%04x CAPACITY=%04x OUTPUT_ALIAS=%04x COUNT_ALIAS=%04x WORKSPACE_ALIAS=%04x CONTROLS=6 %s\n",
            (unsigned long)pc,(unsigned long)r,active,after[0],after[1],after[2],after[3],after[4],after[5],ok?"PASS":"FAIL");
    }
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    ok=ok && original==restored;
    printf("BSP_X87=%s IN=%04x STREAM=%04x OUT=%04x ENVIRONMENTS=12\n",ok?"PASS":"FAIL",original,stream,restored);
    puts("BSP_HELPER_DEVICE_WRITES=NONE MODE640_EXECUTED=0 TMU_WRITES=0");
    return ok;
}

static nq_sst_tmu_t tmu_lifecycle;

static int tmu_startup_test(nq_sst_device_t *device, int keep_active)
{
    nq_sst_tmu_config_t config;
    nq_sst_tmu_t local;
    nq_sst_tmu_t *tmu = keep_active ? &tmu_lifecycle : &local;
    nq_sst_result_t validated, started, stopped;
    memset(&local, 0, sizeof(local));
    if (NQ_SST_TMU_ConfigDefault(&config) != NQ_SST_OK) return 0;
    validated = NQ_SST_TMU_ValidateProfile(&device->io, &config);
    printf("TMU_PROFILE=%u\n", (unsigned)validated);
    if (validated != NQ_SST_OK) return 0;
    started = NQ_SST_TMU_Startup(tmu, device, &config, NQ_SST_DEFAULT_READ_BUDGET);
    printf("TMU_STARTUP=%u READY=%d TREX0=%08lx TREX1=%08lx\n", (unsigned)started,
        NQ_SST_TMU_Ready(tmu), (unsigned long)tmu->trex_init0,
        (unsigned long)tmu->trex_init1);
    if (started != NQ_SST_OK || !NQ_SST_TMU_Ready(tmu)) {
        if (tmu->owns_tmu) {
            nq_sst_result_t recovery = NQ_SST_TMU_Shutdown(tmu);
            printf("TMU_RECOVERY=%u\n", (unsigned)recovery);
        }
        return 0;
    }
    {
        nq_sst_tmu_postcheck_t post;
        nq_sst_result_t observed = NQ_SST_TMU_PostCheck(tmu, &post);
        printf("TMU_POSTCHECK=%u PCI_ID=%08lx FBI_REV=%lu FBI_MEMORY_CODE=%lu LINK_OK=%d\n",
            (unsigned)observed, (unsigned long)post.pci_device_id,
            (unsigned long)post.fbi_revision, (unsigned long)post.fbi_memory_code,
            post.link_verified);
        puts("TMU_REVISION=UNOBSERVED TMU_COUNT=UNOBSERVED TMU_BYTES=UNOBSERVED");
        if (observed != NQ_SST_OK) return 0;
    }
    puts("TMU_PHYSICAL_QUALIFICATION=OPEN");
    if (keep_active) return 1;
    stopped = NQ_SST_TMU_Shutdown(tmu);
    printf("TMU_SHUTDOWN=%u READY=%d OWNED=%d\n", (unsigned)stopped,
        NQ_SST_TMU_Ready(tmu), tmu->owns_tmu);
    return stopped == NQ_SST_OK && !NQ_SST_TMU_Ready(tmu);
}

static uint8_t sample_payload[2048];
static uint32_t sample_words[512];
static uint32_t triangle_debug_words[128];
static nq_sst_download_t sample_download;
static nq_sst_arena_t sample_arena;
static nq_sst_allocation_t sample_slots[512];
static nq_sst_handle_t sample_handle;

static uint32_t intensity_pair(uint32_t intensity)
{
    uint32_t pixel = ((intensity >> 3) << 11) |
                     ((intensity >> 2) << 5) | (intensity >> 3);
    return pixel | (pixel << 16);
}

static int intensity_sampling_test(nq_sst_dos_t *dos, nq_sst_device_t *device)
{
    static const uint32_t shapes[][3] = {
        {1,1,1}, {2,2,1}, {4,4,1}, {8,8,1}, {16,8,1}, {8,16,1},
        {8,1,1}, {1,8,1}, {4,1,1}, {1,4,1}, {32,4,1}, {4,32,1},
        {32,32,1}, {8,8,4}
    };
    nq_sst_upload_io_t io;
    nq_sst_handle_t handle;
    nq_sst_allocation_t allocation;
    nq_sst_storage_t storage;
    nq_sst_sampling_t sampling;
    uint32_t neighbor_base[2];
    uint32_t c, level, x, y, point, pixel, expected, scale, maximum, samples = 0;
    NQ_SST_DOS_UploadIO(dos, &io);
    for (c = 0; c < sizeof(shapes) / sizeof(shapes[0]); ++c) {
        uint32_t width = shapes[c][0], height = shapes[c][1];
        if (NQ_TexturePlan(width, height, shapes[c][2], NQ_TEX_I8, &texture_plan)) return 0;
        for (level = 0; level < texture_plan.count; ++level) {
            const nq_tex_level_t *mip = &texture_plan.levels[level];
            for (y = 0; y < mip->height; ++y) for (x = 0; x < mip->width; ++x)
                sample_payload[mip->offset + y * mip->width + x] =
                    (uint8_t)(32U + x * 37U + y * 53U + level * 17U + c * 11U);
        }
        if (NQ_SST_DownloadPack(&texture_plan, sample_payload, sizeof(sample_payload),
                sample_words, 512U, &sample_download) ||
            NQ_SST_StoragePlan(&texture_plan, &storage) ||
            NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &handle) ||
            NQ_SST_ArenaResolve(&sample_arena, &handle, &allocation) ||
            NQ_SST_UploadTexture(device, &io, &sample_arena, &handle,
                &sample_download, sample_words, 512U, 0x200000U)) return 0;
        printf("I8_UPLOAD CASE=%lu WIDTH=%lu HEIGHT=%lu LEVELS=%lu WORDS=%lu BYTES=%lu BASE=%lu BEGIN=%lu\n",
            (unsigned long)c, (unsigned long)width, (unsigned long)height,
            (unsigned long)texture_plan.count, (unsigned long)sample_download.words,
            (unsigned long)storage.bytes, (unsigned long)allocation.base_word,
            (unsigned long)allocation.begin);
        maximum = width > height ? width : height;
        if (c < 2U) neighbor_base[c] = allocation.base_word;
        for (level = 0; level < texture_plan.count; ++level) {
            const nq_tex_level_t *mip = &texture_plan.levels[level];
            scale = 256U / (maximum >> level);
            if (NQ_SST_SamplingDefault(&sampling, allocation.base_word,
                    sample_download.first_lod + level, 0) ||
                NQ_SST_SamplingSetGeometry(&sampling, width, height) ||
                NQ_SST_SamplingSetFormat(&sampling, NQ_TEX_I8) ||
                NQ_SST_SamplingSetDither(&sampling, 0)) return 0;
            for (point = 0; point < 4U; ++point) {
                x = (point & 1U) ? mip->width - 1U : 0U;
                y = (point & 2U) ? mip->height - 1U : 0U;
                expected = intensity_pair((32U + x * 37U + y * 53U + level * 17U + c * 11U) & 255U);
                if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                        &sampling, 8, 8, 40, 40,
                        ((2U * x + 1U) * scale / 2U) << 18,
                        ((2U * y + 1U) * scale / 2U) << 18) ||
                    NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &pixel)) return 0;
                printf("I8_SAMPLE CASE=%lu LEVEL=%lu POINT=%lu PIXEL=%08lx EXPECTED=%08lx\n",
                    (unsigned long)c, (unsigned long)level, (unsigned long)point,
                    (unsigned long)pixel, (unsigned long)expected);
                if (pixel != expected) return 0;
                ++samples;
                {
                    nq_sst_sampling_t triangle_sampling = sampling;
                    nq_sst_textured_vertex_t triangle[3];
                    uint32_t vertex;
                    const nq_sst_point_t screen[3] = {{128,128},{640,128},{128,640}};
                    for (vertex = 0U; vertex < 3U; ++vertex) {
                        triangle[vertex].screen = screen[vertex];
                        triangle[vertex].s_over_w_14_18 =
                            (int32_t)(((2U * x + 1U) * scale / 2U) << (18U - vertex));
                        triangle[vertex].t_over_w_14_18 =
                            (int32_t)(((2U * y + 1U) * scale / 2U) << (18U - vertex));
                        triangle[vertex].reciprocal_w_2_30 = (1U << 30) >> vertex;
                        triangle[vertex].depth_z = 1000U + vertex * 500U;
                    }
                    if (NQ_SST_SamplingSetPerspective(&triangle_sampling, 1) ||
                        NQ_SST_FillRect(device, 8, 8, 40, 40, 0U) ||
                        NQ_SST_TexturedTriangle(device, &triangle_sampling,
                            triangle, NQ_SST_DEPTH_OFF) ||
                        NQ_SST_Drain(&device->io, NQ_SST_DEFAULT_READ_BUDGET, 0) ||
                        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &pixel)) return 0;
                    printf("I8_TRIANGLE CASE=%lu LEVEL=%lu POINT=%lu PIXEL=%08lx EXPECTED=%08lx VARIED_W=1\n",
                        (unsigned long)c, (unsigned long)level, (unsigned long)point,
                        (unsigned long)pixel, (unsigned long)expected);
                    if (pixel != expected) return 0;
                    ++samples;
                }
            }
        }
        if (c == 1U) {
            if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, 7U, 1) ||
                NQ_SST_SamplingSetGeometry(&sampling, 2U, 2U) ||
                NQ_SST_SamplingSetFormat(&sampling, NQ_TEX_I8) ||
                NQ_SST_SamplingSetDither(&sampling, 0)) return 0;
            /* Half-weight S, then half-weight T with an integer result at
             * each stage: rows 43/80 -> 61 and 96/133 -> 114, then 87.
             * A single final average (88) is a different rounding model. */
            expected = intensity_pair(((43U + 80U) / 2U + (96U + 133U) / 2U) / 2U);
            for (point = 0; point < 2U; ++point) {
                sampling.tLOD = point ? 7U << 8 : 0x71cU;
                sampling.dsdy = point ? 512U << 18 : 0U;
                sampling.textureMode = (sampling.textureMode & ~6U) | (point ? 2U : 4U);
                if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                        &sampling, 8, 8, 40, 40, 128U << 18, 128U << 18) ||
                    NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &pixel)) return 0;
                printf("I8_BILINEAR FILTER=%s PIXEL=%08lx EXPECTED=%08lx TLOD=%08lx DS_DY=%08lx FILTER_BITS=%lu\n",
                    point ? "MIN" : "MAG", (unsigned long)pixel, (unsigned long)expected,
                    (unsigned long)sampling.tLOD, (unsigned long)sampling.dsdy,
                    (unsigned long)(sampling.textureMode & 6U));
                if (pixel != expected) return 0;
                ++samples;
            }
        }
    }
    for (c = 0U; c < 2U; ++c) {
        if (NQ_SST_SamplingDefault(&sampling, neighbor_base[c], 8U - c, 0) ||
            NQ_SST_SamplingSetFormat(&sampling, NQ_TEX_I8) ||
            NQ_SST_SamplingSetDither(&sampling, 0) ||
            NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 8, 8, 40, 40, 64U << 18, 64U << 18) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &pixel)) return 0;
        expected = intensity_pair(32U + c * 11U);
        printf("I8_NEIGHBOR CASE=%lu PIXEL=%08lx EXPECTED=%08lx\n",
            (unsigned long)c, (unsigned long)pixel, (unsigned long)expected);
        if (pixel != expected) return 0;
        ++samples;
    }
    printf("I8_TEXTURES=PASS CASES=14 SAMPLES=%lu\n", (unsigned long)samples);
    return samples == 140U;
}

/* Same screen/depth plane for each pass, deliberately varied W and all six
 * input orders. Uniform 2x2 texels isolate FBI composition from UV filtering. */
static int lightmap_pass_sloped;

static int lightmap_pass_quad(nq_sst_device_t *device,
    const nq_sst_sampling_t *sampling, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t depth, uint32_t permutation,
    const nq_sst_textured_pass_t *pass)
{
    static const uint32_t corners[2][3] = {{0,1,2},{1,2,3}};
    static const uint32_t orders[6][3] = {
        {0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}
    };
    nq_sst_textured_vertex_t vertex[4], triangle[3];
    uint32_t fraction = lightmap_pass_sloped && pass ? 8U : 0U;
    const nq_sst_point_t screen[4] = {
        {(int32_t)(left * 16 + fraction),(int32_t)(top * 16 + fraction)},
        {(int32_t)(right * 16 + fraction),(int32_t)(top * 16 + fraction)},
        {(int32_t)(left * 16 + fraction),(int32_t)(bottom * 16 + fraction)},
        {(int32_t)(right * 16 + fraction),(int32_t)(bottom * 16 + fraction)}
    };
    uint32_t i, t;
    for (i = 0; i < 4U; ++i) {
        uint32_t shift = i % 3U;
        vertex[i].screen = screen[i];
        vertex[i].s_over_w_14_18 = (int32_t)(64U << (18U - shift));
        vertex[i].t_over_w_14_18 = (int32_t)(64U << (18U - shift));
        vertex[i].reciprocal_w_2_30 = (1U << 30) >> shift;
        vertex[i].depth_z = depth;
        /* Global Z plane: base + 4*(x-8) + 2*(y-8). Half-pixel vertices
         * retain integer Z, so the oracle needs no projection tolerance. */
        if (fraction) vertex[i].depth_z +=
            (4U * (uint32_t)screen[i].x + 2U * (uint32_t)screen[i].y) / 16U - 48U;
    }
    for (t = 0; t < 2U; ++t) {
        for (i = 0; i < 3U; ++i)
            triangle[i] = vertex[corners[t][orders[permutation][i]]];
        if (pass ? NQ_SST_TexturedTrianglePass(device, sampling, triangle, pass) :
                   NQ_SST_TexturedTriangle(device, sampling, triangle, NQ_SST_DEPTH_LEQUAL))
            return 0;
    }
    return 1;
}

static int lightmap_pass_sample(nq_sst_dos_t *dos, nq_sst_device_t *device,
    uint32_t c, const char *stage, uint32_t x, uint32_t y,
    nq_sst_buffer_t read_buffer, uint32_t expected_depth)
{
    uint32_t pixel = 0U, depth = 0U, offset = y * 2048U + x * 2U;
    uint32_t depth_step = 0U;
    if (lightmap_pass_sloped && strcmp(stage, "OCCLUDER") &&
        strcmp(stage, "OUTSIDE") && strcmp(stage, "RESTORE")) {
        /* Evaluate the same plane at the two pixel centers. */
        expected_depth += 4U * x + 2U * y - 45U;
        depth_step = 4U;
    }
    if (NQ_SST_SelectReadBuffer(device, read_buffer) ||
        NQ_SST_DOS_ReadLFB32(dos, offset, &pixel) ||
        NQ_SST_SelectReadBuffer(device, NQ_SST_BUFFER_DEPTH) ||
        NQ_SST_DOS_ReadLFB32(dos, offset, &depth) ||
        NQ_SST_SelectReadBuffer(device, device->draw_buffer)) return 0;
    printf("LM_SAMPLE CASE=%lu STAGE=%s PIXEL=%08lx DEPTH=%08lx\n",
        (unsigned long)c, stage, (unsigned long)pixel, (unsigned long)depth);
    /* Pixel values are checked by the independent host blend/dither oracle.
     * The auxiliary plane also has a direct guest-side equality check. */
    return depth == (expected_depth | ((expected_depth + depth_step) << 16));
}

static int lightmap_pass_sampling_test(nq_sst_dos_t *dos, nq_sst_device_t *device)
{
    static const nq_tex_format_t formats[3] = {
        NQ_TEX_RGB565, NQ_TEX_I8, NQ_TEX_ARGB1555
    };
    static const uint32_t intensities[9] = {0,1,63,64,127,128,191,254,255};
    static const uint16_t colors[6] = {0xffff,0x9ceb,0x39e7,0xf800,0x07e0,0x001f};
    static const uint16_t masks[4] = {0x03e0,0xfc1f,0x8000,0x7fff};
    static const char *phases[8] = {
        "PHASE0","PHASE1","PHASE2","PHASE3","PHASE4","PHASE5","PHASE6","PHASE7"
    };
    const nq_sst_textured_pass_t base_pass = {
        NQ_SST_DEPTH_LEQUAL, 1, NQ_SST_TEXTURE_REPLACE
    };
    const nq_sst_textured_pass_t light_pass = {
        NQ_SST_DEPTH_EQUAL, 0, NQ_SST_TEXTURE_MULTIPLY
    };
    const nq_sst_textured_pass_t mask_pass = {
        NQ_SST_DEPTH_EQUAL, 0, NQ_SST_TEXTURE_MASK_REPLACE
    };
    nq_sst_upload_io_t io;
    nq_sst_handle_t handles[3];
    nq_sst_sampling_t sampling[3];
    nq_sst_allocation_t allocation;
    nq_sst_buffer_t original_draw = device->draw_buffer;
    uint32_t c, n, i, p, dither, intensity, base, mask;
    NQ_SST_DOS_UploadIO(dos, &io);
    for (n = 0; n < 3U; ++n) {
        if (NQ_TexturePlan(2, 2, 1, formats[n], &texture_plan) ||
            NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &handles[n]) ||
            NQ_SST_ArenaResolve(&sample_arena, &handles[n], &allocation) ||
            NQ_SST_SamplingDefault(&sampling[n], allocation.base_word, 7U, 0) ||
            NQ_SST_SamplingSetGeometry(&sampling[n], 2U, 2U) ||
            NQ_SST_SamplingSetFormat(&sampling[n], formats[n]) ||
            NQ_SST_SamplingSetPerspective(&sampling[n], 1)) return 0;
    }
    printf("LM_RESOURCES=PASS COUNT=3 DIMENSIONS=2x2 BANK=2M\n");
    for (c = 0; c < 72U; ++c) {
        nq_sst_buffer_t buffer = (nq_sst_buffer_t)((c / 9U) % 2U);
        nq_sst_buffer_t other = buffer == NQ_SST_BUFFER_FRONT ? NQ_SST_BUFFER_BACK : NQ_SST_BUFFER_FRONT;
        uint32_t permutation = c % 6U;
        lightmap_pass_sloped = c >= 36U;
        dither = (c / 18U) % 2U; intensity = intensities[c % 9U];
        base = colors[c % 6U]; mask = masks[c % 4U];
        printf("LM_CASE CASE=%lu BUFFER=%u I8=%lu BASE=%04lx MASK=%04lx DITHER=%lu ORDER=%lu SLOPED=%d UPLOAD=%s\n",
            (unsigned long)c, (unsigned)buffer, (unsigned long)intensity,
            (unsigned long)base, (unsigned long)mask,
            (unsigned long)dither, (unsigned long)permutation, lightmap_pass_sloped,
            c & 1U ? "PLACED" : "ARENA");
        fflush(stdout);
        for (n = 0; n < 3U; ++n) {
            uint32_t value = n == 0U ? base : n == 1U ? intensity : mask;
            if (NQ_TexturePlan(2, 2, 1, formats[n], &texture_plan)) return 0;
            for (i = 0; i < 4U; ++i) {
                if (formats[n] == NQ_TEX_I8) sample_payload[i] = (uint8_t)value;
                else {
                    sample_payload[2U * i] = (uint8_t)value;
                    sample_payload[2U * i + 1U] = (uint8_t)(value >> 8);
                }
            }
            if (NQ_SST_DownloadPack(&texture_plan, sample_payload, sizeof(sample_payload),
                    sample_words, 512U, &sample_download) ||
                NQ_SST_ArenaResolve(&sample_arena, &handles[n], &allocation)) return 0;
            if (c & 1U) {
                if (NQ_SST_UploadPlacedTexture(device, &io, &allocation,
                        &sample_download, sample_words, 512U, 0x200000U)) return 0;
            } else if (NQ_SST_UploadTexture(device, &io, &sample_arena, &handles[n],
                        &sample_download, sample_words, 512U, 0x200000U)) return 0;
            if (NQ_SST_SamplingSetDither(&sampling[n], (int)dither)) return 0;
        }
        if (NQ_SST_SelectDrawBuffer(device, other) ||
            NQ_SST_FillRect(device, 0, 0, 64, 64, 0x00ff00U) ||
            NQ_SST_SelectDrawBuffer(device, buffer) ||
            NQ_SST_FillRect(device, 0, 0, 64, 64, 0U) ||
            NQ_SST_ClearDepth(device, 65535U) ||
            !lightmap_pass_quad(device, &sampling[0], 8, 8, 56, 56, 2000, permutation, &base_pass) ||
            NQ_SST_RectDepth(device, 24, 24, 40, 40, 0x0000ffU, 1000U, NQ_SST_DEPTH_LEQUAL) ||
            !lightmap_pass_quad(device, &sampling[1], 8, 8, 56, 56, 2001, permutation, &light_pass) ||
            !lightmap_pass_sample(dos, device, c, "REJECT_FAR", 44, 16, buffer, 2000) ||
            !lightmap_pass_quad(device, &sampling[1], 8, 8, 56, 56, 1999, permutation, &light_pass) ||
            !lightmap_pass_sample(dos, device, c, "REJECT_NEAR", 44, 16, buffer, 2000) ||
            !lightmap_pass_quad(device, &sampling[1], 8, 8, 56, 56, 2000, permutation, &light_pass) ||
            !lightmap_pass_sample(dos, device, c, "LIT", 44, 16, buffer, 2000) ||
            !lightmap_pass_sample(dos, device, c, "SEAM", 44, 20, buffer, 2000) ||
            !lightmap_pass_sample(dos, device, c, "OCCLUDER", 28, 28, buffer, 1000) ||
            !lightmap_pass_sample(dos, device, c, "OUTSIDE", 4, 4, buffer, 65535)) return 0;
        for (p = 0; p < 8U; ++p)
            if (!lightmap_pass_sample(dos, device, c, phases[p],
                    44U + 2U * (p % 2U), 16U + p / 2U, buffer, 2000)) return 0;
        if (!lightmap_pass_quad(device, &sampling[2], 8, 8, 24, 56, 2000, permutation, &mask_pass) ||
            !lightmap_pass_sample(dos, device, c, "MASK", 16, 16, buffer, 2000) ||
            !lightmap_pass_quad(device, &sampling[0], 48, 8, 56, 56, 1500, permutation, 0) ||
            !lightmap_pass_sample(dos, device, c, "RESTORE", 52, 16, buffer, 1500) ||
            !lightmap_pass_sample(dos, device, c, "OTHER", 44, 16, other, 2000)) return 0;
    }
    if (NQ_SST_SelectDrawBuffer(device, original_draw) ||
        NQ_SST_SelectReadBuffer(device, original_draw)) return 0;
    printf("LM_PASSES=PASS CASES=72 COLOR_PAIRS=1224 DEPTH_PAIRS=1224 DITHER_PHASES=16 SLOPED_CASES=36\n");
    return 1;
}

/* Exercise the spec-sized narrow tails through the real download and sampler
 * path. Every supplied mip has a distinct solid color so LOD/address errors
 * are visible in LFB readback. The two profiles end at 8x1 (8:1) and 4x1
 * (4:1), where SST-1 rev1.61 and MAME differ in their storage footprints. */
static int wide_mip_chain_sampling_test(nq_sst_dos_t *dos,
                                         nq_sst_device_t *device,
                                         uint32_t width, uint32_t height,
                                         uint32_t expected_first_lod,
                                         uint32_t expected_words,
                                         uint32_t expected_storage,
                                         uint32_t expected_begin,
                                         uint32_t expected_base,
                                         uint32_t expected_geometry)
{
    static const uint16_t colors[4] = {0x07e0U, 0x001fU, 0xffffU, 0xffe0U};
    nq_sst_upload_io_t upload_io;
    nq_sst_handle_t handle;
    nq_sst_allocation_t allocation;
    nq_sst_storage_t storage;
    nq_sst_sampling_t sampling;
    nq_sst_result_t uploaded;
    uint32_t level, x, y, offset, lod, pixel, expected;

    if (NQ_TexturePlan(width, height, 4U, NQ_TEX_RGB565, &texture_plan)) return 0;
    for (level = 0; level < 4U; ++level) {
        const nq_tex_level_t *mip = &texture_plan.levels[level];
        for (y = 0; y < mip->height; ++y) for (x = 0; x < mip->width; ++x) {
            offset = mip->offset + (y * mip->width + x) * 2U;
            sample_payload[offset] = (uint8_t)colors[level];
            sample_payload[offset + 1U] = (uint8_t)(colors[level] >> 8);
        }
    }
    if (NQ_SST_DownloadPack16(&texture_plan, sample_payload,
            sizeof(sample_payload), sample_words, 512U, &sample_download) ||
        NQ_SST_StoragePlan16(&texture_plan, &storage) != NQ_TEX_OK ||
        sample_download.first_lod != expected_first_lod ||
        sample_download.words != expected_words ||
        storage.bytes != expected_storage || storage.count != 4U ||
        NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &handle) ||
        NQ_SST_ArenaResolve(&sample_arena, &handle, &allocation)) return 0;
    NQ_SST_DOS_UploadIO(dos, &upload_io);
    uploaded = NQ_SST_UploadTexture(device, &upload_io, &sample_arena, &handle,
        &sample_download, sample_words, 512U, 0x200000U);
    printf("TEXTURE_ASPECT_CHAIN_UPLOAD=%u WIDTH=%lu HEIGHT=%lu WORDS=%lu BASE=%u BEGIN=%lu FIRST=%lu LEVELS=%lu STORAGE=%lu GEOMETRY=%08lx\n",
        (unsigned)uploaded, (unsigned long)width, (unsigned long)height,
        (unsigned long)sample_download.words, allocation.base_word,
        (unsigned long)allocation.begin, (unsigned long)sample_download.first_lod,
        (unsigned long)sample_download.count, (unsigned long)storage.bytes,
        (unsigned long)expected_geometry);
    if (uploaded != NQ_SST_OK || allocation.begin != expected_begin ||
        allocation.base_word != expected_base) return 0;

    for (level = 0; level < sample_download.count; ++level) {
        lod = sample_download.levels[level].download_offset >> 17;
        expected = (uint32_t)colors[level] * 0x00010001UL;
        if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, lod, 0) ||
            NQ_SST_SamplingSetGeometry(&sampling, width, height) ||
            NQ_SST_SamplingSetDither(&sampling, 0) ||
            (sampling.tLOD & NQ_SST_TLOD_GEOMETRY_MASK) != expected_geometry ||
            NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 8U, 8U, 40U, 40U, 0U, 0U) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &pixel)) return 0;
        printf("TEXTURE_ASPECT_CHAIN_SAMPLE WIDTH=%lu HEIGHT=%lu LEVEL=%lu LOD=%lu PIXEL=%08lx EXPECTED=%08lx TLOD=%08lx\n",
            (unsigned long)width, (unsigned long)height,
            (unsigned long)level, (unsigned long)lod,
            (unsigned long)pixel, (unsigned long)expected,
            (unsigned long)sampling.tLOD);
        if (pixel != expected) return 0;
    }
    return 1;
}

static int textured_depth_occlusion_test(nq_sst_dos_t *dos,
                                          nq_sst_device_t *device,
                                          const nq_sst_sampling_t *sampling)
{
    static const nq_sst_point_t far_triangle[3] = {
        {256,64}, {512,64}, {256,256}
    };
    static const uint32_t far_depth[3] = {2000U,2000U,2000U};
    static const nq_sst_point_t overlap_points[3] = {
        {320,64}, {448,64}, {320,192}
    };
    static const uint32_t rejected_depth[3] = {3000U,3000U,3000U};
    const nq_sst_textured_vertex_t foreground[3] = {
        {{320,64}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
        {{448,64}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
        {{320,192}, 88 << 18, 120 << 18, 0x40000000UL, 1000U}
    };
    nq_sst_buffer_t target = device->draw_buffer;
    uint32_t submissions[3], color_overlap, color_far, color_outside;
    uint32_t depth_overlap, depth_far, depth_outside;

    if (NQ_SST_FillRect(device, 0U, 0U, 640U, 480U, 0U) ||
        NQ_SST_ClearDepth(device, 65535U)) return 0;
    submissions[0] = (uint32_t)NQ_SST_TriangleDepth(device, far_triangle,
        far_depth, 0xff0000U, NQ_SST_DEPTH_LEQUAL);
    if (submissions[0] || device->depth_encoding != NQ_SST_DEPTH_ENCODING_Z) return 0;
    submissions[1] = (uint32_t)NQ_SST_TexturedTriangle(device, sampling,
        foreground, NQ_SST_DEPTH_LEQUAL);
    if (submissions[1] || device->depth_encoding != NQ_SST_DEPTH_ENCODING_Z) return 0;
    submissions[2] = (uint32_t)NQ_SST_TriangleDepth(device, overlap_points,
        rejected_depth, 0x0000ffU, NQ_SST_DEPTH_LEQUAL);
    if (submissions[2] || device->depth_encoding != NQ_SST_DEPTH_ENCODING_Z) return 0;

    if (NQ_SST_SelectReadBuffer(device, target) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 22U * 2U, &color_overlap) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 18U * 2U, &color_far) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 34U * 2U, &color_outside) ||
        NQ_SST_SelectReadBuffer(device, NQ_SST_BUFFER_DEPTH) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 22U * 2U, &depth_overlap) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 18U * 2U, &depth_far) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 34U * 2U, &depth_outside) ||
        NQ_SST_SelectReadBuffer(device, target)) return 0;

    printf("TEXTURE_OCCLUSION_SUBMITS=%u,%u,%u\n",
        (unsigned)submissions[0], (unsigned)submissions[1],
        (unsigned)submissions[2]);
    if (color_overlap != 0x00750075UL || color_far != 0xf800f800UL ||
        color_outside != 0x00000000UL || depth_overlap != 0x03e803e8UL ||
        depth_far != 0x07d007d0UL || depth_outside != 0xffffffffUL) {
        printf("TEXTURE_OCCLUSION_MISMATCH COLOR=%08lx,%08lx,%08lx DEPTH=%08lx,%08lx,%08lx\n",
            (unsigned long)color_overlap, (unsigned long)color_far,
            (unsigned long)color_outside, (unsigned long)depth_overlap,
            (unsigned long)depth_far, (unsigned long)depth_outside);
        return 0;
    }
    printf("TEXTURE_OCCLUSION=PASS COMPARE=LEQUAL COLOR_OVERLAP=%08lx COLOR_FAR=%08lx COLOR_OUTSIDE=%08lx DEPTH_OVERLAP=%08lx DEPTH_FAR=%08lx DEPTH_OUTSIDE=%08lx\n",
        (unsigned long)color_overlap, (unsigned long)color_far,
        (unsigned long)color_outside, (unsigned long)depth_overlap,
        (unsigned long)depth_far, (unsigned long)depth_outside);
    return 1;
}

typedef struct {
    nq_sst_io_t original;
    uint32_t register_writes, start_writes, post_start_nops;
    uint32_t injected_status_reads, late_callbacks, status_after_start;
    int start_seen, injected, unexpected;
} texture_fault_trace_t;

typedef struct {
    uint32_t register_writes, start_writes, post_start_nops;
    uint32_t injected_status_reads, late_callbacks;
    int ready;
} texture_fault_record_t;

static texture_fault_record_t texture_fault_record;

/* Forward the real operation, then report an ambiguous status-read failure
 * after the triangle's start command has reached the GPU. */
static int texture_fault_read32(void *context, uint32_t reg, uint32_t *value)
{
    texture_fault_trace_t *trace = (texture_fault_trace_t *)context;
    if (trace->injected) ++trace->late_callbacks;
    if (trace->original.read32(trace->original.context, reg, value)) return -1;
    if (trace->start_seen && !trace->injected) {
        if (reg != 0U) trace->unexpected = 1;
        trace->status_after_start = *value;
        ++trace->injected_status_reads;
        trace->injected = 1;
        return -1;
    }
    return 0;
}

static int texture_fault_write32(void *context, uint32_t reg, uint32_t value)
{
    texture_fault_trace_t *trace = (texture_fault_trace_t *)context;
    if (trace->injected) ++trace->late_callbacks;
    if (trace->original.write32(trace->original.context, reg, value)) return -1;
    if (reg == 0x120U) {
        if (trace->start_seen) ++trace->post_start_nops;
    } else {
        ++trace->register_writes;
        if (reg == 0x080U) {
            ++trace->start_writes;
            trace->start_seen = 1;
        } else if (trace->start_seen) {
            trace->unexpected = 1;
        }
    }
    return 0;
}

static int textured_fault_after_effect_test(nq_sst_device_t *device,
                                             uint32_t texture_base)
{
    static const nq_sst_textured_vertex_t triangle[3] = {
        {{160,160}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
        {{416,160}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
        {{160,416}, 88 << 18, 120 << 18, 0x40000000UL, 1000U}
    };
    nq_sst_sampling_t sampling;
    texture_fault_trace_t trace;
    nq_sst_result_t submitted, rejected;
    if (NQ_SST_SelectReadBuffer(device, device->draw_buffer) ||
        NQ_SST_FillRect(device, 8U, 8U, 32U, 32U, 0U) ||
        NQ_SST_ClearDepth(device, 65535U) ||
        NQ_SST_SamplingDefault(&sampling, texture_base, 4U, 0) ||
        NQ_SST_SamplingSetGeometry(&sampling, 16U, 16U) ||
        NQ_SST_SamplingSetPerspective(&sampling, 1) ||
        NQ_SST_SamplingSetDither(&sampling, 0) ||
        !device->depth_ready ||
        device->depth_encoding != NQ_SST_DEPTH_ENCODING_UNSET) return 0;

    memset(&trace, 0, sizeof(trace));
    trace.original = device->io;
    device->io.context = &trace;
    device->io.read32 = texture_fault_read32;
    device->io.write32 = texture_fault_write32;
    submitted = NQ_SST_TexturedTriangle(device, &sampling, triangle,
                                        NQ_SST_DEPTH_LEQUAL);
    rejected = NQ_SST_TexturedTriangle(device, &sampling, triangle,
                                       NQ_SST_DEPTH_LEQUAL);
    device->io = trace.original;

    if (submitted != NQ_SST_IO_ERROR || rejected != NQ_SST_STATE_ERROR ||
        !trace.start_seen || !trace.injected || trace.unexpected ||
        trace.register_writes != 30U || trace.start_writes != 1U ||
        trace.post_start_nops != 0U || trace.injected_status_reads != 1U ||
        trace.late_callbacks || device->state != NQ_SST_FAULT ||
        device->last_error != NQ_SST_IO_ERROR || device->depth_ready ||
        device->depth_encoding != NQ_SST_DEPTH_ENCODING_UNSET) {
        printf("TEXTURE_FAULT_AFTER_EFFECT_SUBMIT=FAIL RESULT=%u REJECT=%u WRITES=%lu START=%lu NOPS=%lu INJECTED=%lu LATE=%lu STATE=%u ERROR=%u DEPTH_READY=%d ENCODING=%u STATUS=%08lx\n",
            (unsigned)submitted, (unsigned)rejected,
            (unsigned long)trace.register_writes, (unsigned long)trace.start_writes,
            (unsigned long)trace.post_start_nops,
            (unsigned long)trace.injected_status_reads,
            (unsigned long)trace.late_callbacks, (unsigned)device->state,
            (unsigned)device->last_error, device->depth_ready,
            (unsigned)device->depth_encoding,
            (unsigned long)trace.status_after_start);
        return 0;
    }
    texture_fault_record.register_writes = trace.register_writes;
    texture_fault_record.start_writes = trace.start_writes;
    texture_fault_record.post_start_nops = trace.post_start_nops;
    texture_fault_record.injected_status_reads = trace.injected_status_reads;
    texture_fault_record.late_callbacks = trace.late_callbacks;
    texture_fault_record.ready = 1;
    return 1;
}

static int textured_fault_after_effect_capture(nq_sst_dos_t *dos,
                                                nq_sst_device_t *device)
{
    uint32_t pixel = 0;
    int read_ok = NQ_SST_DOS_ReadLFB32(dos, 12U * 2048U + 12U * 2U, &pixel) == NQ_SST_DOS_OK;
    int pass = texture_fault_record.ready && read_ok && pixel == 0xf800f800UL &&
        device->state == NQ_SST_FAULT && device->last_error == NQ_SST_IO_ERROR &&
        !device->depth_ready &&
        device->depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET;
    if (pass) {
        printf("TEXTURE_FAULT_AFTER_EFFECT=PASS STAGE=POST_START_DRAIN_READ REGISTER_WRITES=%lu START_WRITES=%lu POST_START_NOPS=%lu INJECTED_STATUS_READS=%lu LATE_IO=%lu REJECT=STATE_ERROR STATE=FAULT ERROR=IO_ERROR DEPTH_READY=0 ENCODING=UNSET PIXEL=%08lx EXPECTED=f800f800 X=12 Y=12\n",
            (unsigned long)texture_fault_record.register_writes,
            (unsigned long)texture_fault_record.start_writes,
            (unsigned long)texture_fault_record.post_start_nops,
            (unsigned long)texture_fault_record.injected_status_reads,
            (unsigned long)texture_fault_record.late_callbacks,
            (unsigned long)pixel);
        texture_fault_record.ready = 0;
        return 1;
    }
    printf("TEXTURE_FAULT_AFTER_EFFECT_CAPTURE=FAIL READ_OK=%d PIXEL=%08lx EXPECTED=f800f800 READY=%d STATE=%u ERROR=%u DEPTH_READY=%d ENCODING=%u\n",
        read_ok, (unsigned long)pixel, texture_fault_record.ready,
        (unsigned)device->state, (unsigned)device->last_error,
        device->depth_ready, (unsigned)device->depth_encoding);
    return 0;
}

/* Compare uploads with active tLOD bounds that include or exclude the endpoint
 * levels. This is diagnostic evidence for DOSBox-X's model, not silicon
 * qualification, and does not change the production upload policy. */
static int texture_upload_lod_bounds_test(nq_sst_dos_t *dos,
    nq_sst_device_t *device, const nq_sst_upload_io_t *upload_io,
    const nq_sst_allocation_t *allocation,
    const nq_sst_allocation_t *alias_allocation)
{
    static const uint16_t colors[2][5] = {
        {0x07e0U, 0x001fU, 0xffffU, 0xffe0U, 0xf81fU},
        {0x07e0U, 0x001fU, 0xffffU, 0xffe0U, 0x8410U}
    };
    static const uint16_t lod0_markers[2] = {0xf800U, 0x07ffU};
    static const uint32_t lod8_endpoint_tlod = (31U & 0x3fU) | ((32U & 0x3fU) << 6);
    uint32_t original_mode, original_tlod, original_base;
    uint32_t expected_mode, expected_tlod, expected_base;
    uint32_t after_mode, after_tlod, after_base;
    uint32_t case_index, level, x, y, width, height, offset, bounds;
    uint32_t lod4_pixel, lod8_pixel, neighbor_origin, neighbor_sample;
    uint32_t lod4_expected, lod8_expected, lod_min, lod_max;
    int ok = 1;
    nq_sst_sampling_t sampling;
    nq_sst_result_t uploaded;
    const uint32_t texture_mode_reg = 0x300U;
    const uint32_t tlod_reg = 0x304U;
    const uint32_t texbase_reg = 0x30cU;

    if (!dos || !device || !upload_io || !upload_io->mmio_read ||
        !upload_io->mmio_write || !upload_io->drain || !allocation ||
        !alias_allocation || allocation->base_word != 0U ||
        alias_allocation->base_word == allocation->base_word ||
        upload_io->mmio_read(upload_io->context, texture_mode_reg, &original_mode) ||
        upload_io->mmio_read(upload_io->context, tlod_reg, &original_tlod) ||
        upload_io->mmio_read(upload_io->context, texbase_reg, &original_base) ||
        NQ_TexturePlan(16U, 16U, 5U, NQ_TEX_RGB565, &texture_plan))
        return 0;

    for (case_index = 0U; case_index < 2U; ++case_index) {
        if (NQ_TexturePlan(16U, 16U, 5U, NQ_TEX_RGB565, &texture_plan))
            return 0;
        for (level = 0U; level < texture_plan.count; ++level) {
            width = texture_plan.levels[level].width;
            height = texture_plan.levels[level].height;
            for (y = 0U; y < height; ++y) {
                for (x = 0U; x < width; ++x) {
                    uint16_t color = colors[case_index][level];
                    offset = texture_plan.levels[level].offset +
                             (y * width + x) * 2U;
                    if (level == 0U && x == 5U && y == 7U)
                        color = lod0_markers[case_index];
                    sample_payload[offset] = (uint8_t)color;
                    sample_payload[offset + 1U] = (uint8_t)(color >> 8);
                }
            }
        }
        if (NQ_SST_DownloadPack16(&texture_plan, sample_payload,
                texture_plan.bytes, sample_words, 512U, &sample_download))
            return 0;

        /* This chain spans hardware LOD4..8; the second case excludes its
         * endpoints to test whether upload writes honor active bounds. */
        lod_min = case_index == 0U ? 4U : 5U;
        lod_max = case_index == 0U ? 8U : 7U;
        bounds = (lod_min << 2) | (lod_max << 8);
        if (upload_io->drain(upload_io->context) ||
            upload_io->mmio_write(upload_io->context, tlod_reg, bounds) ||
            upload_io->drain(upload_io->context) ||
            upload_io->mmio_read(upload_io->context, texture_mode_reg,
                                 &expected_mode) ||
            upload_io->mmio_read(upload_io->context, tlod_reg,
                                 &expected_tlod) ||
            upload_io->mmio_read(upload_io->context, texbase_reg,
                                 &expected_base))
            return 0;

        uploaded = NQ_SST_UploadTexture(device, upload_io, &sample_arena,
            &sample_handle, &sample_download, sample_words, 512U, 0x200000U);
        if (uploaded != NQ_SST_OK) return 0;
        if (upload_io->mmio_read(upload_io->context, texture_mode_reg,
                                 &after_mode) ||
            upload_io->mmio_read(upload_io->context, tlod_reg, &after_tlod) ||
            upload_io->mmio_read(upload_io->context, texbase_reg, &after_base))
            return 0;

        if (NQ_SST_SamplingDefault(&sampling, allocation->base_word, 4U, 0) ||
            NQ_SST_SamplingSetDither(&sampling, 0) ||
            NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 48U, 8U, 80U, 40U, 80U << 18, 112U << 18) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U,
                                 &lod4_pixel))
            return 0;
        if (NQ_SST_SamplingDefault(&sampling, allocation->base_word, 8U, 0) ||
            NQ_SST_SamplingSetDither(&sampling, 0))
            return 0;
        /* Glide's inclusive LOD-8 endpoint needs LODmin=7.75 and a gradient
         * that selects 8; a pinned min=max=8 is skipped by DOSBox-X. */
        sampling.tLOD = lod8_endpoint_tlod;
        sampling.dsdx = 256U << 18;
        if (
            NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 8U, 8U, 40U, 40U, 0U, 0U) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U,
                                 &lod8_pixel))
            return 0;
        if (NQ_SST_SamplingDefault(&sampling, alias_allocation->base_word,
                4U, 0) || NQ_SST_SamplingSetDither(&sampling, 0) ||
            NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 8U, 8U, 40U, 40U, 0U, 0U) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U,
                                 &neighbor_origin) ||
            NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 48U, 8U, 80U, 40U, 80U << 18, 112U << 18) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U,
                                 &neighbor_sample))
            return 0;

        lod4_expected = (uint32_t)lod0_markers[case_index] |
                        ((uint32_t)lod0_markers[case_index] << 16);
        lod8_expected = (uint32_t)colors[case_index][4] |
                        ((uint32_t)colors[case_index][4] << 16);
        printf("TEXTURE_UPLOAD_TLOD_BOUNDS MIN=%lu MAX=%lu UPLOAD=%u RESTORE=%s BASE_LOD4=%08lx TAIL_LOD8=%08lx NEIGHBOR_ORIGIN=%08lx EXPECTED_NEIGHBOR_ORIGIN=ffe0ffe0 NEIGHBOR_SAMPLE=%08lx EXPECTED_NEIGHBOR_SAMPLE=f800f800\n",
            (unsigned long)lod_min, (unsigned long)lod_max,
            (unsigned)uploaded,
            after_mode == expected_mode && after_tlod == expected_tlod &&
                after_base == expected_base ? "PASS" : "FAIL",
            (unsigned long)lod4_pixel,
            (unsigned long)lod8_pixel,
            (unsigned long)neighbor_origin, (unsigned long)neighbor_sample);
        if (after_mode != expected_mode || after_tlod != expected_tlod ||
            after_base != expected_base ||
            (case_index == 0U &&
                (lod4_pixel != lod4_expected || lod8_pixel != lod8_expected)) ||
            (case_index == 1U &&
                ((lod4_pixel != lod4_expected &&
                  lod4_pixel != ((uint32_t)lod0_markers[0] |
                                 ((uint32_t)lod0_markers[0] << 16))) ||
                 (lod8_pixel != lod8_expected &&
                  lod8_pixel != ((uint32_t)colors[0][4] |
                                 ((uint32_t)colors[0][4] << 16))))) ||
            neighbor_origin != 0xffe0ffe0UL ||
            neighbor_sample != 0xf800f800UL)
            ok = 0;
    }

    if (upload_io->drain(upload_io->context) ||
        upload_io->mmio_write(upload_io->context, texbase_reg, original_base) ||
        upload_io->mmio_write(upload_io->context, tlod_reg, original_tlod) ||
        upload_io->mmio_write(upload_io->context, texture_mode_reg, original_mode) ||
        upload_io->drain(upload_io->context))
        return 0;
    return ok;
}

static int textured_sampling_test(nq_sst_dos_t *dos, nq_sst_device_t *device)
{
    static const uint16_t mip_colors[5] = {
        0x07e0U, 0x001fU, 0xffffU, 0xffe0U, 0xf81fU
    };
    nq_sst_upload_io_t upload_io;
    nq_sst_sampling_t sampling;
    nq_sst_allocation_t allocation;
    nq_sst_result_t uploaded;
    nq_sst_result_t argb_uploaded;
    nq_sst_result_t aspect_uploaded;
    nq_sst_handle_t alias_handle;
    nq_sst_allocation_t alias_allocation;
    nq_sst_handle_t argb_handle;
    nq_sst_allocation_t argb_allocation;
    nq_sst_handle_t aspect_handle;
    nq_sst_allocation_t aspect_allocation;
    uint32_t observed, origin, reload_origin, reload_red, wrap_pixel, clamp_pixel;
    uint32_t triangle_clear, triangle_rect_pixel, triangle_const_pixel;
    uint32_t triangle_var_clear, triangle_pixel;
    uint32_t bilinear_mag_pixel, bilinear_min_pixel;
    uint32_t control_origin, control_red;
    uint32_t seed, lod, s_lod0, t_lod0, i, level, x, y, width, height;
    uint32_t mip_origin, mip_ok, lod8_endpoint_pixel, lod8_storage_pixel;
    uint32_t lod8_sweep_index, lod8_sweep_pixel;
    uint32_t alias_origin, alias_red;
    uint32_t argb_origin, argb_red;
    uint32_t aspect_wide_origin, aspect_wide_sample;
    uint32_t aspect_tall_origin, aspect_tall_sample, aspect_lod;
    static const uint32_t lod8_sweep_gradients[6] = {
        128U, 181U, 192U, 224U, 255U, 256U
    };
    /* tLOD stores unsigned 4.2 LOD values directly: lodmin occupies bits
     * [5:0], while lodmax occupies bits [11:6]. Inputs are already scaled by
     * four; shifting min by two again corrupts its value and can invert the
     * clamp range. */
    static const uint32_t lod_minmax = (31U & 0x3fU) | ((32U & 0x3fU) << 6);
    static const uint32_t lod_sweep_minmax = (28U & 0x3fU) | ((32U & 0x3fU) << 6);
    if (NQ_TexturePlan(16U, 16U, 5U, NQ_TEX_RGB565, &texture_plan)) return 0;
    for (level = 0; level < 5U; ++level) {
        width = texture_plan.levels[level].width;
        height = texture_plan.levels[level].height;
        for (y = 0; y < height; ++y) {
            for (x = 0; x < width; ++x) {
                uint16_t color = mip_colors[level];
                uint32_t offset = texture_plan.levels[level].offset +
                                  (y * width + x) * 2U;
                if (level == 0U && x == 5U && y == 7U) color = 0xf800U;
                if (level == 0U && x == 6U && y == 7U) color = 0x0821U;
                if (level == 0U && x == 5U && y == 8U) color = 0x0021U;
                if (level == 0U && x == 6U && y == 8U) color = 0x0042U;
                if (level == 0U && x == 15U && y == 15U) color = 0xffe0U;
                sample_payload[offset] = (uint8_t)color;
                sample_payload[offset + 1U] = (uint8_t)(color >> 8);
            }
        }
    }
    if (NQ_SST_DownloadPack16(&texture_plan, sample_payload, texture_plan.bytes,
                              sample_words,
                              256U, &sample_download)) return 0;
    memset(&sample_arena, 0, sizeof(sample_arena));
    if (NQ_SST_ArenaInit(&sample_arena, sample_slots, 512U, 0x200000U)) return 0;
    if (NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &sample_handle)) return 0;
    if (NQ_SST_ArenaResolve(&sample_arena, &sample_handle, &allocation)) return 0;
    NQ_SST_DOS_UploadIO(dos, &upload_io);
    uploaded = NQ_SST_UploadTexture(device, &upload_io, &sample_arena, &sample_handle,
                                    &sample_download, sample_words, 256U, 0x200000U);
    printf("TEXTURE_UPLOAD=%u WORDS=%lu BASE=%u ALLOC_BEGIN=%lu CAPACITY=QUALIFIED_2M\n",
        (unsigned)uploaded, (unsigned long)sample_download.words, allocation.base_word,
        (unsigned long)allocation.begin);
    if (uploaded != NQ_SST_OK) return 0;
    /* texBaseAddr is the virtual LOD-0 origin; tLOD selects this 16x16 map at
     * LOD 4. The download aperture slot is not a replacement texture base. */
    lod = sample_download.levels[0].download_offset >> 17;
    s_lod0 = 5U << lod;
    t_lod0 = 7U << lod;
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, lod, 0)) return 0;
    if (NQ_SST_DOS_WriteLFB32(dos, 16U * 2048U + 16U * 2U, 0xf81ff81fUL) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &seed)) return 0;
    printf("TEXTURE_SAMPLE_SEED=%08lx EXPECTED=f81ff81f\n", (unsigned long)seed);
    if (seed != 0xf81ff81fUL) return 0;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &origin)) return 0;
    printf("TEXTURE_SAMPLE_ORIGIN=%08lx EXPECTED=07e007e0 BASE=%u LOD=%lu S=0 T=0\n",
        (unsigned long)origin, sampling.base_word, (unsigned long)lod);
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, s_lod0 << 18, t_lod0 << 18)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &observed)) return 0;
    printf("TEXTURE_SAMPLE=%08lx EXPECTED=f800f800 BASE=%u LOD=%lu S=5 T=7 S_LOD0=%lu T_LOD0=%lu ALLOC_BEGIN=%lu\n",
        (unsigned long)observed, sampling.base_word, (unsigned long)lod,
        (unsigned long)s_lod0, (unsigned long)t_lod0,
        (unsigned long)allocation.begin);
    /* Reload LOD 4 after explicitly programming its sampling layout. */
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U)) return 0;
    for (i = 0; i < 16U; ++i)
        if (NQ_SST_DOS_WriteTMU0Span32(dos,
                sample_download.levels[0].download_offset +
                i * NQ_SST_DOWNLOAD_ROW_STRIDE, sample_words + i * 8U, 8U)) return 0;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &reload_origin)) return 0;
    printf("TEXTURE_SAMPLE_LOD4_RELOAD_ORIGIN=%08lx EXPECTED=07e007e0\n",
        (unsigned long)reload_origin);
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, s_lod0 << 18, t_lod0 << 18)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &reload_red)) return 0;
    printf("TEXTURE_SAMPLE_LOD4_RELOAD=%08lx EXPECTED=f800f800 S=5 T=7\n",
        (unsigned long)reload_red);
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, lod, 0) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 336U << 18, 368U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &wrap_pixel)) return 0;
    printf("TEXTURE_SAMPLE_WRAP=%08lx EXPECTED=f800f800 S=336 T=368\n",
        (unsigned long)wrap_pixel);
    if (NQ_SST_SamplingSetClamp(&sampling, 1, 1) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 512U << 18, 512U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &clamp_pixel)) return 0;
    printf("TEXTURE_SAMPLE_CLAMP=%08lx EXPECTED=ffe0ffe0 S=512 T=512 CLAMP_S=1 CLAMP_T=1\n",
        (unsigned long)clamp_pixel);
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, lod, 1) ||
        NQ_SST_SamplingSetDither(&sampling, 0)) return 0;
    sampling.textureMode &= ~(1U << 1); /* isolate magnification filtering */
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 96U << 18, 128U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &bilinear_mag_pixel)) return 0;
    printf("TEXTURE_SAMPLE_BILINEAR_MAG=%08lx EXPECTED=40214021 S=6 T=8 TLOD=00000410\n",
        (unsigned long)bilinear_mag_pixel);
    sampling.tLOD = 4U << 8; /* LODmin=0, LODmax=4; gradient selects LOD4. */
    sampling.dsdy = 16U << 18;
    sampling.textureMode = (sampling.textureMode & ~(1U << 2)) | (1U << 1);
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 0xff800000UL, 128U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &bilinear_min_pixel)) return 0;
    printf("TEXTURE_SAMPLE_BILINEAR_MIN=%08lx EXPECTED=40214021 S=6 T=8 TLOD=00000400 DS_DY=00400000\n",
        (unsigned long)bilinear_min_pixel);
    mip_ok = 1U;
    for (level = 1U; level < 4U; ++level) {
        uint32_t mip_lod = sample_download.levels[level].download_offset >> 17;
        uint32_t expected = (uint32_t)mip_colors[level] * 0x00010001UL;
        if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, mip_lod, 0)) return 0;
        if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                                8U, 8U, 40U, 40U, 0U, 0U)) return 0;
        if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &mip_origin)) return 0;
        printf("TEXTURE_MIP_LOD=%lu PIXEL=%08lx EXPECTED=%08lx\n",
            (unsigned long)mip_lod, (unsigned long)mip_origin,
            (unsigned long)expected);
        if (mip_origin != expected) mip_ok = 0U;
    }
    lod = sample_download.levels[4].download_offset >> 17;
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, lod, 0)) return 0;
    /* Keep lodmin below 8 so an exact-endpoint LOD sample remains enabled in
     * DOSBox-X, then drive the calculated LOD to 8 with a 14.18 S gradient. */
    sampling.tLOD = lod_minmax;
    sampling.dsdx = 256U << 18;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &lod8_endpoint_pixel)) return 0;
    printf("TEXTURE_MIP_LOD8_ENDPOINT PIXEL=%08lx EXPECTED=f81ff81f STATUS=%s TLOD=%08lx DS_DX=04000000\n",
        (unsigned long)lod8_endpoint_pixel,
        lod8_endpoint_pixel == 0xf81ff81fUL ? "PASS" : "UNQUALIFIED",
        (unsigned long)sampling.tLOD);
    /* Keep LODmin=7 while scanning the 7-to-8 boundary. The gradient values
     * bracket the endpoint without using the DOSBox-X lodmin>=8 skip path. */
    sampling.tLOD = lod_sweep_minmax;
    for (lod8_sweep_index = 0U; lod8_sweep_index < 6U;
            ++lod8_sweep_index) {
        sampling.dsdx = lod8_sweep_gradients[lod8_sweep_index] << 18;
        if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                    &sampling, 8U, 8U, 40U, 40U, 0U, 0U) ||
            NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U,
                    &lod8_sweep_pixel)) return 0;
        printf("TEXTURE_MIP_LOD8_SWEEP DSDX=%lu PIXEL=%08lx TLOD=%08lx\n",
                (unsigned long)lod8_sweep_gradients[lod8_sweep_index],
                (unsigned long)lod8_sweep_pixel,
                (unsigned long)sampling.tLOD);
    }
    /* Read the same physical 1x1 slot through the known-good LOD7 address
     * path: LOD7 begins eight bytes before LOD8 in the packed chain. */
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word + 1U, 7U, 0) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &lod8_storage_pixel)) return 0;
    printf("TEXTURE_MIP_LOD8_STORAGE_ALIAS PIXEL=%08lx EXPECTED=f81ff81f BASE=1 LOD=7\n",
        (unsigned long)lod8_storage_pixel);
    lod = sample_download.levels[0].download_offset >> 17;
    /* Direct LOD-0 control isolates the sampler from virtual LOD placement.
     * Program the same RGB565 words at the canonical LOD-0 download rows. */
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, 0U, 0)) return 0;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U)) return 0;
    for (i = 0; i < 16U; ++i)
        if (NQ_SST_DOS_WriteTMU0Span32(dos, i * NQ_SST_DOWNLOAD_ROW_STRIDE,
                                       sample_words + i * 8U, 8U)) return 0;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &control_origin)) return 0;
    printf("TEXTURE_SAMPLE_CONTROL_ORIGIN=%08lx EXPECTED=07e007e0 LOD=0 S=0 T=0\n",
        (unsigned long)control_origin);
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 5U << 18, 7U << 18)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &control_red)) return 0;
    printf("TEXTURE_SAMPLE_CONTROL=%08lx EXPECTED=f800f800 LOD=0 S=5 T=7\n",
        (unsigned long)control_red);
    if (NQ_SST_SamplingDefault(&sampling, allocation.base_word, 4U, 0) ||
        NQ_SST_SamplingSetPerspective(&sampling, 1) ||
        NQ_SST_SamplingSetDither(&sampling, 0)) return 0;
    if (NQ_SST_FillRect(device, 4U, 4U, 12U, 12U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 6U * 2U, &triangle_clear)) return 0;
    printf("TEXTURE_TRIANGLE_CLEAR_PIXEL=%08lx EXPECTED=00000000 X=6 Y=6\n",
        (unsigned long)triangle_clear);
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            4U, 4U, 12U, 12U, 88U << 18, 120U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 6U * 2U, &triangle_rect_pixel)) return 0;
    printf("TEXTURE_TRIANGLE_RECT_CONTROL=%08lx EXPECTED=f800f800 S=88 T=120 X=6 Y=6\n",
        (unsigned long)triangle_rect_pixel);
    if (NQ_SST_FillRect(device, 4U, 4U, 12U, 12U, 0U)) return 0;
    {
        const nq_sst_textured_vertex_t constant_triangle[3] = {
            {{64,64}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
            {{192,64}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
            {{64,192}, 88 << 18, 120 << 18, 0x40000000UL, 1000U}
        };
        nq_sst_result_t submitted = NQ_SST_TexturedTriangle(
            device, &sampling, constant_triangle, NQ_SST_DEPTH_OFF);
        printf("TEXTURE_TRIANGLE_CONST_SUBMIT=%u STATE=%u ERROR=%u\n",
            (unsigned)submitted, (unsigned)device->state, (unsigned)device->last_error);
        if (submitted != NQ_SST_OK) return 0;
        if (NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 6U * 2U, &triangle_const_pixel)) return 0;
        printf("TEXTURE_TRIANGLE_CONST_READ=%08lx EXPECTED=f800f800 S=88 T=120 W=1 X=6 Y=6\n",
            (unsigned long)triangle_const_pixel);
    }
    /* Encode each texel's linear index in RGB565 so the hardware-selected
     * LOD-4 coordinate can be decoded directly from LFB readback. */
    for (y = 0; y < 16U; ++y) {
        for (x = 0; x < 16U; x += 2U) {
            uint32_t first = y * 16U + x;
            uint32_t second = first + 1U;
            triangle_debug_words[y * 8U + x / 2U] = first | (second << 16);
        }
        if (NQ_SST_DOS_WriteTMU0Span32(dos,
                sample_download.levels[0].download_offset +
                    y * NQ_SST_DOWNLOAD_ROW_STRIDE,
                triangle_debug_words + y * 8U, 8U)) return 0;
    }
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            20U, 4U, 28U, 12U, 88U << 18, 120U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 22U * 2U, &triangle_rect_pixel)) return 0;
    printf("TEXTURE_TRIANGLE_GRID_RECT_CONTROL=%08lx EXPECTED=00750075 S=88 T=120 X=22 Y=6\n",
        (unsigned long)triangle_rect_pixel);
    if (NQ_SST_FillRect(device, 20U, 4U, 28U, 12U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 6U * 2048U + 22U * 2U, &triangle_var_clear)) return 0;
    printf("TEXTURE_TRIANGLE_VAR_CLEAR=%08lx EXPECTED=00000000 X=22 Y=6\n",
        (unsigned long)triangle_var_clear);
    {
        const nq_sst_textured_vertex_t triangle[3] = {
            {{320,64}, 88 << 18, 120 << 18, 0x40000000UL, 1000U},
            {{448,64}, 44 << 18, 60 << 18, 0x20000000UL, 1000U},
            {{320,192}, 22 << 18, 30 << 18, 0x10000000UL, 1000U}
        };
        nq_sst_result_t submitted = NQ_SST_TexturedTriangle(
            device, &sampling, triangle, NQ_SST_DEPTH_OFF);
        printf("TEXTURE_TRIANGLE_SUBMIT=%u STATE=%u ERROR=%u\n",
            (unsigned)submitted, (unsigned)device->state, (unsigned)device->last_error);
        if (submitted != NQ_SST_OK) return 0;
        {
            nq_sst_dos_result_t read = NQ_SST_DOS_ReadLFB32(
                dos, 6U * 2048U + 22U * 2U, &triangle_pixel);
            printf("TEXTURE_TRIANGLE_READ=%u PIXEL=%08lx X=22 Y=6\n",
                (unsigned)read, (unsigned long)triangle_pixel);
            if (read != NQ_SST_DOS_OK) return 0;
        }
        {
            uint32_t row, pair, column;
            for (row = 0; row < 8U; ++row) {
                printf("TEXTURE_TRIANGLE_VAR_ROW=%lu PIXELS=",
                    (unsigned long)row);
                for (column = 0; column < 8U; column += 2U) {
                    if (NQ_SST_DOS_ReadLFB32(dos,
                            (4U + row) * 2048U + (20U + column) * 2U, &pair)) return 0;
                    printf("%08lx", (unsigned long)pair);
                }
                printf("\n");
            }
        }
    }
    printf("TEXTURE_TRIANGLE_PIXEL=%08lx EXPECTED=00750075 BASE=%u LOD=4 PERSPECTIVE=1 CONSTANT_TEXCOORD=88,120 EXPECTED_TEXEL=5,7 VARIED_W=1\n",
        (unsigned long)triangle_pixel, allocation.base_word);
    if (!textured_depth_occlusion_test(dos, device, &sampling)) return 0;
    if (NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &alias_handle) ||
        NQ_SST_ArenaResolve(&sample_arena, &alias_handle, &alias_allocation) ||
        alias_allocation.base_word == allocation.base_word) return 0;
    for (y = 0; y < texture_plan.levels[0].height; ++y) {
        for (x = 0; x < texture_plan.levels[0].width; ++x) {
            uint32_t offset = texture_plan.levels[0].offset +
                              (y * texture_plan.levels[0].width + x) * 2U;
            uint16_t color = (x == 5U && y == 7U) ? 0xf800U : 0xffe0U;
            sample_payload[offset] = (uint8_t)color;
            sample_payload[offset + 1U] = (uint8_t)(color >> 8);
        }
    }
    if (NQ_SST_DownloadPack16(&texture_plan, sample_payload, texture_plan.bytes,
                              sample_words, 256U, &sample_download)) return 0;
    uploaded = NQ_SST_UploadTexture(device, &upload_io, &sample_arena, &alias_handle,
                                    &sample_download, sample_words, 256U, 0x200000U);
    printf("TEXTURE_ALIAS_UPLOAD=%u WORDS=%lu BASE=%u BEGIN=%lu\n",
        (unsigned)uploaded, (unsigned long)sample_download.words,
        alias_allocation.base_word, (unsigned long)alias_allocation.begin);
    if (uploaded != NQ_SST_OK) return 0;
    if (NQ_SST_SamplingDefault(&sampling, alias_allocation.base_word, lod, 0)) return 0;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &alias_origin)) return 0;
    if (NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, s_lod0 << 18, t_lod0 << 18)) return 0;
    if (NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &alias_red)) return 0;
    printf("TEXTURE_BASE_ALIAS BASE=%u BEGIN=%lu ORIGIN=%08lx EXPECTED=ffe0ffe0 RED=%08lx EXPECTED_RED=f800f800\n",
        alias_allocation.base_word, (unsigned long)alias_allocation.begin,
        (unsigned long)alias_origin, (unsigned long)alias_red);
    if (!texture_upload_lod_bounds_test(dos, device, &upload_io,
            &allocation, &alias_allocation)) return 0;
    if (NQ_TexturePlan(16U, 16U, 1U, NQ_TEX_ARGB1555, &texture_plan)) return 0;
    for (y = 0; y < 16U; ++y) {
        for (x = 0; x < 16U; ++x) {
            uint16_t color = 0xfc00U;
            uint32_t offset = (y * 16U + x) * 2U;
            if (x == 0U && y == 0U) color = 0x83e0U;
            sample_payload[offset] = (uint8_t)color;
            sample_payload[offset + 1U] = (uint8_t)(color >> 8);
        }
    }
    if (NQ_SST_DownloadPack16(&texture_plan, sample_payload, texture_plan.bytes,
                              sample_words, 256U, &sample_download) ||
        NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &argb_handle) ||
        NQ_SST_ArenaResolve(&sample_arena, &argb_handle, &argb_allocation)) return 0;
    argb_uploaded = NQ_SST_UploadTexture(device, &upload_io, &sample_arena, &argb_handle,
        &sample_download, sample_words, 256U, 0x200000U);
    printf("TEXTURE_ARGB1555_UPLOAD=%u WORDS=%lu BASE=%u BEGIN=%lu LOD=4\n",
        (unsigned)argb_uploaded, (unsigned long)sample_download.words,
        argb_allocation.base_word, (unsigned long)argb_allocation.begin);
    if (argb_uploaded != NQ_SST_OK ||
        NQ_SST_SamplingDefault(&sampling, argb_allocation.base_word, 4U, 0) ||
        NQ_SST_SamplingSetFormat(&sampling, NQ_TEX_ARGB1555) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &argb_origin) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 80U << 18, 112U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &argb_red)) return 0;
    printf("TEXTURE_ARGB1555_ORIGIN=%08lx EXPECTED=07e007e0 BASE=%u LOD=4\n",
        (unsigned long)argb_origin, argb_allocation.base_word);
    printf("TEXTURE_ARGB1555_SAMPLE=%08lx EXPECTED=f800f800 BASE=%u LOD=4 S=5 T=7\n",
        (unsigned long)argb_red, argb_allocation.base_word);
    if (NQ_TexturePlan(16U, 8U, 1U, NQ_TEX_RGB565, &texture_plan)) return 0;
    for (y = 0; y < 8U; ++y) {
        for (x = 0; x < 16U; ++x) {
            uint16_t color = 0x001fU;
            uint32_t offset = (y * 16U + x) * 2U;
            if (x == 0U && y == 0U) color = 0x07e0U;
            if (x == 9U && y == 3U) color = 0xf800U;
            sample_payload[offset] = (uint8_t)color;
            sample_payload[offset + 1U] = (uint8_t)(color >> 8);
        }
    }
    if (NQ_SST_DownloadPack16(&texture_plan, sample_payload, texture_plan.bytes,
                              sample_words, 256U, &sample_download) ||
        NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &aspect_handle) ||
        NQ_SST_ArenaResolve(&sample_arena, &aspect_handle, &aspect_allocation)) return 0;
    aspect_uploaded = NQ_SST_UploadTexture(device, &upload_io, &sample_arena, &aspect_handle,
        &sample_download, sample_words, 256U, 0x200000U);
    aspect_lod = sample_download.levels[0].download_offset >> 17;
    printf("TEXTURE_ASPECT_16X8_UPLOAD=%u WORDS=%lu BASE=%u BEGIN=%lu LOD=%lu TLOD_GEOMETRY=00300000\n",
        (unsigned)aspect_uploaded, (unsigned long)sample_download.words,
        aspect_allocation.base_word, (unsigned long)aspect_allocation.begin,
        (unsigned long)aspect_lod);
    if (aspect_uploaded != NQ_SST_OK || aspect_lod != 4U ||
        NQ_SST_SamplingDefault(&sampling, aspect_allocation.base_word, aspect_lod, 0) ||
        NQ_SST_SamplingSetGeometry(&sampling, 16U, 8U) ||
        NQ_SST_SamplingSetDither(&sampling, 0) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &aspect_wide_origin) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 144U << 18, 48U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &aspect_wide_sample)) return 0;
    printf("TEXTURE_ASPECT_16X8_ORIGIN=%08lx EXPECTED=07e007e0\n",
        (unsigned long)aspect_wide_origin);
    printf("TEXTURE_ASPECT_16X8_SAMPLE=%08lx EXPECTED=f800f800 S=9 T=3 TLOD=00300410\n",
        (unsigned long)aspect_wide_sample);

    if (NQ_TexturePlan(8U, 16U, 1U, NQ_TEX_RGB565, &texture_plan)) return 0;
    for (y = 0; y < 16U; ++y) {
        for (x = 0; x < 8U; ++x) {
            uint16_t color = 0x001fU;
            uint32_t offset = (y * 8U + x) * 2U;
            if (x == 0U && y == 0U) color = 0xffe0U;
            if (x == 3U && y == 9U) color = 0xf81fU;
            sample_payload[offset] = (uint8_t)color;
            sample_payload[offset + 1U] = (uint8_t)(color >> 8);
        }
    }
    if (NQ_SST_DownloadPack16(&texture_plan, sample_payload, texture_plan.bytes,
                              sample_words, 256U, &sample_download) ||
        NQ_SST_ArenaReserve(&sample_arena, &texture_plan, &aspect_handle) ||
        NQ_SST_ArenaResolve(&sample_arena, &aspect_handle, &aspect_allocation)) return 0;
    aspect_uploaded = NQ_SST_UploadTexture(device, &upload_io, &sample_arena, &aspect_handle,
        &sample_download, sample_words, 256U, 0x200000U);
    aspect_lod = sample_download.levels[0].download_offset >> 17;
    printf("TEXTURE_ASPECT_8X16_UPLOAD=%u WORDS=%lu BASE=%u BEGIN=%lu LOD=%lu TLOD_GEOMETRY=00200000\n",
        (unsigned)aspect_uploaded, (unsigned long)sample_download.words,
        aspect_allocation.base_word, (unsigned long)aspect_allocation.begin,
        (unsigned long)aspect_lod);
    if (aspect_uploaded != NQ_SST_OK || aspect_lod != 4U ||
        NQ_SST_SamplingDefault(&sampling, aspect_allocation.base_word, aspect_lod, 0) ||
        NQ_SST_SamplingSetGeometry(&sampling, 8U, 16U) ||
        NQ_SST_SamplingSetDither(&sampling, 0) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            8U, 8U, 40U, 40U, 0U, 0U) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &aspect_tall_origin) ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &sampling,
                            48U, 8U, 80U, 40U, 48U << 18, 144U << 18) ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 56U * 2U, &aspect_tall_sample)) return 0;
    printf("TEXTURE_ASPECT_8X16_ORIGIN=%08lx EXPECTED=ffe0ffe0\n",
        (unsigned long)aspect_tall_origin);
    printf("TEXTURE_ASPECT_8X16_SAMPLE=%08lx EXPECTED=f81ff81f S=3 T=9 TLOD=00200410\n",
        (unsigned long)aspect_tall_sample);
    return origin == 0x07e007e0UL && observed == 0xf800f800UL &&
           reload_origin == 0x07e007e0UL && reload_red == 0xf800f800UL &&
           wrap_pixel == 0xf800f800UL && clamp_pixel == 0xffe0ffe0UL &&
           bilinear_mag_pixel == 0x40214021UL &&
           bilinear_min_pixel == 0x40214021UL &&
           mip_ok && (lod8_endpoint_pixel == 0xf81ff81fUL ||
                      lod8_endpoint_pixel == 0U) &&
           lod8_storage_pixel == 0xf81ff81fUL &&
           control_origin == 0x07e007e0UL && control_red == 0xf800f800UL &&
           alias_origin == 0xffe0ffe0UL && alias_red == 0xf800f800UL &&
           argb_uploaded == NQ_SST_OK && argb_allocation.base_word == 172U &&
           argb_allocation.begin == 175456U && argb_origin == 0x07e007e0UL &&
           argb_red == 0xf800f800UL && aspect_uploaded == NQ_SST_OK &&
           aspect_wide_origin == 0x07e007e0UL && aspect_wide_sample == 0xf800f800UL &&
           aspect_tall_origin == 0xffe0ffe0UL && aspect_tall_sample == 0xf81ff81fUL &&
           wide_mip_chain_sampling_test(dos, device, 64U, 8U, 2U, 340U,
               1376U, 176480U, 19500U, 0x00700000UL) &&
           wide_mip_chain_sampling_test(dos, device, 32U, 8U, 3U, 170U,
               688U, 177856U, 16856U, 0x00500000UL) &&
           intensity_sampling_test(dos, device) &&
           lightmap_pass_sampling_test(dos, device) &&
           textured_fault_after_effect_test(device, alias_allocation.base_word);
}

static uint32_t upload_words[20000];
static nq_sst_download_t upload_download;
static nq_sst_arena_t upload_arena;
static nq_sst_allocation_t upload_slots[512];
static nq_sst_handle_t upload_handle;

typedef struct {
    nq_sst_upload_io_t upload_original;
    nq_sst_io_t device_original;
    uint32_t spans_effected, fail_after_spans, partial_words_effected;
    uint32_t partial_row_words;
    uint32_t late_upload, late_device;
    int injected;
} texture_upload_fault_trace_t;

static int texture_upload_fault_block_upload(void *context)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (!trace->injected) return 0;
    ++trace->late_upload;
    return 1;
}

static int texture_upload_fault_mmio_read(void *context, uint32_t reg, uint32_t *value)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_block_upload(context)) return -1;
    return trace->upload_original.mmio_read(trace->upload_original.context, reg, value);
}

static int texture_upload_fault_mmio_write(void *context, uint32_t reg, uint32_t value)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_block_upload(context)) return -1;
    return trace->upload_original.mmio_write(trace->upload_original.context, reg, value);
}

static int texture_upload_fault_drain(void *context)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_block_upload(context)) return -1;
    return trace->upload_original.drain(trace->upload_original.context);
}

static int texture_upload_fault_span(void *context, uint32_t offset,
                                     const uint32_t *words, uint32_t count)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_block_upload(context)) return -1;
    /* A callback may report an error after a prefix reached the aperture. Split
     * only this diagnostic span so the emulator can exercise quarantine with
     * a partially written row. The production DOS callback remains unchanged.
     */
    if (trace->spans_effected + 1U == trace->fail_after_spans) {
        uint32_t partial = count / 2U;
        if (!partial) partial = 1U;
        if (partial >= count || trace->upload_original.tmu_span(
                trace->upload_original.context, offset, words, partial))
            return -1;
        trace->partial_words_effected = partial;
        trace->partial_row_words = count;
        trace->injected = 1;
        return -1;
    }
    if (trace->upload_original.tmu_span(trace->upload_original.context,
            offset, words, count)) return -1;
    ++trace->spans_effected;
    return 0;
}

static int texture_upload_fault_device_io(texture_upload_fault_trace_t *trace)
{
    if (!trace->injected) return 0;
    ++trace->late_device;
    return 1;
}

static int texture_upload_fault_device_read(void *context, uint32_t reg, uint32_t *value)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_device_io(trace)) return -1;
    return trace->device_original.read32(trace->device_original.context, reg, value);
}

static int texture_upload_fault_device_write(void *context, uint32_t reg, uint32_t value)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_device_io(trace)) return -1;
    return trace->device_original.write32(trace->device_original.context, reg, value);
}

static int texture_upload_fault_device_pci_read(void *context, uint32_t reg, uint32_t *value)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_device_io(trace)) return -1;
    return trace->device_original.pci_read32(trace->device_original.context, reg, value);
}

static int texture_upload_fault_device_pci_write(void *context, uint32_t reg, uint32_t value)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_device_io(trace)) return -1;
    return trace->device_original.pci_write32(trace->device_original.context, reg, value);
}

static int texture_upload_fault_device_delay(void *context, uint32_t microseconds)
{
    texture_upload_fault_trace_t *trace = (texture_upload_fault_trace_t *)context;
    if (texture_upload_fault_device_io(trace)) return -1;
    return trace->device_original.delay_us(trace->device_original.context, microseconds);
}

static int texture_upload_fault_test(nq_sst_dos_t *dos, nq_sst_device_t *device)
{
    static const nq_sst_point_t depth_triangle[3] = {{32,32},{96,32},{32,96}};
    texture_upload_fault_trace_t trace;
    nq_sst_upload_io_t upload_io;
    nq_sst_handle_t fault_handle;
    nq_sst_result_t uploaded, retry, draw;
    uint32_t i, total_spans = 0U;
    for (i = 0; i < upload_download.count; ++i)
        total_spans += upload_download.levels[i].rows;
    if (total_spans < 2U) return 0;
    if (NQ_SST_ArenaReserve(&upload_arena, &texture_plan, &fault_handle) != NQ_TEX_OK ||
        NQ_SST_Mode640(device) != NQ_SST_OK ||
        NQ_SST_ClearDepth(device, 65535U) != NQ_SST_OK ||
        NQ_SST_TriangleFlat(device, depth_triangle, 0U, 1000U,
                            NQ_SST_DEPTH_LEQUAL) != NQ_SST_OK ||
        !device->depth_ready ||
        device->depth_encoding != NQ_SST_DEPTH_ENCODING_Z) return 0;

    memset(&trace, 0, sizeof(trace));
    /* The fixture is a 16x16 RGB565 chain. Fail on its second base-level row,
     * after the first row is complete and four of eight DWORDs reach the TMU.
     */
    trace.fail_after_spans = 2U;
    NQ_SST_DOS_UploadIO(dos, &trace.upload_original);
    trace.device_original = device->io;
    upload_io.context = &trace;
    upload_io.mmio_read = texture_upload_fault_mmio_read;
    upload_io.mmio_write = texture_upload_fault_mmio_write;
    upload_io.tmu_span = texture_upload_fault_span;
    upload_io.drain = texture_upload_fault_drain;
    device->io.context = &trace;
    device->io.read32 = texture_upload_fault_device_read;
    device->io.write32 = texture_upload_fault_device_write;
    device->io.pci_read32 = texture_upload_fault_device_pci_read;
    device->io.pci_write32 = texture_upload_fault_device_pci_write;
    device->io.delay_us = texture_upload_fault_device_delay;

    uploaded = NQ_SST_UploadTexture(device, &upload_io, &upload_arena,
        &fault_handle, &upload_download, upload_words, 20000U, 0x200000U);
    retry = NQ_SST_UploadTexture(device, &upload_io, &upload_arena,
        &fault_handle, &upload_download, upload_words, 20000U, 0x200000U);
    draw = NQ_SST_TriangleFlat(device, depth_triangle, 0U, 1000U,
                               NQ_SST_DEPTH_LEQUAL);
    device->io = trace.device_original;

    if (uploaded != NQ_SST_IO_ERROR || retry != NQ_SST_STATE_ERROR ||
        draw != NQ_SST_STATE_ERROR ||
        trace.spans_effected + 1U != trace.fail_after_spans ||
        trace.partial_words_effected != 4U ||
        trace.partial_row_words != 8U ||
        trace.late_upload || trace.late_device ||
        device->state != NQ_SST_FAULT || device->last_error != NQ_SST_IO_ERROR ||
        device->depth_ready ||
        device->depth_encoding != NQ_SST_DEPTH_ENCODING_UNSET ||
        NQ_SST_TMU_Ready(&tmu_lifecycle)) {
        printf("TEXTURE_UPLOAD_FAULT_AFTER_EFFECT=FAIL UPLOAD=%u RETRY=%u DRAW=%u SPANS=%lu PARTIAL_WORDS=%lu ROW_WORDS=%lu UPLOAD_LATE=%lu DEVICE_LATE=%lu STATE=%u ERROR=%u DEPTH_READY=%d ENCODING=%u TMU_READY=%d\n",
            (unsigned)uploaded, (unsigned)retry, (unsigned)draw,
            (unsigned long)trace.spans_effected,
            (unsigned long)trace.partial_words_effected,
            (unsigned long)trace.partial_row_words,
            (unsigned long)trace.late_upload, (unsigned long)trace.late_device,
            (unsigned)device->state, (unsigned)device->last_error,
            device->depth_ready, (unsigned)device->depth_encoding,
            NQ_SST_TMU_Ready(&tmu_lifecycle));
        return 0;
    }
    printf("TEXTURE_UPLOAD_FAULT_AFTER_EFFECT=PASS STAGE=MID_ROW_PARTIAL_WORD_PREFIX EFFECTED_SPANS=%lu PARTIAL_WORDS=%lu ROW_WORDS=%lu TARGET_SPAN=%lu TOTAL_SPANS=%lu UPLOAD_LATE_IO=0 RETRY=STATE_ERROR DRAW=STATE_ERROR DEVICE_LATE_IO=0 STATE=FAULT ERROR=IO_ERROR DEPTH_READY=0 ENCODING=UNSET TMU_READY=0\n",
        (unsigned long)trace.spans_effected,
        (unsigned long)trace.partial_words_effected,
        (unsigned long)trace.partial_row_words,
        (unsigned long)trace.fail_after_spans, (unsigned long)total_spans);
    return 1;
}

static int texture_upload_test(nq_sst_dos_t *dos, nq_sst_device_t *device)
{
    nq_sst_upload_io_t io;
    nq_sst_result_t result;
    nq_sst_allocation_t allocation;
    uint32_t i;
    for (i = 0; i < 256U; ++i) {
        texture_palette.rgb[i][0] = (uint8_t)i;
        texture_palette.rgb[i][1] = (uint8_t)(255U - i);
        texture_palette.rgb[i][2] = (uint8_t)(73U * i);
    }
    if (NQ_TexturePlan(16U, 16U, 4U, NQ_TEX_RGB565, &texture_plan)) return 0;
    if (!prepare_texture_sources()) return 0;
    if (NQ_TextureBuildTable(NQ_TEX_RGB565, &texture_palette, 0, -1, &texture_table)) return 0;
    if (NQ_TextureConvert(&texture_plan, texture_sources, &texture_table,
                          texture_output, sizeof(texture_output))) return 0;
    if (NQ_SST_DownloadPack16(&texture_plan, texture_output, sizeof(texture_output),
                              upload_words, 20000U, &upload_download)) return 0;
    memset(&upload_arena, 0, sizeof(upload_arena));
    if (NQ_SST_ArenaInit(&upload_arena, upload_slots, 512U, 0x200000U)) return 0;
    if (NQ_SST_ArenaReserve(&upload_arena, &texture_plan, &upload_handle)) return 0;
    NQ_SST_DOS_UploadIO(dos, &io);
    result = NQ_SST_UploadTexture(device, &io, &upload_arena, &upload_handle,
                                  &upload_download, upload_words, 20000U, 0x200000U);
    if (result == NQ_SST_OK)
        NQ_SST_ArenaResolve(&upload_arena, &upload_handle, &allocation);
    printf("TEXTURE_UPLOAD=%u WORDS=%lu BASE=%u CAPACITY=QUALIFIED_2M\n",
        (unsigned)result, (unsigned long)upload_download.words,
        result == NQ_SST_OK ? allocation.base_word : 0U);
    return result == NQ_SST_OK;
}

static int engine_texture_upload_test(nq_sst_dos_t *dos,
        nq_sst_device_t *device)
{
    static union {
        uint32_t alignment;
        uint8_t bytes[sizeof(texture_t) + 5440U];
    } source_storage;
    static r_native_sst_texture_workspace_t workspace;
    static nq_sst_arena_t arena;
    static nq_sst_allocation_t slots[16];
    texture_t *texture = (texture_t *)source_storage.bytes;
    nq_sst_upload_io_t io;
    nq_sst_handle_t handle, filler_handle;
    nq_sst_sampling_t sampling, prior_sampling;
    nq_sst_allocation_t allocation;
    nq_tex_plan_t filler_plan;
    uint32_t source_offset = (uint32_t)sizeof(texture_t);
    uint32_t level, pixel, drains;
    nq_sst_result_t uploaded;

    if (!device || !dos || !device->tmu_link_owned ||
        (device->state != NQ_SST_CONTROL_READY &&
         device->state != NQ_SST_MODE_READY))
        return 0;
    if (!arena.generation) {
        if (NQ_SST_ArenaInit(&arena, slots, 16U, 0x200000U) != NQ_TEX_OK)
            return 0;
    } else if (NQ_SST_ArenaReset(&arena) != NQ_TEX_OK) {
        return 0;
    }

    memset(source_storage.bytes, 0, sizeof(source_storage.bytes));
    memset(&workspace, 0, sizeof(workspace));
    memset(&texture_palette, 0, sizeof(texture_palette));
    memcpy(texture->name, "med3_0", 7U);
    texture->width = 64U;
    texture->height = 64U;
    for (level = 0U; level < 4U; ++level) {
        uint32_t side = 64U >> level;
        uint32_t bytes = side * side;
        texture->offsets[level] = source_offset;
        memset(source_storage.bytes + source_offset, 64, bytes);
        source_offset += bytes;
    }
    if (source_offset != sizeof(source_storage.bytes)) return 0;
    texture_palette.rgb[64U][0] = 255U;

    handle.owner = &arena;
    handle.generation = 77U;
    handle.index = 88U;
    memset(&sampling, 0x5a, sizeof(sampling));
    memcpy(&prior_sampling, &sampling, sizeof(sampling));
    NQ_SST_DOS_UploadIO(dos, &io);
    if (R_NativeSSTTextureUpload(texture,
                (uint32_t)sizeof(source_storage.bytes), &texture_palette, 1,
                device, &io, &arena, 0x200000U, &workspace,
                texture_output, 1U, upload_words,
                sizeof(upload_words) / sizeof(upload_words[0]), &handle,
                &sampling) != NQ_SST_INVALID || arena.count != 0U ||
        handle.owner != &arena || handle.generation != 77U || handle.index != 88U ||
        memcmp(&sampling, &prior_sampling, sizeof(sampling)))
        return 0;
    if (R_NativeSSTTextureUpload(texture,
                (uint32_t)sizeof(source_storage.bytes), &texture_palette, 1,
                device, &io, &arena, 0x100000U, &workspace,
                texture_output, sizeof(texture_output), upload_words,
                sizeof(upload_words) / sizeof(upload_words[0]), &handle,
                &sampling) != NQ_SST_INVALID || arena.count != 0U ||
        handle.owner != &arena || handle.generation != 77U || handle.index != 88U ||
        memcmp(&sampling, &prior_sampling, sizeof(sampling)))
        return 0;
    if (NQ_TexturePlan(256U, 256U, 1U, NQ_TEX_RGB565,
                       &filler_plan) != NQ_TEX_OK) return 0;
    for (level = 0U; level < 10U; ++level)
        if (NQ_SST_ArenaReserve(&arena, &filler_plan, &filler_handle) != NQ_TEX_OK)
            return 0;
    if (arena.count != 10U || arena.cursor <= 0x100000U) return 0;
    printf("ENGINE_TEXTURE_PREFLIGHT=PASS SHORT=UNCHANGED BANK2M=SUPPORTED FILL=10 CURSOR=%lu\n",
        (unsigned long)arena.cursor);

    uploaded = R_NativeSSTTextureUpload(texture,
            (uint32_t)sizeof(source_storage.bytes), &texture_palette, 1,
            device, &io, &arena, 0x200000U, &workspace,
            texture_output, sizeof(texture_output), upload_words,
            sizeof(upload_words) / sizeof(upload_words[0]), &handle, &sampling);
    if (uploaded != NQ_SST_OK ||
        NQ_SST_ArenaResolve(&arena, &handle, &allocation) != NQ_TEX_OK ||
        workspace.download.count != 4U || workspace.download.words != 2720U ||
        sampling.base_word != allocation.base_word ||
        sampling.base_word <= 0x1ffffU ||
        sampling.base_word > NQ_SST_TEXBASE_MAX_2MIB_WORD || !sampling.bilinear ||
        allocation.begin <= 0x100000U || allocation.end > 0x200000U ||
        arena.count != 11U)
        return 0;
    printf("ENGINE_TEXTURE_UPLOAD=%u WORDS=%lu LEVELS=%lu BASE=%lu BEGIN=%lu BANK=2M BILINEAR=%u\n",
        (unsigned)uploaded, (unsigned long)workspace.download.words,
        (unsigned long)workspace.download.count,
        (unsigned long)allocation.base_word, (unsigned long)allocation.begin,
        (unsigned)sampling.bilinear);

    if (NQ_SST_SamplingSetDither(&sampling, 0) != NQ_SST_OK ||
        NQ_SST_TexturedRect(&device->io, NQ_SST_DEFAULT_READ_BUDGET,
                &sampling, 8U, 8U, 40U, 40U, 0U, 0U) != NQ_SST_OK ||
        NQ_SST_DOS_ReadLFB32(dos, 16U * 2048U + 16U * 2U, &pixel) != NQ_SST_DOS_OK ||
        pixel != 0xf800f800UL ||
        NQ_SST_Drain(&device->io, NQ_SST_DEFAULT_READ_BUDGET, &drains) != NQ_SST_OK)
        return 0;
    printf("ENGINE_TEXTURE_SAMPLE=%08lx EXPECTED=f800f800 X=16 Y=16 DRAIN_READS=%lu\n",
        (unsigned long)pixel, (unsigned long)drains);
    return 1;
}

static int tmu_identity_test(nq_sst_device_t *device, nq_sst_dos_t *dos)
{
    nq_sst_identity_io_t io;
    nq_sst_identity_result_t out;
    nq_sst_result_t result;
    (void)device;
    NQ_SST_DOS_IdentityIO(dos, &io);
    result = NQ_SST_ObserveTMU(&io, &tmu_lifecycle, &out);
    printf("TMU_IDENTITY_RESULT=%u STATE=%u PHASE=%u RAW=%08lx REV=%u COUNT=%u BYTES=%u\n",
        (unsigned)result, (unsigned)out.state, out.failure_phase,
        (unsigned long)out.tmu_config_raw, (unsigned)out.tmu_revision,
        (unsigned)out.tmu_count, (unsigned)out.tmu_bytes);
    if (result != NQ_SST_OK) return 0;
    if (out.state == NQ_SST_ID_UNOBSERVED) {
        puts("TMU_IDENTITY=UNOBSERVED");
        return 1;
    }
    if (out.state == NQ_SST_ID_OBSERVED_UNSUPPORTED) return 0;
    printf("TMU_IDENTITY=PASS REV=%u COUNT=%u BYTES=%u\n", (unsigned)out.tmu_revision,
        (unsigned)out.tmu_count, (unsigned)out.tmu_bytes);
    return 1;
}

static int tmu_link_after_mode_check(nq_sst_device_t *device)
{
    uint32_t value;
    if (!device->tmu_link_owned) return 0;
    if (device->io.read32(device->io.context, NQ_SST_FBIINIT3, &value)) return 0;
    printf("TMU_LINK_AFTER_MODE=%08lx EXPECTED=%08lx\n", (unsigned long)value,
        (unsigned long)device->tmu_fbi3_full);
    return value == device->tmu_fbi3_full;
}

static int tmu_shutdown_check(nq_sst_device_t *device)
{
    nq_sst_result_t stopped;
    (void)device;
    if (!tmu_lifecycle.owns_tmu) return 0;
    stopped = NQ_SST_TMU_Shutdown(&tmu_lifecycle);
    printf("TMU_SHUTDOWN=%u READY=%d OWNED=%d LINK_OWNED=%d\n", (unsigned)stopped,
        NQ_SST_TMU_Ready(&tmu_lifecycle), tmu_lifecycle.owns_tmu,
        ((nq_sst_device_t *)tmu_lifecycle.device)->tmu_link_owned);
    return stopped == NQ_SST_OK && !NQ_SST_TMU_Ready(&tmu_lifecycle) &&
           !((nq_sst_device_t *)tmu_lifecycle.device)->tmu_link_owned;
}

/* Resource qualification consumes the provider's actual validated binding.
 * The existing owned rectangle primitive supplies geometry until the shared
 * frontend's floating-point triangle provider is implemented. No LFB writes. */
static rnb_id_t resource_allocate(int width, int height, int format,
    int smallest, int largest, int aspect)
{
    return RNB_TextureAllocate(0, 3U, width, height, format, RNB_MIPMAP_NEAREST,
        smallest, largest, aspect, 0, 0, 0, 0, 0.0f, 0);
}

static uint32_t resource_payload(int format, uint32_t count, uint32_t level)
{
    static const uint16_t rgb[] = {0xf800, 0x07e0, 0x001f, 0xffff};
    static const uint16_t argb[] = {0xfc00, 0x83e0, 0x801f, 0xffff};
    static const uint8_t intensity[] = {32, 64, 128, 255};
    uint32_t i;
    for (i = 0; i < count; ++i) {
        uint16_t value = format == 10 ? rgb[level] : argb[level];
        if (format == 3) sample_payload[i] = intensity[level];
        else {
            sample_payload[i * 2U] = (uint8_t)value;
            sample_payload[i * 2U + 1U] = (uint8_t)(value >> 8);
        }
    }
    return format == 3 ? intensity_pair(intensity[level]) : (uint32_t)rgb[level] * 0x10001U;
}

static int resource_sample(uint32_t round, const char *stage, int format,
    uint32_t lod, uint32_t expected)
{
    rnb_device_t *owned = RNB_DeviceContext();
    rnb_texture_binding_t bound;
    nq_sst_sampling_t sampling;
    uint32_t pixel, outside;
    /* A full texture period per pixel gives LOD8 before the provider's bias.
     * Uniform mip payloads isolate level/base/format from coordinate filtering. */
    RNB_TextureLodBias(0, (float)((int)lod - 8));
    if (!RNB_TextureBinding(&bound) ||
        NQ_SST_SamplingDefault(&sampling, bound.base_word, 8, 0)) return 0;
    sampling.textureMode = bound.texture_mode;
    sampling.tLOD = bound.t_lod;
    sampling.dither = 0;
    if (NQ_SST_TexturedRect(&owned->gpu.io, NQ_SST_DEFAULT_READ_BUDGET,
            &sampling, 8, 8, 40, 40, 0, 0) ||
        NQ_SST_SelectReadBuffer(&owned->gpu, NQ_SST_BUFFER_FRONT) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 16U * 2048U + 16U * 2U, &pixel) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 4U * 2048U + 4U * 2U, &outside)) return 0;
    printf("RESOURCE_PIXEL ROUND=%lu STAGE=%s FORMAT=%d LOD=%lu VALUE=%08lx OUTSIDE=%08lx\n",
        (unsigned long)round, stage, format, (unsigned long)lod,
        (unsigned long)pixel, (unsigned long)outside);
    return pixel == expected && !outside && !RNB_LastError();
}

static int provider_resources_test(uint32_t round, rnb_id_t *stale)
{
    static const int formats[] = {10, 11, 3};
    static const uint32_t order[] = {6, 8, 5, 7};
    uint8_t chain[170];
    uint32_t f, level, offset, count, bytes, address, expected;
    rnb_texture_info_t info = {8, 5, RNB_ASPECT_1x1, 0, sample_payload};
    rnb_id_t first = RNB_NO_TEXTURE, id;
    if (RNB_TextureAvailable(0) != 0x200000U) return 0;
    RNB_TextureFilter(0, 0, 0);
    RNB_TextureClamp(0, 0, 0);
    for (f = 0; f < 3; ++f) {
        offset = 0;
        for (level = 0; level < 4; ++level) {
            count = 64U >> (level * 2U);
            (void)resource_payload(formats[f], count, level);
            bytes = count * (formats[f] == 3 ? 1U : 2U);
            memcpy(chain + offset, sample_payload, bytes); offset += bytes;
        }
        id = resource_allocate(8, 8, formats[f], 8, 5, RNB_ASPECT_1x1);
        if (id == RNB_NO_TEXTURE) return 0;
        if (!f) first = id;
        RNB_ManagedTextureUpload(id, chain, 0);
        RNB_ManagedTextureSource(id);
        for (level = 0; level < 4; ++level) {
            expected = resource_payload(formats[f], 1, level);
            if (!resource_sample(round, "MANAGED", formats[f], 5U + level, expected)) return 0;
        }
    }
    /* Compact single-level writes must retain the full 8:1 parent's geometry,
     * including the 4x1/2x1/1x1 tails and their shared storage unit. */
    for (f = 0; f < 3; ++f) {
        info.format = formats[f]; info.aspectRatio = RNB_ASPECT_8x1;
        bytes = RNB_TextureBytes(3U, &info);
        id = resource_allocate(8, 1, formats[f], 8, 5, RNB_ASPECT_8x1);
        if (id == RNB_NO_TEXTURE || !bytes) return 0;
        address = 0x200000U - RNB_TextureAvailable(0) - bytes;
        for (level = 0; level < 4; ++level) {
            uint32_t lod = order[level];
            (void)resource_payload(formats[f], 8U >> (lod - 5U), lod - 5U);
            RNB_TextureUploadLevel(0, address, (int)lod, 5, RNB_ASPECT_8x1,
                                  formats[f], 3U, sample_payload);
        }
        RNB_TextureMipMode(0, RNB_MIPMAP_NEAREST, 0);
        RNB_TextureSource(0, address, 3U, &info);
        for (level = 0; level < 4; ++level) {
            expected = resource_payload(formats[f], 1, level);
            if (!resource_sample(round, "PARTIAL", formats[f], 5U + level, expected)) return 0;
        }
    }
    /* The engine loans raw lightmap spans inside managed dummy blocks. Upload B
     * while A is bound, update A without rebinding, then verify B survived. */
    info.smallLod = info.largeLod = 1; info.aspectRatio = RNB_ASPECT_1x1; info.format = 3;
    bytes = RNB_TextureBytes(3U, &info);
    id = resource_allocate(128, 128, 3, 1, 1, RNB_ASPECT_1x1);
    if (id == RNB_NO_TEXTURE || !bytes) return 0;
    address = 0x200000U - RNB_TextureAvailable(0) - bytes;
    info.smallLod = info.largeLod = 5;
    memset(sample_payload, 32, 64);
    RNB_TextureUpload(0, address, 3U, &info);
    RNB_TextureSource(0, address, 3U, &info);
    memset(sample_payload, 128, 64);
    RNB_TextureUploadLevel(0, address + 64U, 5, 5, RNB_ASPECT_1x1, 3, 3U, sample_payload);
    if (!resource_sample(round, "BORROW_INITIAL", 3, 5, intensity_pair(32))) return 0;
    memset(sample_payload, 192, 64);
    RNB_TextureUploadLevel(0, address, 5, 5, RNB_ASPECT_1x1, 3, 3U, sample_payload);
    if (!resource_sample(round, "BORROW_UPDATE", 3, 5, intensity_pair(192))) return 0;
    RNB_TextureSource(0, address + 64U, 3U, &info);
    if (!resource_sample(round, "BORROW_NEIGHBOR", 3, 5, intensity_pair(128)) ||
        !RNB_TextureResetChecked() || RNB_TextureInfo(first) ||
        RNB_TextureAvailable(0) != 0x200000U) return 0;
    printf("RESOURCE_RESET ROUND=%lu STALE=1 FREE=2097152\n", (unsigned long)round);
    id = resource_allocate(1, 1, 3, 8, 8, RNB_ASPECT_1x1);
    if (id == RNB_NO_TEXTURE || id == first || RNB_TextureInfo(first)) return 0;
    sample_payload[0] = 255;
    RNB_ManagedTextureUpload(id, sample_payload, 0);
    RNB_ManagedTextureSource(id);
    if (!resource_sample(round, "RESET", 3, 8, 0xffffffffU)) return 0;
    *stale = id;
    printf("RESOURCE_ROUND=PASS ROUND=%lu MANAGED=12 PARTIAL=12 BORROWED=3 RESET=1\n",
           (unsigned long)round);
    return 1;
}

static int provider_resource_recovery(rnb_id_t stale)
{
    rnb_device_t *owned = RNB_DeviceContext();
    rnb_hardware_t hardware;
    RNB_Init();
    if (RNB_LastError() || !RNB_QueryHardware(&hardware)) return 0;
    RNB_Select(0);
    if (!RNB_OpenWindow(0, RNB_RESOLUTION_640x480, RNB_REFRESH_60Hz,
            RNB_COLORFORMAT_ARGB, RNB_ORIGIN_UPPER_LEFT, 2, 1) || RNB_TextureInfo(stale)) return 0;
    RNB_ManagedTextureSource(stale);
    if (RNB_LastError() != NQ_SST_STATE_ERROR || !RNB_Drain() ||
        !RNB_TextureResetChecked() || RNB_LastError() != NQ_SST_STATE_ERROR) return 0;
    RNB_CloseWindow();
    if (RNB_LastError() != NQ_SST_STATE_ERROR || owned->gpu.owns_control || owned->tmu.owns_tmu) return 0;
    RNB_Shutdown();
    if (RNB_LastError() || owned->initialized || owned->transport.state != NQ_SST_DOS_PARKED ||
        !owned->transport.mapping_reused) return 0;
    puts("RESOURCE_RECOVERY=PASS STALE_REJECTED=1 DRAIN=1 RESET=1 CAUSE=6 CLEAN=1");
    return 1;
}

static void provider_raster_triangle(const char *stage)
{
    rnb_vertex_t v[4] = {0};
    static const float xy[4][2] = {{8.5f,8.5f},{56.5f,8.5f},{8.5f,56.5f},{56.5f,56.5f}};
    uint32_t i;
    for (i = 0; i < 4; ++i) {
        v[i].x = xy[i][0]; v[i].y = xy[i][1];
        v[i].ooz = 1000.25f + v[i].x * 0.125f + v[i].y * 0.25f;
        if (!strcmp(stage, "FAR")) v[i].ooz -= 1.0f;
        if (!strcmp(stage, "RESTORE")) v[i].ooz += 1.0f;
        v[i].r = v[i].g = v[i].b = v[i].a = 255.0f;
        if (!strcmp(stage, "MODULATE")) v[i].r = v[i].g = v[i].b = 128.0f;
        if (!strcmp(stage, "ALPHA0") || !strcmp(stage, "ALPHA1")) {
            v[i].g = v[i].b = 0;
            if (!strcmp(stage, "ALPHA0")) v[i].a = 0;
        }
        if (!strcmp(stage, "RESTORE")) v[i].r = v[i].b = 0;
        v[i].oow = 0.5f + v[i].x / 512.0f;
        /* Texel center, away from reciprocal-approximation edge rounding. */
        if (!strcmp(stage, "MASK1")) v[i].tmuvtx[0].sow = 192.0f * v[i].oow;
    }
    RNB_DrawTriangle(&v[2], &v[0], &v[1]);
    RNB_DrawTriangle(&v[1], &v[3], &v[2]);
}

static int provider_raster_sample(uint32_t round, const char *stage,
    uint32_t expected_color, uint32_t expected_depth)
{
    rnb_device_t *owned = RNB_DeviceContext();
    uint32_t color, depth, outside, other, seam_color, seam_depth;
    if (RNB_LastError() || !RNB_Drain() ||
        NQ_SST_SelectReadBuffer(&owned->gpu, NQ_SST_BUFFER_BACK) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 16U*2048U+32U, &color) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 32U*2048U+64U, &seam_color) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 4U*2048U+8U, &outside) ||
        NQ_SST_SelectReadBuffer(&owned->gpu, NQ_SST_BUFFER_DEPTH) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 16U*2048U+32U, &depth) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 32U*2048U+64U, &seam_depth) ||
        NQ_SST_SelectReadBuffer(&owned->gpu, NQ_SST_BUFFER_FRONT) ||
        NQ_SST_DOS_ReadLFB32(&owned->transport, 16U*2048U+32U, &other)) return 0;
    printf("FRAME_RASTER_PIXEL ROUND=%lu STAGE=%s COLOR=%08lx DEPTH=%08lx OUTSIDE=%08lx OTHER=%08lx SEAM_COLOR=%08lx SEAM_DEPTH=%08lx\n",
        (unsigned long)round, stage, (unsigned long)color, (unsigned long)depth,
        (unsigned long)outside, (unsigned long)other, (unsigned long)seam_color, (unsigned long)seam_depth);
    return color == expected_color && depth == expected_depth && !outside && other == 0xffffffffU &&
           seam_color == expected_color && seam_depth == expected_depth + 0x00060006U;
}

static int provider_raster_test(uint32_t round)
{
    uint8_t light[16];
    uint16_t mask[2] = {0x7c00, 0x801f};
    rnb_id_t light_id, mask_id;
    RNB_ColorCombine(1,0,1,0,0); RNB_AlphaCombine(1,0,1,0,0);
    RNB_AlphaTest(7); RNB_AlphaBlend(4,0,4,0);
    RNB_DepthComparison(4); RNB_DepthWrite(1); RNB_Clear(0,255,0);
    provider_raster_triangle("BASE");
    if (!provider_raster_sample(round,"BASE",0xffffffffU,0x03ee03eeU)) return 0;
    provider_raster_triangle("FAR");
    if (!provider_raster_sample(round,"FAR",0xffffffffU,0x03ee03eeU)) return 0;
    light_id = resource_allocate(4,4,3,6,6,RNB_ASPECT_1x1);
    mask_id = resource_allocate(2,1,11,7,7,RNB_ASPECT_2x1);
    if (light_id == RNB_NO_TEXTURE || mask_id == RNB_NO_TEXTURE) return 0;
    memset(light,128,sizeof(light));
    RNB_ManagedTextureUpload(light_id,light,0); RNB_ManagedTextureSource(light_id);
    RNB_ColorCombine(2,1,0,1,0); RNB_AlphaCombine(2,1,0,1,0);
    RNB_DepthComparison(2); RNB_DepthWrite(0); RNB_AlphaBlend(2,0,0,4);
    provider_raster_triangle("LIGHT");
    if (!provider_raster_sample(round,"LIGHT",0x7bef7befU,0x03ee03eeU)) return 0;
    RNB_ManagedTextureUpload(mask_id,mask,0); RNB_ManagedTextureSource(mask_id);
    RNB_AlphaBlend(4,0,4,0); RNB_AlphaReference(0); RNB_AlphaTest(4);
    provider_raster_triangle("MASK0");
    if (!provider_raster_sample(round,"MASK0",0x7bef7befU,0x03ee03eeU)) return 0;
    provider_raster_triangle("MASK1");
    if (!provider_raster_sample(round,"MASK1",0x001f001fU,0x03ee03eeU)) return 0;
    RNB_ManagedTextureSource(light_id); RNB_ColorCombine(2,2,1,1,0);
    RNB_AlphaTest(7); RNB_DepthComparison(7);
    provider_raster_triangle("MODULATE");
    if (!provider_raster_sample(round,"MODULATE",0x420839e7U,0x03ee03eeU)) return 0;
    RNB_ColorCombine(1,0,1,0,0); RNB_AlphaCombine(1,0,1,0,0);
    RNB_AlphaBlend(1,5,4,0);
    provider_raster_triangle("ALPHA0");
    if (!provider_raster_sample(round,"ALPHA0",0x420839e7U,0x03ee03eeU)) return 0;
    provider_raster_triangle("ALPHA1");
    if (!provider_raster_sample(round,"ALPHA1",0xf800f800U,0x03ee03eeU)) return 0;
    /* Retain texture alpha state while returning to flat opaque rendering. */
    RNB_AlphaCombine(2,1,0,1,0); RNB_AlphaBlend(4,0,4,0);
    RNB_DepthComparison(4); RNB_DepthWrite(1);
    provider_raster_triangle("RESTORE");
    if (!provider_raster_sample(round,"RESTORE",0x07e007e0U,0x03ef03efU)) return 0;
    printf("FRAME_RASTER_ROUND=PASS ROUND=%lu CASES=9 PAIRS=54\n",(unsigned long)round);
    return 1;
}

static int provider_device_test(int absent)
{
    static const uint32_t offsets[] = {0U, 239U * 2048U + 318U * 2U,
                                      479U * 2048U + 638U * 2U};
    rnb_device_t *owned = RNB_DeviceContext();
    rnb_hardware_t hardware;
    nq_sst_dos_t before;
    uint32_t round, buffer, i, pixel, linear = 0;
    rnb_id_t stale = RNB_NO_TEXTURE;
    for (round = 1; round <= 5; ++round) {
        before = owned->transport;
        if (!RNB_QueryBoards(&hardware)) {
            if (absent && !RNB_LastError() && !owned->initialized &&
                !memcmp(&before, &owned->transport, sizeof(before))) {
                puts("PROVIDER_ABSENT=PASS INITIALIZED=0 GPU_OWNED=0 TMU_OWNED=0");
                puts("RESOURCE_ABSENT=PASS");
                puts("FRAME_RASTER_ABSENT=PASS");
                return 1;
            }
            goto failed;
        }
        if (absent || memcmp(&before, &owned->transport, sizeof(before))) goto failed;
        printf("PROVIDER_DISCOVER ROUND=%lu TRANSPORT_UNCHANGED=1\n", (unsigned long)round);
        RNB_Init();
        if (RNB_LastError() || !RNB_QueryHardware(&hardware)) goto failed;
        if (hardware.num_sst != 1 || hardware.SSTs[0].sstBoard.VoodooConfig.nTexelfx != 1 ||
            hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam != 2 ||
            hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRev != -1 ||
            RNB_PaletteSupported()) goto failed;
        if (round == 1) puts("PROVIDER_PROFILE=DECLARED TMUS=1 TMU_BYTES=2097152 PALETTE=0");
        RNB_Select(0);
        if (!RNB_OpenWindow(0, RNB_RESOLUTION_640x480, RNB_REFRESH_60Hz,
                RNB_COLORFORMAT_ARGB, RNB_ORIGIN_UPPER_LEFT, 2, 1) ||
            RNB_ScreenWidth() != 640 || RNB_ScreenHeight() != 480 ||
            owned->gpu.draw_buffer != NQ_SST_BUFFER_BACK || !NQ_SST_TMU_Ready(&owned->tmu) ||
            RNB_IsBusy() || RNB_LastError()) goto failed;
        printf("PROVIDER_OPEN ROUND=%lu WIDTH=640 HEIGHT=480 DRAW=1 TMU_READY=1 ERROR=0\n",
               (unsigned long)round);
        for (buffer = 0; buffer < 2; ++buffer) {
            if (NQ_SST_SelectReadBuffer(&owned->gpu, (nq_sst_buffer_t)buffer)) goto failed;
            for (i = 0; i < 3; ++i) {
                if (NQ_SST_DOS_ReadLFB32(&owned->transport, offsets[i], &pixel)) goto failed;
                printf("PROVIDER_PIXEL ROUND=%lu BUFFER=%lu INDEX=%lu VALUE=%08lx\n",
                       (unsigned long)round, (unsigned long)buffer, (unsigned long)i, (unsigned long)pixel);
                if (pixel) goto failed;
            }
        }
        if (!provider_resources_test(round, &stale)) goto failed;
        if (!provider_raster_test(round)) goto failed;
        RNB_CloseWindow();
        if (RNB_LastError() || owned->gpu.owns_control || owned->tmu.owns_tmu ||
            owned->window_open || owned->transport.state != NQ_SST_DOS_OPEN) goto failed;
        printf("PROVIDER_CLOSE ROUND=%lu GPU_OWNED=0 TMU_OWNED=0 TRANSPORT_OPEN=1 ERROR=0\n",
               (unsigned long)round);
        RNB_Shutdown();
        if (RNB_LastError() || owned->initialized || owned->transport.state != NQ_SST_DOS_PARKED ||
            !owned->transport.mapped || owned->transport.selector || owned->transport.command_changed ||
            owned->transport.mapping_reused != (round != 1U)) goto failed;
        if (round == 1) linear = owned->transport.linear;
        if (linear != owned->transport.linear) goto failed;
        printf("PROVIDER_STOP ROUND=%lu STATE=5 MAPPED=1 SELECTOR=0 COMMAND_CHANGED=0 REUSED=%d LINEAR=%08lx ERROR=0\n",
               (unsigned long)round, owned->transport.mapping_reused, (unsigned long)linear);
    }
    puts("PROVIDER_LIFECYCLE=PASS ROUNDS=5 PIXEL_PAIRS=30 REUSED_MAPPINGS=4");
    if (!provider_resource_recovery(stale)) goto failed;
    puts("RESOURCE_SUITE=PASS ROUNDS=5 PIXEL_PAIRS=280 RECOVERY=1");
    puts("FRAME_RASTER_SUITE=PASS ROUNDS=5 CASES=45 PAIRS=270");
    return 1;
failed:
    printf("PROVIDER_FAILURE ERROR=%d\n", RNB_LastError());
    RNB_Shutdown();
    return 0;
}

int main(int argc, char **argv)
{
    nq_sst_dos_t dos = {0};
    nq_sst_device_t device = {0};
    nq_sst_dos_result_t result;
    uint32_t status;
    int identity = 0;
    int provider_lifecycle = 0;
    int round, reused = 0, expected_absence = 0, control = 0, display = 0, raster = 0, gradient = 0, present = 0, wbuffer = 0, camera = 0, texture_prep = 0, download_prep = 0, storage_prep = 0, gouraud = 0, fade = 0, blend = 0, clut_upload = 0, base_prep = 0, depthrect = 0, depthstate = 0, arena_prep = 0, bsp_prep = 0, tmu_startup = 0, tmu_identity = 0, texture_upload = 0, texture_upload_fault = 0, texture_sample = 0, i;
    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--expect-no-card")) expected_absence = 1;
        else if (!strcmp(argv[i], "--identity")) ++identity;
        else if (!strcmp(argv[i], "--control")) { ++control; provider_lifecycle = 1; }
        else if (!strcmp(argv[i], "--display")) { ++control; display = 1; }
        else if (!strcmp(argv[i], "--raster")) { ++control; raster = 1; }
        else if (!strcmp(argv[i], "--gradient")) { ++control; gradient = 1; }
        else if (!strcmp(argv[i], "--present")) { ++control; present = 1; }
        else if (!strcmp(argv[i], "--wbuffer")) { ++control; wbuffer = 1; }
        else if (!strcmp(argv[i], "--camera")) { ++control; camera = 1; }
        else if (!strcmp(argv[i], "--texture-prep")) { ++control; texture_prep = 1; }
        else if (!strcmp(argv[i], "--download-prep")) { ++control; download_prep = 1; }
        else if (!strcmp(argv[i], "--storage-prep")) { ++control; storage_prep = 1; }
        else if (!strcmp(argv[i], "--gouraud")) { ++control; gouraud = 1; }
        else if (!strcmp(argv[i], "--fade")) { ++control; fade = 1; }
        else if (!strcmp(argv[i], "--blend")) { ++control; blend = 1; }
        else if (!strcmp(argv[i], "--clut-upload")) { ++control; clut_upload = 1; }
        else if (!strcmp(argv[i], "--base-prep")) { ++control; base_prep = 1; }
        else if (!strcmp(argv[i], "--depth-rect")) { ++control; depthrect = 1; }
        else if (!strcmp(argv[i], "--depth-state")) { ++control; depthstate = 1; }
        else if (!strcmp(argv[i], "--arena-prep")) { ++control; arena_prep = 1; }
        else if (!strcmp(argv[i], "--bsp-prep")) { ++control; bsp_prep = 1; }
        else if (!strcmp(argv[i], "--tmu-startup")) { ++control; tmu_startup = 1; }
        else if (!strcmp(argv[i], "--tmu-identity")) { ++control; tmu_startup = 1; display = 1; tmu_identity = 1; }
        else if (!strcmp(argv[i], "--texture-upload")) { ++control; tmu_startup = 1; texture_upload = 1; }
        else if (!strcmp(argv[i], "--texture-upload-fault")) { ++control; tmu_startup = 1; texture_upload = 1; texture_upload_fault = 1; }
        else if (!strcmp(argv[i], "--texture-sample")) { ++control; tmu_startup = 1; display = 1; texture_sample = 1; }
        else { puts("Usage: NQCTRL [--identity|--control|--display|--raster|--gradient|--present|--wbuffer|--camera|--texture-prep|--download-prep|--storage-prep|--gouraud|--fade|--blend|--clut-upload|--base-prep|--depth-rect|--depth-state|--arena-prep|--bsp-prep|--tmu-startup|--tmu-identity|--texture-upload|--texture-upload-fault|--texture-sample] [--expect-no-card]"); return 2; }
    }
    if (identity && control) { puts("Identity cannot be combined with a control mode."); return 2; }
    if (!identity && !control) { puts("Select exactly one diagnostic mode."); return 2; }
    puts("NQCTRL_VERSION=44");
    puts("BACKEND=NATIVE_DOS_PCI_BIOS_DPMI");
    puts(provider_lifecycle ? "RENDERING=GPU_PROVIDER_RASTER" : texture_sample ? "RENDERING=GPU_TEXTURE_SAMPLE" : texture_upload_fault ? "RENDERING=GPU_TEXTURE_UPLOAD_FAULT" : depthstate ? "RENDERING=GPU_DEPTH_STATE" : depthrect ? "RENDERING=GPU_DEPTH_RECTANGLES" : clut_upload ? "RENDERING=GPU_CLUT_SUBMISSION" : blend ? "RENDERING=GPU_SOLID_ALPHA" : fade ? "RENDERING=GPU_SPATIAL_FADE" : gouraud ? "RENDERING=GPU_GOURAUD" : camera ? "RENDERING=GPU_CAMERA_SCENE" : wbuffer ? "RENDERING=GPU_W_BUFFER" : present ? "RENDERING=GPU_BACKBUFFER_PRESENT" : gradient ? "RENDERING=GPU_DEPTH_GRADIENT" : raster ? "RENDERING=GPU_TRIANGLE_DEPTH" : display ? "RENDERING=GPU_FASTFILL" : "RENDERING=NONE");
    puts("MAPPING_POLICY=PROCESS_LIFETIME");
    if (identity) {
        puts("IDENTITY_VERSION=1");
        puts("IDENTITY_CONTROL_INIT=NOT_RUN");
        puts("IDENTITY_TMU_COUNT=UNOBSERVED");
        puts("IDENTITY_TMU_REVISION=UNOBSERVED");
        puts("IDENTITY_TMU_BYTES=UNOBSERVED");
        puts("IDENTITY_DAC_PART=UNOBSERVED");
        puts("IDENTITY_DRAM_GRADE=UNOBSERVED");
        puts("IDENTITY_BOARD_PROFILE=UNQUALIFIED");
        puts("MODE=IDENTITY");
    }
    if (!identity) puts(texture_sample ? "MODE=TEXTURE_SAMPLE" : texture_upload_fault ? "MODE=TEXTURE_UPLOAD_FAULT" : texture_upload ? "MODE=TEXTURE_UPLOAD" : tmu_identity ? "MODE=TMU_IDENTITY" : (tmu_startup && display) ? "MODE=TMU_DISPLAY" : tmu_startup ? "MODE=TMU_STARTUP" : bsp_prep ? "MODE=BSP_PREP" : arena_prep ? "MODE=ARENA_PREP" : depthstate ? "MODE=DEPTH_STATE" : depthrect ? "MODE=DEPTHRECT" : base_prep ? "MODE=BASE_PREP" : clut_upload ? "MODE=CLUT_UPLOAD" : blend ? "MODE=BLEND" : fade ? "MODE=FADE" : gouraud ? "MODE=GOURAUD" : storage_prep ? "MODE=STORAGE_PREP" : download_prep ? "MODE=DOWNLOAD_PREP" : texture_prep ? "MODE=TEXTURE_PREP" : camera ? "MODE=CAMERA" : wbuffer ? "MODE=WBUFFER" : present ? "MODE=PRESENT" : gradient ? "MODE=GRADIENT" : raster ? "MODE=RASTER" : display ? "MODE=DISPLAY" : control ? "MODE=CONTROL" : "MODE=TRANSPORT");
    if (texture_sample && !expected_absence)
        puts("TEXTURE_UPLOAD_TLOD_BOUNDS_PROTOCOL=1");
    if (clut_upload) puts("CLUT_DISPLAY_GAMMA=UNVALIDATED");
    if (provider_lifecycle && !provider_device_test(expected_absence)) {
        puts("RESULT=FAIL"); return 1;
    }
    dos.mapping_policy = NQ_SST_DOS_PROCESS_MAPPING;
    dos.aperture = control ? NQ_SST_DOS_GRAPHICS_APERTURE : NQ_SST_DOS_CONTROL_APERTURE;
    for (round = 0; round < 5; ++round) {
        result = NQ_SST_DOS_Open(&dos);
        if (expected_absence && result == NQ_SST_DOS_NO_CARD) {
            puts("RESULT=EXPECTED_NO_CARD");
            return 0;
        }
        if (result != NQ_SST_DOS_OK || expected_absence) {
            printf("OPEN_ERROR=%u CLEANUP_ERROR=%u STATE=%u\n",
                (unsigned)result, (unsigned)dos.cleanup_error, (unsigned)dos.state);
            if (result == NQ_SST_DOS_OK) NQ_SST_DOS_Close(&dos);
            puts("RESULT=FAIL");
            return 1;
        }
        printf("ROUND=%d BDF=%04x BASE=%08lx LINEAR=%08lx REUSED=%d\n", round + 1,
            dos.bdf, (unsigned long)dos.physical, (unsigned long)dos.linear, dos.mapping_reused);
        printf("APERTURE_BYTES=%lu\n", (unsigned long)dos.mapped_bytes);
        fflush(stdout);
        reused += dos.mapping_reused;
        if (control) {
            nq_sst_result_t initialized = NQ_SST_ControlInit(&device, &dos.io, NQ_SST_DEFAULT_READ_BUDGET);
            printf("CONTROL_INIT=%u DAC=%u STATE=%u CLEANUP=%u\n", (unsigned)initialized,
                (unsigned)device.dac, (unsigned)device.state, (unsigned)device.cleanup_error);
            if (initialized != NQ_SST_OK) {
                if (device.owns_control) {
                    nq_sst_result_t cleanup = NQ_SST_ControlShutdown(&device);
                    printf("CONTROL_RECOVERY=%u OWNED=%d\n", (unsigned)cleanup, device.owns_control);
                }
                if (!device.owns_control) NQ_SST_DOS_Close(&dos);
                puts("RESULT=FAIL");
                return 1;
            }
        }
        if (identity) {
            nq_identity_observation_t observation;
            nq_sst_result_t observed = identity_read(&dos.io, &observation);
            if (observed != NQ_SST_OK) {
                printf("IDENTITY_ERROR=%u\n", (unsigned)observed);
                NQ_SST_DOS_Close(&dos);
                puts("RESULT=FAIL");
                return 1;
            }
            status = observation.status;
            printf("IDENTITY_ROUND=%d PCI_CLASS_REV=%08lx INIT_ENABLE=%08lx STATUS=%08lx ",
                round + 1, (unsigned long)observation.pci_class_revision,
                (unsigned long)observation.init_enable, (unsigned long)observation.status);
            if (observation.fbi_init3_valid)
                printf("FBI_INIT3=%08lx FBI_MEMORY_CODE=%lu\n", (unsigned long)observation.fbi_init3,
                    (unsigned long)((observation.fbi_init3 >> 8) & 7U));
            else puts("FBI_INIT3=UNOBSERVED FBI_MEMORY_CODE=UNOBSERVED");
        } else if (dos.io.read32(&dos, 0, &status) || dos.io.delay_us(&dos, 300)) {
            puts("TRANSPORT_IO_ERROR=1");
            if (!device.owns_control || NQ_SST_ControlShutdown(&device) == NQ_SST_OK)
                NQ_SST_DOS_Close(&dos);
            puts("RESULT=FAIL");
            return 1;
        }
        printf("STATUS=%08lx\n", (unsigned long)status);
        if (control) {
            uint32_t reads;
            nq_sst_result_t drained = NQ_SST_Drain(&dos.io, NQ_SST_DEFAULT_READ_BUDGET, &reads);
            printf("DRAIN=%u READS=%lu\n", (unsigned)drained, (unsigned long)reads);
            if (drained != NQ_SST_OK) {
                if (NQ_SST_ControlShutdown(&device) == NQ_SST_OK) NQ_SST_DOS_Close(&dos);
                puts("RESULT=FAIL");
                return 1;
            }
            if ((tmu_startup && !tmu_startup_test(&device, display || texture_upload)) ||
                (display && !display_test(&dos, &device, round == 4)) ||
                (tmu_startup && display && !tmu_link_after_mode_check(&device)) ||
                (texture_upload && !texture_upload_test(&dos, &device)) ||
                (texture_upload_fault && !texture_upload_fault_test(&dos, &device)) ||
                (texture_sample && !engine_texture_upload_test(&dos, &device)) ||
                (texture_sample && !textured_sampling_test(&dos, &device)) ||
                (tmu_identity && !tmu_identity_test(&device, &dos)) ||
                (tmu_startup && (display || texture_upload) && !tmu_shutdown_check(&device)) ||
                (texture_sample && !textured_fault_after_effect_capture(&dos, &device)) ||
                (raster && !raster_test(&dos, &device, round == 4)) ||
                (gradient && !gradient_test(&dos, &device, round == 4)) ||
                (present && !present_test(&dos, &device, round == 4)) ||
                (wbuffer && !w_test(&dos, &device, round == 4)) ||
                (camera && !camera_with_environment(&dos, &device, round)) ||
                (texture_prep && !texture_preparation_test(round==4)) ||
                (download_prep && !download_preparation_test(round==4)) ||
                (storage_prep && !storage_preparation_test(round==4)) ||
                (gouraud && !gouraud_with_environment(&dos,&device,round)) ||
                (fade && !fade_with_environment(&dos,&device,round)) ||
                (blend && !overlay_with_environment(&dos,&device,round)) ||
                (clut_upload && !clut_with_environment(&dos,&device,round)) ||
                (depthrect && (!depthrect_with_environment(&dos,&device,round) ||
                    !b7_depth_test(&dos,&device,round))) ||
                (depthstate && !depthstate_with_environment(&dos,&device,round)) ||
                (arena_prep && !arena_with_environment(round)) ||
                (bsp_prep && (!NQ_NativeBrushContract() || !bsp_with_environment(round))) ||
                (base_prep && !base_preparation_test(round))) {
                if (tmu_startup && tmu_lifecycle.owns_tmu) {
                    nq_sst_result_t tmu_cleanup = NQ_SST_TMU_Shutdown(&tmu_lifecycle);
                    printf("TMU_FAILURE_CLEANUP=%u READY=%d OWNED=%d LINK_OWNED=%d\n",
                        (unsigned)tmu_cleanup, NQ_SST_TMU_Ready(&tmu_lifecycle),
                        tmu_lifecycle.owns_tmu, device.tmu_link_owned);
                }
                if (NQ_SST_ControlShutdown(&device) == NQ_SST_OK) NQ_SST_DOS_Close(&dos);
                puts("RESULT=FAIL");
                return 1;
            }
            nq_sst_result_t cleanup = NQ_SST_ControlShutdown(&device);
            printf("CONTROL_SHUTDOWN=%u STATE=%u OWNED=%d\n", (unsigned)cleanup,
                (unsigned)device.state, device.owns_control);
            if (cleanup != NQ_SST_OK) { puts("RESULT=FAIL"); return 1; }
            if (depthstate) {
                if (device.depth_ready || device.depth_encoding!=NQ_SST_DEPTH_ENCODING_UNSET) { puts("RESULT=FAIL");return 1; }
                puts("DEPTH_STATE_RESET=PASS ENCODING=UNSET READY=0");
            }
        }
        result = NQ_SST_DOS_Close(&dos);
        printf("CLOSE=%u STATE=%u MAPPED=%d SELECTOR=%x COMMAND_CHANGED=%d\n",
            (unsigned)result, (unsigned)dos.state, dos.mapped, dos.selector, dos.command_changed);
        if (result != NQ_SST_DOS_OK || dos.state != NQ_SST_DOS_PARKED || dos.selector || dos.command_changed) {
            puts("RESULT=FAIL");
            return 1;
        }
    }
    puts("ROUNDS=5");
    printf("REUSED_MAPPINGS=%d\n", reused);
    if (reused != 4) { puts("RESULT=FAIL"); return 1; }
    puts("RESULT=PASS");
    return 0;
}
