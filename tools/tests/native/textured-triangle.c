/* SPDX-License-Identifier: GPL-2.0-or-later
 * Perspective texture triangle setup, ownership, and fault tests. No device.
 */
#include "nq_sst_sampling.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, writes, queued, maximum, triangles;
    uint32_t fail_after_effect, triangle_start_op;
    uint32_t write_reg[128], write_value[128];
    uint32_t register_value[256], position[256];
    uint32_t coordinates, gradients, starts, last_nop, nop_before_color_path;
} mock_t;

static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    assert(reg == 0U && ++m->ops < 10000U);
    if (m->ops == m->fail_at && !m->fail_after_effect) return -1;
    m->queued = 0U;
    *value = 63U;
    return m->ops == m->fail_at ? -1 : 0;
}

static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    uint32_t slot;
    assert(!(reg & 3U) && reg < 1024U && ++m->ops < 10000U);
    if (m->ops == m->fail_at && !m->fail_after_effect) return -1;
    assert(m->writes < 128U && ++m->queued <= 63U);
    if (m->queued > m->maximum) m->maximum = m->queued;
    slot = reg / 4U;
    m->write_reg[m->writes] = reg;
    m->write_value[m->writes] = value;
    ++m->writes;
    m->position[slot] = m->writes;
    m->register_value[slot] = value;
    if (reg == 0x120U) m->last_nop = m->writes;
    if (reg == 0x104U) m->nop_before_color_path = m->last_nop;
    if (reg == 0x008U) m->coordinates |= 1U << 0;
    if (reg == 0x00cU) m->coordinates |= 1U << 1;
    if (reg == 0x010U) m->coordinates |= 1U << 2;
    if (reg == 0x014U) m->coordinates |= 1U << 3;
    if (reg == 0x018U) m->coordinates |= 1U << 4;
    if (reg == 0x01cU) m->coordinates |= 1U << 5;
    if (reg == 0x04cU) m->gradients |= 1U << 0;
    if (reg == 0x054U) m->gradients |= 1U << 1;
    if (reg == 0x058U) m->gradients |= 1U << 2;
    if (reg == 0x05cU) m->gradients |= 1U << 3;
    if (reg == 0x06cU) m->gradients |= 1U << 4;
    if (reg == 0x074U) m->gradients |= 1U << 5;
    if (reg == 0x078U) m->gradients |= 1U << 6;
    if (reg == 0x07cU) m->gradients |= 1U << 7;
    if (reg == 0x02cU || reg == 0x034U || reg == 0x038U || reg == 0x03cU) {
        assert(m->coordinates == 0x3fU && m->gradients == 0xffU);
        if (reg == 0x02cU) m->starts |= 1U << 0;
        if (reg == 0x034U) m->starts |= 1U << 1;
        if (reg == 0x038U) m->starts |= 1U << 2;
        if (reg == 0x03cU) m->starts |= 1U << 3;
    }
    if (reg == 0x080U) {
        assert(m->starts == 0x0fU);
        ++m->triangles;
        m->triangle_start_op = m->ops;
    }
    return m->ops == m->fail_at ? -1 : 0;
}

static void reset(nq_sst_device_t *device, mock_t *mock)
{
    memset(device, 0, sizeof(*device));
    memset(mock, 0, sizeof(*mock));
    device->io.context = mock;
    device->io.read32 = read32;
    device->io.write32 = write32;
    device->state = NQ_SST_MODE_READY;
    device->owns_control = 1;
    device->read_budget = 64U;
    device->draw_buffer = NQ_SST_BUFFER_BACK;
}

static int32_t oracle_gradient(const nq_sst_textured_vertex_t v[3],
    int64_t p0, int64_t p1, int64_t p2, int64_t units_per_pixel, int y_axis)
{
    int64_t area = (int64_t)(v[1].screen.x - v[0].screen.x) *
                   (v[2].screen.y - v[0].screen.y) -
                   (int64_t)(v[2].screen.x - v[0].screen.x) *
                   (v[1].screen.y - v[0].screen.y);
    int64_t numerator;
    if (!y_axis)
        numerator = ((p1 - p0) * (v[2].screen.y - v[0].screen.y) -
                     (p2 - p0) * (v[1].screen.y - v[0].screen.y)) * units_per_pixel;
    else
        numerator = ((int64_t)(v[1].screen.x - v[0].screen.x) * (p2 - p0) -
                     (int64_t)(v[2].screen.x - v[0].screen.x) * (p1 - p0)) * units_per_pixel;
    if (area < 0) { area = -area; numerator = -numerator; }
    return (int32_t)(numerator / area);
}

static void check(const nq_sst_device_t *device, const mock_t *mock,
    const nq_sst_sampling_t *state, const nq_sst_textured_vertex_t original[3])
{
    nq_sst_textured_vertex_t v[3];
    uint32_t i, j;
    int32_t expect;
    assert(mock->triangles == 1U && mock->maximum <= 31U);
    assert(device->state == NQ_SST_MODE_READY && device->last_error == NQ_SST_OK);
    assert(mock->register_value[0x110U / 4U] == (0x201U | (1U << 14)));
    assert(mock->register_value[0x104U / 4U] == 0x0c000001UL);
    assert(mock->register_value[0x300U / 4U] == state->textureMode);
    assert(mock->register_value[0x304U / 4U] == state->tLOD);
    assert(mock->register_value[0x30cU / 4U] == state->base_word);
    assert(mock->nop_before_color_path > 0U &&
           mock->nop_before_color_path < mock->position[0x104U / 4U]);
    for (i = 0; i < 3U; ++i) v[i] = original[i];
    for (i = 0; i < 3U; ++i) {
        for (j = i + 1U; j < 3U; ++j) {
            if (v[i].screen.y > v[j].screen.y ||
                (v[i].screen.y == v[j].screen.y && v[i].screen.x > v[j].screen.x)) {
                nq_sst_textured_vertex_t swap = v[i]; v[i] = v[j]; v[j] = swap;
            }
        }
    }
    assert(mock->register_value[0x008U / 4U] == (uint32_t)v[0].screen.x);
    assert(mock->register_value[0x00cU / 4U] == (uint32_t)v[0].screen.y);
    assert(mock->register_value[0x010U / 4U] == (uint32_t)v[1].screen.x);
    assert(mock->register_value[0x014U / 4U] == (uint32_t)v[1].screen.y);
    assert(mock->register_value[0x018U / 4U] == (uint32_t)v[2].screen.x);
    assert(mock->register_value[0x01cU / 4U] == (uint32_t)v[2].screen.y);
    expect = oracle_gradient(original, original[0].depth_z, original[1].depth_z,
                             original[2].depth_z, 65536, 0);
    assert((int32_t)mock->register_value[0x04cU / 4U] == expect);
    expect = oracle_gradient(original, original[0].depth_z, original[1].depth_z,
                             original[2].depth_z, 65536, 1);
    assert((int32_t)mock->register_value[0x06cU / 4U] == expect);
    expect = oracle_gradient(original, original[0].s_over_w_14_18,
                             original[1].s_over_w_14_18,
                             original[2].s_over_w_14_18, 16, 0);
    assert((int32_t)mock->register_value[0x054U / 4U] == expect);
    expect = oracle_gradient(original, original[0].s_over_w_14_18,
                             original[1].s_over_w_14_18,
                             original[2].s_over_w_14_18, 16, 1);
    assert((int32_t)mock->register_value[0x074U / 4U] == expect);
    expect = oracle_gradient(original, original[0].t_over_w_14_18,
                             original[1].t_over_w_14_18,
                             original[2].t_over_w_14_18, 16, 0);
    assert((int32_t)mock->register_value[0x058U / 4U] == expect);
    expect = oracle_gradient(original, original[0].t_over_w_14_18,
                             original[1].t_over_w_14_18,
                             original[2].t_over_w_14_18, 16, 1);
    assert((int32_t)mock->register_value[0x078U / 4U] == expect);
    expect = oracle_gradient(original, original[0].reciprocal_w_2_30,
                             original[1].reciprocal_w_2_30,
                             original[2].reciprocal_w_2_30, 16, 0);
    assert((int32_t)mock->register_value[0x05cU / 4U] == expect);
    expect = oracle_gradient(original, original[0].reciprocal_w_2_30,
                             original[1].reciprocal_w_2_30,
                             original[2].reciprocal_w_2_30, 16, 1);
    assert((int32_t)mock->register_value[0x07cU / 4U] == expect);
    assert(mock->register_value[0x02cU / 4U] == (v[0].depth_z << 12));
    assert(mock->register_value[0x034U / 4U] == (uint32_t)v[0].s_over_w_14_18);
    assert(mock->register_value[0x038U / 4U] == (uint32_t)v[0].t_over_w_14_18);
    assert(mock->register_value[0x03cU / 4U] == v[0].reciprocal_w_2_30);
    assert(mock->position[0x04cU / 4U] < mock->position[0x02cU / 4U]);
    assert(mock->position[0x054U / 4U] < mock->position[0x034U / 4U]);
    assert(mock->position[0x074U / 4U] < mock->position[0x034U / 4U]);
    assert(mock->position[0x080U / 4U] > mock->position[0x03cU / 4U]);
}

int main(void)
{
    static const uint32_t order[6][3] = {
        {0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}
    };
    static const nq_sst_textured_vertex_t points[3] = {
        {{160,160}, 1 << 18, 2 << 18, 0x40000000UL, 1000U},
        {{800,240}, 4 << 18, 3 << 17, 0x20000000UL, 2200U},
        {{240,800}, 1 << 17, 1 << 18, 0x10000000UL, 3700U}
    };
    nq_sst_device_t device, before;
    nq_sst_sampling_t state, invalid_state;
    nq_sst_textured_vertex_t input[3], bad[3];
    mock_t mock;
    uint32_t i, j, total;

    assert(NQ_SST_SamplingDefault(&state, NQ_SST_TEXBASE_MAX_2MIB_WORD,
                                  4U, 0) == NQ_SST_OK);
    assert(NQ_SST_SamplingDefault(&invalid_state,
            NQ_SST_TEXBASE_MAX_2MIB_WORD + 1U, 4U, 0) == NQ_SST_INVALID);
    assert(!(state.textureMode & NQ_SST_TEXTURE_PERSPECTIVE));
    assert(NQ_SST_SamplingSetPerspective(&state, 1) == NQ_SST_OK);
    assert(state.textureMode & NQ_SST_TEXTURE_PERSPECTIVE);
    assert(NQ_SST_SamplingSetPerspective(&state, 0) == NQ_SST_OK);
    assert(!(state.textureMode & NQ_SST_TEXTURE_PERSPECTIVE));
    assert(NQ_SST_SamplingSetPerspective(&state, -1) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetPerspective(0, 1) == NQ_SST_INVALID);
    assert(NQ_SST_SamplingSetPerspective(&state, 1) == NQ_SST_OK);
    assert(NQ_SST_SamplingSetGeometry(&state, 16U, 16U) == NQ_SST_OK);
    assert(NQ_SST_SamplingSetDither(&state, 0) == NQ_SST_OK);

    for (i = 0; i < 6U; ++i) {
        reset(&device, &mock);
        for (j = 0; j < 3U; ++j) input[j] = points[order[i][j]];
        assert(NQ_SST_TexturedTriangle(&device, &state, input, NQ_SST_DEPTH_OFF) == NQ_SST_OK);
        check(&device, &mock, &state, input);
    }

    /* SST-1 trilinear LOD blend is a valid textureMode bit and must reach
     * the register packet unchanged. */
    {
        nq_sst_sampling_t trilinear = state;
        trilinear.textureMode |= NQ_SST_TEXTURE_TRILINEAR;
        reset(&device, &mock);
        memcpy(input, points, sizeof(input));
        assert(NQ_SST_TexturedTriangle(&device, &trilinear, input,
                                       NQ_SST_DEPTH_OFF) == NQ_SST_OK);
        check(&device, &mock, &trilinear, input);
    }

    /* SST-1 nearest-dither LOD selection is a separate legal textureMode bit. */
    {
        nq_sst_sampling_t dithered_lod = state;
        dithered_lod.textureMode |= NQ_SST_TEXTURE_LOD_DITHER;
        reset(&device, &mock);
        memcpy(input, points, sizeof(input));
        assert(NQ_SST_TexturedTriangle(&device, &dithered_lod, input,
                                       NQ_SST_DEPTH_OFF) == NQ_SST_OK);
        check(&device, &mock, &dithered_lod, input);
    }

    /* I8 follows the same perspective setup for every winding/order. */
    assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_I8) == NQ_SST_OK);
    for (i = 0; i < 6U; ++i) {
        reset(&device, &mock);
        for (j = 0; j < 3U; ++j) input[j] = points[order[i][j]];
        assert(NQ_SST_TexturedTriangle(&device, &state, input, NQ_SST_DEPTH_OFF) == NQ_SST_OK);
        check(&device, &mock, &state, input);
    }

    /* Uniform endpoint binding must retain the original depth plane and
     * leave caller state/vertices intact, including nonconstant vertex W. */
    for (i = 0; i < 3U; ++i) {
        static const nq_tex_format_t formats[3] = {
            NQ_TEX_RGB565, NQ_TEX_ARGB1555, NQ_TEX_I8
        };
        nq_sst_sampling_t endpoint, saved;
        assert(NQ_SST_SamplingDefault(&endpoint, 123U, 8U, 1) == NQ_SST_OK);
        assert(NQ_SST_SamplingSetFormat(&endpoint, formats[i]) == NQ_SST_OK);
        assert(NQ_SST_SamplingSetPerspective(&endpoint, 1) == NQ_SST_OK);
        saved = endpoint;
        memcpy(input, points, sizeof(input));
        reset(&device, &mock);
        device.depth_ready = 1U;
        assert(NQ_SST_TexturedTriangle(&device, &endpoint, input,
                                       NQ_SST_DEPTH_LEQUAL) == NQ_SST_OK);
        assert(!memcmp(&endpoint, &saved, sizeof(endpoint)));
        assert(!memcmp(input, points, sizeof(input)));
        assert(mock.register_value[0x300U / 4U] ==
               (endpoint.textureMode & ~NQ_SST_TEXTURE_PERSPECTIVE));
        assert(mock.register_value[0x304U / 4U] == 0x81fU);
        assert(mock.register_value[0x054U / 4U] == (256U << 18));
        assert(mock.register_value[0x058U / 4U] == 0U);
        assert(mock.register_value[0x074U / 4U] == 0U);
        assert(mock.register_value[0x078U / 4U] == 0U);
        assert(mock.register_value[0x05cU / 4U] == 0U);
        assert(mock.register_value[0x07cU / 4U] == 0U);
        assert(mock.register_value[0x034U / 4U] == (128U << 18));
        assert(mock.register_value[0x038U / 4U] == (128U << 18));
        assert(mock.register_value[0x03cU / 4U] == (1U << 30));
        assert(mock.register_value[0x04cU / 4U] == (uint32_t)oracle_gradient(
            points, 1000, 2200, 3700, 65536, 0));
        assert(mock.register_value[0x06cU / 4U] == (uint32_t)oracle_gradient(
            points, 1000, 2200, 3700, 65536, 1));
        assert(mock.register_value[0x02cU / 4U] == (1000U << 12));
        assert(device.depth_encoding == NQ_SST_DEPTH_ENCODING_Z);
    }

    {
        static const nq_sst_depth_t compares[4] = {
            NQ_SST_DEPTH_LEQUAL, NQ_SST_DEPTH_GREATER, NQ_SST_DEPTH_GEQUAL,
            NQ_SST_DEPTH_EQUAL
        };
        static const uint32_t compare_modes[4] = {3U, 4U, 6U, 2U};
        for (i = 0; i < 4U; ++i) {
            nq_sst_depth_t compare = compares[i];
            uint32_t compare_mode = compare_modes[i];
            reset(&device, &mock);
            device.depth_ready = 1U;
            device.depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
            assert(NQ_SST_TexturedTriangle(&device, &state, points, compare) == NQ_SST_OK);
            assert(device.depth_encoding == NQ_SST_DEPTH_ENCODING_Z);
            assert(mock.register_value[0x110U / 4U] ==
                   (0x201U | (1U << 14) | 0x410U | (compare_mode << 5)));
        }
    }

    {
        static const nq_tex_format_t formats[3] = {
            NQ_TEX_RGB565, NQ_TEX_ARGB1555, NQ_TEX_I8
        };
        static const nq_sst_depth_t compares[5] = {
            NQ_SST_DEPTH_OFF, NQ_SST_DEPTH_LEQUAL, NQ_SST_DEPTH_GEQUAL,
            NQ_SST_DEPTH_GREATER, NQ_SST_DEPTH_EQUAL
        };
        static const uint32_t compare_codes[5] = {0,3,6,4,2};
        uint32_t f, composite, compare, write;
        for (f = 0; f < 3U; ++f) for (composite = 0; composite < 3U; ++composite)
            for (compare = 0; compare < 5U; ++compare) for (write = 0; write < 2U; ++write) {
                nq_sst_sampling_t saved_state;
                nq_sst_textured_pass_t pass = {compares[compare], (int)write,
                    (nq_sst_texture_composite_t)composite}, saved_pass = pass;
                nq_sst_result_t result;
                uint32_t expected_mode = 0x4201U;
                assert(NQ_SST_SamplingSetFormat(&state, formats[f]) == NQ_SST_OK);
                saved_state = state;
                reset(&device, &mock);
                device.depth_ready = 1U;
                before = device;
                result = NQ_SST_TexturedTrianglePass(&device, &state, points, &pass);
                if (!compare && write) {
                    assert(result == NQ_SST_INVALID && !mock.ops);
                    assert(!memcmp(&before, &device, sizeof(device)));
                } else if (composite == 2U && formats[f] != NQ_TEX_ARGB1555) {
                    assert(result == NQ_SST_UNSUPPORTED && !mock.ops);
                    assert(!memcmp(&before, &device, sizeof(device)));
                } else {
                    assert(result == NQ_SST_OK && mock.triangles == 1U);
                    if (compare) expected_mode |= 0x10U | (compare_codes[compare] << 5);
                    if (write) expected_mode |= 0x400U;
                    assert(mock.register_value[0x110U / 4U] == expected_mode);
                    assert(mock.register_value[0x10cU / 4U] ==
                        (composite == 1U ? 0x400210U : composite == 2U ? 9U : 0U));
                    assert(mock.register_value[0x104U / 4U] ==
                        (composite == 2U ? 0x0c000005U : 0x0c000001U));
                    assert(device.depth_encoding == (write ? NQ_SST_DEPTH_ENCODING_Z :
                                                              NQ_SST_DEPTH_ENCODING_UNSET));
                }
                assert(!memcmp(&state, &saved_state, sizeof(state)));
                assert(!memcmp(&pass, &saved_pass, sizeof(pass)));
            }
        for (composite = 0; composite < 3U; ++composite) {
            nq_sst_textured_pass_t pass = {NQ_SST_DEPTH_EQUAL, 0,
                (nq_sst_texture_composite_t)composite};
            assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_ARGB1555) == NQ_SST_OK);
            assert(NQ_SST_SamplingSetDither(&state, 1) == NQ_SST_OK);
            reset(&device, &mock); device.depth_ready = 1U;
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_OK);
            assert(mock.register_value[0x110U / 4U] ==
                (0x4351U | (composite == 1U ? 0x80000U : 0U)));
            assert(NQ_SST_SamplingSetDither(&state, 0) == NQ_SST_OK);
        }
        for (composite = 0; composite < 3U; ++composite) {
            nq_sst_textured_pass_t pass = {NQ_SST_DEPTH_EQUAL, 0,
                (nq_sst_texture_composite_t)composite};
            assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_ARGB1555) == NQ_SST_OK);
            reset(&device, &mock); device.depth_ready = 1U;
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_OK);
            total = mock.ops;
            for (j = 0; j < 2U; ++j) for (i = 1; i <= total; ++i) {
                uint32_t failed_ops;
                reset(&device, &mock); device.depth_ready = 1U;
                device.depth_encoding = NQ_SST_DEPTH_ENCODING_Z;
                mock.fail_at = i; mock.fail_after_effect = j;
                assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_IO_ERROR);
                assert(device.state == NQ_SST_FAULT && !device.depth_ready &&
                       device.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET && mock.ops == i);
                failed_ops = mock.ops;
                assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_STATE_ERROR);
                assert(mock.ops == failed_ops);
            }
            reset(&device, &mock); device.depth_ready = 1U;
            device.depth_encoding = NQ_SST_DEPTH_ENCODING_W;
            before = device;
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_STATE_ERROR);
            assert(!mock.ops && !memcmp(&before, &device, sizeof(device)));
        }
        {
            nq_sst_textured_pass_t pass = {NQ_SST_DEPTH_EQUAL, 0, NQ_SST_TEXTURE_MULTIPLY};
            reset(&device, &mock); device.depth_ready = 1U;
            pass.depth_write = 2;
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_INVALID);
            pass.depth_write = 0; pass.composite = (nq_sst_texture_composite_t)99;
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_INVALID);
            pass.composite = NQ_SST_TEXTURE_MULTIPLY; pass.depth_test = (nq_sst_depth_t)99;
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, &pass) == NQ_SST_INVALID);
            assert(NQ_SST_TexturedTrianglePass(&device, &state, points, 0) == NQ_SST_INVALID);
            assert(!mock.ops);
        }
        assert(NQ_SST_SamplingSetFormat(&state, NQ_TEX_I8) == NQ_SST_OK);
    }

    reset(&device, &mock);
    device.depth_ready = 1U;
    device.depth_encoding = NQ_SST_DEPTH_ENCODING_W;
    before = device;
    assert(NQ_SST_TexturedTriangle(&device, &state, points, NQ_SST_DEPTH_LEQUAL) == NQ_SST_STATE_ERROR);
    assert(!mock.ops && !memcmp(&before, &device, sizeof(device)));

    reset(&device, &mock);
    invalid_state = state;
    invalid_state.textureMode &= ~NQ_SST_TEXTURE_PERSPECTIVE;
    before = device;
    assert(NQ_SST_TexturedTriangle(&device, &invalid_state, points, NQ_SST_DEPTH_OFF) == NQ_SST_STATE_ERROR);
    assert(!mock.ops && !memcmp(&before, &device, sizeof(device)));
    invalid_state = state;
    invalid_state.textureMode = (invalid_state.textureMode & ~(15U << 8)) | (9U << 8);
    assert(NQ_SST_TexturedTriangle(&device, &invalid_state, points, NQ_SST_DEPTH_OFF) == NQ_SST_UNSUPPORTED);
    assert(!mock.ops);
    invalid_state = state;
    invalid_state.textureMode |= 1U << 31;
    assert(NQ_SST_TexturedTriangle(&device, &invalid_state, points, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(!mock.ops);
    assert(NQ_SST_TexturedTriangle(&device, &state, points, (nq_sst_depth_t)99) == NQ_SST_INVALID);
    assert(!mock.ops);
    assert(NQ_SST_TexturedTriangle(&device, &state, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(NQ_SST_TexturedTriangle(&device, 0, points, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(!mock.ops);

    memcpy(bad, points, sizeof(bad));
    bad[0].screen.x = -1;
    assert(NQ_SST_TexturedTriangle(&device, &state, bad, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !mock.ops);
    memcpy(bad, points, sizeof(bad));
    bad[0].reciprocal_w_2_30 = 0U;
    assert(NQ_SST_TexturedTriangle(&device, &state, bad, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !mock.ops);
    memcpy(bad, points, sizeof(bad));
    bad[0].depth_z = 65536U;
    assert(NQ_SST_TexturedTriangle(&device, &state, bad, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !mock.ops);
    memcpy(bad, points, sizeof(bad));
    bad[1].screen = bad[0].screen;
    bad[2].screen = bad[0].screen;
    assert(NQ_SST_TexturedTriangle(&device, &state, bad, NQ_SST_DEPTH_OFF) == NQ_SST_OK && !mock.ops);
    memcpy(bad, points, sizeof(bad));
    bad[0].screen = (nq_sst_point_t){1,1};
    bad[1].screen = (nq_sst_point_t){2,1};
    bad[2].screen = (nq_sst_point_t){1,2};
    bad[0].s_over_w_14_18 = INT32_MIN;
    bad[1].s_over_w_14_18 = INT32_MAX;
    bad[2].s_over_w_14_18 = 0;
    assert(NQ_SST_TexturedTriangle(&device, &state, bad, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !mock.ops);

    for (j = 0; j < 2U; ++j) {
        nq_sst_depth_t compare = j ? NQ_SST_DEPTH_LEQUAL : NQ_SST_DEPTH_OFF;
        reset(&device, &mock);
        device.depth_ready = j;
        assert(NQ_SST_TexturedTriangle(&device, &state, points, compare) == NQ_SST_OK);
        total = mock.ops;
        {
            uint32_t start_op = mock.triangle_start_op;
            uint32_t after_effect;
            for (after_effect = 0; after_effect < 2U; ++after_effect) {
                for (i = 1U; i <= total; ++i) {
                    reset(&device, &mock);
                    device.depth_ready = j;
                    mock.fail_at = i;
                    mock.fail_after_effect = after_effect;
                    assert(NQ_SST_TexturedTriangle(&device, &state, points, compare) == NQ_SST_IO_ERROR);
                    assert(device.state == NQ_SST_FAULT && device.last_error == NQ_SST_IO_ERROR);
                    assert(!device.depth_ready && device.depth_encoding == NQ_SST_DEPTH_ENCODING_UNSET);
                    assert(mock.ops == i);
                    if (after_effect && i == start_op) assert(mock.triangles == 1U);
                }
            }
        }
    }
    puts("Textured triangle host PASS: I8/perspective gradients, uniform LOD8 Z, explicit multiply/mask/read-only EQUAL passes, dither subtraction, ordering, invalid inputs and before/after-effect IO quarantine");
    return 0;
}
