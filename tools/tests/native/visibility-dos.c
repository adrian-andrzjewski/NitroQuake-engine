/* SPDX-License-Identifier: GPL-2.0-or-later
 * Included after the actual typed fixture and shared C body, for DOS only.
 */
#include <stddef.h>
#define VIS_LAYOUT(name,condition) typedef char name[(condition) ? 1 : -1]
VIS_LAYOUT(vis_ptr32,sizeof(void *) == 4 && sizeof(int) == 4);
VIS_LAYOUT(vis_world,offsetof(client_state_t,worldmodel) == 2692);
VIS_LAYOUT(vis_model_count,offsetof(model_t,numleafs) == 136);
VIS_LAYOUT(vis_model_leaves,offsetof(model_t,leafs) == 140);
VIS_LAYOUT(vis_leaf_size,sizeof(mleaf_t) == 48);
VIS_LAYOUT(vis_node_stamp,offsetof(mnode_t,visframe) == 4);
VIS_LAYOUT(vis_leaf_stamp,offsetof(mleaf_t,visframe) == 4);
VIS_LAYOUT(vis_node_parent,offsetof(mnode_t,parent) == 20);
VIS_LAYOUT(vis_leaf_parent,offsetof(mleaf_t,parent) == 20);

unsigned NQ_VisibilityCall(void (*function)(void));
void NQ_VisBadEBX(void), NQ_VisBadESI(void), NQ_VisBadEDI(void), NQ_VisBadEBP(void), NQ_VisBadESP(void);
static void (*visibility_selected)(void);
static unsigned visibility_observed;

static void visibility_observe(void)
{
    unsigned short before, after;
    unsigned failure;
    __asm__ volatile("fnstcw %0" : "=m"(before));
    failure = NQ_VisibilityCall(visibility_selected);
    __asm__ volatile("fnstcw %0" : "=m"(after));
    VIS_REQUIRE(failure == 0 && before == after);
    ++visibility_observed;
}

int main(void)
{
    static const unsigned pc_bits[] = {0,2,3};
    static void (*const failures[])(void) = {NQ_VisBadEBX,NQ_VisBadESI,NQ_VisBadEDI,NQ_VisBadEBP,NQ_VisBadESP};
    unsigned short incoming, active, restored;
    unsigned path, pc, rc, i, total = 0;
    __asm__ volatile("fnstcw %0" : "=m"(incoming));
    printf("VISIBILITY_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE\n");
    for (i = 0; i < sizeof(failures)/sizeof(failures[0]); ++i)
        VIS_REQUIRE(NQ_VisibilityCall(failures[i]) == (1U << i));
    printf("VISIBILITY_ABI_CONTROLS=5 PASS\n");
    for (path = 0; path < 2; ++path) {
        visibility_selected = path ? R_MarkLeaves : R_MarkLeaves_C;
        for (pc = 0; pc < 3; ++pc) for (rc = 0; rc < 4; ++rc) {
            unsigned calls;
            active = (unsigned short)((incoming & ~0xf00U) | (pc_bits[pc] << 8) | (rc << 10));
            __asm__ volatile("fldcw %0" : : "m"(active));
            visibility_observed = 0;
            calls = visibility_run();
            VIS_REQUIRE(calls == 2376 && visibility_observed == calls);
            __asm__ volatile("fnstcw %0" : "=m"(restored));
            VIS_REQUIRE(active == restored);
            __asm__ volatile("fldcw %0" : : "m"(incoming));
            total += calls;
            printf("VISIBILITY_CASE PATH=%s PC=%u RC=%u CASES=792 CALLS=2376 PASS\n",
                path ? "ASM" : "C", pc == 0 ? 24U : pc == 1 ? 53U : 64U, rc);
        }
    }
    __asm__ volatile("fnstcw %0" : "=m"(restored));
    VIS_REQUIRE(incoming == restored && total == 57024);
    printf("VISIBILITY_DOS=PASS CASES=19008 CALLS=57024 ABI=PASS CW=RESTORED LEAF=48\n");
    return 0;
}
