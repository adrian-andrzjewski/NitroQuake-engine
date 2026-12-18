/* SPDX-License-Identifier: GPL-2.0-or-later
 * Synthetic oriented-loop oracle; no Quake assets, model mutation or GPU.
 */
#include "nq_bsp.h"
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

/* Actual-shaped medge_t, including cache data that must never change. */
typedef struct { uint16_t v[2]; uint32_t cachededgeoffset; } engine_edge_t;
static engine_edge_t edges[NQ_BSP_MAX_FACE_EDGES + 3U], saved_edges[NQ_BSP_MAX_FACE_EDGES + 3U];
static int32_t refs[NQ_BSP_MAX_FACE_EDGES + 8U], saved_refs[NQ_BSP_MAX_FACE_EDGES + 8U];
static uint16_t ring[NQ_BSP_MAX_FACE_EDGES];
static nq_bsp_triangle_t triangles[NQ_BSP_MAX_FACE_EDGES + 2U], saved_triangles[NQ_BSP_MAX_FACE_EDGES + 2U];
static nq_bsp_workspace_t workspace, saved_workspace;
static uint32_t written, success_count, failure_count;
typedef struct { uint32_t count, stop_after; int stop; } visit_state_t;

static int visit_triangle(void *opaque, const nq_bsp_triangle_t *triangle)
{
    visit_state_t *state = (visit_state_t *)opaque;
    if (state->stop && state->count == state->stop_after) return 0;
    triangles[state->count++] = *triangle;
    return 1;
}

static nq_bsp_topology_t fixture(uint32_t n, uint32_t rotation, int reverse)
{
    nq_bsp_topology_t t;
    uint32_t i;
    assert(n >= 3U && n <= NQ_BSP_MAX_FACE_EDGES);
    memset(edges, 0x6d, sizeof(edges)); memset(refs, 0x59, sizeof(refs));
    for (i = 0; i < n; ++i) {
        uint32_t index = reverse ? (rotation + n - i) % n : (rotation + i) % n;
        ring[i] = (uint16_t)(65535U - index * 40503U);
    }
    for (i = 0; i < n; ++i) {
        uint32_t id = i + 1U, side = (i * 17U + rotation) % 2U;
        edges[id].v[side] = ring[i]; edges[id].v[1U-side] = ring[(i+1U)%n];
        edges[id].cachededgeoffset = 0xdead0000U + i;
        refs[3U+i] = side ? -(int32_t)id : (int32_t)id;
    }
    memcpy(saved_edges, edges, sizeof(edges)); memcpy(saved_refs, refs, sizeof(refs));
    t.edges = edges; t.edge_count = n+1U; t.edge_stride = sizeof(*edges);
    t.surfedges = refs; t.surfedge_count = n+3U; t.vertex_count = NQ_BSP_MAX_VERTEXES;
    return t;
}

static void reset_output(void)
{
    memset(triangles, 0xa7, sizeof(triangles));
    memcpy(saved_triangles, triangles, sizeof(triangles)); written = 0xabcdef12U;
}

static void verify(nq_bsp_topology_t *t, uint32_t first, uint32_t n)
{
    uint32_t i;
    nq_bsp_topology_t before = *t;
    reset_output();
    assert(NQ_BSP_FaceTriangles(t, first, n, &workspace, triangles, n-2U, &written) == NQ_BSP_OK);
    assert(written == n-2U);
    for (i = 0; i < written; ++i) {
        assert(triangles[i].vertex[0] == ring[0]);
        assert(triangles[i].vertex[1] == ring[i+1U]);
        assert(triangles[i].vertex[2] == ring[i+2U]);
    }
    if (n <= 17U) {
        int boundary[17][17] = {{0}};
        uint32_t j, k;
        /* Independent oriented boundary cancellation: every internal diagonal
         * must cancel, leaving precisely the original directed perimeter. */
        for (i = 0; i < written; ++i) for (j = 0; j < 3U; ++j) {
            uint32_t a = n, b = n;
            for (k = 0; k < n; ++k) {
                if (ring[k] == triangles[i].vertex[j]) a = k;
                if (ring[k] == triangles[i].vertex[(j+1U)%3U]) b = k;
            }
            assert(a < n && b < n);
            ++boundary[a][b]; --boundary[b][a];
        }
        for (j = 0; j < n; ++j) for (k = 0; k < n; ++k)
            assert(boundary[j][k] == (k == (j+1U)%n ? 1 : (j == (k+1U)%n ? -1 : 0)));
    }
    assert(!memcmp(triangles+written, saved_triangles+written, sizeof(triangles)-written*sizeof(*triangles)));
    assert(!memcmp(t, &before, sizeof(*t)));
    assert(!memcmp(edges, saved_edges, sizeof(edges)) && !memcmp(refs, saved_refs, sizeof(refs)));
    ++success_count;
}

static void verify_visit(nq_bsp_topology_t *t, uint32_t first, uint32_t n)
{
    uint32_t pass, i;
    memset(saved_triangles, 0xa7, sizeof(saved_triangles));
    for (pass = 0; pass < 2; ++pass) {
        uint32_t visited = 0xabcdef12U;
        visit_state_t state = {0, 0, 0};
        nq_bsp_result_t result;
        memcpy(triangles, saved_triangles, sizeof(triangles));
        if (pass == 0)
            result = NQ_BSP_FaceVisit(t, first, n, &workspace, visit_triangle,
                &state, &visited);
        else
            result = NQ_BSP_FaceVisitValidatedRing(t, first, n, &workspace,
                visit_triangle, &state, &visited);
        assert(result == NQ_BSP_OK && visited == n-2U && state.count == n-2U);
        for (i = 0; i < state.count; ++i) {
            assert(triangles[i].vertex[0] == ring[0]);
            assert(triangles[i].vertex[1] == ring[i+1U]);
            assert(triangles[i].vertex[2] == ring[i+2U]);
        }
        assert(!memcmp(triangles+state.count, saved_triangles+state.count,
            sizeof(triangles)-state.count*sizeof(*triangles)));
    }
    ++success_count;
}

static void fail(nq_bsp_topology_t *t, uint32_t first, uint32_t n, uint32_t cap, nq_bsp_result_t result)
{
    reset_output();
    assert(NQ_BSP_FaceTriangles(t, first, n, &workspace, triangles, cap, &written) == result);
    assert(written == 0xabcdef12U && !memcmp(triangles, saved_triangles, sizeof(triangles)));
    ++failure_count;
}

static void loops(void)
{
    uint32_t n, r, reverse;
    for (n = 3; n <= 257; ++n) for (r = 0; r < 4; ++r) for (reverse = 0; reverse < 2; ++reverse) {
        nq_bsp_topology_t t = fixture(n, r*(n/4U), (int)reverse);
        verify(&t, 3, n);
        verify_visit(&t, 3, n);
    }
    {
        nq_bsp_topology_t t = fixture(NQ_BSP_MAX_FACE_EDGES, 17009, 1);
        verify(&t, 3, NQ_BSP_MAX_FACE_EDGES);
        verify_visit(&t, 3, NQ_BSP_MAX_FACE_EDGES);
    }
    {
        /* Edge zero has a forward meaning, matching CalcSurfaceExtents. */
        nq_bsp_topology_t t = fixture(5, 0, 0);
        edges[0].v[0] = ring[0]; edges[0].v[1] = ring[1]; refs[3] = 0;
        memcpy(saved_edges, edges, sizeof(edges)); memcpy(saved_refs, refs, sizeof(refs));
        verify(&t, 3, 5);
    }
    {
        /* Five distinct perimeter indices retain a legitimate collinear
         * midpoint; this API deliberately does not classify coordinates. */
        static const int xy[5][2] = {{0,0},{1,0},{2,0},{2,2},{0,2}};
        int doubled_area = 0;
        nq_bsp_topology_t t = fixture(5, 0, 0);
        verify(&t, 3, 5);
        for (n = 1; n < 4; ++n)
            doubled_area += (xy[n][0]-xy[0][0])*(xy[n+1][1]-xy[0][1]) -
                (xy[n][1]-xy[0][1])*(xy[n+1][0]-xy[0][0]);
        assert(doubled_area == 8);
    }
}

static void bad_inputs(void)
{
    nq_bsp_topology_t t = fixture(5, 0, 0), bad;
    uint32_t i;
    fail(&t, 3, 5, 2, NQ_BSP_CAPACITY);
    fail(&t, 3, 5, 0, NQ_BSP_CAPACITY);
    for (i = 0; i < 3; ++i) fail(&t, 3, i, 10, NQ_BSP_INVALID);
    fail(&t, 3, 32768, UINT32_MAX, NQ_BSP_INVALID);
    fail(&t, UINT32_MAX, 5, 3, NQ_BSP_INVALID);
    fail(&t, t.surfedge_count, 3, 3, NQ_BSP_INVALID);
    fail(&t, 4, 5, 3, NQ_BSP_INVALID);
    fail(0, 3, 5, 3, NQ_BSP_INVALID);
    fail((nq_bsp_topology_t *)(uintptr_t)(UINTPTR_MAX-3U), 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edges = 0; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.surfedges = 0; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edge_count = 0; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edge_count = 5; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edge_count = UINT32_MAX; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edge_count = 2; bad.edge_stride = UINT32_MAX-1U; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edge_count = 1; bad.edge_stride = UINT32_MAX-1U;
    bad.edges = (const void *)(uintptr_t)(UINTPTR_MAX-7U); fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.surfedge_count = 7; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.surfedge_count = UINT32_MAX; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.vertex_count = 2; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.vertex_count = 65537; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.vertex_count = 65535; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    for (i = 0; i < 4; ++i) { bad = t; bad.edge_stride = i; fail(&bad, 3, 5, 3, NQ_BSP_INVALID); }
    bad = t; bad.edge_stride = 5; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edges = (const unsigned char *)edges+1; fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.surfedges = (const int32_t *)((const unsigned char *)refs+1); fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.edges = (const void *)(uintptr_t)(UINTPTR_MAX-1U); fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    bad = t; bad.surfedges = (const int32_t *)(uintptr_t)(UINTPTR_MAX-3U); fail(&bad, 3, 5, 3, NQ_BSP_INVALID);
    for (i = 0; i < 5; ++i) {
        int32_t old = refs[3U+i];
        refs[3U+i] = INT32_MIN; fail(&t, 3, 5, 3, NQ_BSP_INVALID);
        refs[3U+i] = INT32_MAX; fail(&t, 3, 5, 3, NQ_BSP_INVALID);
        refs[3U+i] = -6; fail(&t, 3, 5, 3, NQ_BSP_INVALID);
        refs[3U+i] = -old; fail(&t, 3, 5, 3, NQ_BSP_INVALID);
        refs[3U+i] = old;
    }
    edges[1].v[1] = edges[1].v[0]; fail(&t, 3, 5, 3, NQ_BSP_INVALID);
    t = fixture(5, 0, 0); edges[5].v[1] = 123; fail(&t, 3, 5, 3, NQ_BSP_INVALID);
    /* A closed walk with an interior repeated index is not a simple ring. */
    t = fixture(5, 0, 0);
    edges[2].v[0] = ring[0]; edges[3].v[0] = ring[0];
    fail(&t, 3, 5, 3, NQ_BSP_INVALID);
}

static void visit_controls(void)
{
    nq_bsp_topology_t t = fixture(9, 3, 1);
    visit_state_t state = {0, 3, 1};
    uint32_t visited = 0xabcdef12U;
    memset(triangles, 0xa7, sizeof(triangles));
    assert(NQ_BSP_FaceVisit(&t, 3, 9, &workspace, visit_triangle,
        &state, &visited) == NQ_BSP_STOPPED);
    assert(visited == 3 && state.count == 3);
    ++success_count;
    t = fixture(5, 0, 0); refs[5] = INT32_MIN;
    state.count = 0; visited = 0xabcdef12U;
    assert(NQ_BSP_FaceVisit(&t, 3, 5, &workspace, visit_triangle,
        &state, &visited) == NQ_BSP_INVALID);
    assert(!state.count && visited == 0xabcdef12U);
    ++failure_count;
    state.count = 0;
    assert(NQ_BSP_FaceVisit(&t, 3, 5, &workspace, 0,
        &state, &visited) == NQ_BSP_INVALID);
    assert(!state.count && visited == 0xabcdef12U);
    ++failure_count;
    assert(NQ_BSP_FaceVisit(&t, 3, 5, &workspace,
        visit_triangle, &state, (uint32_t *)&workspace) == NQ_BSP_OVERLAP);
    ++failure_count;
}

static void alias_and_spans(void)
{
    nq_bsp_topology_t t = fixture(5, 0, 0);
    union { nq_bsp_workspace_t workspace; nq_bsp_topology_t topology; uint32_t words[4096]; } store;
    uint32_t i;
    struct { nq_bsp_workspace_t *w; nq_bsp_triangle_t *o; uint32_t *n; nq_bsp_result_t wanted; } calls[] = {
        {0, triangles, &written, NQ_BSP_INVALID},
        {&workspace, 0, &written, NQ_BSP_INVALID},
        {&workspace, triangles, 0, NQ_BSP_INVALID},
        {(nq_bsp_workspace_t *)((unsigned char *)&workspace+1), triangles, &written, NQ_BSP_INVALID},
        {&workspace, (nq_bsp_triangle_t *)((unsigned char *)triangles+1), &written, NQ_BSP_INVALID},
        {&workspace, triangles, (uint32_t *)((unsigned char *)&written+1), NQ_BSP_INVALID},
        {(nq_bsp_workspace_t *)(uintptr_t)(UINTPTR_MAX-3U), triangles, &written, NQ_BSP_INVALID},
        {&workspace, (nq_bsp_triangle_t *)(uintptr_t)(UINTPTR_MAX-1U), &written, NQ_BSP_INVALID},
        {&workspace, triangles, (uint32_t *)(uintptr_t)(UINTPTR_MAX-1U), NQ_BSP_INVALID},
        {&workspace, (nq_bsp_triangle_t *)&t, &written, NQ_BSP_OVERLAP},
        {&workspace, (nq_bsp_triangle_t *)edges, &written, NQ_BSP_OVERLAP},
        {&workspace, (nq_bsp_triangle_t *)refs, &written, NQ_BSP_OVERLAP},
        {&workspace, (nq_bsp_triangle_t *)&workspace, &written, NQ_BSP_OVERLAP},
        {&workspace, triangles, (uint32_t *)&t, NQ_BSP_OVERLAP},
        {&workspace, triangles, (uint32_t *)edges, NQ_BSP_OVERLAP},
        {&workspace, triangles, (uint32_t *)refs, NQ_BSP_OVERLAP},
        {&workspace, triangles, (uint32_t *)&workspace, NQ_BSP_OVERLAP},
        {&workspace, triangles, (uint32_t *)triangles, NQ_BSP_OVERLAP},
        {(nq_bsp_workspace_t *)edges, triangles, &written, NQ_BSP_OVERLAP},
        {(nq_bsp_workspace_t *)refs, triangles, &written, NQ_BSP_OVERLAP},
        {(nq_bsp_workspace_t *)triangles, triangles, &written, NQ_BSP_OVERLAP}
    };
    memset(&workspace, 0xd3, sizeof(workspace)); saved_workspace = workspace;
    for (i = 0; i < sizeof(calls)/sizeof(*calls); ++i) {
        nq_bsp_topology_t before = t;
        reset_output();
        assert(NQ_BSP_FaceTriangles(&t, 3, 5, calls[i].w, calls[i].o, 3, calls[i].n) == calls[i].wanted);
        assert(written == 0xabcdef12U && !memcmp(triangles, saved_triangles, sizeof(triangles)));
        assert(!memcmp(&workspace, &saved_workspace, sizeof(workspace)) && !memcmp(&t, &before, sizeof(t)));
        assert(!memcmp(edges, saved_edges, sizeof(edges)) && !memcmp(refs, saved_refs, sizeof(refs)));
        ++failure_count;
    }
    memset(&store, 0x37, sizeof(store)); store.topology = t;
    reset_output();
    assert(NQ_BSP_FaceTriangles(&store.topology, 3, 5, &store.workspace, triangles, 3, &written) == NQ_BSP_OVERLAP);
    assert(written == 0xabcdef12U && !memcmp(triangles, saved_triangles, sizeof(triangles)));
    ++failure_count;
    /* Preserve the FINAL medge_t's trailing cachededgeoffset too. The input
     * extent must not end at that record's last endpoint. All three writable
     * spans fit real backing but alias the formerly unprotected cache bytes. */
    {
        unsigned char *cache = (unsigned char *)&edges[t.edge_count-1U].cachededgeoffset;
        struct { nq_bsp_workspace_t *w; nq_bsp_triangle_t *o; uint32_t *n; } tail[] = {
            {&workspace, (nq_bsp_triangle_t *)cache, &written},
            {&workspace, triangles, (uint32_t *)cache},
            {(nq_bsp_workspace_t *)cache, triangles, &written}
        };
        for (i = 0; i < sizeof(tail)/sizeof(*tail); ++i) {
            reset_output();
            assert(NQ_BSP_FaceTriangles(&t, 3, 5, tail[i].w, tail[i].o, 3, tail[i].n) == NQ_BSP_OVERLAP);
            assert(written == 0xabcdef12U && !memcmp(triangles, saved_triangles, sizeof(triangles)));
            assert(!memcmp(&workspace, &saved_workspace, sizeof(workspace)));
            assert(!memcmp(edges, saved_edges, sizeof(edges)) && !memcmp(refs, saved_refs, sizeof(refs)));
            ++failure_count;
        }
    }
}

static void compact_and_tail(void)
{
    struct { uint16_t endpoint[2]; } small[] = {{{0,1}},{{1,2}},{{2,3}},{{3,0}}};
    int32_t references[] = {0,1,2,3};
    nq_bsp_topology_t t = {small, 4, sizeof(*small), references, 4, 4};
    memset(&workspace, 0x92, sizeof(workspace));
    assert(NQ_BSP_WorkspaceInit(&workspace) == NQ_BSP_OK);
    saved_workspace = workspace;
    reset_output();
    assert(NQ_BSP_FaceTriangles(&t, 0, 4, &workspace, triangles, UINT32_MAX, &written) == NQ_BSP_OK);
    assert(written == 2 && triangles[0].vertex[0] == 0 && triangles[0].vertex[1] == 1 && triangles[0].vertex[2] == 2);
    assert(triangles[1].vertex[0] == 0 && triangles[1].vertex[1] == 2 && triangles[1].vertex[2] == 3);
    assert(!memcmp(workspace.seen+1, saved_workspace.seen+1,
        sizeof(workspace.seen)-sizeof(workspace.seen[0])));
    ++success_count;
}

int main(void)
{
    assert(offsetof(engine_edge_t, v) == 0 && sizeof(edges[0].v[0]) == 2 &&
        offsetof(engine_edge_t, cachededgeoffset) == 4 && sizeof(engine_edge_t) == 8);
    assert(NQ_BSP_WorkspaceInit(&workspace) == NQ_BSP_OK);
    loops(); bad_inputs(); visit_controls(); alias_and_spans(); compact_and_tail();
    printf("BSP topology PASS: %lu oriented/large/compact faces; %lu atomic rejection controls; scratch %lu bytes\n",
        (unsigned long)success_count, (unsigned long)failure_count, (unsigned long)sizeof(workspace));
    return 0;
}
