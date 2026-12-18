/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party host test declarations for the DJGPP calls exercised here.
 * Not a DOS runtime or replacement shipping header.
 */
#include <stdint.h>
typedef union {
    struct { uint32_t edi, esi, ebp, reserved, ebx, edx, ecx, eax; } d;
    struct {
        uint16_t di, di_hi, si, si_hi, bp, bp_hi, res, res_hi;
        uint16_t bx, bx_hi, dx, dx_hi, cx, cx_hi, ax, ax_hi;
        uint16_t flags, es, ds, fs, gs, ip, cs, sp, ss;
    } x;
    struct {
        uint8_t prefix[16];
        uint8_t bl, bh, b2, b3, dl, dh, d2, d3, cl, ch, c2, c3, al, ah, a2, a3;
    } h;
} __dpmi_regs;
typedef struct { unsigned long handle, size, address; } __dpmi_meminfo;
int __dpmi_int(int interrupt, __dpmi_regs *registers);
int __dpmi_physical_address_mapping(__dpmi_meminfo *mapping);
int __dpmi_free_physical_address_mapping(__dpmi_meminfo *mapping);
int __dpmi_allocate_ldt_descriptors(int count);
int __dpmi_free_ldt_descriptor(int selector);
int __dpmi_set_segment_base_address(int selector, unsigned long address);
int __dpmi_set_segment_limit(int selector, unsigned long limit);
