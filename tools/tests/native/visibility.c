/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual engine types; generated independent PVS/ancestor expectations.
 * CPU characterization only. No assets, decompressor implementation or GPU.
 */
#include "common.h"
#include "mathlib.h"
#include "zone.h"
#include "bspfile.h"
#include "model.h"
#include "client.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { VIS_LEAVES = 67, VIS_NODES = 18, VIS_BYTES = 17 };
typedef struct {
    int count, frame, node_frames[VIS_NODES], leaf_frames[VIS_LEAVES];
    int expected_nodes[VIS_NODES], expected_leaves[VIS_LEAVES];
    byte bits[VIS_BYTES];
} visibility_case_t;
#include "visibility-cases.h"

client_state_t cl;
int r_visframecount;
mleaf_t *r_viewleaf, *r_oldviewleaf;
void R_MarkLeaves(void);
#ifndef NQ_VISIBILITY_INVOKE
#define NQ_VISIBILITY_INVOKE() R_MarkLeaves()
#endif
#ifndef NQ_VISIBILITY_REPORT
#define NQ_VISIBILITY_REPORT(cases,calls) printf("VISIBILITY_PASS CASES=%u CALLS=%u\n",cases,calls)
#endif

static struct { unsigned before[4]; mleaf_t data[VIS_LEAVES]; unsigned after[4]; } vis_leaves, old_leaves;
static struct { unsigned before[4]; mnode_t data[VIS_NODES]; unsigned after[4]; } vis_nodes, old_nodes;
static struct { unsigned before[4]; byte data[VIS_BYTES]; unsigned after[4]; } vis_bits, old_bits;
static model_t vis_model, old_model;
static client_state_t old_client;
static unsigned vis_case, pvs_calls, expected_calls;
static int expected_frame;
static mleaf_t *expected_view;

#define VIS_REQUIRE(c) do { if (!(c)) { \
    fprintf(stderr,"VISIBILITY_FAIL case=%u line=%u: %s\n",vis_case,(unsigned)__LINE__,#c); exit(1); \
} } while (0)

byte *Mod_LeafPVS(mleaf_t *leaf, model_t *model)
{
    ++pvs_calls;
    VIS_REQUIRE(pvs_calls == expected_calls);
    VIS_REQUIRE(leaf == expected_view && model == &vis_model);
    /* The leaf cache and frame stamp are updated before decompression. */
    VIS_REQUIRE(r_oldviewleaf == r_viewleaf && r_viewleaf == expected_view);
    VIS_REQUIRE(r_visframecount == expected_frame);
    return vis_bits.data;
}

static void visibility_cached(void)
{
    /* No world/PVS access is needed for the same leaf, including both NULL. */
    cl.worldmodel = NULL;
    memcpy(&old_client,&cl,sizeof(cl));
    expected_calls = pvs_calls;
    NQ_VISIBILITY_INVOKE();
    VIS_REQUIRE(r_visframecount == expected_frame && r_oldviewleaf == r_viewleaf);
    VIS_REQUIRE(pvs_calls == expected_calls);
    VIS_REQUIRE(memcmp(&cl,&old_client,sizeof(cl)) == 0);
    VIS_REQUIRE(memcmp(&vis_model,&old_model,sizeof(vis_model)) == 0);
    VIS_REQUIRE(memcmp(&vis_nodes,&old_nodes,sizeof(vis_nodes)) == 0);
    VIS_REQUIRE(memcmp(&vis_leaves,&old_leaves,sizeof(vis_leaves)) == 0);
    VIS_REQUIRE(memcmp(&vis_bits,&old_bits,sizeof(vis_bits)) == 0);
}

static unsigned visibility_run(void)
{
    unsigned i, calls = 0;
    for (vis_case = 0; vis_case < sizeof(visibility_cases)/sizeof(visibility_cases[0]); ++vis_case) {
        const visibility_case_t *test = &visibility_cases[vis_case];
        memset(&vis_nodes,0x53,sizeof(vis_nodes));
        memset(&vis_leaves,0x6b,sizeof(vis_leaves));
        memset(&vis_bits,0x47,sizeof(vis_bits));
        memset(&vis_model,0,sizeof(vis_model));
        memset(&cl,0x35,sizeof(cl));
        for (i = 0; i < VIS_NODES; ++i) {
            int parent = visibility_node_parents[i];
            vis_nodes.data[i].parent = parent < 0 ? NULL : &vis_nodes.data[parent];
            vis_nodes.data[i].visframe = test->node_frames[i];
        }
        for (i = 0; i < VIS_LEAVES; ++i) {
            int parent = visibility_leaf_parents[i];
            vis_leaves.data[i].parent = parent < 0 ? NULL : &vis_nodes.data[parent];
            vis_leaves.data[i].visframe = test->leaf_frames[i];
        }
        memcpy(vis_bits.data,test->bits,sizeof(vis_bits.data));
        vis_model.numleafs = test->count; vis_model.leafs = vis_leaves.data;
        cl.worldmodel = &vis_model;
        r_visframecount = test->frame;
        r_viewleaf = &vis_leaves.data[1 + vis_case % 65];
        r_oldviewleaf = &vis_leaves.data[0];
        expected_view = r_viewleaf; expected_frame = test->frame + 1;
        pvs_calls = 0; expected_calls = 1;
        memcpy(&old_nodes,&vis_nodes,sizeof(vis_nodes));
        memcpy(&old_leaves,&vis_leaves,sizeof(vis_leaves));
        memcpy(&old_bits,&vis_bits,sizeof(vis_bits));
        memcpy(&old_model,&vis_model,sizeof(vis_model));
        memcpy(&old_client,&cl,sizeof(cl));
        /* Only stamps in the independently computed closure may change. */
        for (i = 0; i < VIS_NODES; ++i) old_nodes.data[i].visframe = test->expected_nodes[i];
        for (i = 0; i < VIS_LEAVES; ++i) old_leaves.data[i].visframe = test->expected_leaves[i];
        NQ_VISIBILITY_INVOKE();
        VIS_REQUIRE(pvs_calls == 1 && r_visframecount == expected_frame);
        VIS_REQUIRE(r_oldviewleaf == expected_view && r_viewleaf == expected_view);
        VIS_REQUIRE(memcmp(&cl,&old_client,sizeof(cl)) == 0);
        VIS_REQUIRE(memcmp(&vis_model,&old_model,sizeof(vis_model)) == 0);
        VIS_REQUIRE(memcmp(&vis_nodes,&old_nodes,sizeof(vis_nodes)) == 0);
        VIS_REQUIRE(memcmp(&vis_leaves,&old_leaves,sizeof(vis_leaves)) == 0);
        VIS_REQUIRE(memcmp(&vis_bits,&old_bits,sizeof(vis_bits)) == 0);
        ++calls;
        visibility_cached(); ++calls;
        r_viewleaf = r_oldviewleaf = NULL;
        visibility_cached(); ++calls;
    }
    NQ_VISIBILITY_REPORT(vis_case,calls);
    return calls;
}

#ifdef NQ_VISIBILITY_HOST_MAIN
int main(void) { return visibility_run() == 0; }
#endif
