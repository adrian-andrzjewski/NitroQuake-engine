/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef R_NATIVE_SST_SERVICES_H
#define R_NATIVE_SST_SERVICES_H
void RNB_ServicesBegin(void);
/* Release an active/partially acquired LFB borrow before stopping the GPU.
 * Admitted after sticky errors. A failed restore retains the borrow for retry. */
int RNB_ServicesRelease(void);
#endif
