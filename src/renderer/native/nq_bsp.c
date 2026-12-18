/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party bounded signed-surfedge fan preparation; no external code import.
 */
#include "nq_bsp.h"
#include <stddef.h>

#define ALIGNMENT(type) offsetof(struct { char padding; type value; }, value)

static int span(const void *p, uint32_t bytes, uint32_t alignment)
{
    return p && bytes && (uintptr_t)p % alignment == 0U &&
        (uintptr_t)(bytes - 1U) <= UINTPTR_MAX - (uintptr_t)p;
}
/* Called only after both complete spans have passed span. */
static int overlap(const void *a, uint32_t an, const void *b, uint32_t bn)
{
    uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
    return x <= y + bn - 1U && y <= x + an - 1U;
}

nq_bsp_result_t NQ_BSP_WorkspaceInit(nq_bsp_workspace_t *workspace)
{
    uint32_t i;
    if (!span(workspace, sizeof(*workspace), ALIGNMENT(nq_bsp_workspace_t)))
        return NQ_BSP_INVALID;
    for (i = 0; i < NQ_BSP_VERTEX_WORDS; ++i) workspace->seen[i] = 0;
    workspace->magic = NQ_BSP_WORKSPACE_MAGIC;
    return NQ_BSP_OK;
}

/* Copy the native representation through character lvalues, not an aliased
 * engine struct or an assumed disk byte order. Compiles to native scalar loads. */
static uint16_t endpoint(const nq_bsp_topology_t *t, uint32_t edge, uint32_t side)
{
    uint16_t result;
    unsigned char *out = (unsigned char *)&result;
    const unsigned char *in = (const unsigned char *)t->edges + edge * t->edge_stride + side * 2U;
    out[0] = in[0]; out[1] = in[1];
    return result;
}

/* The signed reference and both endpoints have already passed preflight. */
static uint16_t start(const nq_bsp_topology_t *t, uint32_t position)
{
    int32_t e = t->surfedges[position];
    uint32_t edge = e < 0 ? 0U - (uint32_t)e : (uint32_t)e;
    return endpoint(t, edge, e < 0 ? 1U : 0U);
}

static nq_bsp_result_t descriptor(const nq_bsp_topology_t *t, uint32_t first,
    uint32_t count, uint32_t *edge_bytes, uint32_t *surfedge_bytes)
{
    if (!span(t, sizeof(*t), ALIGNMENT(nq_bsp_topology_t)) ||
        count < 3U || count > NQ_BSP_MAX_FACE_EDGES ||
        !t->edge_count || t->edge_stride < 4U || t->edge_stride % 2U ||
        t->edge_count > UINT32_MAX / t->edge_stride ||
        !t->surfedge_count || t->surfedge_count > UINT32_MAX / sizeof(*t->surfedges) ||
        first > t->surfedge_count || count > t->surfedge_count - first ||
        t->vertex_count < 3U || t->vertex_count > NQ_BSP_MAX_VERTEXES)
        return NQ_BSP_INVALID;
    *edge_bytes = t->edge_count * t->edge_stride;
    *surfedge_bytes = t->surfedge_count * (uint32_t)sizeof(*t->surfedges);
    if (!span(t->edges, *edge_bytes, ALIGNMENT(uint16_t)) ||
        !span(t->surfedges, *surfedge_bytes, ALIGNMENT(int32_t)))
        return NQ_BSP_INVALID;
    return NQ_BSP_OK;
}

static void clear_touched(nq_bsp_workspace_t *workspace, uint32_t count)
{
    while (count) workspace->seen[workspace->touched[--count]] = 0;
}

static nq_bsp_result_t validate_ring(const nq_bsp_topology_t *t, uint32_t first,
    uint32_t count, nq_bsp_workspace_t *workspace, uint32_t *first_vertex)
{
    uint32_t i, previous_end = 0, touched_count = 0;
    *first_vertex = 0;
    if (workspace->magic != NQ_BSP_WORKSPACE_MAGIC) return NQ_BSP_INVALID;
    for (i = 0; i < count; ++i) {
        int32_t e = t->surfedges[first + i];
        uint32_t edge, from, to, word, bit;
        if (e == INT32_MIN) { clear_touched(workspace, touched_count); return NQ_BSP_INVALID; }
        edge = e < 0 ? 0U - (uint32_t)e : (uint32_t)e;
        if (edge >= t->edge_count) { clear_touched(workspace, touched_count); return NQ_BSP_INVALID; }
        from = endpoint(t, edge, e < 0 ? 1U : 0U);
        to = endpoint(t, edge, e < 0 ? 0U : 1U);
        if (from >= t->vertex_count || to >= t->vertex_count || from == to ||
            (i && from != previous_end)) {
            clear_touched(workspace, touched_count);
            return NQ_BSP_INVALID;
        }
        word = from / 32U;
        bit = 1U << (from % 32U);
        if (!workspace->seen[word]) workspace->touched[touched_count++] = (uint16_t)word;
        if (workspace->seen[word] & bit) {
            clear_touched(workspace, touched_count);
            return NQ_BSP_INVALID;
        }
        workspace->seen[word] |= bit;
        if (!i) *first_vertex = from;
        previous_end = to;
    }
    if (previous_end != *first_vertex) {
        clear_touched(workspace, touched_count);
        return NQ_BSP_INVALID;
    }
    clear_touched(workspace, touched_count);
    return NQ_BSP_OK;
}

nq_bsp_result_t NQ_BSP_FaceTriangles(const nq_bsp_topology_t *t,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_t *triangles, uint32_t capacity, uint32_t *written)
{
    uint32_t edge_bytes, surfedge_bytes, output_bytes, i, first_vertex;
    uint16_t a, b;
    nq_bsp_result_t valid;
    valid = descriptor(t, first, count, &edge_bytes, &surfedge_bytes);
    if (valid != NQ_BSP_OK) return valid;
    /* Protect complete records, including the final cache/padding bytes,
     * even though endpoint reads only consume each record's first four bytes. */
    output_bytes = (count - 2U) * (uint32_t)sizeof(*triangles);
    if (!span(workspace, sizeof(*workspace), ALIGNMENT(nq_bsp_workspace_t)) ||
        !span(triangles, output_bytes, ALIGNMENT(nq_bsp_triangle_t)) ||
        !span(written, sizeof(*written), ALIGNMENT(uint32_t))) return NQ_BSP_INVALID;
    if (overlap(workspace, sizeof(*workspace), t, sizeof(*t)) ||
        overlap(workspace, sizeof(*workspace), t->edges, edge_bytes) ||
        overlap(workspace, sizeof(*workspace), t->surfedges, surfedge_bytes) ||
        overlap(workspace, sizeof(*workspace), triangles, output_bytes) ||
        overlap(workspace, sizeof(*workspace), written, sizeof(*written)) ||
        overlap(triangles, output_bytes, t, sizeof(*t)) ||
        overlap(triangles, output_bytes, t->edges, edge_bytes) ||
        overlap(triangles, output_bytes, t->surfedges, surfedge_bytes) ||
        overlap(triangles, output_bytes, written, sizeof(*written)) ||
        overlap(written, sizeof(*written), t, sizeof(*t)) ||
        overlap(written, sizeof(*written), t->edges, edge_bytes) ||
        overlap(written, sizeof(*written), t->surfedges, surfedge_bytes))
        return NQ_BSP_OVERLAP;
    if (capacity < count - 2U) return NQ_BSP_CAPACITY;

    valid = validate_ring(t, first, count, workspace, &first_vertex);
    if (valid != NQ_BSP_OK) return valid;

    a = (uint16_t)first_vertex; b = start(t, first + 1U);
    for (i = 2U; i < count; ++i) {
        uint16_t c = start(t, first + i);
        triangles[i - 2U].vertex[0] = a;
        triangles[i - 2U].vertex[1] = b;
        triangles[i - 2U].vertex[2] = c;
        b = c;
    }
    *written = count - 2U;
    return NQ_BSP_OK;
}

static nq_bsp_result_t face_visit(const nq_bsp_topology_t *t,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_visitor_t visitor, void *context, uint32_t *visited,
    int ring_validated)
{
    uint32_t edge_bytes, surfedge_bytes, i, first_vertex;
    uint32_t completed = 0;
    uint16_t a, b;
    nq_bsp_result_t valid;
    valid = descriptor(t, first, count, &edge_bytes, &surfedge_bytes);
    if (valid != NQ_BSP_OK) return valid;
    if (!span(workspace, sizeof(*workspace), ALIGNMENT(nq_bsp_workspace_t)) ||
        !span(visited, sizeof(*visited), ALIGNMENT(uint32_t)) || !visitor)
        return NQ_BSP_INVALID;
    if (overlap(workspace, sizeof(*workspace), t, sizeof(*t)) ||
        overlap(workspace, sizeof(*workspace), t->edges, edge_bytes) ||
        overlap(workspace, sizeof(*workspace), t->surfedges, surfedge_bytes) ||
        overlap(visited, sizeof(*visited), t, sizeof(*t)) ||
        overlap(visited, sizeof(*visited), t->edges, edge_bytes) ||
        overlap(visited, sizeof(*visited), t->surfedges, surfedge_bytes) ||
        overlap(visited, sizeof(*visited), workspace, sizeof(*workspace)))
        return NQ_BSP_OVERLAP;

    if (ring_validated) {
        if (workspace->magic != NQ_BSP_WORKSPACE_MAGIC) return NQ_BSP_INVALID;
        first_vertex = start(t, first);
    } else {
        valid = validate_ring(t, first, count, workspace, &first_vertex);
        if (valid != NQ_BSP_OK) return valid;
    }

    a = (uint16_t)first_vertex; b = start(t, first + 1U);
    for (i = 2U; i < count; ++i) {
        nq_bsp_triangle_t triangle;
        uint16_t c = start(t, first + i);
        triangle.vertex[0] = a;
        triangle.vertex[1] = b;
        triangle.vertex[2] = c;
        if (!visitor(context, &triangle)) {
            *visited = completed;
            return NQ_BSP_STOPPED;
        }
        ++completed;
        b = c;
    }
    *visited = completed;
    return NQ_BSP_OK;
}

nq_bsp_result_t NQ_BSP_FaceVisit(const nq_bsp_topology_t *t,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_visitor_t visitor, void *context, uint32_t *visited)
{
    return face_visit(t, first, count, workspace, visitor, context, visited, 0);
}

nq_bsp_result_t NQ_BSP_FaceVisitValidatedRing(const nq_bsp_topology_t *t,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_visitor_t visitor, void *context, uint32_t *visited)
{
    return face_visit(t, first, count, workspace, visitor, context, visited, 1);
}
