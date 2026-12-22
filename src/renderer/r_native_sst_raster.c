/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party shared-frontend raster provider. Register facts: SST-1 rev1.61
 * sections 5.2-5.20 and 9.4. No vendor implementation or ABI is incorporated.
 */
#include "r_native_sst_backend.h"
#include "r_native_sst_device.h"
#include "r_native_sst_resources.h"
#include "r_native_sst_raster.h"
#include "renderer/native/nq_fog.h"
#include "tests/bench486/bench486_profile.h"
#include <string.h>

typedef nq_sst_dos_mmio_write_t word_t;
typedef struct { int32_t x, y; float p[8]; } vertex_t;
static struct {
    int color, alpha, lighting, chroma, compare, depth_write, alpha_test;
    uint32_t alpha_ref, constant, chromakey, blend, credits, valid;
    uint32_t fog_mode;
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
void RNB_FogMode(int mode)
{
    uint32_t value;
    if (!RNB_DeviceRequireMode()) return;
    if (mode == RNB_FOG_DISABLE) value = 0;
    else if (mode == RNB_FOG_TABLE) value = 1; /* enable, lerp fog color, table */
    else { RNB_DeviceFail(NQ_SST_UNSUPPORTED); return; }
    if (raster.fog_mode == value) return;
    raster.fog_mode = value;
    /* fogMode is one of the cached triangle-state words; force the next
     * packet to emit it after this transition. */
    raster.valid &= ~(1U << 5);
}

void RNB_FogColor(uint32_t rgb)
{
    rnb_device_t *owned = RNB_DeviceContext();
    nq_sst_result_t result;
    if (!RNB_DeviceRequireMode()) return;
    if (rgb > 0xffffffU) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    result = NQ_SST_SetFogColor(&owned->gpu, rgb);
    if (result != NQ_SST_OK) RNB_DeviceFail(result);
}

void RNB_FogTable(const float table[RNB_FOG_ENTRIES])
{
    rnb_device_t *owned = RNB_DeviceContext();
    uint32_t words[NQ_FOG_TABLE_WORDS];
    nq_sst_result_t result;
    if (!RNB_DeviceRequireMode()) return;
    if (NQ_FogPackTable(table, words) != NQ_FOG_OK) {
        RNB_DeviceFail(NQ_SST_INVALID); return;
    }
    result = NQ_SST_SetFogTable(&owned->gpu, words);
    if (result != NQ_SST_OK) RNB_DeviceFail(result);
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
    /* W is needed by perspective texture and by the fog unit. Untextured
     * draws without fog keep the historical constant, so their packet is
     * unchanged. */
    out->p[7] = textured || raster.fog_mode ? in->oow : 1.0f;
    /* p[0..4] (r,g,b,ooz,a) and p[7] (oow) are range-checked below, which
     * excludes NaN/Inf for those fields; only p[5] (sow) and p[6] (tow)
     * lack a range check, plus p[7] when textured since +Inf oow passes >0. */
    for (p = 5; p < 8; ++p) if (!finite_value(out->p[p])) return 0;
    return in->r >= 0 && in->r <= 255 && in->g >= 0 && in->g <= 255 &&
           in->b >= 0 && in->b <= 255 && in->a >= 0 && in->a <= 255 &&
           in->ooz >= 0 && in->ooz <= 65535 &&
           (!(textured || raster.fog_mode) || in->oow > 0);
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
/* Geometry of a base half, retained so the fused lightmap half can skip the
 * register writes whose values the first half already latched. SST-1 registers
 * are sticky state; only the triangle command consumes them. */
typedef struct {
    vertex_t v[3];
    vertex_t *o[3];
    int32_t x1, y1, x2, y2;
    int64_t area;
    float inverse;
    uint32_t emitted;   /* planes half one wrote to hardware */
    int textured;
    uint32_t fog_mode;
    int usable;
} tri_shared_t;
/* Everything vertex() reads except the per-pass texture coordinates. */
static int pair_vertex_shared(const rnb_vertex_t *x, const rnb_vertex_t *y)
{
    return bits(x->x) == bits(y->x) && bits(x->y) == bits(y->y) &&
           bits(x->r) == bits(y->r) && bits(x->g) == bits(y->g) &&
           bits(x->b) == bits(y->b) && bits(x->ooz) == bits(y->ooz) &&
           bits(x->a) == bits(y->a) && bits(x->oow) == bits(y->oow);
}
/* One triangle never emits more than the full state set (13) plus the
 * texture-enable pre-write (1), six XY, eight plane pairs and starts, and
 * one command word.
 * reuse 0 builds and records the shared half; reuse 1 skips the register
 * writes half one already made and falls back to an ordinary build when the
 * halves diverge. */
static int triangle_packet_shared(const rnb_vertex_t *a, const rnb_vertex_t *b,
        const rnb_vertex_t *c, word_t *packet, uint32_t *out_count,
        rnb_raster_trace_t *trace_out, tri_shared_t *shared, int reuse)
{
    static const uint32_t offsets[13] = {0x110,0x114,0x118,0x11c,0x104,0x108,0x10c,
                                        0x144,0x14c,0x300,0x304,0x308,0x30c};
    rnb_device_t *owned = RNB_DeviceContext();
    rnb_texture_binding_t bound = {0};
    tri_shared_t local;
    vertex_t *v0, *v1, *v2, *swap;
    uint32_t values[13], used = 0, count = 0, p, i;
    uint32_t path = 1U << 26, mode = 0x301U, alpha;
    int textured, depth, blending, alpha_needed, binding_ok;
    int32_t x1, y1, x2, y2;
    int64_t area;
    float inverse;
    float dx[8], dy[8];
    if (!shared) shared = &local;
    if (!RNB_DeviceRequireMode()) return 0;
    alpha_needed = raster.alpha_test != RNB_CMP_ALWAYS ||
        ((raster.blend >> 8) & 15U) == 1U || ((raster.blend >> 8) & 15U) == 5U ||
        ((raster.blend >> 12) & 15U) == 1U || ((raster.blend >> 12) & 15U) == 5U;
    textured = raster.color != 0 || (alpha_needed && raster.alpha != 0) || raster.lighting;
    depth = raster.compare != RNB_CMP_ALWAYS || raster.depth_write;
    blending = (raster.blend & 0xffffU) != (4U << 8);
    if (!reuse) {
        if (!vertex(a, &shared->v[0], textured) ||
            !vertex(b, &shared->v[1], textured) ||
            !vertex(c, &shared->v[2], textured)) {
            RNB_DeviceFail(NQ_SST_INVALID); return 0;
        }
        shared->o[0] = &shared->v[0];
        shared->o[1] = &shared->v[1];
        shared->o[2] = &shared->v[2];
        /* Sort pointers, not 40-byte vertex records. */
        if (after(shared->o[0], shared->o[1])) {
            swap = shared->o[0]; shared->o[0] = shared->o[1]; shared->o[1] = swap;
        }
        if (after(shared->o[1], shared->o[2])) {
            swap = shared->o[1]; shared->o[1] = shared->o[2]; shared->o[2] = swap;
        }
        if (after(shared->o[0], shared->o[1])) {
            swap = shared->o[0]; shared->o[0] = shared->o[1]; shared->o[1] = swap;
        }
        shared->x1 = shared->o[1]->x - shared->o[0]->x;
        shared->y1 = shared->o[1]->y - shared->o[0]->y;
        shared->x2 = shared->o[2]->x - shared->o[0]->x;
        shared->y2 = shared->o[2]->y - shared->o[0]->y;
        /* A full signed-XY triangle can exceed INT32_MAX in either winding. */
        shared->area = (int64_t)shared->x1 * shared->y2 -
                (int64_t)shared->x2 * shared->y1;
        shared->inverse = shared->area ? 16.0f / (float)shared->area : 0.0f;
        shared->emitted = 0;
        shared->textured = textured;
        shared->fog_mode = raster.fog_mode;
        shared->usable = 1;
    } else {
        /* Only S/T may differ between the halves: patch them in, then run
         * the checks vertex() would have run for them. The XY bounds, the
         * value ranges and the positive-oow rule already held for half one
         * with bitwise-identical inputs and the same textured/fog state. */
        if (!shared->usable || textured != shared->textured ||
            raster.fog_mode != shared->fog_mode)
            return triangle_packet_shared(a, b, c, packet, out_count,
                    trace_out, NULL, 0);
        shared->v[0].p[5] = a->tmuvtx[0].sow; shared->v[0].p[6] = a->tmuvtx[0].tow;
        shared->v[1].p[5] = b->tmuvtx[0].sow; shared->v[1].p[6] = b->tmuvtx[0].tow;
        shared->v[2].p[5] = c->tmuvtx[0].sow; shared->v[2].p[6] = c->tmuvtx[0].tow;
        for (p = 5; p < 8; ++p)
            if (!finite_value(shared->v[0].p[p]) ||
                !finite_value(shared->v[1].p[p]) ||
                !finite_value(shared->v[2].p[p])) {
                RNB_DeviceFail(NQ_SST_INVALID); return 0;
            }
    }
    v0 = shared->o[0]; v1 = shared->o[1]; v2 = shared->o[2];
    x1 = shared->x1; y1 = shared->y1;
    x2 = shared->x2; y2 = shared->y2;
    area = shared->area;
    inverse = shared->inverse;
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
    values[4] = path; values[5] = raster.fog_mode; values[6] = alpha;
    values[7] = raster.constant; values[8] = raster.chromakey;
    values[9] = bound.texture_mode; values[10] = bound.t_lod;
    values[11] = 0; values[12] = bound.base_word;
    if (raster.color != 1) used |= 7U;
    if (depth) used |= 1U << 3;
    if (alpha_needed && raster.alpha != 1) used |= 1U << 4;
    if (textured) used |= (1U << 5) | (1U << 6);
    if (textured || raster.fog_mode != 0) used |= 1U << 7;
    /* inverse already holds 16/area from the shared build; a second x87
     * division here was pure duplicate work on every packet. */
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_PLANES);
    for (p = 0; p < 8; ++p) if ((used & (1U << p)) &&
            !(reuse && !trace_out && (p <= 4 || p == 7) &&
              (shared->emitted & (1U << p)))) {
        float d1 = v1->p[p] - v0->p[p];
        float d2 = v2->p[p] - v0->p[p];
        dx[p] = (d1 * (float)y2 - d2 * (float)y1) * inverse;
        dy[p] = (d2 * (float)x1 - d1 * (float)x2) * inverse;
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
        v0->p[5] = v0->p[6] = 128.0f; v0->p[7] = 1.0f;
        dx[5] = 256.0f; dy[5] = dx[6] = dy[6] = dx[7] = dy[7] = 0;
        /* The endpoint rewrites vertex zero and planes 5-7 after their
         * registers were derived, so the next half cannot inherit them. */
        if (!reuse) shared->usable = 0;
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_RASTER_PACKET);
    for (i = 0; i < 13; ++i) {
        uint32_t bit = 1U << i;
        if (i >= 9 && !textured) continue;
        if ((raster.valid & bit) && raster.shadow[i] == values[i]) continue;
        if (i == 4 && (!(raster.valid & bit) || ((raster.shadow[4] ^ path) & (1U << 27))))
            packet[count++] = (word_t){0x120, 0};
        packet[count++] = (word_t){offsets[i], values[i]};
        raster.shadow[i] = values[i];
        raster.valid |= bit;
    }
    /* The reuse half inherits half one's XY and every shared-input plane in
     * hardware; re-writing identical values is pure FIFO traffic. Traces
     * still record the full triangle state. */
    if (!reuse) {
        packet[count++] = (word_t){0x008U, (uint32_t)(uint16_t)v0->x};
        packet[count++] = (word_t){0x00cU, (uint32_t)(uint16_t)v0->y};
        packet[count++] = (word_t){0x010U, (uint32_t)(uint16_t)v1->x};
        packet[count++] = (word_t){0x014U, (uint32_t)(uint16_t)v1->y};
        packet[count++] = (word_t){0x018U, (uint32_t)(uint16_t)v2->x};
        packet[count++] = (word_t){0x01cU, (uint32_t)(uint16_t)v2->y};
    }
    for (p = 0; p < 8; ++p) if ((used & (1U << p)) &&
            !(reuse && (p <= 4 || p == 7) && (shared->emitted & (1U << p)))) {
        packet[count++] = (word_t){0x0c0U + p * 4U, bits(dx[p])};
        packet[count++] = (word_t){0x0e0U + p * 4U, bits(dy[p])};
    }
    for (p = 0; p < 8; ++p) if ((used & (1U << p)) &&
            !(reuse && (p <= 4 || p == 7) && (shared->emitted & (1U << p))))
        packet[count++] = (word_t){0x0a0U + p * 4U, bits(v0->p[p])};
    if (!reuse) shared->emitted = used;
    packet[count++] = (word_t){0x100, area < 0 ? 0x80000000U : 0};
    BENCH486_PROFILE_LEAVE ();
    if (depth && raster.depth_write) owned->gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    if (trace_out) {
        memset(trace_out, 0, sizeof(*trace_out));
        memcpy(trace_out->state, values, sizeof(trace_out->state));
        trace_out->xy[0] = (uint32_t)(uint16_t)v0->x;
        trace_out->xy[1] = (uint32_t)(uint16_t)v0->y;
        trace_out->xy[2] = (uint32_t)(uint16_t)v1->x;
        trace_out->xy[3] = (uint32_t)(uint16_t)v1->y;
        trace_out->xy[4] = (uint32_t)(uint16_t)v2->x;
        trace_out->xy[5] = (uint32_t)(uint16_t)v2->y;
        for (p = 0; p < 8; ++p) if (used & (1U << p)) {
            trace_out->used_planes |= 1U << p;
            trace_out->planes[p][0] = bits(v0->p[p]);
            trace_out->planes[p][1] = bits(dx[p]);
            trace_out->planes[p][2] = bits(dy[p]);
        }
        trace_out->command = area < 0 ? 0x80000000U : 0;
    }
    *out_count = count;
    return 1;
}
static int triangle_packet(const rnb_vertex_t *a, const rnb_vertex_t *b,
        const rnb_vertex_t *c, word_t *packet, uint32_t *out_count,
        rnb_raster_trace_t *trace_out)
{
    return triangle_packet_shared(a, b, c, packet, out_count, trace_out,
            NULL, 0);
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
    /* Record construction is diagnostic-only: skip its clears and copies
     * entirely when no observer is installed. */
    rnb_raster_trace_t *trace_out = trace_observer ? &trace : NULL;
    uint32_t count = 0;
    if (!triangle_packet(a, b, c, packet, &count, trace_out)) return;
    if (!count) return;
    if (!raster_submit(owned, packet, count)) return;
    raster_emit_trace(trace_out);
}

/* Submit a base pass and a second pass (the one-TMU lightmap multiply) as one
 * bounded FIFO burst when both packets fit. switch_pass applies the second
 * pass's pure-state changes (texture bind, combine modes) between the two
 * builds; it runs even after a failed first build so caller counters tied to
 * it stay faithful, and it must never emit device IO. Each half keeps its own
 * shadow dedup and trace contract (degenerate halves emit nothing). When the
 * halves describe the same screen geometry, the second half skips the XY and
 * shared-input plane writes the first half already latched, since SST-1
 * registers are sticky state consumed by the triangle command; the final
 * register state equals two separate RNB_DrawTriangle calls. A combined
 * packet larger than the transport limit falls back to two independent
 * bursts with the same final register history. */
void RNB_DrawTrianglePaired(const rnb_vertex_t *a, const rnb_vertex_t *b,
        const rnb_vertex_t *c, void (*switch_pass)(void *), void *context,
        const rnb_vertex_t *a2, const rnb_vertex_t *b2, const rnb_vertex_t *c2)
{
    rnb_device_t *owned = RNB_DeviceContext();
    /* Room for both halves even when they cannot share one burst. */
    word_t packet[NQ_SST_DOS_MMIO_PACKET_MAX_WORDS + RNB_TRIANGLE_PACKET_MAX];
    rnb_raster_trace_t trace1, trace2;
    rnb_raster_trace_t *trace1_out = trace_observer ? &trace1 : NULL;
    rnb_raster_trace_t *trace2_out = trace_observer ? &trace2 : NULL;
    tri_shared_t shared;
    /* The immediate base+lightmap pair describes one screen triangle; the
     * deferred pair does not, so register reuse is gated on the inputs that
     * vertex() consumes being bitwise equal. */
    int compatible = pair_vertex_shared(a, a2) && pair_vertex_shared(b, b2) &&
            pair_vertex_shared(c, c2);
    uint32_t count = 0, count2 = 0;
    int ok1 = triangle_packet_shared(a, b, c, packet, &count, trace1_out,
            &shared, 0);
    /* The state switch always runs: the frontend ties bind/pipeline counters
     * to it, and pure recorded state is harmless on a faulted device. */
    if (switch_pass) switch_pass(context);
    if (!ok1) return;
    if (compatible && shared.usable)
        ok1 = triangle_packet_shared(a2, b2, c2, packet + count, &count2,
                trace2_out, &shared, 1);
    else
        ok1 = triangle_packet_shared(a2, b2, c2, packet + count, &count2,
                trace2_out, NULL, 0);
    if (!ok1) {
        /* The first half is already built: submit it, exactly as a standalone
         * base submit before a failed second pass would. */
        if (count && raster_submit(owned, packet, count))
            raster_emit_trace(trace1_out);
        return;
    }
    if (count && count + count2 > NQ_SST_DOS_MMIO_PACKET_MAX_WORDS) {
        /* Too large for one burst: two bursts, same order and dedup. */
        if (!raster_submit(owned, packet, count)) return;
        raster_emit_trace(trace1_out);
        if (!count2) return;
        if (!raster_submit(owned, packet + count, count2)) return;
        raster_emit_trace(trace2_out);
        return;
    }
    if ((count || count2) &&
        !raster_submit(owned, packet, count + count2)) return;
    if (count) raster_emit_trace(trace1_out);
    if (count2) raster_emit_trace(trace2_out);
}
