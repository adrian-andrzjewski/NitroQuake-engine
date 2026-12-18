/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned CPU brush-face topology preparation. No model layout or device access.
 */
#ifndef NQ_BSP_H
#define NQ_BSP_H
#include <stdint.h>

#define NQ_BSP_MAX_FACE_EDGES 32767U /* positive signed-short BSP face count */
#define NQ_BSP_MAX_VERTEXES 65536U  /* native unsigned-short edge endpoints */
#define NQ_BSP_VERTEX_WORDS (NQ_BSP_MAX_VERTEXES / 32U)
#define NQ_BSP_WORKSPACE_MAGIC 0x4e514253U

typedef enum {
    NQ_BSP_OK = 0, NQ_BSP_INVALID, NQ_BSP_CAPACITY, NQ_BSP_OVERLAP,
    NQ_BSP_UNSUPPORTED, NQ_BSP_STOPPED
} nq_bsp_result_t;

typedef struct {
    /* Each edge record starts with two NATIVE uint16_t endpoints. The stride
     * permits borrowing medge_t without copying or reading its cached offset.
     * This is not an on-disk/little-endian file parser. */
    const void *edges;
    uint32_t edge_count, edge_stride;
    const int32_t *surfedges;
    uint32_t surfedge_count, vertex_count;
} nq_bsp_topology_t;

typedef struct { uint16_t vertex[3]; } nq_bsp_triangle_t;
typedef struct {
    uint32_t seen[NQ_BSP_VERTEX_WORDS];
    uint16_t touched[NQ_BSP_VERTEX_WORDS];
    uint32_t magic;
} nq_bsp_workspace_t;
typedef int (*nq_bsp_triangle_visitor_t)(void *context,
    const nq_bsp_triangle_t *triangle);

/* Emit a convex Quake brush face's fan as (v0,vi,vi+1), retaining its global
 * vertex indices and input winding. first/count select the signed surfedge
 * range: e >= 0 traverses endpoints 0->1, e < 0 traverses 1->0 of edge -e.
 * count is 3..32767; vertex_count is 3..65536. Full strided table/pointer spans,
 * both endpoints, continuity, closure and unique ring indices are checked.
 * INT32_MIN, zero-length edges and repeated vertices reject. This proves
 * topology only: the caller still supplies planar convex geometry, determines
 * visibility/materials and handles positions/attributes/degenerate coordinates.
 * No plane flag causes implicit index reversal.
 *
 * All storage is caller-owned, stable, suitably aligned and valid for the
 * declared spans. The borrowed edge span covers edge_count*edge_stride bytes,
 * including the final record's cache/padding, which no output may overwrite.
 * Input arrays may overlap each other but must not overlap
 * workspace, output's required prefix, or written. Output/workspace/written
 * are mutually disjoint; the descriptor must not overlap any writable span.
 * A successful call writes count-2 triangles and then sets *written. Other
 * output capacity is untouched. Capacity is a logical limit: span/overlap checks
 * cover only the required count-2 triangle prefix, not capacity*sizeof(triangle).
 * The caller must keep workspace/written outside any output backing/tail whose
 * preservation is promised, including storage outside that checked prefix.
 * Every failure leaves triangles and *written unchanged. Initialize the
 * reusable 12 KiB workspace once with NQ_BSP_WorkspaceInit; keep it outside
 * per-face stack storage and reuse it across faces. The touched bitset words
 * are cleared after validation, including a malformed ring.
 * Only bitset words touched by this face are cleared, so validation work scales
 * with the face ring instead of clearing the complete 65,536-vertex domain.
 *
 * The topology helper itself performs no heap allocation, FP/x87 operation,
 * engine/hunk pointer ownership or device IO. Visit callbacks are synchronous
 * and may not retain borrowed triangle storage. Preprocessing is O(count),
 * independent of other faces. No software renderer caller is changed.
 */
nq_bsp_result_t NQ_BSP_FaceTriangles(const nq_bsp_topology_t *topology,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_t *triangles, uint32_t capacity, uint32_t *written);
/* Initialize caller-owned reusable scratch once before either face operation. */
nq_bsp_result_t NQ_BSP_WorkspaceInit(nq_bsp_workspace_t *workspace);

/* Validate the complete oriented ring before synchronously visiting its fan.
 * There is no triangle output allocation. A callback returning zero stops the
 * walk; *visited is then the number it accepted before that callback. A bad
 * descriptor/ring or preflight overlap invokes no callback and leaves visited
 * unchanged. Workspace is the same initialized, reusable 12 KiB scratch as
 * FaceTriangles. */
nq_bsp_result_t NQ_BSP_FaceVisit(const nq_bsp_topology_t *topology,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_visitor_t visitor, void *context, uint32_t *visited);

/* Revisit a successfully checked ring while its descriptor, range, and
 * oriented endpoints remain unchanged. Descriptor and output checks still
 * apply. The caller owns the lifetime of the successful validation. */
nq_bsp_result_t NQ_BSP_FaceVisitValidatedRing(const nq_bsp_topology_t *topology,
    uint32_t first, uint32_t count, nq_bsp_workspace_t *workspace,
    nq_bsp_triangle_visitor_t visitor, void *context, uint32_t *visited);
#endif
