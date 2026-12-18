/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private owned-provider texture identity and validated hardware binding.
 */
#ifndef R_NATIVE_SST_RESOURCES_H
#define R_NATIVE_SST_RESOURCES_H
#include <stdint.h>

typedef struct {
    uint32_t base_word, texture_mode, t_lod;
    uint32_t first_lod, last_lod;
    int uniform_lod8;
} rnb_texture_binding_t;

/* Device owner calls Begin only after mode setup and Retire only after GPU
 * shutdown. Neither manufactures a fence or exposes raw resource pointers. */
int RNB_ResourcesBegin(void);
void RNB_ResourcesRetire(void);
int RNB_TextureBinding(rnb_texture_binding_t *output);
/* Test-only fault seam used by the emulator recovery smoke. The upload fault
 * is raised after real TMU spans, then queried before device shutdown. */
int RNB_TestArmTMUUploadFailure(uint32_t after_spans);
int RNB_TestTMUUploadFailureInfo(uint32_t *spans_effected,
                                 uint32_t *offset, uint32_t *words);
#endif
