/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party shared-frontend raster provider. Register facts: SST-1 rev1.61
 * sections 5.2-5.20 and 9.4. No vendor implementation or ABI is incorporated.
 */
#include "r_native_sst_backend.h"
#include "r_native_sst_device.h"
#include "r_native_sst_resources.h"
#include "r_native_sst_raster.h"
#include "tests/bench486/bench486_profile.h"
#include <string.h>

typedef nq_sst_dos_mmio_write_t word_t;
typedef struct { int32_t x, y; float p[8]; } vertex_t;
static struct {
    int color, alpha, lighting, chroma, compare, depth_write, alpha_test;
    uint32_t alpha_ref, constant, chromakey, blend, credits, valid;
    uint32_t shadow[13];
} raster;
static rnb_raster_trace_fn trace_observer;
static void *trace_context;

void RNB_RasterTraceSet(rnb_raster_trace_fn observer, void *context)
{
    trace_observer = observer;
    trace_context = observer ? context : NULL;
}

void RNB_RasterInvalidate(void) { raster.valid = raster.credits = 0; }
void RNB_RasterBegin(void)
{
    RNB_RasterTraceSet(NULL, NULL);
    memset(&raster, 0, sizeof(raster));
    raster.compare = raster.alpha_test = RNB_CMP_ALWAYS;
    raster.blend = (4U << 8) | (4U << 16);
}

int RNB_DrawParticleRect(uint32_t left, uint32_t top, uint32_t right,
        uint32_t bottom, uint32_t rgb, uint32_t depth)
{
    rnb_device_t *owned = RNB_DeviceContext();
    nq_sst_result_t result;
    if (!RNB_DeviceRequireMode()) return 0;
    /* This screen primitive bypasses the Glide-shaped triangle state cache.
     * Keep the logical raster state, but force the next triangle to restore
     * every hardware word before it is submitted. */
    RNB_RasterInvalidate();
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_IO);
    result = NQ_SST_RectDepth(&owned->gpu, left, top, right, bottom, rgb,
            depth, NQ_SST_DEPTH_GEQUAL);
    BENCH486_PROFILE_LEAVE ();
    RNB_RasterInvalidate();
    if (result != NQ_SST_OK) return RNB_DeviceFail(result);
    return 1;
}

static int boolean(int v) { return v == 0 || v == 1; }
static int comparison(int v) { return v == 2 || v == 4 || v == 6 || v == 7; }
static uint32_t bits(float v)
{
    uint32_t u;
    /* Explicit builtin keeps this four-byte bit copy inline with the native
     * freestanding flags; ordinary memcpy would call DOS libc per parameter. */
    __builtin_memcpy(&u, &v, sizeof(u));
    return u;
}
static int finite_value(float v)
{
    /* DOS i486 floats are IEEE-754 binary32. An all-ones exponent denotes
     * either infinity or NaN; testing the copied bits avoids two x87 compares
     * for every vertex parameter and generated gradient in this hot path. */
    return (bits(v) & 0x7f800000U) != 0x7f800000U;
}

static int combine(int function, int factor, int local, int other, int invert)
{
    if (invert) return -1;
    if (function == RNB_COMBINE_FUNCTION_LOCAL && factor == RNB_COMBINE_FACTOR_NONE &&
        local == RNB_COMBINE_LOCAL_ITERATED && other == RNB_COMBINE_OTHER_NONE) return 0;
    if (function == RNB_COMBINE_FUNCTION_SCALE_OTHER && other == RNB_COMBINE_OTHER_TEXTURE) {
        if (factor == RNB_COMBINE_FACTOR_ONE && local == RNB_COMBINE_LOCAL_NONE) return 1;
        if (factor == RNB_COMBINE_FACTOR_LOCAL && local == RNB_COMBINE_LOCAL_ITERATED) return 2;
    }
    return -1;
}

void RNB_ColorCombine(int function, int factor, int local, int other, int invert)
{
    int mode;
    if (!RNB_DeviceRequireMode()) return;
    mode = combine(function, factor, local, other, invert);
    if (mode < 0) { RNB_DeviceFail(NQ_SST_UNSUPPORTED); return; }
    raster.color = mode;
}
void RNB_AlphaCombine(int function, int factor, int local, int other, int invert)
{
    int mode;
    if (!RNB_DeviceRequireMode()) return;
    mode = combine(function, factor, local, other, invert);
    if (mode < 0) { RNB_DeviceFail(NQ_SST_UNSUPPORTED); return; }
    raster.alpha = mode;
}
void RNB_AlphaBlend(int sr, int dr, int sa, int da)
{
    if (!RNB_DeviceRequireMode()) return;
    if ((sr != 0 && sr != 1 && sr != 2 && sr != 4 && sr != 5) ||
        (dr != 0 && dr != 1 && dr != 2 && dr != 4 && dr != 5) ||
        (sa != 0 && sa != 4) || (da != 0 && da != 4)) {
        RNB_DeviceFail(NQ_SST_UNSUPPORTED); return;
    }
    raster.blend = ((uint32_t)sr << 8) | ((uint32_t)dr << 12) |
                   ((uint32_t)sa << 16) | ((uint32_t)da << 20);
}
void RNB_AlphaControlsLighting(int v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (!boolean(v)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    raster.lighting = v;
}
void RNB_AlphaTest(int v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (!comparison(v)) { RNB_DeviceFail(NQ_SST_UNSUPPORTED); return; }
    raster.alpha_test = v;
}
void RNB_AlphaReference(uint32_t v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (v > 255U) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    raster.alpha_ref = v;
}
void RNB_Chromakey(int v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (!boolean(v)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    raster.chroma = v;
}
void RNB_ChromakeyValue(uint32_t v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (v > 0xffffffU) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    raster.chromakey = v;
}
void RNB_ConstantColor(uint32_t v)
{
    if (RNB_DeviceRequireMode()) raster.constant = v;
}
void RNB_Cull(int v)
{
    if (RNB_DeviceRequireMode() && v != RNB_CULL_DISABLE) RNB_DeviceFail(NQ_SST_UNSUPPORTED);
}
void RNB_DepthComparison(int v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (!comparison(v)) { RNB_DeviceFail(NQ_SST_UNSUPPORTED); return; }
    raster.compare = v;
}
void RNB_DepthMode(int v)
{
    if (RNB_DeviceRequireMode() && v != RNB_DEPTHBUFFER_ZBUFFER) RNB_DeviceFail(NQ_SST_UNSUPPORTED);
}
void RNB_DepthWrite(int v)
{
    if (!RNB_DeviceRequireMode()) return;
    if (!boolean(v)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    raster.depth_write = v;
}
void RNB_Clear(uint32_t rgb, uint32_t alpha, uint32_t depth)
{
    rnb_device_t *owned = RNB_DeviceContext();
    nq_sst_result_t result;
    if (!RNB_DeviceRequireMode()) return;
    if (rgb > 0xffffffU || alpha > 255U || depth > 65535U) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    RNB_RasterInvalidate();
    result = NQ_SST_FillRect(&owned->gpu, 0, 0, 640, 480, rgb);
    if (!result && raster.depth_write) result = NQ_SST_ClearDepth(&owned->gpu, depth);
    if (result) RNB_DeviceFail(result);
}

/* Canonical hardware-grid geometry makes winding/degeneracy and parameter
 * planes permutation independent. Only XY is snapped; Z/color/ST/W retain
 * their float values. Starts are submitted after XY and every gradient so
 * hardware subpixel correction uses this triangle's complete plane. */
static int32_t grid(float coordinate)
{
    float scaled = coordinate * 16.0f;
    int32_t fixed = (int32_t)scaled;
    /* Preserve the existing floor snap on both sides of zero. The caller
     * bounds scaled to the signed 16-bit coordinate register's range. */
    return fixed - ((float)fixed > scaled);
}
static int vertex(const rnb_vertex_t *in, vertex_t *out, int textured)
{
    uint32_t p;
    /* SST-1 section 5.2 defines two's-complement 12.4 XY. Quake's
     * pixel-center projection legitimately reaches outside the viewport;
     * the enabled FBI clip rectangle, not this input guard, clips pixels. */
    if (!in || !(in->x >= -2048.0f && in->x < 2048.0f &&
                 in->y >= -2048.0f && in->y < 2048.0f)) return 0;
    out->x = grid(in->x); out->y = grid(in->y);
    out->p[0] = in->r; out->p[1] = in->g; out->p[2] = in->b;
    out->p[3] = in->ooz; out->p[4] = in->a;
    out->p[5] = textured ? in->tmuvtx[0].sow : 0.0f;
    out->p[6] = textured ? in->tmuvtx[0].tow : 0.0f;
    /* The admitted profile has one shared FBI/TMU W source, as requested by
     * the frontend's default hint. The otherwise unused per-TMU W is ignored. */
    out->p[7] = textured ? in->oow : 1.0f;
    for (p = 0; p < 8; ++p) if (!finite_value(out->p[p])) return 0;
    return in->r >= 0 && in->r <= 255 && in->g >= 0 && in->g <= 255 &&
           in->b >= 0 && in->b <= 255 && in->a >= 0 && in->a <= 255 &&
           in->ooz >= 0 && in->ooz <= 65535 && (!textured || in->oow > 0);
}
static int after(const vertex_t *a, const vertex_t *b)
{
    return a->y > b->y || (a->y == b->y && a->x > b->x);
}

static int reserve(rnb_device_t *owned, uint32_t count)
{
    uint32_t i, status;
    if (raster.credits >= count) { raster.credits -= count; return 1; }
    for (i = 0; i < owned->gpu.read_budget; ++i) {
        if (owned->gpu.io.read32(owned->gpu.io.context, 0, &status)) return RNB_DeviceFail(NQ_SST_IO_ERROR);
        raster.credits = status & 63U;
        if (raster.credits >= count) { raster.credits -= count; return 1; }
    }
    return RNB_DeviceFail(NQ_SST_TIMEOUT);
}

#define RNB_TRIANGLE_PACKET_MAX 45U
/* One triangle never emits more than the full state set (13) plus the
 * texture-enable pre-write (1), six XY, eight plane pairs and starts, and
 * one command word. */
static int triangle_packet(const rnb_vertex_t *a, const rnb_vertex_t *b,
        const rnb_vertex_t *c, word_t *packet, uint32_t *out_count,
        rnb_raster_trace_t *trace_out)
{
    static const uint32_t offsets[13] = {0x110,0x114,0x118,0x11c,0x104,0x108,0x10c,
                                        0x144,0x14c,0x300,0x304,0x308,0x30c};
    rnb_device_t *owned = RNB_DeviceContext();
    rnb_texture_binding_t bound = {0};
    vertex_t v[3], swap;
    uint32_t values[13], used[8] = {0}, changed = 0, count = 0, p, i;
    uint32_t path = 1U << 26, mode = 0x301U, alpha;
    int textured, depth, blending, alpha_needed, binding_ok;
    int32_t x1, y1, x2, y2;
    int64_t area;
    double inverse;
    float dx[8], dy[8];
    if (!RNB_DeviceRequireMode()) return 0;
    alpha_needed = raster.alpha_test != RNB_CMP_ALWAYS ||
        ((raster.blend >> 8) & 15U) == 1U || ((raster.blend >> 8) & 15U) == 5U ||
        ((raster.blend >> 12) & 15U) == 1U || ((raster.blend >> 12) & 15U) == 5U;
    textured = raster.color != 0 || (alpha_needed && raster.alpha != 0) || raster.lighting;
    depth = raster.compare != RNB_CMP_ALWAYS || raster.depth_write;
    blending = (raster.blend & 0xffffU) != (4U << 8);
    if (!vertex(a, &v[0], textured) || !vertex(b, &v[1], textured) || !vertex(c, &v[2], textured)) {
        RNB_DeviceFail(NQ_SST_INVALID); return 0;
    }
    if (after(&v[0], &v[1])) { swap = v[0]; v[0] = v[1]; v[1] = swap; }
    if (after(&v[1], &v[2])) { swap = v[1]; v[1] = v[2]; v[2] = swap; }
    if (after(&v[0], &v[1])) { swap = v[0]; v[0] = v[1]; v[1] = swap; }
    x1 = v[1].x - v[0].x; y1 = v[1].y - v[0].y;
    x2 = v[2].x - v[0].x; y2 = v[2].y - v[0].y;
    /* A full signed-XY triangle can exceed INT32_MAX in either winding. */
    area = (int64_t)x1 * y2 - (int64_t)x2 * y1;
    if (!area) return 1;
    if (depth && (!owned->gpu.depth_ready || owned->gpu.depth_encoding == NQ_SST_DEPTH_ENCODING_W)) {
        RNB_DeviceFail(NQ_SST_STATE_ERROR); return 0;
    }
    if (textured) {
        BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_TEXTURE_BIND);
        binding_ok = RNB_TextureBinding(&bound);
        BENCH486_PROFILE_LEAVE ();
        if (!binding_ok) return 0;
    }
    if (raster.color == 0) path |= (1U << 8) | (1U << 14);
    else {
        path |= 1U;
        if (raster.color == 2) path |= (1U << 10) | (1U << 13);
    }
    if (raster.alpha == 0) path |= (1U << 17) | (1U << 23);
    else {
        path |= 1U << 2;
        if (raster.alpha == 2) path |= (1U << 19) | (1U << 22);
    }
    if (raster.lighting) path |= 1U << 7;
    if (textured) path |= 1U << 27;
    if (depth) mode |= (1U << 4) | ((uint32_t)raster.compare << 5);
    if (raster.depth_write) mode |= 1U << 10;
    if (raster.chroma) mode |= 1U << 1;
    if (blending) mode |= 1U << 19;
    mode |= (uint32_t)owned->gpu.draw_buffer << 14;
    alpha = raster.blend | (raster.alpha_ref << 24);
    if (blending) alpha |= 1U << 4;
    if (raster.alpha_test != RNB_CMP_ALWAYS) alpha |= 1U | ((uint32_t)raster.alpha_test << 1);
    values[0] = mode; values[1] = 0; values[2] = 640; values[3] = 480;
    values[4] = path; values[5] = 0; values[6] = alpha;
    values[7] = raster.constant; values[8] = raster.chromakey;
    values[9] = bound.texture_mode; values[10] = bound.t_lod;
    values[11] = 0; values[12] = bound.base_word;
    if (raster.color != 1) used[0] = used[1] = used[2] = 1;
    used[3] = depth; used[4] = alpha_needed && raster.alpha != 1;
    used[5] = used[6] = used[7] = textured;
    inverse = 16.0 / area;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_PLANES);
    for (p = 0; p < 8; ++p) if (used[p]) {
        double d1 = (double)v[1].p[p] - v[0].p[p];
        double d2 = (double)v[2].p[p] - v[0].p[p];
        dx[p] = (float)((d1 * y2 - d2 * y1) * inverse);
        dy[p] = (float)((d2 * x1 - d1 * x2) * inverse);
        if (!finite_value(dx[p]) || !finite_value(dy[p])) {
            BENCH486_PROFILE_LEAVE ();
            RNB_DeviceFail(NQ_SST_INVALID); return 0;
        }
    }
    BENCH486_PROFILE_LEAVE ();
    if (textured && bound.uniform_lod8) {
        /* Uniform 1x1 endpoint: select LOD8 with affine full-period S, keeping
         * the independent floating Z/color planes and caller inputs intact. */
        values[9] &= ~1U;
        v[0].p[5] = v[0].p[6] = 128.0f; v[0].p[7] = 1.0f;
        dx[5] = 256.0f; dy[5] = dx[6] = dy[6] = dx[7] = dy[7] = 0;
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_PACKET);
    for (i = 0; i < 13; ++i) {
        if (i >= 9 && !textured) continue;
        if ((raster.valid & (1U << i)) && raster.shadow[i] == values[i]) continue;
        if (i == 4 && (!(raster.valid & (1U << 4)) || ((raster.shadow[4] ^ path) & (1U << 27))))
            packet[count++] = (word_t){0x120, 0};
        packet[count++] = (word_t){offsets[i], values[i]};
        changed |= 1U << i;
    }
    for (i = 0; i < 3; ++i) {
        packet[count++] = (word_t){0x008U + i * 8U, (uint32_t)(uint16_t)v[i].x};
        packet[count++] = (word_t){0x00cU + i * 8U, (uint32_t)(uint16_t)v[i].y};
    }
    for (p = 0; p < 8; ++p) if (used[p]) {
        packet[count++] = (word_t){0x0c0U + p * 4U, bits(dx[p])};
        packet[count++] = (word_t){0x0e0U + p * 4U, bits(dy[p])};
    }
    for (p = 0; p < 8; ++p) if (used[p])
        packet[count++] = (word_t){0x0a0U + p * 4U, bits(v[0].p[p])};
    packet[count++] = (word_t){0x100, area < 0 ? 0x80000000U : 0};
    BENCH486_PROFILE_LEAVE ();
    for (i = 0; i < 13; ++i) if (changed & (1U << i)) raster.shadow[i] = values[i];
    raster.valid |= changed;
    if (depth && raster.depth_write) owned->gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    if (trace_out) {
        memset(trace_out, 0, sizeof(*trace_out));
        memcpy(trace_out->state, values, sizeof(trace_out->state));
        for (i = 0; i < 3; ++i) {
            trace_out->xy[i * 2] = (uint32_t)(uint16_t)v[i].x;
            trace_out->xy[i * 2 + 1] = (uint32_t)(uint16_t)v[i].y;
        }
        for (p = 0; p < 8; ++p) if (used[p]) {
            trace_out->used_planes |= 1U << p;
            trace_out->planes[p][0] = bits(v[0].p[p]);
            trace_out->planes[p][1] = bits(dx[p]);
            trace_out->planes[p][2] = bits(dy[p]);
        }
        trace_out->command = area < 0 ? 0x80000000U : 0;
    }
    *out_count = count;
    return 1;
}
static int raster_submit(rnb_device_t *owned, const word_t *packet, uint32_t count)
{
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_IO);
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_FIFO_RESERVE);
    if (!reserve(owned, count)) {
        BENCH486_PROFILE_LEAVE ();
        BENCH486_PROFILE_LEAVE ();
        return 0;
    }
    BENCH486_PROFILE_LEAVE ();
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_REGISTER_WRITES);
    if (!RNB_DeviceWriteRasterPacket(packet, count)) {
        BENCH486_PROFILE_LEAVE ();
        BENCH486_PROFILE_LEAVE ();
        RNB_DeviceFail(NQ_SST_IO_ERROR); return 0;
    }
    BENCH486_PROFILE_LEAVE ();
    BENCH486_PROFILE_LEAVE ();
    return 1;
}

static void raster_emit_trace(const rnb_raster_trace_t *record)
{
    if (trace_observer) trace_observer(trace_context, record);
}

void RNB_DrawTriangle(const rnb_vertex_t *a, const rnb_vertex_t *b, const rnb_vertex_t *c)
{
    rnb_device_t *owned = RNB_DeviceContext();
    word_t packet[RNB_TRIANGLE_PACKET_MAX];
    rnb_raster_trace_t trace;
    uint32_t count = 0;
    if (!triangle_packet(a, b, c, packet, &count, &trace)) return;
    if (!count) return;
    if (!raster_submit(owned, packet, count)) return;
    raster_emit_trace(&trace);
}

/* Submit a base pass and a second pass (the one-TMU lightmap multiply) as one
 * bounded FIFO burst when both packets fit. switch_pass applies the second
 * pass's pure-state changes (texture bind, combine modes) between the two
 * builds; it runs even after a failed first build so caller counters tied to
 * it stay faithful, and it must never emit device IO. Each half keeps its own
 * shadow dedup and trace contract (degenerate halves emit nothing), so the
 * emitted FIFO stream is identical to two separate RNB_DrawTriangle calls. A
 * combined packet larger than the transport limit falls back to two
 * independent bursts with the same final register history. */
void RNB_DrawTrianglePaired(const rnb_vertex_t *a, const rnb_vertex_t *b,
        const rnb_vertex_t *c, void (*switch_pass)(void *), void *context,
        const rnb_vertex_t *a2, const rnb_vertex_t *b2, const rnb_vertex_t *c2)
{
    rnb_device_t *owned = RNB_DeviceContext();
    /* Room for both halves even when they cannot share one burst. */
    word_t packet[NQ_SST_DOS_MMIO_PACKET_MAX_WORDS + RNB_TRIANGLE_PACKET_MAX];
    rnb_raster_trace_t trace1, trace2;
    uint32_t count = 0, count2 = 0;
    int ok1 = triangle_packet(a, b, c, packet, &count, &trace1);
    /* The state switch always runs: the frontend ties bind/pipeline counters
     * to it, and pure recorded state is harmless on a faulted device. */
    if (switch_pass) switch_pass(context);
    if (!ok1) return;
    if (!triangle_packet(a2, b2, c2, packet + count, &count2, &trace2)) {
        /* The first half is already built: submit it, exactly as a standalone
         * base submit before a failed second pass would. */
        if (count && raster_submit(owned, packet, count))
            raster_emit_trace(&trace1);
        return;
    }
    if (count && count + count2 > NQ_SST_DOS_MMIO_PACKET_MAX_WORDS) {
        /* Too large for one burst: two bursts, same order and dedup. */
        if (!raster_submit(owned, packet, count)) return;
        raster_emit_trace(&trace1);
        if (!count2) return;
        if (!raster_submit(owned, packet + count, count2)) return;
        raster_emit_trace(&trace2);
        return;
    }
    if ((count || count2) &&
        !raster_submit(owned, packet, count + count2)) return;
    if (count) raster_emit_trace(&trace1);
    if (count2) raster_emit_trace(&trace2);
}
