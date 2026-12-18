/* SPDX-License-Identifier: GPL-2.0-or-later
 * Explicit engine LFB borrow adapter over an already owned DPMI mapping.
 * DJGPP documents nearptr_enable and subtraction of __djgpp_base_address for
 * mapped linear regions. No new mapping or selector is acquired here.
 */
#include "nq_sst_dos.h"
#include <go32.h>
#include <sys/nearptr.h>

nq_sst_dos_result_t NQ_SST_DOS_LFBPointer(nq_sst_dos_t *d, void **output)
{
    uint32_t offset;
    if (!d || !output || d->state != NQ_SST_DOS_OPEN || !d->mapped || d->selector <= 0 ||
        d->aperture != NQ_SST_DOS_GRAPHICS_APERTURE ||
        d->mapped_bytes != NQ_SST_DOS_APERTURE_BYTES ||
        d->linear > UINT32_MAX - (NQ_SST_DOS_APERTURE_BYTES - 1U)) return NQ_SST_DOS_INVALID;
    if (!__djgpp_nearptr_enable()) return NQ_SST_DOS_SELECTOR_ERROR;
    offset = d->linear + NQ_SST_DOS_LFB_BASE - (uint32_t)__djgpp_base_address;
    if (!offset || offset > UINT32_MAX - (NQ_SST_DOS_LFB_BYTES - 1U)) return NQ_SST_DOS_INVALID;
    *output = (void *)(uintptr_t)offset;
    return NQ_SST_DOS_OK;
}
