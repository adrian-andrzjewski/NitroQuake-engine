/* SPDX-License-Identifier: GPL-2.0-or-later
 * The actual shared production implementation, plus a test-only ABI observer.
 */
.arch i486
.arch .387
.code32
#include "renderer/r_visibility_mark_asm.inc"

.data
.p2align 2
vis_call_sp:
    .long 0
.text
.p2align 3
.globl _NQ_VisibilityCall
_NQ_VisibilityCall:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp), %eax
    subl $12, %esp
    movl %esp, vis_call_sp
    movl $0x12345678, %ebx
    movl $0x23456789, %esi
    movl $0x3456789a, %edi
    movl $0x456789ab, %ebp
    call *%eax
    xorl %eax, %eax
    cmpl $0x12345678, %ebx
    je vis_esi
    orl $1, %eax
vis_esi:
    cmpl $0x23456789, %esi
    je vis_edi
    orl $2, %eax
vis_edi:
    cmpl $0x3456789a, %edi
    je vis_ebp
    orl $4, %eax
vis_ebp:
    cmpl $0x456789ab, %ebp
    je vis_esp
    orl $8, %eax
vis_esp:
    cmpl vis_call_sp, %esp
    je vis_restore
    orl $16, %eax
vis_restore:
    movl vis_call_sp, %esp
    addl $12, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

/* Deliberate one-bit failures prove the observer is active. Never game code. */
.globl _NQ_VisBadEBX, _NQ_VisBadESI, _NQ_VisBadEDI, _NQ_VisBadEBP, _NQ_VisBadESP
_NQ_VisBadEBX:
    xorl %ebx, %ebx
    ret
_NQ_VisBadESI:
    xorl %esi, %esi
    ret
_NQ_VisBadEDI:
    xorl %edi, %edi
    ret
_NQ_VisBadEBP:
    xorl %ebp, %ebp
    ret
_NQ_VisBadESP:
    popl %eax
    subl $4, %esp
    jmp *%eax
