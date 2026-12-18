/* SPDX-License-Identifier: GPL-2.0-or-later
 * Included after the actual C functions and independently generated cases.
 */
#include <stddef.h>
#include "renderer/asm_draw.h"
#ifdef NQ_LIGHTMAP_ASM_LEAVES
#define LM_PATH "ASM_LEAVES"
#else
#define LM_PATH "C"
#endif
#define LM_LAYOUT(name,condition) typedef char name[(condition) ? 1 : -1]
LM_LAYOUT(observer_lm_pointer32,sizeof(void *) == 4 && sizeof(int) == 4);
LM_LAYOUT(observer_lm_surface64,sizeof(msurface_t) == 64);
LM_LAYOUT(observer_lm_draw44,sizeof(drawsurf_t) == 44);
LM_LAYOUT(observer_lm_draw_surface,offsetof(drawsurf_t,surf) == lm_drawsurf_surf);
LM_LAYOUT(observer_lm_draw_weights,offsetof(drawsurf_t,lightadj) == lm_drawsurf_lightadj);
LM_LAYOUT(observer_lm_surface_frame,offsetof(msurface_t,dlightframe) == lm_surface_dlightframe);
LM_LAYOUT(observer_lm_surface_grid,offsetof(msurface_t,extents) == lm_surface_extents);
LM_LAYOUT(observer_lm_surface_styles,offsetof(msurface_t,styles) == lm_surface_styles);
LM_LAYOUT(observer_lm_surface_samples,offsetof(msurface_t,samples) == lm_surface_samples);
LM_LAYOUT(observer_lm_client_world,offsetof(client_state_t,worldmodel) == lm_client_worldmodel);
LM_LAYOUT(observer_lm_model_lightdata,offsetof(model_t,lightdata) == lm_model_lightdata);
LM_LAYOUT(observer_lm_refdef_ambient,offsetof(refdef_t,ambientlight) == lm_refdef_ambientlight);
LM_LAYOUT(observer_lm_cvar_number,offsetof(cvar_t,value) == lm_cvar_value);

int main(int argc, char **argv)
{
    static const unsigned pc_bits[] = {0,2,3};
    unsigned short incoming, active, after;
    unsigned pc, rc, total = 0;
    __asm__ volatile("fnstcw %0" : "=m"(incoming));
    puts("LIGHTMAP_OBSERVER_VERSION=1 CPU=I486 RENDERING=NONE");
    if (argc == 2 && !strcmp(argv[1], "--negative-oracle")) {
        static const unsigned wrong[] = {0};
        if (!freopen("NEGERR.TXT", "w", stderr) || setvbuf(stderr, NULL, _IONBF, 0)) return 2;
        puts("LIGHTMAP_NEGATIVE=ARMED");
        if (fflush(stdout)) return 2;
        case_name = "negative-oracle";
        reset(1,1,1,0,0,0);
        blocklights[0] = 0;
#ifdef NQ_LIGHTMAP_ASM_LEAVES
        R_BuildLightMapNormalize_asm486(blocklights,1);
#else
        R_BuildLightMapNormalize_C(blocklights,1);
#endif
        verify(wrong,1);
        puts("LIGHTMAP_NEGATIVE=UNEXPECTED_SUCCESS");
        return 0;
    }
    if (argc != 1) return 2;
    if (!freopen("LIGHTERR.TXT", "w", stderr) || setvbuf(stderr, NULL, _IONBF, 0)) return 2;
    puts("LIGHTMAP_LAYOUT POINTERS=32 SURFACE=64 DRAWSURF=44 PASS");
    for (pc = 0; pc < 3; ++pc) for (rc = 0; rc < 4; ++rc) {
        int result;
#ifdef NQ_LIGHTMAP_ABI
        unsigned matrix_checks;
#endif
        active = (unsigned short)((incoming & ~0xf00U) | (pc_bits[pc] << 8) | (rc << 10));
        __asm__ volatile("fldcw %0" : : "m"(active));
        checks = 0;
        result = lightmap_case_main();
#ifdef NQ_LIGHTMAP_ABI
        matrix_checks = checks;
        case_name = "abi-controls";
        lm_abi_controls();
        lm_abi_calls = 0;
        lm_abi_cases();
        REQUIRE(lm_abi_calls == 74 && checks == matrix_checks+74,"ABI invocation/check count mismatch");
        checks = matrix_checks;
#endif
        __asm__ volatile("fnstcw %0" : "=m"(after));
        __asm__ volatile("fldcw %0" : : "m"(incoming));
        case_name = "control-word";
        REQUIRE(result == 0 && checks == 322 && after == active,"case result or control word changed");
        total += checks;
        printf("LIGHTMAP_CASE PATH=%s PC=%u RC=%u CHECKS=322 PASS\n",LM_PATH,pc == 0 ? 24U : pc == 1 ? 53U : 64U,rc);
#ifdef NQ_LIGHTMAP_ABI
        printf("LIGHTMAP_ABI PATH=%s PC=%u RC=%u CALLS=74 CONTROLS=9 PASS\n",LM_PATH,pc == 0 ? 24U : pc == 1 ? 53U : 64U,rc);
#endif
    }
    __asm__ volatile("fnstcw %0" : "=m"(after));
    REQUIRE(after == incoming && total == 3864,"incoming control word or total mismatch");
    puts("LIGHTMAP_DOS=PASS PATH=" LM_PATH " CHECKS=3864"
#ifdef NQ_LIGHTMAP_ABI
        " ABI_CALLS=888 ABI_CONTROLS=108"
#endif
        " CW=RESTORED");
    return 0;
}
