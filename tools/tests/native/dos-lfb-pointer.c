/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "nq_sst_dos.h"
#include <assert.h>
#include <stdio.h>
unsigned long __djgpp_base_address;
static int enabled, calls;
int __djgpp_nearptr_enable(void) { ++calls; return enabled; }
int main(void)
{
    nq_sst_dos_t d = {0}; void *out = (void*)1;
    d.state = NQ_SST_DOS_OPEN; d.mapped = 1; d.selector = 0x87;
    d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE; d.mapped_bytes = 0x1000000; d.linear = 0x10000000;
    enabled = 1; __djgpp_base_address = 0x500000;
    assert(!NQ_SST_DOS_LFBPointer(&d,&out) && (uintptr_t)out == 0xff00000 && calls == 1);
    __djgpp_base_address = 0x600000;
    assert(!NQ_SST_DOS_LFBPointer(&d,&out) && (uintptr_t)out == 0xfe00000);
    enabled = 0; out = (void*)1;
    assert(NQ_SST_DOS_LFBPointer(&d,&out) == NQ_SST_DOS_SELECTOR_ERROR && out == (void*)1);
    enabled = 1; d.state = NQ_SST_DOS_PARKED; calls = 0;
    assert(NQ_SST_DOS_LFBPointer(&d,&out) && !calls && out == (void*)1);
    d.state = NQ_SST_DOS_OPEN; d.linear = 0xff000001;
    assert(NQ_SST_DOS_LFBPointer(&d,&out) && !calls);
    d.linear = 0x10000000; __djgpp_base_address = 0x10400000;
    assert(NQ_SST_DOS_LFBPointer(&d,&out) && out == (void*)1);
    __djgpp_base_address = 0x10400010;
    assert(NQ_SST_DOS_LFBPointer(&d,&out) && out == (void*)1);
    puts("DOS LFB pointer host PASS: explicit nearptr, refreshed DS base, bounded window and unchanged-output failures");
    return 0;
}
