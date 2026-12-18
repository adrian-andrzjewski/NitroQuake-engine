/* SPDX-License-Identifier: GPL-2.0-or-later
 * Private, single-threaded DOS observer. Never linked into a game product.
 */
.arch i486
.arch .387
.code32
.data
.p2align 2
lm_call_sp:
    .long 0
.text
.p2align 3
.globl _NQ_LightmapCall
/* unsigned NQ_LightmapCall(void (*target)(void), const unsigned args[9], unsigned *value);
 * Always reserve nine cdecl argument words. Extra words are caller-owned.
 * The 60-byte area keeps the pre-call stack 16-byte aligned when entered
 * through the configured DJGPP C ABI. Absolute recovery is test-only and
 * deliberately nonreentrant, including callbacks into this observer.
 */
_NQ_LightmapCall:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    subl $60, %esp
    movl %esp, lm_call_sp
    movl 80(%esp), %eax
    movl %eax, 40(%esp)
    movl 84(%esp), %esi
    movl %esp, %edi
    movl $9, %ecx
    cld
    rep movsl
    movl $0x56789abc, 36(%esp)
    movl $0x6789abcd, 56(%esp)
    fnstcw 48(%esp)
    fnstsw 50(%esp)
    movl $0x12345678, %ebx
    movl $0x23456789, %esi
    movl $0x3456789a, %edi
    movl $0x456789ab, %ebp
    call *40(%esp)
    movl %eax, %edx
    xorl %eax, %eax
    cmpl $0x12345678, %ebx
    je lm_check_esi
    orl $1, %eax
lm_check_esi:
    cmpl $0x23456789, %esi
    je lm_check_edi
    orl $2, %eax
lm_check_edi:
    cmpl $0x3456789a, %edi
    je lm_check_ebp
    orl $4, %eax
lm_check_ebp:
    cmpl $0x456789ab, %ebp
    je lm_check_esp
    orl $8, %eax
lm_check_esp:
    cmpl lm_call_sp, %esp
    je lm_restore_sp
    orl $16, %eax
lm_restore_sp:
    movl lm_call_sp, %esp
    pushfl
    popl %ecx
    cld
    testl $0x400, %ecx
    jz lm_check_cw
    orl $32, %eax
lm_check_cw:
    fnstcw 52(%esp)
    fnstsw 54(%esp)
    movzwl 48(%esp), %ecx
    cmpw 52(%esp), %cx
    je lm_check_top
    orl $64, %eax
lm_check_top:
    movzwl 50(%esp), %ecx
    xorw 54(%esp), %cx
    testw $0x3800, %cx
    jz lm_check_guard
    orl $128, %eax
lm_check_guard:
    cmpl $0x56789abc, 36(%esp)
    jne lm_bad_guard
    cmpl $0x6789abcd, 56(%esp)
    je lm_return
lm_bad_guard:
    orl $256, %eax
lm_return:
    /* Return the callee's integer result via a separate output, preserving
     * its unspecified value for void targets without interpreting it.
     */
    movl 88(%esp), %ecx
    movl %edx, (%ecx)
    fldcw 48(%esp)
    addl $60, %esp
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

/* Deliberate independent one-bit violations; only the observer calls these. */
.globl _NQ_LmBadEBX, _NQ_LmBadESI, _NQ_LmBadEDI, _NQ_LmBadEBP
.globl _NQ_LmBadESP, _NQ_LmBadDF, _NQ_LmBadCW, _NQ_LmBadTOP, _NQ_LmBadGuard
_NQ_LmBadEBX:
    xorl %ebx, %ebx
    ret
_NQ_LmBadESI:
    xorl %esi, %esi
    ret
_NQ_LmBadEDI:
    xorl %edi, %edi
    ret
_NQ_LmBadEBP:
    xorl %ebp, %ebp
    ret
_NQ_LmBadESP:
    popl %eax
    subl $4, %esp
    jmp *%eax
_NQ_LmBadDF:
    std
    ret
_NQ_LmBadCW:
    subl $4, %esp
    fnstcw (%esp)
    xorw $0x400, (%esp)
    fldcw (%esp)
    addl $4, %esp
    ret
_NQ_LmBadTOP:
    fld1
    ret
_NQ_LmBadGuard:
    movl $0, 40(%esp)
    ret
