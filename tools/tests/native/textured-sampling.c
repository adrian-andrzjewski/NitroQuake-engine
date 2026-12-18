/* SPDX-License-Identifier: GPL-2.0-or-later
 * Deterministic register-level test of textured quad dispatch. No device.
 */
#include "nq_sst_sampling.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, writes, reg[64], value[64], triangles;
} mock_t;

static int read32(void *ctx, uint32_t reg, uint32_t *value)
{
    mock_t *m = ctx;
    if (++m->ops >= 10000 || (m->fail_at && m->ops == m->fail_at)) return -1;
    assert(reg == 0U);
    *value = 63U;
    return 0;
}

static int write32(void *ctx, uint32_t reg, uint32_t value)
{
    mock_t *m = ctx;
    if (++m->ops >= 10000 || (m->fail_at && m->ops == m->fail_at)) return -1;
    assert(m->writes < 64U);
    m->reg[m->writes] = reg;
    m->value[m->writes] = value;
    ++m->writes;
    if (reg == 0x080U) ++m->triangles;
    return 0;
}

static nq_sst_io_t bus(mock_t *m)
{
    nq_sst_io_t io;
    io.context = m;
    io.read32 = read32;
    io.write32 = write32;
    io.pci_read32 = 0;
    io.pci_write32 = 0;
    io.delay_us = 0;
    return io;
}

static uint32_t find(const mock_t *m, uint32_t reg)
{
    uint32_t i;
    for (i = 0; i < m->writes; ++i) if (m->reg[i] == reg) return m->value[i];
    return 0xffffffffU;
}

int main(void)
{
    mock_t m;
    nq_sst_io_t io;
    nq_sst_sampling_t state;
    nq_sst_result_t result;
    uint32_t fault, total, geometry, prior_tlod;
    memset(&m, 0, sizeof(m));
    io = bus(&m);
    assert(NQ_SST_SamplingDefault(&state, 0U, 8U, 0) == NQ_SST_OK);
    assert(state.bilinear == 0 && state.dither == 1);
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U, 0U, 0U) == NQ_SST_OK);
    assert(m.triangles == 2U);
    {
        uint32_t color_path = 0xffffffffU, i;
        for (i = 0; i < m.writes; ++i) {
            if (m.reg[i] == 0x104U) { color_path = i; break; }
        }
        assert(color_path > 0U && color_path < m.writes &&
               m.reg[color_path - 1U] == 0x120U &&
               m.value[color_path - 1U] == 0U);
    }
    assert(find(&m, 0x300U) == (10U << 8 | (1U << 12) | (1U << 18) | (1U << 21) | (1U << 27)));
    assert(find(&m, 0x104U) == (1U | (1U << 27)));
    assert(find(&m, 0x110U) == ((1U << 9) | (1U << 8)));
    assert(find(&m, 0x30cU) == 0U);
    assert(find(&m, 0x03cU) == (1U << 30));
    assert(find(&m, 0x034U) == 0U && find(&m, 0x038U) == 0U);
    assert(find(&m, 0x304U) == 0x81fU);
    assert(find(&m, 0x054U) == (256U << 18) && find(&m, 0x058U) == 0U &&
           find(&m, 0x05cU) == 0U);
    assert(find(&m, 0x074U) == 0U && find(&m, 0x078U) == 0U &&
           find(&m, 0x07cU) == 0U);
    assert(state.dsdx == (256U << 18) && state.dtdx == 0U &&
           state.dsdy == 0U && state.dtdy == 0U);
    assert(find(&m, 0x118U) == ((8U << 16) | 40U));
    assert(find(&m, 0x11cU) == ((8U << 16) | 40U));
    assert(NQ_SST_SamplingDefault(&state, NQ_SST_TEXBASE_MAX_2MIB_WORD,
                                 8U, 0) == NQ_SST_OK);
    memset(&m, 0, sizeof(m));
    io = bus(&m);
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U,
                               0U, 0U) == NQ_SST_OK);
    assert(find(&m, 0x30cU) == NQ_SST_TEXBASE_MAX_2MIB_WORD);
    assert(NQ_SST_SamplingDefault(&state, NQ_SST_TEXBASE_MAX_2MIB_WORD + 1U,
                                 8U, 0) == NQ_SST_INVALID);
    assert(state.base_word == NQ_SST_TEXBASE_MAX_2MIB_WORD);
    assert(NQ_SST_SamplingDefault(&state, 0x10000U, 8U, 1) == NQ_SST_OK);
    assert(state.bilinear == 1 && state.dither == 1);
    assert((state.textureMode & ((1U << 1) | (1U << 2))) == ((1U << 1) | (1U << 2)));
    assert(NQ_SST_SamplingDefault(&state, 0U, 4U, 0) == NQ_SST_OK);
    assert(NQ_SST_SamplingDefault(&state, 0U, 4U, 2) == NQ_SST_INVALID);
    assert(state.base_word == 0U && state.tLOD == ((4U << 2) | (4U << 8)));
    assert(NQ_SST_TextureGeometryBits16(16U, 8U, &geometry) == NQ_TEX_OK);
    assert(geometry == 0x00300000U);
    assert(NQ_SST_TextureGeometryBits16(8U, 16U, &geometry) == NQ_TEX_OK);
    assert(geometry == 0x00200000U);
    assert(NQ_SST_TextureGeometryBits16(32U, 4U, &geometry) == NQ_TEX_OK);
    assert(geometry == 0x00700000U);
    assert(NQ_SST_TextureGeometryBits16(4U, 32U, &geometry) == NQ_TEX_OK);
    assert(geometry == 0x00600000U);
    assert(NQ_SST_TextureGeometryBits16(12U, 4U, &geometry) == NQ_TEX_INVALID);
    assert(geometry == 0x00600000U);
    assert(NQ_SST_SamplingSetGeometry(&state, 16U, 8U) == NQ_SST_OK);
    assert(state.tLOD == 0x00300410U);
    assert(NQ_SST_SamplingSetGeometry(&state, 8U, 16U) == NQ_SST_OK);
    assert(state.tLOD == 0x00200410U);
    assert(NQ_SST_SamplingSetGeometry(&state, 16U, 16U) == NQ_SST_OK);
    assert(state.tLOD == 0x00000410U);
    prior_tlod = state.tLOD;
    assert(NQ_SST_SamplingSetGeometry(&state, 16U, 1U) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetGeometry(0, 16U, 8U) == NQ_SST_INVALID);
    assert(state.tLOD == prior_tlod);
    assert((state.textureMode & (NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T)) == 0U);
    assert(NQ_SST_SamplingSetClamp(&state, 1, 1) == NQ_SST_OK);
    assert((state.textureMode & (NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T)) ==
           (NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T));
    assert(NQ_SST_SamplingSetClamp(&state, 0, 1) == NQ_SST_OK);
    assert((state.textureMode & (NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T)) ==
           NQ_SST_TEXTURE_CLAMP_T);
    assert(NQ_SST_SamplingSetClamp(&state, 0, 0) == NQ_SST_OK);
    assert(NQ_SST_SamplingSetClamp(0, 1, 1) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetClamp(&state, -1, 0) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_ARGB1555) == NQ_SST_OK);
    assert(((state.textureMode >> 8) & 15U) == 11U);
    assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_I8) == NQ_SST_OK);
    assert(((state.textureMode >> 8) & 15U) == 3U);
    assert((state.textureMode & (NQ_SST_TEXTURE_CLAMP_S | NQ_SST_TEXTURE_CLAMP_T)) == 0U);
    assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_RGB565) == NQ_SST_OK);
    assert(((state.textureMode >> 8) & 15U) == 10U);
    assert(NQ_SST_SamplingSetFormat(0, NQ_TEX_RGB565) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_INDEX8) == NQ_SST_UNSUPPORTED);
    assert(NQ_SST_SamplingSetDither(&state, 0) == NQ_SST_OK && state.dither == 0);
    assert(NQ_SST_SamplingSetDither(&state, 1) == NQ_SST_OK && state.dither == 1);
    assert(NQ_SST_SamplingSetDither(0, 0) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetDither(&state, -1) == NQ_SST_INVALID);
    memset(&m, 0, sizeof(m));
    io = bus(&m);
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U,
                               336U << 18, 368U << 18) == NQ_SST_OK);
    assert(find(&m, 0x034U) == (336U << 18) && find(&m, 0x038U) == (368U << 18));
    memset(&m, 0, sizeof(m));
    io = bus(&m);
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U,
                               512U << 18, 512U << 18) == NQ_SST_OK);
    assert(find(&m, 0x034U) == (512U << 18) && find(&m, 0x038U) == (512U << 18));
    memset(&m, 0, sizeof(m));
    io = bus(&m);
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U,
                               0x80000000U, 0xffffffffU) == NQ_SST_OK);
    assert(find(&m, 0x034U) == 0x80000000U && find(&m, 0x038U) == 0xffffffffU);

    assert(NQ_SST_SamplingDefault(&state, 0U, 4U, 1) == NQ_SST_OK);
    assert(NQ_SST_SamplingSetDither(&state, 0) == NQ_SST_OK);
    memset(&m, 0, sizeof(m));
    io = bus(&m);
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U,
                               88U << 18, 120U << 18) == NQ_SST_OK);
    assert(find(&m, 0x110U) == (1U << 9));

    memset(&m, 0, sizeof(m));
    io = bus(&m);
    state.dsdx = 256U << 18;
    state.dtdx = 0xffffffffU;
    state.dsdy = 17U << 18;
    state.dtdy = 0x80000000U;
    assert(NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U, 0U, 0U) == NQ_SST_OK);
    assert(find(&m, 0x054U) == (256U << 18));
    assert(find(&m, 0x058U) == 0xffffffffU);
    assert(find(&m, 0x074U) == (17U << 18));
    assert(find(&m, 0x078U) == 0x80000000U);

    assert(NQ_SST_SamplingDefault(&state, 0U, 4U, 0) == NQ_SST_OK);
    total = m.ops;
    for (fault = 1; fault <= total; ++fault) {
        memset(&m, 0, sizeof(m));
        m.fail_at = fault;
        io = bus(&m);
        result = NQ_SST_TexturedRect(&io, 64U, &state, 8U, 8U, 40U, 40U, 0U, 0U);
        assert(result == NQ_SST_IO_ERROR);
    }
    puts("Textured sampling host PASS: registers, filtering, injected faults");
    return 0;
}

