/* SPDX-License-Identifier: GPL-2.0-or-later
 * Production raster provider with independent numeric plane/register oracles.
 */
#include "renderer/r_native_sst_device.h"
#include "renderer/r_native_sst_resources.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static rnb_device_t device;
static rnb_texture_binding_t binding;
static uint32_t offsets[4096], words[4096], count, operations, reads;
static uint32_t fault, late, empty_reads, registers[256];
static int after_effect, need_binding;
static uint32_t observed;
static int step(void)
{
    ++operations;
    if (fault && operations > fault) ++late;
    return operations == fault;
}
static int read32(void *context, uint32_t offset, uint32_t *value)
{
    int fail = step(); (void)context;
    if (fail && !after_effect) return -1;
    ++reads;
    *value = offset ? registers[offset / 4] : (empty_reads ? (--empty_reads, 0U) : 63U);
    return fail ? -1 : 0;
}
static int write32(void *context, uint32_t offset, uint32_t value)
{
    int fail = step(); (void)context;
    if (fail && !after_effect) return -1;
    assert(count < 4096 && offset / 4 < 256);
    offsets[count] = offset; words[count++] = value; registers[offset / 4] = value;
    return fail ? -1 : 0;
}
rnb_device_t *RNB_DeviceContext(void) { return &device; }
int RNB_DeviceRequireMode(void) { return !device.error; }
int RNB_DeviceFail(int error);
int RNB_DeviceWriteRasterPacket(const nq_sst_dos_mmio_write_t *packet, uint32_t words)
{
    uint32_t i;
    for (i = 0; i < words; ++i)
        if (write32(device.gpu.io.context, packet[i].offset, packet[i].value)) return 0;
    return 1;
}
int RNB_TextureBinding(rnb_texture_binding_t *out)
{
    ++need_binding; *out = binding; return 1;
}
#include "../../../src/renderer/r_native_sst_raster.c"
int RNB_DeviceFail(int error)
{
    RNB_RasterInvalidate();
    if (!device.error) device.error = error;
    device.gpu.depth_ready = 0; device.gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    device.gpu.state = NQ_SST_FAULT; return 0;
}

static void reset(void)
{
    memset(&device, 0, sizeof(device)); memset(registers, 0, sizeof(registers));
    count = operations = reads = fault = late = empty_reads = 0;
    after_effect = need_binding = 0;
    observed = 0;
    device.gpu.io.read32 = read32; device.gpu.io.write32 = write32;
    device.gpu.read_budget = 8; device.gpu.owns_control = device.gpu.depth_ready = 1;
    device.gpu.state = NQ_SST_MODE_READY; device.gpu.draw_buffer = NQ_SST_BUFFER_BACK;
    binding = (rnb_texture_binding_t){0x1234,0x08241a01,0x514,5,5,0};
    RNB_RasterBegin();
}
static rnb_vertex_t make(float x, float y)
{
    rnb_vertex_t v = {0};
    v.x = x; v.y = y; v.r = 20 + x * 1.5f + y * 0.25f;
    v.g = 128; v.b = 64; v.a = 64 + x;
    v.ooz = 1000.25f + x * 0.125f + y * 0.25f;
    v.oow = 0.5f + x / 1024.0f;
    v.tmuvtx[0].sow = x * 0.5f; v.tmuvtx[0].tow = y * 0.25f;
    v.tmuvtx[0].oow = 12345; /* Shared-W profile must ignore this field. */
    return v;
}
static void pipeline(void)
{
    RNB_ColorCombine(2,2,1,1,0); RNB_AlphaCombine(2,1,0,1,0);
    RNB_AlphaTest(4); RNB_DepthComparison(6); RNB_DepthWrite(1);
}
static uint32_t value(uint32_t offset)
{
    uint32_t i;
    for (i = count; i; --i) if (offsets[i-1] == offset) return words[i-1];
    assert(0); return 0;
}
static float number(uint32_t offset)
{
    uint32_t u = value(offset); float f; memcpy(&f, &u, 4); return f;
}

static void observe(void *context, const rnb_raster_trace_t *record)
{
    static const uint32_t state_offsets[13] = {0x110,0x114,0x118,0x11c,0x104,0x108,0x10c,
                                              0x144,0x14c,0x300,0x304,0x308,0x30c};
    uint32_t i, p;
    assert(context == &observed && count && offsets[count - 1] == 0x100);
    assert(record->command == words[count - 1]);
    for (i = 0; i < 13; ++i)
        if (i < 9 || (record->state[4] & (1U << 27)))
            assert(record->state[i] == registers[state_offsets[i] / 4]);
    for (i = 0; i < 6; ++i)
        assert(record->xy[i] == registers[(0x008 + i * 4) / 4]);
    for (p = 0; p < 8; ++p) {
        if (record->used_planes & (1U << p)) {
            assert(record->planes[p][0] == registers[(0x0a0 + p * 4) / 4]);
            assert(record->planes[p][1] == registers[(0x0c0 + p * 4) / 4]);
            assert(record->planes[p][2] == registers[(0x0e0 + p * 4) / 4]);
        } else assert(!record->planes[p][0] && !record->planes[p][1] && !record->planes[p][2]);
    }
    ++observed;
}

int main(void)
{
    static const unsigned perm[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    rnb_vertex_t v[3] = {make(8.5f,8.5f),make(40.5f,8.5f),make(8.5f,40.5f)}, bad;
    uint32_t reference_offsets[48], reference_words[48], n, i, p, a, end;
    reset(); pipeline(); RNB_DrawTriangle(&v[0],&v[1],&v[2]);
    assert(!observed);
    n = count; memcpy(reference_offsets,offsets,n*4); memcpy(reference_words,words,n*4);
    for (p = 0; p < 6; ++p) {
        reset(); pipeline();
        RNB_RasterTraceSet(observe, &observed);
        RNB_DrawTriangle(&v[perm[p][0]],&v[perm[p][1]],&v[perm[p][2]]);
        assert(observed == 1);
        assert(!device.error && need_binding == 1 && count < 48 && reads == 1);
        assert(value(0x008) == 136 && value(0x010) == 648 && value(0x018) == 136);
        assert(number(0x0ac) == v[0].ooz && number(0x0cc) == 0.125f && number(0x0ec) == 0.25f);
        assert(number(0x0c0) == 1.5f && number(0x0e0) == 0.25f);
        assert(number(0x0bc) == v[0].oow && number(0x0dc) == 1.0f/1024.0f);
        assert(value(0x104) == 0x0c002405 && value(0x100) == 0);
        assert(value(0x110) == 0x47d1 && value(0x30c) == 0x1234);
        assert(device.gpu.depth_encoding == NQ_SST_DEPTH_ENCODING_Z);
        assert(count == n && !memcmp(offsets,reference_offsets,n*4) && !memcmp(words,reference_words,n*4));
    }
    /* Actual demo1 frame-170 input: Quake's pixel-center projection reaches
     * half a pixel above the clip rectangle. The rasterizer clips it. */
    {
        static const float input[3][6] = {
            {635.499268f,-0.49957782f,2968.09766f,0.045290269f,8.08847904f,0.405625701f},
            {635.499023f,431.499603f,2968.09448f,0.0452902205f,8.08847523f,5.87396717f},
            {3.50057793f,431.499634f,2968.08691f,0.045290105f,0.0884920731f,5.87396049f}};
        rnb_vertex_t captured[3];
        for (i = 0; i < 3; ++i) {
            captured[i] = make(input[i][0],input[i][1]);
            captured[i].r = captured[i].g = captured[i].b = captured[i].a = 255;
            captured[i].ooz = input[i][2]; captured[i].oow = input[i][3];
            captured[i].tmuvtx[0].sow = input[i][4]; captured[i].tmuvtx[0].tow = input[i][5];
        }
        for (p = 0; p < 6; ++p) {
            reset(); pipeline();
            RNB_DrawTriangle(&captured[perm[p][0]],&captured[perm[p][1]],&captured[perm[p][2]]);
            assert(!device.error && count > 0);
            assert(value(0x00c) == 0xfff8 && value(0x118) == 640 && value(0x11c) == 480);
            if (!p) { n = count; memcpy(reference_offsets,offsets,n*4); memcpy(reference_words,words,n*4); }
            else assert(count == n && !memcmp(offsets,reference_offsets,n*4) && !memcmp(words,reference_words,n*4));
        }
    }
    /* Both signs of the largest determinant exceed signed 32-bit range.
     * Supplied affine Z coefficients provide an independent gradient oracle. */
    for (a = 0; a < 2; ++a) {
        rnb_vertex_t edge[3];
        edge[0] = make(-2048,-2048);
        edge[1] = make(a ? -2048 : 2047.9375f,a ? 2047.9375f : -2048);
        edge[2] = make(a ? 2047.9375f : -2048,2047.9375f);
        for (i = 0; i < 3; ++i) {
            edge[i].r = edge[i].g = edge[i].b = edge[i].a = 128;
            edge[i].ooz = 20000 + edge[i].x * 0.125f + edge[i].y * 0.25f;
            edge[i].oow = 1;
        }
        for (p = 0; p < 6; ++p) {
            reset(); pipeline();
            RNB_DrawTriangle(&edge[perm[p][0]],&edge[perm[p][1]],&edge[perm[p][2]]);
            assert(!device.error && value(0x008) == 0x8000 && value(0x00c) == 0x8000);
            assert(number(0x0cc) == 0.125f && number(0x0ec) == 0.25f);
            assert(value(0x100) == (a ? 0x80000000U : 0U));
        }
    }
    reset(); pipeline(); bad = make(-0.01f,-0.01f);
    RNB_DrawTriangle(&bad,&v[1],&v[2]);
    assert(!device.error && value(0x008) == 0xffff && value(0x00c) == 0xffff);
    {
        rnb_vertex_t line[3] = {make(-2048,-2048),make(0,0),make(2047.9375f,2047.9375f)};
        for (i = 0; i < 3; ++i) {
            line[i].r = line[i].g = line[i].b = line[i].a = 128;
            line[i].ooz = 20000; line[i].oow = 1;
        }
        reset(); pipeline(); RNB_DrawTriangle(&line[0],&line[1],&line[2]);
        assert(!device.error && !operations && !count);
    }
    /* A large deterministic plane set checks sub-integer depth and both signs
     * with integer/half-grid origins, against supplied affine coefficients. */
    for (i = 0; i < 1000; ++i) {
        float sx = (float)(i % 17) / 8.0f - 1.0f, sy = (float)(i % 13) / 8.0f - 0.75f;
        reset(); pipeline();
        for (p = 0; p < 3; ++p) v[p].ooz = 1000.25f + v[p].x * sx + v[p].y * sy;
        RNB_DrawTriangle(&v[0],&v[2],&v[1]);
        assert(!device.error && number(0x0cc) == sx && number(0x0ec) == sy);
    }
    reset(); pipeline(); RNB_DrawTriangle(&v[0],&v[1],&v[2]);
    assert(!observed);
    RNB_RasterTraceSet(observe, &observed);
    count = reads = 0; raster.credits = 63;
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); end = count;
    assert(observed == 1);
    assert(!reads && end == 28); /* RGB, Z, STW: 7 complete parameter planes. */
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(!reads && count == end * 2);
    assert(observed == 2);
    RNB_RasterInvalidate(); count = reads = 0;
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(reads == 1 && count > end);
    assert(observed == 3);
    RNB_RasterTraceSet(NULL, &observed);
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(observed == 3);
    RNB_RasterTraceSet(observe, &observed);
    RNB_RasterBegin(); pipeline();
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(observed == 3);
    reset(); pipeline(); empty_reads = 7;
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(reads == 8 && !device.error);
    reset(); pipeline(); empty_reads = 8;
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(device.error == NQ_SST_TIMEOUT && !count);
    /* Every failed FIFO read / state, gradient, start or command write is
     * tested both before and after its effect. No later IO is allowed. */
    reset(); pipeline(); RNB_DrawTriangle(&v[0],&v[1],&v[2]); end = operations;
    for (a = 0; a < 2; ++a) for (i = 1; i <= end; ++i) {
        reset(); pipeline(); fault = i; after_effect = a;
        RNB_RasterTraceSet(observe, &observed);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        assert(device.error == NQ_SST_IO_ERROR && !raster.valid && !raster.credits && !observed);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(!late && operations == i);
    }
    reset(); pipeline(); binding.uniform_lod8 = 1;
    RNB_RasterTraceSet(observe, &observed);
    RNB_DrawTriangle(&v[0],&v[1],&v[2]);
    assert(observed == 1);
    assert(!device.error && !(value(0x300)&1) && number(0x0b4) == 128 && number(0x0d4) == 256);
    assert(number(0x0ac) == v[0].ooz && number(0x0cc) != 0);
    reset(); pipeline(); RNB_AlphaCombine(2,2,1,1,0);
    RNB_DrawTriangle(&v[0],&v[1],&v[2]);
    assert(!device.error && count == 45 && number(0x0d0) == 1.0f);
    for (i = 0; i < 8; ++i) {
        reset();
        if (i == 0) RNB_Cull(1);
        if (i == 1) RNB_DepthMode(0);
        if (i == 2) RNB_AlphaControlsLighting(2);
        if (i == 3) RNB_AlphaReference(256);
        if (i == 4) RNB_ColorCombine(0,0,0,0,0);
        if (i == 5) RNB_AlphaCombine(1,0,1,0,1);
        if (i == 6) RNB_AlphaBlend(4,0,1,0);
        if (i == 7) RNB_ChromakeyValue(0x1000000);
        assert(device.error && !operations);
    }
    /* Flat opaque particles can retain a previous texture alpha combiner;
     * unused alpha must not require a binding, W or texture iterators. */
    reset(); pipeline(); RNB_ColorCombine(1,0,1,0,0); RNB_AlphaTest(7);
    RNB_RasterTraceSet(observe, &observed);
    v[0].oow = v[1].oow = v[2].oow = 0;
    RNB_DrawTriangle(&v[0],&v[1],&v[2]); assert(!device.error && !need_binding && !(value(0x104)&(1U<<27)) && observed == 1);
    reset(); RNB_DepthWrite(0); device.gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_W;
    RNB_Clear(0x102030,255,123); assert(!device.error && device.gpu.depth_encoding == NQ_SST_DEPTH_ENCODING_W);
    RNB_DepthWrite(1); RNB_Clear(0,255,0); assert(!device.error && device.gpu.depth_ready);
    for (i = 0; i < 7; ++i) {
        reset(); bad = make(8,8);
        if (i == 0) bad.x = NAN;
        if (i == 1) bad.y = INFINITY;
        if (i == 2) bad.ooz = 65536;
        if (i == 3) bad.r = -1;
        if (i == 4) bad.a = NAN;
        if (i == 5) bad.x = -2048.0625f;
        if (i == 6) bad.y = 2048;
        RNB_DrawTriangle(&bad,&v[1],&v[2]); assert(device.error && !operations);
    }
    reset(); RNB_DrawTriangle(&v[0],&v[0],&v[0]); assert(!device.error && !operations);
    RNB_RasterTraceSet(observe, &observed);
    RNB_DrawTriangle(&v[0],&v[0],&v[0]); assert(!observed);

    /* The fused base+lightmap pair reproduces the two-single-call FIFO stream
     * word for word when the halves describe different geometry: build 1,
     * unchanged state switch, build 2 with the same shadow dedup, then one
     * reserve and one packet write. */
    {
        uint32_t single_offsets[128], single_words[128], single_count;
        uint32_t single_registers[256];
        /* The flat-particle check above leaves oow at zero; restore the
         * textured reference triangle this block compares against. */
        v[0] = make(8.5f,8.5f); v[1] = make(40.5f,8.5f); v[2] = make(8.5f,40.5f);
        reset(); pipeline();
        RNB_RasterTraceSet(observe, &observed);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        assert(observed == 2);
        single_count = count;
        assert(single_count <= 128);
        memcpy(single_offsets, offsets, single_count * 4);
        memcpy(single_words, words, single_count * 4);

        /* Warm the shadow state with one single, then capture two more
         * singles: the fused pair must reproduce those last 46 words in one
         * burst with one reservation read. */
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        count = reads = 0;
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        RNB_DrawTriangle(&v[1],&v[2],&v[0]);
        assert(observed == 5);
        single_count = count;
        assert(single_count <= 128);
        memcpy(single_offsets, offsets, single_count * 4);
        memcpy(single_words, words, single_count * 4);

        reset(); pipeline();
        observed = 0;
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        RNB_RasterTraceSet(observe, &observed);
        count = reads = 0;
        RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                               &v[1],&v[2],&v[0]);
        assert(!device.error && observed == 2 && reads == 1);
        assert(count == single_count);
        assert(!memcmp(offsets, single_offsets, single_count * 4));
        assert(!memcmp(words, single_words, single_count * 4));

        /* Production lightmap shape: the halves share screen geometry and
         * every vertex field except the texture coordinates. The fused pair
         * skips the XY and shared-input plane writes half one already made,
         * so the stream is shorter but the final register state and both
         * traces match the two-single-call sequence. */
        {
            rnb_vertex_t paired[3];
            paired[0] = v[0]; paired[1] = v[1]; paired[2] = v[2];
            paired[0].tmuvtx[0].sow = 3.5f; paired[0].tmuvtx[0].tow = 7.25f;
            paired[1].tmuvtx[0].sow = 8.5f; paired[1].tmuvtx[0].tow = 2.5f;
            paired[2].tmuvtx[0].sow = 1.5f; paired[2].tmuvtx[0].tow = 9.75f;
            reset(); pipeline();
            RNB_DrawTriangle(&v[0],&v[1],&v[2]);
            RNB_DrawTriangle(&paired[0],&paired[1],&paired[2]);
            single_count = count;
            assert(single_count <= 128);
            memcpy(single_registers, registers, sizeof(single_registers));
            reset(); pipeline();
            /* No trace observer here: the first half's recorded S/T planes no
             * longer match the register file once the second half overwrites
             * them, and the observer oracle compares records to registers. */
            RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                                   &paired[0],&paired[1],&paired[2]);
            assert(!device.error && reads == 1);
            assert(count < single_count);
            assert(!memcmp(registers, single_registers, sizeof(single_registers)));
        }

        /* Identical halves: the second half adds only the command word. */
        reset(); pipeline();
        RNB_RasterTraceSet(observe, &observed);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        single_count = count;
        assert(single_count <= 128);
        memcpy(single_registers, registers, sizeof(single_registers));
        reset(); pipeline();
        observed = 0;
        RNB_RasterTraceSet(observe, &observed);
        RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                               &v[0],&v[1],&v[2]);
        assert(!device.error && observed == 2 && reads == 1);
        assert(count < single_count);
        assert(!memcmp(registers, single_registers, sizeof(single_registers)));

        /* FIFO exhaustion across the pair times out once, with no writes. */
        reset(); pipeline(); empty_reads = 8;
        RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                               &v[0],&v[1],&v[2]);
        assert(device.error == NQ_SST_TIMEOUT && !count && observed == 0);

        /* Every failed fused read/state/geometry/command write is tested
         * before and after its effect; no later IO and no traced half. */
        reset(); pipeline();
        RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                               &v[0],&v[1],&v[2]);
        end = operations;
        for (a = 0; a < 2; ++a) for (i = 1; i <= end; ++i) {
            reset(); pipeline(); fault = i; after_effect = a;
            RNB_RasterTraceSet(observe, &observed);
            RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                                   &v[0],&v[1],&v[2]);
            assert(device.error == NQ_SST_IO_ERROR && !raster.valid);
            /* A fault after half 1's burst legitimately leaves it traced. */
            assert(!raster.credits && observed <= 1);
            RNB_DrawTrianglePaired(&v[0],&v[1],&v[2], 0, NULL,
                                   &v[0],&v[1],&v[2]);
            assert(!late && operations == i);
        }
        RNB_RasterTraceSet(NULL, &observed);
    }
    {
        float fog[64]; uint32_t expected[32];
        for (i = 0; i < 64U; ++i) fog[i] = (float)i / 63.0f;
        assert(NQ_FogPackTable(fog, expected) == NQ_FOG_OK);
        reset(); pipeline();
        RNB_FogMode(RNB_FOG_TABLE); RNB_FogColor(0x123456U); RNB_FogTable(fog);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        assert(value(0x108) == 1U && value(0x12c) == 0x123456U);
        for (i = 0; i < 32U; ++i) assert(value(0x160U + i * 4U) == expected[i]);
        /* A 2D primitive writes fogMode=0 directly and invalidates the
         * triangle-state cache; the next 3D draw must restore fog. */
        RNB_Clear(0,0,0);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        assert(value(0x108) == 1U);
        RNB_FogMode(RNB_FOG_DISABLE);
        RNB_DrawTriangle(&v[0],&v[1],&v[2]);
        assert(value(0x108) == 0U);
        reset(); pipeline();
        RNB_FogMode(7); assert(device.error == NQ_SST_UNSUPPORTED);
        reset(); pipeline();
        RNB_FogColor(0x1000000U); assert(device.error == NQ_SST_INVALID);
        reset(); pipeline();
        RNB_FogTable(0); assert(device.error == NQ_SST_INVALID);
    }
    puts("Owned raster host PASS: 1000 fractional planes, six permutations, shared W, flat/texture state, fog mode/table/color, FIFO credits/timeouts, every before/after-effect IO fault, clear and quarantine");
    return 0;
}
