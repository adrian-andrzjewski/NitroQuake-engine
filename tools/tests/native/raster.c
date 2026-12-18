/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host submission/fault oracle. Actual pixels require the separate DOS test.
 */
#include "nq_sst.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t ops, fail_at, busy, queued, max_queued, commands, nops;
    uint32_t regs[256], parameter_mask;
} mock_t;

static int read32(void *context, uint32_t reg, uint32_t *value)
{
    mock_t *m = context;
    assert(reg == 0 && ++m->ops < 10000U);
    if (m->ops == m->fail_at) return -1;
    m->queued = 0;
    *value = m->busy ? 0x3bfU : 63U;
    return 0;
}
static int write32(void *context, uint32_t reg, uint32_t value)
{
    mock_t *m = context;
    assert(!(reg & 3U) && reg < 1024 && ++m->ops < 10000U);
    if (m->ops == m->fail_at) return -1;
    assert(++m->queued <= 63U);
    if (m->queued > m->max_queued) m->max_queued = m->queued;
    if (reg == 0x120U) { assert(!value); ++m->nops; }
    else m->regs[reg / 4] = value;
    if (reg == 0x104U) m->parameter_mask = 0;
    if (reg == 0x008U) m->parameter_mask |= 1;
    if (reg == 0x00cU) m->parameter_mask |= 2;
    if (reg == 0x04cU) m->parameter_mask |= 4;
    if (reg == 0x06cU) m->parameter_mask |= 8;
    if (reg == 0x02cU && (m->regs[0x104 / 4] & (1U << 26))) assert(m->parameter_mask == 15);
    if (reg == 0x80U) ++m->commands;
    return 0;
}

static void reset(nq_sst_device_t *d, mock_t *m)
{
    memset(d, 0, sizeof(*d)); memset(m, 0, sizeof(*m));
    d->io.context = m; d->io.read32 = read32; d->io.write32 = write32;
    d->owns_control = 1; d->state = NQ_SST_MODE_READY; d->read_budget = 16;
}
static void check_command(mock_t *m, uint32_t rgb, uint32_t depth, uint32_t mode)
{
    int64_t ax = m->regs[2], ay = m->regs[3], bx = m->regs[4], by = m->regs[5];
    int64_t cx = m->regs[6], cy = m->regs[7];
    int64_t cross = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    assert(ay <= by && by <= cy && cross);
    assert((m->regs[0x80 / 4] >> 31) == (uint32_t)(cross < 0));
    assert(m->regs[0x144 / 4] == rgb && m->regs[0x104 / 4] == 0x4110U);
    assert(m->regs[0x110 / 4] == mode && m->regs[0x114 / 4] == 0);
    assert(m->regs[0x108 / 4] == 0 && m->regs[0x10c / 4] == 0);
    assert(m->regs[0x118 / 4] == 640 && m->regs[0x11c / 4] == 480);
    assert(m->regs[0x2c / 4] == depth * 4096U && !m->regs[0x4c / 4] && !m->regs[0x6c / 4]);
    assert(m->max_queued <= 19U);
}

static void gradients(void)
{
    static const unsigned order[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    static const nq_sst_point_t points[3] = {{132,132},{900,132},{132,900}};
    static const uint32_t depths[3] = {1099,1483,1291};
    nq_sst_point_t v[3];
    uint32_t z[3], i, j, seed = 81, faults;
    nq_sst_device_t d;
    mock_t m;
    for (i = 0; i < 6; ++i) {
        reset(&d, &m); d.depth_ready = 1;
        for (j = 0; j < 3; ++j) { v[j] = points[order[i][j]]; z[j] = depths[order[i][j]]; }
        assert(NQ_SST_TriangleDepth(&d, v, z, 0xff0000U, NQ_SST_DEPTH_GEQUAL) == 0);
        assert(m.regs[0x4c / 4] == 8U * 4096 && m.regs[0x6c / 4] == 4U * 4096);
        assert(m.regs[0x2c / 4] == 1099U * 4096 && m.regs[0x104 / 4] == 0x4004110U);
    }
    for (i = 0; i < 5000; ++i) {
        int64_t area, nx, ny, ax, ay;
        uint32_t before;
        nq_sst_result_t result;
        reset(&d, &m); d.depth_ready = 1;
        for (j = 0; j < 3; ++j) {
            seed = seed * 1664525U + 1013904223U; v[j].x = (int32_t)(seed % 10241U);
            seed = seed * 1664525U + 1013904223U; v[j].y = (int32_t)(seed % 7681U);
            seed = seed * 1664525U + 1013904223U; z[j] = seed & 65535U;
        }
        area = (int64_t)(v[1].x-v[0].x)*(v[2].y-v[0].y) - (int64_t)(v[2].x-v[0].x)*(v[1].y-v[0].y);
        nx = ((int64_t)((int32_t)z[1]-(int32_t)z[0])*(v[2].y-v[0].y) -
              (int64_t)((int32_t)z[2]-(int32_t)z[0])*(v[1].y-v[0].y))*65536;
        ny = ((int64_t)(v[1].x-v[0].x)*((int32_t)z[2]-(int32_t)z[0]) -
              (int64_t)(v[2].x-v[0].x)*((int32_t)z[1]-(int32_t)z[0]))*65536;
        if (area < 0) { area = -area; nx = -nx; ny = -ny; }
        before = m.ops;
        result = NQ_SST_TriangleDepth(&d, v, z, 0, NQ_SST_DEPTH_LEQUAL);
        if (!area) { assert(!result && m.ops == before); continue; }
        if (nx < (-2147483647LL-1)*area || nx > 2147483647LL*area ||
            ny < (-2147483647LL-1)*area || ny > 2147483647LL*area) {
            assert(result == NQ_SST_INVALID && m.ops == before); continue;
        }
        assert(result == 0 && m.commands == 1);
        ax = (int32_t)m.regs[0x4c / 4]; ay = (int32_t)m.regs[0x6c / 4];
        assert(ax >= nx/area-1 && ax <= nx/area+1 && ay >= ny/area-1 && ay <= ny/area+1);
        for (j = 0; j < 3; ++j)
            if ((uint32_t)v[j].x == m.regs[2] && (uint32_t)v[j].y == m.regs[3]) break;
        assert(j < 3 && m.regs[0x2c / 4] == z[j]*4096U);
    }
    reset(&d, &m);
    v[0] = (nq_sst_point_t){0,0}; v[1] = (nq_sst_point_t){1,0}; v[2] = (nq_sst_point_t){0,1};
    z[0] = z[2] = 0; z[1] = 32768;
    assert(NQ_SST_TriangleDepth(&d, v, z, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !m.ops);
    z[0] = z[2] = 32768; z[1] = 0;
    assert(NQ_SST_TriangleDepth(&d, v, z, 0, NQ_SST_DEPTH_OFF) == 0);
    assert(m.regs[0x4c / 4] == 0x80000000U);
    reset(&d, &m);
    assert(NQ_SST_TriangleDepth(&d, v, 0, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !m.ops);
    z[0] = 65536;
    assert(NQ_SST_TriangleDepth(&d, v, z, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID && !m.ops);
    memcpy(v, points, sizeof(v)); memcpy(z, depths, sizeof(z));
    assert(NQ_SST_TriangleDepth(&d, v, z, 0, NQ_SST_DEPTH_OFF) == 0);
    faults = m.ops;
    for (i = 1; i <= faults; ++i) {
        reset(&d, &m); d.depth_ready = 1; m.fail_at = i;
        assert(NQ_SST_TriangleDepth(&d, v, z, 0, NQ_SST_DEPTH_GEQUAL) == NQ_SST_IO_ERROR);
        assert(m.ops == i && d.state == NQ_SST_FAULT && !d.depth_ready && d.owns_control);
    }
    printf("Native depth-gradient host PASS: 5006 vertex cases, rational oracle, limits, parameter order, %lu IO faults\n", (unsigned long)faults);
}

int main(void)
{
    static const unsigned permutations[6][3] = {{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    static const nq_sst_point_t shapes[][3] = {
        {{0,0},{10240,0},{0,7680}}, {{0,7680},{10240,7680},{5120,0}},
        {{1921,1601},{8001,2001},{321,6001}}
    };
    nq_sst_device_t d;
    mock_t m;
    nq_sst_point_t vertices[3];
    uint32_t i, j, k, calls, fault, seed = 17, cases = 0;
    assert(NQ_SST_DEPTH_OFF == 0 && NQ_SST_DEPTH_LEQUAL == 1 &&
           NQ_SST_DEPTH_GEQUAL == 2 && NQ_SST_DEPTH_GREATER == 3);
    for (i = 0; i < 3; ++i) for (j = 0; j < 6; ++j) {
        reset(&d, &m);
        for (k = 0; k < 3; ++k) vertices[k] = shapes[i][permutations[j][k]];
        assert(NQ_SST_TriangleFlat(&d, vertices, 0xabcdefU, 42, NQ_SST_DEPTH_OFF) == 0);
        check_command(&m, 0xabcdefU, 42, 0x201U);
        assert(m.commands == 1 && m.nops == 2 && !d.depth_ready);
        ++cases;
    }
    for (i = 0; i < 5000; ++i) {
        int64_t area;
        reset(&d, &m);
        for (j = 0; j < 3; ++j) {
            seed = seed * 1664525U + 1013904223U; vertices[j].x = (int32_t)(seed % 10241U);
            seed = seed * 1664525U + 1013904223U; vertices[j].y = (int32_t)(seed % 7681U);
        }
        area = (int64_t)(vertices[1].x - vertices[0].x) * (vertices[2].y - vertices[0].y) -
               (int64_t)(vertices[1].y - vertices[0].y) * (vertices[2].x - vertices[0].x);
        assert(NQ_SST_TriangleFlat(&d, vertices, 0, 65535, NQ_SST_DEPTH_OFF) == 0);
        if (area) { check_command(&m, 0, 65535, 0x201U); assert(m.commands == 1); }
        else assert(!m.ops);
        ++cases;
    }
    memcpy(vertices, shapes[0], sizeof(vertices));
    reset(&d, &m);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_GEQUAL) == NQ_SST_STATE_ERROR && !m.ops);
    assert(NQ_SST_ClearDepth(&d, 0) == 0 && d.depth_ready);
    assert(m.regs[0x110 / 4] == 0x401U && m.regs[0x130 / 4] == 0);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0x123456U, 0, NQ_SST_DEPTH_GEQUAL) == 0);
    check_command(&m, 0x123456U, 0, 0x6d1U);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0x123456U, 0, NQ_SST_DEPTH_GREATER) == 0);
    check_command(&m, 0x123456U, 0, 0x691U);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0x123456U, 65535, NQ_SST_DEPTH_LEQUAL) == 0);
    check_command(&m, 0x123456U, 65535, 0x671U);
    calls = m.ops;
    assert(NQ_SST_ClearDepth(&d, 65536) == NQ_SST_INVALID);
    assert(NQ_SST_TriangleFlat(&d, 0, 0, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0x1000000U, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 65536, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, (nq_sst_depth_t)4) == NQ_SST_INVALID);
    vertices[0].x = -1;
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    vertices[0].x = 10241;
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    vertices[0].x = 0; vertices[0].y = 7681;
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_OFF) == NQ_SST_INVALID);
    assert(m.ops == calls);
    vertices[0] = vertices[1] = vertices[2] = (nq_sst_point_t){1,1};
    assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_OFF) == 0 && m.ops == calls);
    for (k = 0; k < 2; ++k) {
        reset(&d, &m); memcpy(vertices, shapes[0], sizeof(vertices));
        if (k) { assert(NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_OFF) == 0); }
        else assert(NQ_SST_ClearDepth(&d, 65535) == 0);
        calls = m.ops;
        for (fault = 1; fault <= calls; ++fault) {
            reset(&d, &m); m.fail_at = fault; d.depth_ready = 1;
            assert((k ? NQ_SST_TriangleFlat(&d, vertices, 0, 0, NQ_SST_DEPTH_OFF) :
                NQ_SST_ClearDepth(&d, 65535)) == NQ_SST_IO_ERROR);
            assert(d.state == NQ_SST_FAULT && d.owns_control && !d.depth_ready && d.last_error == NQ_SST_IO_ERROR);
            assert(m.ops == fault);
        }
    }
    reset(&d, &m); m.busy = 1;
    assert(NQ_SST_ClearDepth(&d, 0) == NQ_SST_TIMEOUT && m.ops == 17 && !m.commands && !d.depth_ready);
    reset(&d, &m); d.state = NQ_SST_CLOSED;
    assert(NQ_SST_ClearDepth(&d, 0) == NQ_SST_STATE_ERROR && !m.ops);
    assert(NQ_SST_ClearDepth(0, 0) == NQ_SST_INVALID);
    gradients();
    printf("Native raster host PASS: %lu vertex cases, bounds, degenerates, FIFO bursts and all clear/triangle IO failures\n", (unsigned long)cases);
    return 0;
}
