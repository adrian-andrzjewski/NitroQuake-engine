/* SPDX-License-Identifier: GPL-2.0-or-later
 * Included after the typed lighting fixture, only for the explicit ABI variant.
 */
unsigned NQ_LightmapCall(void (*target)(void), const unsigned args[9], unsigned *value);
void NQ_LmBadEBX(void), NQ_LmBadESI(void), NQ_LmBadEDI(void), NQ_LmBadEBP(void);
void NQ_LmBadESP(void), NQ_LmBadDF(void), NQ_LmBadCW(void), NQ_LmBadTOP(void), NQ_LmBadGuard(void);
typedef char lm_abi_code_pointer32[(sizeof(void (*)(void)) == 4) ? 1 : -1];
typedef char lm_abi_float32[(sizeof(float) == 4 && sizeof(unsigned) == 4) ? 1 : -1];

static unsigned lm_abi_calls;

static unsigned lm_abi_invoke(void (*target)(void), const unsigned args[9])
{
    unsigned value, mask = NQ_LightmapCall(target,args,&value);
    if (mask) fprintf(stderr,"%s: ABI mask %u\n",case_name,mask);
    REQUIRE(mask == 0,"callee register/stack/DF/CW/TOP/guard failure");
    ++lm_abi_calls;
    return value;
}

static void lm_abi_controls(void)
{
    static void (*const bad[])(void) = {NQ_LmBadEBX,NQ_LmBadESI,NQ_LmBadEDI,NQ_LmBadEBP,
        NQ_LmBadESP,NQ_LmBadDF,NQ_LmBadCW,NQ_LmBadTOP,NQ_LmBadGuard};
    static const unsigned args[9] = {0};
    unsigned i,value;
    case_name = "abi-controls";
    for (i = 0; i < sizeof(bad)/sizeof(bad[0]); ++i) {
        unsigned mask = NQ_LightmapCall(bad[i],args,&value);
        /* The TOP fault deliberately pushes one private value. General
         * recovery of an arbitrary corrupted x87 stack is not claimed.
         */
        if (i == 7) __asm__ volatile("fstp %%st(0)" : : : "st");
        REQUIRE(mask == (1U << i),"ABI negative did not produce its exact bit");
    }
}

#ifdef NQ_LIGHTMAP_ASM_LEAVES
#define LM_ABI_NORMALIZE R_BuildLightMapNormalize_asm486
#define LM_ABI_FUSED R_BuildLightMapFusedNoDlights_asm486
#define LM_ABI_SAMPLES R_AddDynamicLightSamples_asm486
#else
#define LM_ABI_NORMALIZE R_BuildLightMapNormalize_C
#define LM_ABI_FUSED R_BuildLightMapFusedNoDlights_C
#define LM_ABI_SAMPLES R_AddDynamicLightSamples_C
#endif
#include "lightmap-abi-cases.h"
