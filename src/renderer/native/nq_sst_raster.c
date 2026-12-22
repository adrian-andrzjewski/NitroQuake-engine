/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party SST1 raster primitives, independently written from functional
 * register facts in SST1 specification rev1.61 sections 5 and 9. No vendor
 * implementation/header, generated table or emulator code is incorporated.
 */
#include "nq_sst.h"
#include "nq_sst_regs.h"
#include "nq_sst_sampling.h"

typedef struct { uint32_t offset, value; } register_write_t;

static nq_sst_result_t submit(nq_sst_device_t *d, const register_write_t *writes, uint32_t count)
{
    nq_sst_result_t result = NQ_SST_Drain(&d->io, d->read_budget, 0);
    uint32_t i;
    /* Each caller emits a fixed burst smaller than the empty 63-slot FIFO.
     * No chip field transitions or out-of-order/WC mappings are used.
     */
    if (result == NQ_SST_OK) {
        for (i = 0; i < count; ++i) {
            if (d->io.write32(d->io.context, writes[i].offset, writes[i].value)) {
                result = NQ_SST_IO_ERROR; break;
            }
        }
        if (result == NQ_SST_OK) result = NQ_SST_Drain(&d->io, d->read_budget, 0);
    }
    if (result != NQ_SST_OK) {
        d->depth_ready = 0;
        d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
        d->state = NQ_SST_FAULT;
        d->last_error = result;
    }
    return result;
}

static nq_sst_result_t ready(nq_sst_device_t *d)
{
    if (!d) return NQ_SST_INVALID;
    if (d->state != NQ_SST_MODE_READY || !d->owns_control) return NQ_SST_STATE_ERROR;
    if (!d->io.read32 || !d->io.write32 || d->read_budget < 6U ||
        d->read_budget > NQ_SST_MAX_READ_BUDGET ||
        (d->draw_buffer != NQ_SST_BUFFER_FRONT && d->draw_buffer != NQ_SST_BUFFER_BACK)) return NQ_SST_INVALID;
    return NQ_SST_OK;
}

static int depth_compatible(const nq_sst_device_t *d, nq_sst_depth_encoding_t encoding)
{
    return d->depth_ready && (d->depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET ||
                             d->depth_encoding == encoding);
}

static uint32_t depth_compare_function(nq_sst_depth_t test)
{
    if (test == NQ_SST_DEPTH_EQUAL) return 2U;
    if (test == NQ_SST_DEPTH_LEQUAL) return 3U;
    if (test == NQ_SST_DEPTH_GREATER) return 4U;
    if (test == NQ_SST_DEPTH_GEQUAL) return 6U;
    return 0U;
}

static nq_sst_result_t rectangle(nq_sst_device_t *d, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb, uint32_t alpha, int fade,
    uint32_t depth, nq_sst_depth_t test)
{
    register_write_t writes[24] = {
        {0x114U, 0}, {0x110U, 0x200U}, {0x104U, 0x4110U},
        {0x108U, 0}, {0x10cU, 0},
        {0x144U, rgb}, {0x140U, 0xdd77dd77UL}
    };
    uint32_t x[4], y[4], i, j, first = fade ? 7U : 6U;
    uint32_t stride = test == NQ_SST_DEPTH_OFF ? 7U : 8U;
    static const uint32_t corner[2][3] = {{0,1,2}, {1,2,3}};
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (left >= right || right > 640U || top >= bottom || bottom > 480U ||
        rgb > 0xffffffUL || alpha > 255U || depth > 65535U ||
        (test != NQ_SST_DEPTH_OFF && test != NQ_SST_DEPTH_LEQUAL &&
         test != NQ_SST_DEPTH_GEQUAL && test != NQ_SST_DEPTH_GREATER))
        return NQ_SST_INVALID;
    if (test != NQ_SST_DEPTH_OFF && !depth_compatible(d, NQ_SST_DEPTH_ENCODING_Z))
        return NQ_SST_STATE_ERROR;
    if (!fade && !alpha) return NQ_SST_OK;
    if (fade) writes[1].value = 0x1204U;
    else {
        writes[5].value |= alpha << 24;
        if (alpha != 255U) {
            /* Constant COLOR0 RGB/alpha; independent CCU/ACU add-local paths.
             * RGB source-alpha / one-minus-source-alpha, no auxiliary writes.
             */
            writes[2].value = 0x824130U;
            writes[4].value = 0x5110U;
        }
    }
    if (test != NQ_SST_DEPTH_OFF) {
        writes[1].value |= 0x410U | (depth_compare_function(test) << 5);
        writes[6] = (register_write_t){0x04cU, 0};
        writes[7] = (register_write_t){0x06cU, 0};
        first = 8U;
    }
    /* Pattern mode addresses bit 8*(y&3)+7-(x&7), independent of the triangle.
     * Even rows draw 0x77, odd rows 0xdd. One bits replace RGB; zero bits retain
     * the existing pixel. No fastfill: its masking contract is different.
     * All vertices lie on the validated rectangle, so its convex triangles
     * need no scissor. Pixel centers inside them cannot escape the screen.
     * Blends use the same partition without stipple; each pixel belongs to
     * exactly one triangle. Alpha 255 bypasses blending, alpha 0 emits no IO.
     * Depth draws reset Z gradients and both starts without enabling scissor.
     */
    writes[1].value |= (uint32_t)d->draw_buffer << 14;
    x[0] = x[2] = left * 16U; x[1] = x[3] = right * 16U;
    y[0] = y[1] = top * 16U; y[2] = y[3] = bottom * 16U;
    for (i = 0; i < 2U; ++i) {
        for (j = 0; j < 3U; ++j) {
            uint32_t n = corner[i][j], k = first + i * stride + j * 2U;
            writes[k] = (register_write_t){0x008U + j * 8U, x[n]};
            writes[k+1U] = (register_write_t){0x00cU + j * 8U, y[n]};
        }
        /* Both triangles are already sorted by Y then X. */
        /* Refresh startZ after each A coordinate, even with zero gradients. */
        if (test != NQ_SST_DEPTH_OFF)
            writes[first+6U+i*stride] = (register_write_t){0x02cU, depth << 12};
        writes[first+stride-1U+i*stride] = (register_write_t){0x080U, i ? 0x80000000UL : 0};
    }
    result = submit(d, writes, first+2U*stride);
    if (result == NQ_SST_OK && test != NQ_SST_DEPTH_OFF)
        d->depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    return result;
}

nq_sst_result_t NQ_SST_FadeRect(nq_sst_device_t *d, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb)
{
    return rectangle(d,left,top,right,bottom,rgb,0,1,0,NQ_SST_DEPTH_OFF);
}

nq_sst_result_t NQ_SST_BlendRect(nq_sst_device_t *d, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb, uint32_t alpha)
{
    return rectangle(d,left,top,right,bottom,rgb,alpha,0,0,NQ_SST_DEPTH_OFF);
}

nq_sst_result_t NQ_SST_RectDepth(nq_sst_device_t *d, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb, uint32_t depth, nq_sst_depth_t test)
{
    if (test != NQ_SST_DEPTH_LEQUAL && test != NQ_SST_DEPTH_GEQUAL &&
        test != NQ_SST_DEPTH_GREATER) return NQ_SST_INVALID;
    return rectangle(d,left,top,right,bottom,rgb,255U,0,depth,test);
}

nq_sst_result_t NQ_SST_SetCLUT(nq_sst_device_t *d, const uint32_t rgb[33])
{
    register_write_t writes[33];
    uint32_t i;
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (!rgb) return NQ_SST_INVALID;
    /* Index travels in the data, not the register address. Reserved high bits
     * stay zero; index 32 is a distinct interpolation endpoint. All source
     * values are copied before callbacks can run or a partial upload can fail.
     */
    for (i = 0; i < 33U; ++i) {
        if (rgb[i] > 0xffffffUL) return NQ_SST_INVALID;
        writes[i] = (register_write_t){0x228U, (i << 24) | rgb[i]};
    }
    return submit(d,writes,33U);
}

nq_sst_result_t NQ_SST_SetFogColor(nq_sst_device_t *d, uint32_t rgb)
{
    register_write_t writes[1];
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (rgb > 0xffffffUL) return NQ_SST_INVALID;
    writes[0] = (register_write_t){NQ_SST_FOGCOLOR, rgb};
    return submit(d, writes, 1U);
}

nq_sst_result_t NQ_SST_SetFogTable(nq_sst_device_t *d,
    const uint32_t words[32])
{
    register_write_t writes[NQ_SST_FOGTABLE_WORDS];
    uint32_t i;
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (!words) return NQ_SST_INVALID;
    /* Snapshot the caller-owned payload before any callback can run. */
    for (i = 0; i < NQ_SST_FOGTABLE_WORDS; ++i)
        writes[i] = (register_write_t){NQ_SST_FOGTABLE + i * 4U, words[i]};
    return submit(d, writes, NQ_SST_FOGTABLE_WORDS);
}

nq_sst_result_t NQ_SST_ClearDepth(nq_sst_device_t *d, uint32_t depth)
{
    register_write_t writes[] = {{0x110U, 0x401U}, {0x118U, 640}, {0x11cU, 480},
        {0x130U, depth}, {0x124U, 0}};
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (depth > 65535U) return NQ_SST_INVALID;
    d->depth_ready = 0;
    d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    result = submit(d, writes, sizeof(writes) / sizeof(writes[0]));
    if (result == NQ_SST_OK) d->depth_ready = 1;
    return result;
}

static int after(nq_sst_point_t a, nq_sst_point_t b)
{
    return a.y > b.y || (a.y == b.y && a.x > b.x);
}

static nq_sst_result_t triangle(nq_sst_device_t *d, const nq_sst_point_t vertices[3],
    const uint32_t depth[3], uint32_t rgb, nq_sst_depth_t test, int varying,
    const uint32_t colors[3])
{
    nq_sst_point_t v[3], swap;
    nq_sst_result_t result = ready(d);
    int32_t area;
    uint32_t i, mode = 0x201U, z[3], swap_z, c[3] = {0,0,0}, swap_c, count = 18U;
    int32_t dx = 0, dy = 0;
    register_write_t writes[27] = {
        {0x114U, 0}, {0x110U, 0}, {0x104U, 0x4110U}, {0x108U, 0}, {0x10cU, 0},
        {0x118U, 640}, {0x11cU, 480}, {0x144U, rgb},
        {0x04cU, 0}, {0x06cU, 0},
        {0x008U, 0}, {0x00cU, 0}, {0x010U, 0}, {0x014U, 0},
        {0x018U, 0}, {0x01cU, 0}, {0x02cU, 0}, {0x080U, 0}
    };
    if (result != NQ_SST_OK) return result;
    if (!vertices || !depth || rgb > 0xffffffUL ||
        (test != NQ_SST_DEPTH_OFF && test != NQ_SST_DEPTH_LEQUAL &&
         test != NQ_SST_DEPTH_GEQUAL && test != NQ_SST_DEPTH_GREATER))
        return NQ_SST_INVALID;
    if (test != NQ_SST_DEPTH_OFF && !d->depth_ready) return NQ_SST_STATE_ERROR;
    for (i = 0; i < 3; ++i) {
        if (vertices[i].x < 0 || vertices[i].x > 640 * 16 ||
            vertices[i].y < 0 || vertices[i].y > 480 * 16 ||
            (varying == 2 ? (!depth[i] || depth[i] > 0x40000000UL) : depth[i] > 65535U) ||
            (colors && colors[i] > 0xffffffUL)) return NQ_SST_INVALID;
        v[i] = vertices[i]; z[i] = depth[i]; c[i] = colors ? colors[i] : 0;
    }
    if (after(v[0], v[1])) { swap = v[0]; v[0] = v[1]; v[1] = swap; swap_z = z[0]; z[0] = z[1]; z[1] = swap_z; swap_c = c[0]; c[0] = c[1]; c[1] = swap_c; }
    if (after(v[1], v[2])) { swap = v[1]; v[1] = v[2]; v[2] = swap; swap_z = z[1]; z[1] = z[2]; z[2] = swap_z; swap_c = c[1]; c[1] = c[2]; c[2] = swap_c; }
    if (after(v[0], v[1])) { swap = v[0]; v[0] = v[1]; v[1] = swap; swap_z = z[0]; z[0] = z[1]; z[1] = swap_z; swap_c = c[0]; c[0] = c[1]; c[1] = swap_c; }
    /* Screen bounds prove both products and their difference fit int32_t.
     * The area sign MUST match sorted vertices: a mismatch can hang SST1.
     */
    area = (v[0].x - v[1].x) * (v[1].y - v[2].y) -
           (v[1].x - v[2].x) * (v[0].y - v[1].y);
    if (!area) return NQ_SST_OK;
    if (test != NQ_SST_DEPTH_OFF && !depth_compatible(d,
        varying == 2 ? NQ_SST_DEPTH_ENCODING_W : NQ_SST_DEPTH_ENCODING_Z))
        return NQ_SST_STATE_ERROR;
    if (colors) {
        uint32_t channel;
        /* Screen-linear RGB iterators are signed 24-bit 12.12, independently
         * of the Z/W depth format. Validate every channel before any IO.
         */
        writes[2].value = 0x4004100U;
        for (channel = 0; channel < 3U; ++channel) {
            uint32_t shift = 16U - 8U * channel;
            int32_t a = (int32_t)((c[0] >> shift) & 255U);
            int32_t b = (int32_t)((c[1] >> shift) & 255U);
            int32_t e = (int32_t)((c[2] >> shift) & 255U);
            double gx = ((double)(b-a) * (v[2].y-v[0].y) -
                         (double)(e-a) * (v[1].y-v[0].y)) * 65536.0 / area;
            double gy = ((double)(v[1].x-v[0].x) * (e-a) -
                         (double)(v[2].x-v[0].x) * (b-a)) * 65536.0 / area;
            if (gx < -8388608.0 || gx > 8388607.0 ||
                gy < -8388608.0 || gy > 8388607.0) return NQ_SST_INVALID;
            writes[17U+channel*2U] = (register_write_t){0x040U+channel*4U, (uint32_t)(int32_t)gx};
            writes[18U+channel*2U] = (register_write_t){0x060U+channel*4U, (uint32_t)(int32_t)gy};
            writes[23U+channel] = (register_write_t){0x020U+channel*4U, (uint32_t)a << 12};
        }
        count = 27U;
    }
    if (varying) {
        /* Per-pixel Z (20.12) or reciprocal W (2.30). Double/x87 avoids
         * overflowing 32-bit products or pulling in 64-bit division helpers.
         * All inputs and nonzero area are bounded integers, so these values
         * are finite. Reject unrepresentable gradients before any device IO.
         */
        double scale = varying == 2 ? 16.0 : 65536.0;
        double zx = (((double)z[1] - z[0]) * (v[2].y - v[0].y) -
                     ((double)z[2] - z[0]) * (v[1].y - v[0].y)) * scale / area;
        double zy = ((v[1].x - v[0].x) * ((double)z[2] - z[0]) -
                     (v[2].x - v[0].x) * ((double)z[1] - z[0])) * scale / area;
        if (zx < -2147483648.0 || zx > 2147483647.0 ||
            zy < -2147483648.0 || zy > 2147483647.0) return NQ_SST_INVALID;
        dx = (int32_t)zx; dy = (int32_t)zy;
        writes[2].value |= 1U << 26; /* hardware subpixel correction */
    }
    if (test != NQ_SST_DEPTH_OFF)
        mode |= 0x410U | (depth_compare_function(test) << 5);
    if (varying == 2) {
        mode |= 8U;
        writes[8].offset = 0x05cU; writes[9].offset = 0x07cU;
        writes[16].offset = 0x03cU;
    }
    writes[1].value = mode | ((uint32_t)d->draw_buffer << 14);
    writes[8].value = (uint32_t)dx; writes[9].value = (uint32_t)dy;
    for (i = 0; i < 3; ++i) {
        writes[10U + i * 2U].value = (uint32_t)v[i].x;
        writes[11U + i * 2U].value = (uint32_t)v[i].y;
    }
    /* A coordinates and gradients precede startZ/startW: correction may happen
     * when a start parameter leaves the FIFO, not only at triangleCMD.
     */
    writes[16].value = varying == 2 ? z[0] : z[0] << 12;
    writes[count-1U] = (register_write_t){0x080U, area < 0 ? 0x80000000UL : 0};
    result = submit(d, writes, count);
    if (result == NQ_SST_OK && test != NQ_SST_DEPTH_OFF)
        d->depth_encoding = varying == 2 ? NQ_SST_DEPTH_ENCODING_W : NQ_SST_DEPTH_ENCODING_Z;
    return result;
}

nq_sst_result_t NQ_SST_TriangleFlat(nq_sst_device_t *d, const nq_sst_point_t vertices[3],
    uint32_t rgb, uint32_t depth, nq_sst_depth_t test)
{
    const uint32_t z[3] = {depth, depth, depth};
    return triangle(d, vertices, z, rgb, test, 0, 0);
}

nq_sst_result_t NQ_SST_TriangleDepth(nq_sst_device_t *d, const nq_sst_point_t vertices[3],
    const uint32_t depth[3], uint32_t rgb, nq_sst_depth_t test)
{
    return triangle(d, vertices, depth, rgb, test, 1, 0);
}

nq_sst_result_t NQ_SST_TriangleW(nq_sst_device_t *d, const nq_sst_point_t vertices[3],
    const uint32_t reciprocal[3], uint32_t rgb, nq_sst_depth_t test)
{
    return triangle(d, vertices, reciprocal, rgb, test, 2, 0);
}

nq_sst_result_t NQ_SST_TriangleGouraud(nq_sst_device_t *d, const nq_sst_point_t vertices[3],
    const uint32_t depth[3], const uint32_t rgb[3], nq_sst_depth_t test)
{
    if (!rgb) return NQ_SST_INVALID;
    return triangle(d, vertices, depth, 0, test, 1, rgb);
}

nq_sst_result_t NQ_SST_TriangleGouraudW(nq_sst_device_t *d, const nq_sst_point_t vertices[3],
    const uint32_t reciprocal[3], const uint32_t rgb[3], nq_sst_depth_t test)
{
    if (!rgb) return NQ_SST_INVALID;
    return triangle(d, vertices, reciprocal, 0, test, 2, rgb);
}

static int textured_gradient(const nq_sst_textured_vertex_t v[3], int32_t a,
    int32_t b, int32_t c, double units_per_pixel, int32_t area,
    int32_t *dx, int32_t *dy)
{
    double gx = (((double)b - a) * (v[2].screen.y - v[0].screen.y) -
                 ((double)c - a) * (v[1].screen.y - v[0].screen.y)) * units_per_pixel / area;
    double gy = ((v[1].screen.x - v[0].screen.x) * ((double)c - a) -
                 (v[2].screen.x - v[0].screen.x) * ((double)b - a)) * units_per_pixel / area;
    if (gx < -2147483648.0 || gx > 2147483647.0 ||
        gy < -2147483648.0 || gy > 2147483647.0) return 0;
    *dx = (int32_t)gx;
    *dy = (int32_t)gy;
    return 1;
}

nq_sst_result_t NQ_SST_TexturedTriangle(nq_sst_device_t *d,
    const nq_sst_sampling_t *sampling, const nq_sst_textured_vertex_t vertices[3],
    nq_sst_depth_t test)
{
    nq_sst_textured_pass_t pass = {test, test != NQ_SST_DEPTH_OFF,
                                    NQ_SST_TEXTURE_REPLACE};
    return NQ_SST_TexturedTrianglePass(d, sampling, vertices, &pass);
}

nq_sst_result_t NQ_SST_TexturedTrianglePass(nq_sst_device_t *d,
    const nq_sst_sampling_t *sampling, const nq_sst_textured_vertex_t vertices[3],
    const nq_sst_textured_pass_t *pass)
{
    const uint32_t texture_mode_allowed = NQ_SST_TEXTURE_PERSPECTIVE |
        (1U << 1) | (1U << 2) | NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T |
        (15U << 8) | (1U << 12) | (1U << 18) | (1U << 21) | (1U << 27) |
        NQ_SST_TEXTURE_LOD_DITHER | NQ_SST_TEXTURE_TRILINEAR;
    const uint32_t texture_rgb565 = 10U << 8;
    const uint32_t texture_argb1555 = 11U << 8;
    const uint32_t texture_i8 = 3U << 8;
    nq_sst_textured_vertex_t v[3], swap;
    nq_sst_sampling_t state;
    nq_sst_textured_pass_t draw;
    register_write_t writes[31];
    nq_sst_result_t result = ready(d);
    uint32_t i, mode = 0x201U, alpha_mode = 0U, color_path = 0x0c000001UL;
    int32_t area, dzdx, dzdy, dsdx, dsdy, dtdx, dtdy, dwdx, dwdy;
    if (result != NQ_SST_OK) return result;
    if (!sampling || !vertices || !pass) return NQ_SST_INVALID;
    draw = *pass;
    if ((draw.depth_test != NQ_SST_DEPTH_OFF && draw.depth_test != NQ_SST_DEPTH_LEQUAL &&
         draw.depth_test != NQ_SST_DEPTH_GEQUAL && draw.depth_test != NQ_SST_DEPTH_GREATER &&
         draw.depth_test != NQ_SST_DEPTH_EQUAL) ||
        (draw.depth_write != 0 && draw.depth_write != 1) ||
        (draw.depth_write && draw.depth_test == NQ_SST_DEPTH_OFF) ||
        (draw.composite != NQ_SST_TEXTURE_REPLACE &&
         draw.composite != NQ_SST_TEXTURE_MULTIPLY &&
         draw.composite != NQ_SST_TEXTURE_MASK_REPLACE)) return NQ_SST_INVALID;
    state = *sampling;
    if (state.base_word > NQ_SST_TEXBASE_MAX_2MIB_WORD || state.lod > 8U ||
        (state.bilinear != 0 && state.bilinear != 1) ||
        (state.dither != 0 && state.dither != 1) ||
        (state.textureMode & ~texture_mode_allowed)) return NQ_SST_INVALID;
    if (!(state.textureMode & NQ_SST_TEXTURE_PERSPECTIVE))
        return NQ_SST_STATE_ERROR;
    if ((state.textureMode & (15U << 8)) != texture_rgb565 &&
        (state.textureMode & (15U << 8)) != texture_argb1555 &&
        (state.textureMode & (15U << 8)) != texture_i8)
        return NQ_SST_UNSUPPORTED;
    if (draw.composite == NQ_SST_TEXTURE_MASK_REPLACE &&
        (state.textureMode & (15U << 8)) != texture_argb1555) return NQ_SST_UNSUPPORTED;
    if (draw.depth_test != NQ_SST_DEPTH_OFF && !d->depth_ready) return NQ_SST_STATE_ERROR;
    for (i = 0; i < 3U; ++i) {
        if (vertices[i].screen.x < 0 || vertices[i].screen.x > 640 * 16 ||
            vertices[i].screen.y < 0 || vertices[i].screen.y > 480 * 16 ||
            !vertices[i].reciprocal_w_2_30 ||
            vertices[i].reciprocal_w_2_30 > 0x7fffffffUL ||
            vertices[i].depth_z > 65535U) return NQ_SST_INVALID;
        v[i] = vertices[i];
    }
    if (after(v[0].screen, v[1].screen)) { swap = v[0]; v[0] = v[1]; v[1] = swap; }
    if (after(v[1].screen, v[2].screen)) { swap = v[1]; v[1] = v[2]; v[2] = swap; }
    if (after(v[0].screen, v[1].screen)) { swap = v[0]; v[0] = v[1]; v[1] = swap; }
    /* Screen bounds prove both products and their difference fit int32_t. */
    area = (v[0].screen.x - v[1].screen.x) *
           (v[1].screen.y - v[2].screen.y) -
           (v[1].screen.x - v[2].screen.x) *
           (v[0].screen.y - v[1].screen.y);
    if (!area) return NQ_SST_OK;
    if (draw.depth_test != NQ_SST_DEPTH_OFF &&
        !depth_compatible(d, NQ_SST_DEPTH_ENCODING_Z)) return NQ_SST_STATE_ERROR;
    if (!textured_gradient(v, (int32_t)v[0].depth_z,
            (int32_t)v[1].depth_z, (int32_t)v[2].depth_z, 65536.0,
            area, &dzdx, &dzdy)) return NQ_SST_INVALID;
    if (state.lod == 8U && (state.tLOD & 0xfffU) == 0x81fU) {
        /* Default LOD8 binding is a single uniform texel. Use an affine
         * full-period gradient to select it even with varying vertex W;
         * perspective division cannot change this mip's color. Keep the
         * independently derived Z plane and all caller data unchanged. */
        state.textureMode &= ~NQ_SST_TEXTURE_PERSPECTIVE;
        v[0].s_over_w_14_18 = 128 << 18;
        v[0].t_over_w_14_18 = 128 << 18;
        v[0].reciprocal_w_2_30 = 1U << 30;
        dsdx = 256 << 18;
        dsdy = dtdx = dtdy = dwdx = dwdy = 0;
    } else if (!textured_gradient(v, v[0].s_over_w_14_18, v[1].s_over_w_14_18,
            v[2].s_over_w_14_18, 16.0, area, &dsdx, &dsdy) ||
        !textured_gradient(v, v[0].t_over_w_14_18, v[1].t_over_w_14_18,
            v[2].t_over_w_14_18, 16.0, area, &dtdx, &dtdy) ||
        !textured_gradient(v, (int32_t)v[0].reciprocal_w_2_30,
            (int32_t)v[1].reciprocal_w_2_30, (int32_t)v[2].reciprocal_w_2_30,
            16.0, area, &dwdx, &dwdy)) return NQ_SST_INVALID;
    if (draw.depth_test != NQ_SST_DEPTH_OFF)
        mode |= 0x10U | (depth_compare_function(draw.depth_test) << 5);
    if (draw.depth_write) mode |= 1U << 10;
    if (draw.composite == NQ_SST_TEXTURE_MULTIPLY) {
        /* SST-1 5.18: source RGB factor 2 = destination color, destination
         * factor 0 = zero. Preserve alpha (auxiliary writes are independent). */
        alpha_mode = (1U << 4) | (2U << 8) | (4U << 20);
        /* Recover the discarded channel bits at the current dither phase
         * before the framebuffer multiply (SST-1 fbzMode bit 19). */
        if (state.dither) mode |= 1U << 19;
    } else if (draw.composite == NQ_SST_TEXTURE_MASK_REPLACE) {
        /* Texture alpha selects the ACU input; compare source alpha > 0. */
        color_path |= 1U << 2;
        alpha_mode = 1U | (4U << 1);
    }
    if (state.dither) mode |= 1U << 8;
    mode |= (uint32_t)d->draw_buffer << 14;

    i = 0;
    writes[i++] = (register_write_t){0x110U, mode};
    writes[i++] = (register_write_t){0x114U, 0U};
    writes[i++] = (register_write_t){0x118U, 640U};
    writes[i++] = (register_write_t){0x11cU, 480U};
    writes[i++] = (register_write_t){0x120U, 0U};
    /* Bit 26 enables the hardware's start-parameter subpixel correction. The
     * A coordinates and all gradients precede starts below, as required for
     * the correction to use the submitted triangle plane. */
    writes[i++] = (register_write_t){0x104U, color_path};
    writes[i++] = (register_write_t){0x108U, 0U};
    writes[i++] = (register_write_t){0x10cU, alpha_mode};
    writes[i++] = (register_write_t){0x300U, state.textureMode};
    writes[i++] = (register_write_t){0x304U, state.tLOD};
    writes[i++] = (register_write_t){0x308U, 0U};
    writes[i++] = (register_write_t){0x30cU, state.base_word};
    writes[i++] = (register_write_t){0x04cU, (uint32_t)dzdx};
    writes[i++] = (register_write_t){0x054U, (uint32_t)dsdx};
    writes[i++] = (register_write_t){0x058U, (uint32_t)dtdx};
    writes[i++] = (register_write_t){0x05cU, (uint32_t)dwdx};
    writes[i++] = (register_write_t){0x06cU, (uint32_t)dzdy};
    writes[i++] = (register_write_t){0x074U, (uint32_t)dsdy};
    writes[i++] = (register_write_t){0x078U, (uint32_t)dtdy};
    writes[i++] = (register_write_t){0x07cU, (uint32_t)dwdy};
    for (uint32_t vertex = 0; vertex < 3U; ++vertex) {
        writes[i++] = (register_write_t){0x008U + vertex * 8U,
                                         (uint32_t)v[vertex].screen.x};
        writes[i++] = (register_write_t){0x00cU + vertex * 8U,
                                         (uint32_t)v[vertex].screen.y};
    }
    writes[i++] = (register_write_t){0x02cU, v[0].depth_z << 12};
    writes[i++] = (register_write_t){0x034U, (uint32_t)v[0].s_over_w_14_18};
    writes[i++] = (register_write_t){0x038U, (uint32_t)v[0].t_over_w_14_18};
    writes[i++] = (register_write_t){0x03cU, v[0].reciprocal_w_2_30};
    writes[i++] = (register_write_t){0x080U, area < 0 ? 0x80000000UL : 0U};
    if (i != sizeof(writes) / sizeof(writes[0])) return NQ_SST_STATE_ERROR;
    result = submit(d, writes, i);
    if (result == NQ_SST_OK && draw.depth_write)
        d->depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
    return result;
}

nq_sst_result_t NQ_SST_SelectDrawBuffer(nq_sst_device_t *d, nq_sst_buffer_t buffer)
{
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (buffer != NQ_SST_BUFFER_FRONT && buffer != NQ_SST_BUFFER_BACK) return NQ_SST_INVALID;
    d->draw_buffer = buffer;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_SelectReadBuffer(nq_sst_device_t *d, nq_sst_buffer_t buffer)
{
    register_write_t write = {0x114U, (uint32_t)buffer << 6};
    nq_sst_result_t result = ready(d);
    if (result != NQ_SST_OK) return result;
    if (buffer != NQ_SST_BUFFER_FRONT && buffer != NQ_SST_BUFFER_BACK && buffer != NQ_SST_BUFFER_DEPTH)
        return NQ_SST_INVALID;
    return submit(d, &write, 1);
}

nq_sst_result_t NQ_SST_Present(nq_sst_device_t *d, int vsync, uint32_t budget, uint32_t *reads_used)
{
    nq_sst_result_t result;
    uint32_t used = 0, status, expected, stable = 0;
    if (reads_used) *reads_used = 0;
    result = ready(d);
    if (result != NQ_SST_OK) return result;
    if ((vsync != 0 && vsync != 1) || budget < 12U || budget > NQ_SST_MAX_READ_BUDGET)
        return NQ_SST_INVALID;
    if (d->draw_buffer != NQ_SST_BUFFER_BACK) return NQ_SST_STATE_ERROR;
    /* Reserve one pre-command sample and five completion samples. */
    result = NQ_SST_Drain(&d->io, budget - 6U, &used);
    if (result != NQ_SST_OK) goto failed;
    ++used;
    if (d->io.read32(d->io.context, 0, &status)) { result = NQ_SST_IO_ERROR; goto failed; }
    if ((status & 0x70000380UL) || (status & 63U) != 63U || ((status >> 10) & 3U) > 1U) {
        result = NQ_SST_STATE_ERROR; goto failed;
    }
    expected = ((status >> 10) & 1U) ^ 1U;
    if (d->io.write32(d->io.context, 0x128U, (uint32_t)vsync) ||
        d->io.write32(d->io.context, 0x120U, 0)) {
        result = NQ_SST_IO_ERROR; goto failed;
    }
    while (used < budget) {
        ++used;
        if (d->io.read32(d->io.context, 0, &status)) { result = NQ_SST_IO_ERROR; goto failed; }
        if (!(status & 0x70000380UL) && (status & 63U) == 63U &&
            ((status >> 10) & 3U) == expected) ++stable;
        else stable = 0;
        if (stable == 5U) {
            if (reads_used) *reads_used = used;
            return NQ_SST_OK;
        }
    }
    result = NQ_SST_TIMEOUT;
failed:
    if (reads_used) *reads_used = used;
    d->last_error = result;
    d->state = NQ_SST_FAULT;
    d->depth_ready = 0;
    d->depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    return result;
}
