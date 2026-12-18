/* SPDX-License-Identifier: GPL-2.0-or-later
 * SW-5: rendered TMU identity, TMU-count and texture-capacity observation.
 *
 * All register values, field encodings, sentinels and geometry candidates are
 * functional facts from the pinned Glide 2.x SST1 initializer (V). No vendor
 * code, table or header is copied. No register is read that the hardware
 * defines as write-only, and no undocumented register is touched.
 *
 * Success means a measurement that passed the documented consistency checks.
 * A failed, ambiguous or unsupported measurement is reported as UNOBSERVED or
 * OBSERVED_UNSUPPORTED; it is never converted into an assumed capability.
 */
#include "nq_sst_identity.h"

#define NQ_ID_STATUS 0x000U
#define NQ_ID_FBZCOLORPATH 0x104U
#define NQ_ID_FBZMODE 0x110U
#define NQ_ID_LFBMODE 0x114U
#define NQ_ID_CLIP_LR 0x118U
#define NQ_ID_CLIP_Y 0x11cU
#define NQ_ID_C0 0x144U
#define NQ_ID_C1 0x148U
#define NQ_ID_TEXTUREMODE 0x300U
#define NQ_ID_TLOD 0x304U
#define NQ_ID_TDETAIL 0x308U
#define NQ_ID_TEXBASE 0x30cU
#define NQ_ID_TREX0 0x31cU
#define NQ_ID_TREX1 0x320U
#define NQ_ID_TREX0_TMU0 0xb1cU
#define NQ_ID_TREX1_TMU0 0xb20U
#define NQ_ID_TRIANGLECMD 0x080U

#define NQ_ID_RGBSEL_TREXOUT 1U
#define NQ_ID_ENTEXTUREMAP (1U << 27)
#define NQ_ID_TEX_AI88 (13U << 8)
#define NQ_ID_TEX_RGB565 (10U << 8)
#define NQ_ID_TC_REPLACE ((1U << 8) | (1U << 14))
#define NQ_ID_TCA_REPLACE ((1U << 21) | (1U << 27))
#define NQ_ID_RGBWRMASK (1U << 9)
#define NQ_ID_ENDITHER (1U << 8)
#define NQ_ID_SEND_CONFIG (1U << 18)
#define NQ_ID_ST_FRAC 18U
#define NQ_ID_XY_FRAC 4U
#define NQ_ID_LFB_STRIDE 2048U
#define NQ_ID_GEOMETRY_MASK 0x7000U
#define NQ_ID_GEOMETRY_4MB 0x5000U
#define NQ_ID_GEOMETRY_2MB 0x2000U
#define NQ_ID_SENSE0 0xbadbeef1UL
#define NQ_ID_SENSE1 0xf2a916b5UL
#define NQ_ID_SENSE2 0x92f56eb0UL
#define NQ_ID_MAX_LEVELS 4U

/* Only registers the SST-1 manual defines as readable may be saved and
 * restored. Vertex/plane, texture and TREX-init registers are write-only:
 * reading them yields undefined data (0xffffffff on DOSBox-X) and writing
 * that back poisons live state, including tDetail's separate-RGBA-filter
 * select. Write-only state the probe touches is restored explicitly in
 * restore_state() from documented reset/startup values. */
static const uint32_t saved_registers[] = {
    NQ_ID_FBZCOLORPATH,0x108U,0x10cU,NQ_ID_FBZMODE,NQ_ID_LFBMODE,
    NQ_ID_CLIP_LR,NQ_ID_CLIP_Y,0x140U,NQ_ID_C0,NQ_ID_C1
};
#define NQ_ID_SAVED_COUNT (sizeof(saved_registers) / sizeof(saved_registers[0]))

#define NQ_ID_SCRATCH_DWORDS ((NQ_SST_ID_SCRATCH_W * NQ_SST_ID_SCRATCH_H) / 2U)
static uint32_t saved_values[NQ_ID_SAVED_COUNT];
/* Startup TREX init words from the running TMU profile; the probe varies
 * geometry/send-config around these and restore_state() rewrites them. */
static uint32_t probe_trex_init0, probe_trex_init1;
static uint32_t saved_lfb[NQ_ID_SCRATCH_DWORDS];
static int32_t rb_table[4096];
static int32_t g_table[4096];

static uint32_t scratch_offset(uint32_t x, uint32_t y)
{
    return (NQ_SST_ID_SCRATCH_Y + y) * NQ_ID_LFB_STRIDE +
           (NQ_SST_ID_SCRATCH_X + x) * 2U;
}

static int save_state(const nq_sst_identity_io_t *io)
{
    uint32_t i;
    for (i = 0; i < NQ_ID_SAVED_COUNT; ++i)
        if (io->mmio_read(io->context, saved_registers[i], &saved_values[i]))
            return -1;
    for (i = 0; i < NQ_ID_SCRATCH_DWORDS; ++i)
        if (io->lfb_read(io->context, scratch_offset((i * 2U) % NQ_SST_ID_SCRATCH_W,
                                                     (i * 2U) / NQ_SST_ID_SCRATCH_W),
                         &saved_lfb[i]))
            return -1;
    for (i = 0; i < 4096U; ++i) { rb_table[i] = -1; g_table[i] = -1; }
    return 0;
}

static int restore_state(const nq_sst_identity_io_t *io)
{
    uint32_t i, failures = 0;
    for (i = NQ_ID_SAVED_COUNT; i-- > 0;)
        if (io->mmio_write(io->context, saved_registers[i], saved_values[i]))
            ++failures;
    for (i = NQ_ID_SCRATCH_DWORDS; i-- > 0;)
        if (io->lfb_write(io->context, scratch_offset((i * 2U) % NQ_SST_ID_SCRATCH_W,
                                                      (i * 2U) / NQ_SST_ID_SCRATCH_W),
                          saved_lfb[i]))
            ++failures;
    /* Write-only state touched by the probe: documented tDetail reset and
     * the startup TREX init words (geometry/send-config restored). */
    if (io->mmio_write(io->context, NQ_ID_TEXBASE, 0U)) ++failures;
    if (io->mmio_write(io->context, NQ_ID_TEXTUREMODE, 0U)) ++failures;
    if (io->mmio_write(io->context, NQ_ID_TLOD, 0U)) ++failures;
    if (io->mmio_write(io->context, NQ_ID_TDETAIL, 0U)) ++failures;
    if (io->mmio_write(io->context, NQ_ID_TREX0_TMU0, probe_trex_init0)) ++failures;
    if (io->mmio_write(io->context, NQ_ID_TREX1_TMU0, probe_trex_init1)) ++failures;
    if (io->drain(io->context)) ++failures;
    return failures ? -1 : 0;
}

static int draw_triangle(const nq_sst_identity_io_t *io, uint32_t textured)
{
    uint32_t x0;
    (void)textured;
    x0 = NQ_SST_ID_SCRATCH_X * 16U;
    uint32_t y0 = NQ_SST_ID_SCRATCH_Y * 16U;
    uint32_t edge = NQ_SST_ID_TRIANGLE_SIZE * 16U;
    static const uint32_t regs[] = {
        0x008U,0x00cU,0x010U,0x014U,0x018U,0x01cU,
        0x020U,0x024U,0x028U,0x034U,0x038U,0x03cU,
        0x054U,0x058U,0x05cU,0x074U,0x078U,0x07cU
    };
    static const uint32_t values[] = {
        0U,0U, 0U,0U, 0U,0U,
        0U,0U,0U, 0U,0U,0U,
        1U << NQ_ID_ST_FRAC,0U,0U, 0U,1U << NQ_ID_ST_FRAC,0U
    };
    uint32_t i;
    /* A right triangle with sorted vertices: A=(x0,y0), B=(x0+edge,y0),
     * C=(x0,y0+edge). The area sign is positive in this orientation. */
    if (io->mmio_write(io->context, regs[0], x0) ||
        io->mmio_write(io->context, regs[1], y0) ||
        io->mmio_write(io->context, regs[2], x0 + edge) ||
        io->mmio_write(io->context, regs[3], y0) ||
        io->mmio_write(io->context, regs[4], x0) ||
        io->mmio_write(io->context, regs[5], y0 + edge)) return -1;
    for (i = 6U; i < 12U; ++i)
        if (io->mmio_write(io->context, regs[i], 0U)) return -1;
    for (i = 12U; i < 18U; ++i)
        if (io->mmio_write(io->context, regs[i], values[i])) return -1;
    /* Vertices A=(x0,y0), B=(x0+edge,y0), C=(x0,y0+edge) give a positive
     * area; the sign bit must match or SST1 can hang. */
    if (io->mmio_write(io->context, NQ_ID_TRIANGLECMD, 0U)) return -1;
    return io->drain(io->context);
}

static int read_4x4(const nq_sst_identity_io_t *io, uint32_t *r, uint32_t *g, uint32_t *b)
{
    uint32_t row, col, word, pair;
    *r = *g = *b = 0;
    for (row = 0; row < 4U; ++row) {
        for (col = 0; col < 2U; ++col) {
            if (io->lfb_read(io->context, scratch_offset(col * 2U, row), &word)) return -1;
            pair = word & 0xffffU;
            *r += ((pair >> 11) & 31U) * 8U;
            *g += ((pair >> 5) & 63U) * 4U;
            *b += (pair & 31U) * 8U;
            pair = word >> 16;
            *r += ((pair >> 11) & 31U) * 8U;
            *g += ((pair >> 5) & 63U) * 4U;
            *b += (pair & 31U) * 8U;
        }
    }
    return 0;
}

static int build_sum_tables(const nq_sst_identity_io_t *io)
{
    uint32_t color, r, g, b;
    if (io->mmio_write(io->context, NQ_ID_FBZCOLORPATH, 2U)) return -1;
    if (io->mmio_write(io->context, NQ_ID_FBZMODE, NQ_ID_RGBWRMASK | NQ_ID_ENDITHER)) return -1;
    if (io->mmio_write(io->context, NQ_ID_LFBMODE, 0U)) return -1;
    if (io->mmio_write(io->context, NQ_ID_CLIP_LR, 640U)) return -1;
    if (io->mmio_write(io->context, NQ_ID_CLIP_Y, 480U)) return -1;
    for (color = 0; color < 256U; ++color) {
        if (io->mmio_write(io->context, NQ_ID_C1,
                           (color << 16) | (color << 8) | color)) return -1;
        if (draw_triangle(io, 0)) return -1;
        if (read_4x4(io, &r, &g, &b)) return -1;
        if (r != b || r > 0xfffU || g > 0xfffU) return -1;
        if (rb_table[r] != -1 || g_table[g] != -1) return -1;
        rb_table[r] = (int32_t)color;
        g_table[g] = (int32_t)color;
    }
    return 0;
}

static int unDither(uint32_t r, uint32_t g, uint32_t b, uint32_t *config)
{
    if (r > 0xfffU || g > 0xfffU || b > 0xfffU) return -1;
    if (rb_table[r] < 0 || g_table[g] < 0 || rb_table[b] < 0) return -1;
    *config = ((uint32_t)rb_table[r] << 16) |
              ((uint32_t)g_table[g] << 8) |
              (uint32_t)rb_table[b];
    return 0;
}

static int render_forwarded_config(const nq_sst_identity_io_t *io, uint32_t *config)
{
    uint32_t r, g, b, init1;
    init1 = probe_trex_init1 | NQ_ID_SEND_CONFIG;
    if (io->mmio_write(io->context, NQ_ID_TREX1_TMU0, init1)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXBASE, 0U)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXTUREMODE,
                       NQ_ID_TEX_AI88)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TLOD, 0U)) return -1;
    if (io->mmio_write(io->context, NQ_ID_FBZCOLORPATH,
                       NQ_ID_RGBSEL_TREXOUT | NQ_ID_ENTEXTUREMAP)) return -1;
    if (draw_triangle(io, 1)) return -1;
    if (read_4x4(io, &r, &g, &b)) return -1;
    return unDither(r, g, b, config);
}

static int sense_capacity(const nq_sst_identity_io_t *io, uint32_t geometry,
                          uint32_t memory_bytes, uint32_t *sample)
{
    uint32_t init0 = (probe_trex_init0 & ~NQ_ID_GEOMETRY_MASK) | geometry;
    if (io->mmio_write(io->context, NQ_ID_TREX0_TMU0, init0)) return -1;
    if (io->drain(io->context)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXBASE, 0x200000U >> 3)) return -1;
    if (io->tmu_write(io->context, 0U, NQ_ID_SENSE2)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXBASE, 0x100000U >> 3)) return -1;
    if (io->tmu_write(io->context, 0U, NQ_ID_SENSE1)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXBASE, 0U)) return -1;
    if (io->tmu_write(io->context, 0U, NQ_ID_SENSE0)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXBASE, memory_bytes >> 3)) return -1;
    if (io->mmio_write(io->context, NQ_ID_TEXTUREMODE,
                       NQ_ID_TEX_RGB565 | NQ_ID_TC_REPLACE | NQ_ID_TCA_REPLACE)) return -1;
    if (draw_triangle(io, 1)) return -1;
    if (io->lfb_read(io->context, scratch_offset(0U, 0U), sample)) return -1;
    if (io->drain(io->context)) return -1;
    return 0;
}

nq_sst_result_t NQ_SST_ObserveTMU(const nq_sst_identity_io_t *io,
                                  const nq_sst_tmu_t *tmu,
                                  nq_sst_identity_result_t *out)
{
    nq_sst_result_t result = NQ_SST_OK;
    uint32_t config = 0, rev1, rev2, sample = 0, i;
    int restored;
    if (!out) return NQ_SST_INVALID;
    for (i = 0; i < sizeof(*out); ++i) ((unsigned char *)out)[i] = 0;
    if (!io || !io->mmio_read || !io->mmio_write || !io->lfb_read ||
        !io->lfb_write || !io->tmu_write || !io->delay_us || !io->drain)
        return NQ_SST_INVALID;
    if (!tmu || !NQ_SST_TMU_Ready(tmu)) return NQ_SST_STATE_ERROR;
    probe_trex_init0 = tmu->trex_init0;
    probe_trex_init1 = tmu->trex_init1;
    if (NQ_SST_ID_SCRATCH_X + NQ_SST_ID_SCRATCH_W > 640U ||
        NQ_SST_ID_SCRATCH_Y + NQ_SST_ID_SCRATCH_H > 480U)
        return NQ_SST_INVALID;

    out->state = NQ_SST_ID_UNOBSERVED;
    if (save_state(io)) { out->failure_phase = 1U; return NQ_SST_IO_ERROR; }
    /* Documented detail-reset value (SST1 initializer): zero detail/maximum.
     * It removes the separate-RGBA-filter select from the sampling path. */
    if (io->mmio_write(io->context, NQ_ID_TDETAIL, 0U)) {
        out->failure_phase = 2U; result = NQ_SST_IO_ERROR; goto done;
    }
    if (io->drain(io->context)) { out->failure_phase = 2U; result = NQ_SST_IO_ERROR; goto done; }
    if (io->delay_us(io->context, 300U)) { out->failure_phase = 3U; result = NQ_SST_IO_ERROR; goto done; }
    if (build_sum_tables(io)) { out->failure_phase = 4U; result = NQ_SST_IO_ERROR; goto done; }
    if (render_forwarded_config(io, &config)) {
        out->failure_phase = 5U; result = NQ_SST_IO_ERROR; goto done;
    }
    if (io->mmio_write(io->context, NQ_ID_TREX1_TMU0,
                       probe_trex_init1)) {
        out->failure_phase = 6U; result = NQ_SST_IO_ERROR; goto done;
    }
    out->tmu_config_raw = config;
    out->tmu_revision = config & 7U;
    rev1 = (config >> 7) & 7U;
    rev2 = (config >> 14) & 7U;
    if ((config & (1U << 6)) && rev1 != out->tmu_revision) {
        out->failure_phase = 7U; out->no_tmu = 0; result = NQ_SST_OK; goto done;
    }
    if ((config & (1U << 13)) && rev2 != out->tmu_revision) {
        out->failure_phase = 7U; out->no_tmu = 0; result = NQ_SST_OK; goto done;
    }
    out->tmu_count = 1U + ((config >> 6) & 1U) + ((config >> 13) & 1U);
    if (out->tmu_count != 1U) {
        out->failure_phase = 8U;
        out->state = NQ_SST_ID_OBSERVED_UNSUPPORTED;
        result = NQ_SST_OK; goto done;
    }
    if (sense_capacity(io, NQ_ID_GEOMETRY_4MB, 0x200000U, &sample)) {
        out->failure_phase = 9U; result = NQ_SST_IO_ERROR; goto done;
    }
    if (sample == NQ_ID_SENSE2) out->tmu_bytes = 4U;
    else {
        if (sense_capacity(io, NQ_ID_GEOMETRY_2MB, 0x100000U, &sample)) {
            out->failure_phase = 10U; result = NQ_SST_IO_ERROR; goto done;
        }
        if (sample == NQ_ID_SENSE1) out->tmu_bytes = 2U;
        else {
            if (sense_capacity(io, NQ_ID_GEOMETRY_2MB, 0U, &sample)) {
                out->failure_phase = 11U; result = NQ_SST_IO_ERROR; goto done;
            }
            if (sample == NQ_ID_SENSE0) out->tmu_bytes = 1U;
            else { out->failure_phase = 12U; result = NQ_SST_OK; goto done; }
        }
    }
    out->state = (out->tmu_revision == 1U && out->tmu_count == 1U && out->tmu_bytes == 2U)
        ? NQ_SST_ID_OBSERVED_SUPPORTED : NQ_SST_ID_OBSERVED_UNSUPPORTED;
done:
    restored = restore_state(io);
    if (restored && result == NQ_SST_OK) {
        out->state = NQ_SST_ID_UNOBSERVED;
        out->failure_phase = 13U;
        result = NQ_SST_IO_ERROR;
    } else if (restored) {
        out->failure_phase = 13U;
    }
    if (out->state == NQ_SST_ID_UNOBSERVED) {
        out->tmu_revision = out->tmu_count = out->tmu_bytes = 0U;
    }
    return result;
}
