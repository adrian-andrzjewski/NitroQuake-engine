/* SPDX-License-Identifier: GPL-2.0-or-later
 * Compile-only integration contract using real engine and native headers.
 * Never linked into an engine or diagnostic; no executable adapter is added.
 */
#ifdef NQ_NATIVE_FIRST
#include "renderer/native/nq_bsp.h"
#endif
#include "common.h"
#include "mathlib.h"
#include "zone.h"
#include "bspfile.h"
#include "model.h"
#include "renderer/native/nq_bsp.h"
#include <stddef.h>

#define REQUIRE(name, predicate) typedef char name[(predicate) ? 1 : -1]
REQUIRE(native_int32_matches_engine_int,
    __builtin_types_compatible_p(int32_t, int));
REQUIRE(native_uint32_matches_engine_uint,
    __builtin_types_compatible_p(uint32_t, unsigned int));
REQUIRE(native_edge_endpoint_matches_engine,
    __builtin_types_compatible_p(uint16_t, __typeof__(((medge_t *)0)->v[0])));
REQUIRE(native_reference_matches_engine,
    __builtin_types_compatible_p(int32_t, __typeof__(*(((model_t *)0)->surfedges))));
REQUIRE(native_target_is_32_bit, sizeof(void *) == 4 && sizeof(int) == 4);
REQUIRE(engine_edges_are_borrowable,
    offsetof(medge_t, v) == 0 && sizeof(((medge_t *)0)->v) == 4 &&
    offsetof(medge_t, cachededgeoffset) == 4 && sizeof(medge_t) == 8);
REQUIRE(native_topology_matches_qualified_layout,
    sizeof(nq_bsp_topology_t) == 24 && sizeof(nq_bsp_triangle_t) == 6 &&
    sizeof(nq_bsp_workspace_t) == 12292);

/* A type-checked borrowed view only. Signed range/geometry/lifetime validation
 * still belongs to the future engine adapter and is not implemented here. */
nq_bsp_topology_t NQ_HeaderContractView(const model_t *model)
{
    nq_bsp_topology_t result;
    result.edges = model->edges;
    result.edge_count = (uint32_t)model->numedges;
    result.edge_stride = sizeof(medge_t);
    result.surfedges = model->surfedges;
    result.surfedge_count = (uint32_t)model->numsurfedges;
    result.vertex_count = (uint32_t)model->numvertexes;
    return result;
}
