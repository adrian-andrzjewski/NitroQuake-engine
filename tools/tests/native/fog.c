/* SPDX-License-Identifier: GPL-2.0-or-later
 * Fog table arithmetic and SST-1 packing against an independent oracle.
 */
#include "nq_fog.h"
#include "nq_sst.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Minimal cvar storage for the extracted production fog_generate: the real
 * cvar_t is engine-owned, but fog_generate reads only .value. The globals
 * below mirror r_native_fog.c's statics so the insertion compiles as-is. */
typedef struct {
    const char *name;
    const char *string;
    float value;
} cvar_t;

static cvar_t r_fog_mode = {"r_fog_mode", "2", 2.0f};
static cvar_t r_fog_density = {"r_fog_density", "0.001", 0.001f};
static cvar_t r_fog_start = {"r_fog_start", "256", 256.0f};
static cvar_t r_fog_end = {"r_fog_end", "4096", 4096.0f};
static cvar_t r_fog_anchor_distance = {"r_fog_anchor_distance", "256", 256.0f};
static float fog_distance_scale[64];
static int fog_scale_ready;

/* PRODUCTION_FOG_GENERATE_INSERTED_HERE */

static double clamp01(double value)
{
    if (!(value > 0.0)) return 0.0;
    return value > 1.0 ? 1.0 : value;
}

static void check_generation(nq_fog_mode_t mode, float near_value,
    float far_value, float density)
{
    float table[NQ_FOG_TABLE_ENTRIES], saved[NQ_FOG_TABLE_ENTRIES];
    unsigned i;
    memset(table, 0, sizeof(table));
    assert(NQ_FogGenerateTable(mode, near_value, far_value, density, table) ==
        NQ_FOG_OK);
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) {
        double position = (double)i / (double)(NQ_FOG_TABLE_ENTRIES - 1U);
        double expected;
        if (mode == NQ_FOG_LINEAR)
            expected = clamp01((position - near_value) /
                ((double)far_value - near_value));
        else {
            double x = (double)density * position;
            if (mode == NQ_FOG_EXP2) x *= x;
            expected = 1.0 - exp(-x);
        }
        assert(table[i] >= 0.0f && table[i] <= 1.0f);
        assert(fabs((double)table[i] - expected) <
            (mode == NQ_FOG_LINEAR ? 1e-6 : 6e-5));
        if (i) assert(table[i] >= table[i - 1U]);
    }
    memcpy(saved, table, sizeof(saved));
    assert(NQ_FogGenerateTable(mode, near_value, far_value, density, table) ==
        NQ_FOG_OK);
    assert(!memcmp(saved, table, sizeof(saved)));
}

static void check_factor(void)
{
    float out = 0.25f;
    assert(NQ_FogFactor(NQ_FOG_LINEAR, 0.25f, 0.0f, 1.0f, 0.0f, &out) ==
        NQ_FOG_OK && fabs(out - 0.25f) < 1e-6f);
    assert(NQ_FogFactor(NQ_FOG_EXP, 2.0f, 0.0f, 1.0f, 0.5f, &out) ==
        NQ_FOG_OK && fabs(out - (1.0 - exp(-1.0))) < 6e-5);
    assert(NQ_FogFactor(NQ_FOG_EXP2, 2.0f, 0.0f, 1.0f, 0.5f, &out) ==
        NQ_FOG_OK && fabs(out - (1.0 - exp(-1.0))) < 6e-5);
    out = 0.25f;
    assert(NQ_FogFactor(NQ_FOG_LINEAR, NAN, 0.0f, 1.0f, 0.0f, &out) ==
        NQ_FOG_INVALID && out == 0.25f);
    assert(NQ_FogFactor(NQ_FOG_LINEAR, -1.0f, 0.0f, 1.0f, 0.0f, &out) ==
        NQ_FOG_INVALID);
    assert(NQ_FogFactor(NQ_FOG_LINEAR, 1.0f, 1.0f, 1.0f, 0.0f, &out) ==
        NQ_FOG_INVALID);
    assert(NQ_FogFactor((nq_fog_mode_t)9, 1.0f, 0.0f, 1.0f, 0.0f, &out) ==
        NQ_FOG_INVALID);
    assert(NQ_FogFactor(NQ_FOG_EXP, 1.0f, 0.0f, 1.0f, -1.0f, &out) ==
        NQ_FOG_INVALID);
    assert(NQ_FogFactor(NQ_FOG_EXP, 1.0f, 0.0f, 1.0f, 0.0f, 0) ==
        NQ_FOG_INVALID);
}

static void check_invalid_generation(void)
{
    float table[NQ_FOG_TABLE_ENTRIES], saved[NQ_FOG_TABLE_ENTRIES];
    unsigned i;
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) table[i] = (float)i / 1000.0f;
    memcpy(saved, table, sizeof(saved));
    assert(NQ_FogGenerateTable(NQ_FOG_LINEAR, 0.0f, 0.0f, 0.0f, table) ==
        NQ_FOG_INVALID);
    assert(NQ_FogGenerateTable(NQ_FOG_LINEAR, 1.0f, 0.0f, 0.0f, table) ==
        NQ_FOG_INVALID);
    assert(NQ_FogGenerateTable(NQ_FOG_LINEAR, NAN, 1.0f, 0.0f, table) ==
        NQ_FOG_INVALID);
    assert(NQ_FogGenerateTable(NQ_FOG_EXP, 0.0f, 1.0f, -1.0f, table) ==
        NQ_FOG_INVALID);
    assert(NQ_FogGenerateTable(NQ_FOG_EXP2, 0.0f, 1.0f, INFINITY, table) ==
        NQ_FOG_INVALID);
    assert(NQ_FogGenerateTable((nq_fog_mode_t)3, 0.0f, 1.0f, 0.0f, table) ==
        NQ_FOG_INVALID);
    assert(NQ_FogGenerateTable(NQ_FOG_EXP, 0.0f, 1.0f, 0.0f, 0) ==
        NQ_FOG_INVALID);
    assert(!memcmp(saved, table, sizeof(saved)));
}

static uint32_t quantize(double value)
{
    uint32_t result = (uint32_t)(value * 255.0 + 0.5);
    return result > 255U ? 255U : result;
}

static uint32_t delta_for(const float *table, unsigned i)
{
    uint32_t blend = quantize(table[i]);
    uint32_t next = i + 1U < NQ_FOG_TABLE_ENTRIES ? quantize(table[i + 1U]) : blend;
    uint32_t difference = next > blend ? next - blend : 0U;
    uint32_t delta = difference << 2;
    if (delta > 0xfcU) delta = 0xfcU;
    if (blend + delta > 255U) delta = 255U - blend;
    return delta & 0xfcU;
}

static uint32_t packed_word(const float *table, unsigned i)
{
    return ((quantize(table[i * 2U]) << 8) | delta_for(table, i * 2U)) |
        (((quantize(table[i * 2U + 1U]) << 8) |
          delta_for(table, i * 2U + 1U)) << 16);
}

static void check_packing(void)
{
    float table[NQ_FOG_TABLE_ENTRIES], saved[NQ_FOG_TABLE_ENTRIES];
    uint32_t words[NQ_FOG_TABLE_WORDS], saved_words[NQ_FOG_TABLE_WORDS];
    unsigned i;
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) table[i] = (float)i / 63.0f;
    assert(NQ_FogPackTable(table, words) == NQ_FOG_OK);
    for (i = 0; i < NQ_FOG_TABLE_WORDS; ++i)
        assert(words[i] == packed_word(table, i));
    table[0] = 0.5f; table[1] = 1.0f; table[2] = 0.0f; table[3] = 0.499f;
    assert(NQ_FogPackTable(table, words) == NQ_FOG_OK);
    assert(words[0] == packed_word(table, 0));
    assert(words[1] == packed_word(table, 1));
    memcpy(saved, table, sizeof(saved));
    memcpy(saved_words, words, sizeof(saved_words));
    table[7] = NAN;
    assert(NQ_FogPackTable(table, words) == NQ_FOG_INVALID);
    assert(!memcmp(saved_words, words, sizeof(saved_words)));
    table[7] = saved[7];
    table[8] = INFINITY;
    assert(NQ_FogPackTable(table, words) == NQ_FOG_INVALID);
    table[8] = -0.01f;
    assert(NQ_FogPackTable(table, words) == NQ_FOG_INVALID);
    table[8] = 1.01f;
    assert(NQ_FogPackTable(table, words) == NQ_FOG_INVALID);
    assert(NQ_FogPackTable(0, words) == NQ_FOG_INVALID);
    assert(NQ_FogPackTable(saved, 0) == NQ_FOG_INVALID);
}

typedef struct {
    uint32_t ops, fail_at, queued, count, offsets[32], words[32];
    uint32_t *mutate;
    int busy;
} mock_t;

static int mock_read(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    assert(!reg && ++m->ops < 10000U);
    if (m->ops == m->fail_at) return -1;
    m->queued = 0;
    *value = m->busy ? 0x3bfU : 63U;
    return 0;
}

static int mock_write(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    assert(++m->ops < 10000U);
    if (m->ops == m->fail_at) return -1;
    assert(++m->queued <= 63U);
    if (m->mutate) {
        m->mutate[0] = 0xdeadbeefU;
        m->mutate = 0;
    }
    if (reg == 0x120U) {
        assert(!value);
        return 0;
    }
    assert(m->count < 32U);
    m->offsets[m->count] = reg;
    m->words[m->count++] = value;
    return 0;
}

static void mock_reset(nq_sst_device_t *d, mock_t *m)
{
    memset(d, 0, sizeof(*d));
    memset(m, 0, sizeof(*m));
    d->io.context = m;
    d->io.read32 = mock_read;
    d->io.write32 = mock_write;
    d->state = NQ_SST_MODE_READY;
    d->owns_control = 1;
    d->read_budget = 16;
    d->draw_buffer = NQ_SST_BUFFER_BACK;
}

static void check_device(void)
{
    nq_sst_device_t d;
    mock_t m;
    uint32_t words[32], saved[32], i, faults;
    for (i = 0; i < 32U; ++i) words[i] = 0x04030201U * (i + 1U);
    memcpy(saved, words, sizeof(words));
    mock_reset(&d, &m);
    assert(NQ_SST_SetFogColor(&d, 0x123456U) == NQ_SST_OK);
    assert(m.count == 1U && m.offsets[0] == 0x12cU && m.words[0] == 0x123456U);
    mock_reset(&d, &m);
    m.mutate = words;
    assert(NQ_SST_SetFogTable(&d, words) == NQ_SST_OK);
    assert(m.count == 32U);
    for (i = 0; i < 32U; ++i) {
        assert(m.offsets[i] == 0x160U + i * 4U);
        assert(m.words[i] == saved[i]);
    }
    memcpy(words, saved, sizeof(words));
    mock_reset(&d, &m);
    assert(NQ_SST_SetFogColor(&d, 0x1000000U) == NQ_SST_INVALID && !m.ops);
    assert(NQ_SST_SetFogTable(&d, 0) == NQ_SST_INVALID && !m.ops);
    assert(NQ_SST_SetFogColor(0, 0) == NQ_SST_INVALID);
    d.draw_buffer = NQ_SST_BUFFER_DEPTH;
    assert(NQ_SST_SetFogColor(&d, 0) == NQ_SST_INVALID && !m.ops);
    mock_reset(&d, &m);
    m.busy = 1;
    assert(NQ_SST_SetFogColor(&d, 0) == NQ_SST_TIMEOUT && !m.count);
    mock_reset(&d, &m);
    assert(NQ_SST_SetFogColor(&d, 0) == NQ_SST_OK);
    faults = m.ops;
    for (i = 1; i <= faults; ++i) {
        mock_reset(&d, &m);
        m.fail_at = i;
        d.depth_ready = 1;
        assert(NQ_SST_SetFogColor(&d, 0) == NQ_SST_IO_ERROR && m.ops == i);
        assert(d.state == NQ_SST_FAULT && d.owns_control && !d.depth_ready);
    }
    mock_reset(&d, &m);
    assert(NQ_SST_SetFogTable(&d, saved) == NQ_SST_OK);
    faults = m.ops;
    for (i = 1; i <= faults; ++i) {
        mock_reset(&d, &m);
        m.fail_at = i;
        d.depth_ready = 1;
        assert(NQ_SST_SetFogTable(&d, saved) == NQ_SST_IO_ERROR && m.ops == i);
        assert(d.state == NQ_SST_FAULT && d.owns_control && !d.depth_ready);
    }
}

/* Frontend table generation (r_native_fog.c fog_generate) against an
 * independent oracle. Documented mapping: entry i is at distance
 * anchor * 2^((i-32)/4) (four entries per octave, index 32 at the anchor);
 * cvar mode 0 is linear, 1 is exp, anything else is exp2; a non-positive or
 * >1e9 anchor falls back to 256; a factor the owned helper rejects becomes
 * zero. The oracle recomputes distances with pow() and factors with libm
 * exp(), never via the production scale table or NQ_FogFactor. */
static void check_frontend(int mode, float anchor, float near_value,
    float far_value, float density)
{
    float table[NQ_FOG_TABLE_ENTRIES];
    double effective_anchor = anchor;
    unsigned i;
    r_fog_mode.value = (float)mode;
    r_fog_anchor_distance.value = anchor;
    r_fog_start.value = near_value;
    r_fog_end.value = far_value;
    r_fog_density.value = density;
    fog_scale_ready = 0;
    fog_generate(table);
    if (!(effective_anchor > 0.0) || effective_anchor > 1.0e9)
        effective_anchor = 256.0;
    for (i = 0; i < NQ_FOG_TABLE_ENTRIES; ++i) {
        double distance = effective_anchor *
            pow(2.0, ((double)i - 32.0) / 4.0);
        double expected;
        if (mode == 0) {
            expected = (double)far_value > (double)near_value ?
                clamp01((distance - near_value) /
                    ((double)far_value - near_value)) : 0.0;
        } else if (!(density >= 0.0f)) {
            expected = 0.0;
        } else {
            double x = (double)density * distance;
            if (mode != 1) x *= x;
            expected = clamp01(1.0 - exp(-x));
        }
        assert(table[i] >= 0.0f && table[i] <= 1.0f);
        assert(table[i] >= (i ? table[i - 1U] : 0.0f) || expected == 0.0);
        assert(fabs((double)table[i] - expected) <
            (mode == 0 ? 1e-4 : 6e-5));
    }
}

int main(void)
{
    check_generation(NQ_FOG_LINEAR, 0.0f, 1.0f, 0.0f);
    check_generation(NQ_FOG_LINEAR, -0.5f, 1.5f, 0.0f);
    check_generation(NQ_FOG_LINEAR, 0.25f, 0.75f, 0.0f);
    check_generation(NQ_FOG_EXP, 0.0f, 1.0f, 0.0f);
    check_generation(NQ_FOG_EXP, 0.0f, 1.0f, 0.5f);
    check_generation(NQ_FOG_EXP, 0.0f, 1.0f, 10.0f);
    check_generation(NQ_FOG_EXP2, 0.0f, 1.0f, 0.5f);
    check_generation(NQ_FOG_EXP2, 0.0f, 1.0f, 2.0f);
    check_generation(NQ_FOG_EXP2, 0.0f, 1.0f, 10.0f);
    check_factor();
    check_invalid_generation();
    check_packing();
    check_device();
    check_frontend(0, 256.0f, 256.0f, 4096.0f, 0.0f);
    check_frontend(0, 512.0f, 256.0f, 4096.0f, 0.0f);
    check_frontend(0, 256.0f, 0.0f, 100000.0f, 0.0f);
    check_frontend(0, 0.0f, 256.0f, 4096.0f, 0.0f);
    check_frontend(0, 2.0e9f, 256.0f, 4096.0f, 0.0f);
    check_frontend(1, 256.0f, 0.0f, 1.0f, 0.001f);
    check_frontend(1, 512.0f, 0.0f, 1.0f, 0.0005f);
    check_frontend(1, 256.0f, 0.0f, 1.0f, 0.0f);
    check_frontend(1, 256.0f, 0.0f, 1.0f, -1.0f);
    check_frontend(2, 256.0f, 0.0f, 1.0f, 0.001f);
    check_frontend(2, 256.0f, 0.0f, 1.0f, 0.0002f);
    check_frontend(2, 256.0f, 0.0f, 1.0f, 0.0f);
    check_frontend(99, 256.0f, 0.0f, 1.0f, 0.001f);
    check_frontend(-1, 256.0f, 0.0f, 1.0f, 0.001f);
    check_frontend(0, 256.0f, 4096.0f, 4096.0f, 0.0f);
    printf("Fog host PASS: linear/exp/exp2 oracle, invalid controls, exact SST-1 packing, register writes, frontend anchor/mode mapping\n");
    return 0;
}
