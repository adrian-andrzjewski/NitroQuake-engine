	.file	"s_ceil.c"
	.section .text
	.p2align 4,,15
	.globl	_ceil
_ceil:
LFB0:
	.cfi_startproc
	pushl	%ebp
	.cfi_def_cfa_offset 8
	.cfi_offset 5, -8
	pushl	%edi
	.cfi_def_cfa_offset 12
	.cfi_offset 7, -12
	pushl	%esi
	.cfi_def_cfa_offset 16
	.cfi_offset 6, -16
	pushl	%ebx
	.cfi_def_cfa_offset 20
	.cfi_offset 3, -20
	subl	$28, %esp
	.cfi_def_cfa_offset 48
	fldl	48(%esp)
	fstl	(%esp)
	fstl	8(%esp)
	movl	12(%esp), %edx
	movl	8(%esp), %edi
	movl	%edx, %ebx
	movl	%edx, %ebp
	sarl	$20, %ebx
	andl	$2047, %ebx
	leal	-1023(%ebx), %esi
	cmpl	$19, %esi
	jg	L2
	testl	%esi, %esi
	js	L31
	fstp	%st(0)
	movl	$1048575, %ebx
	movl	%esi, %ecx
	sarl	%cl, %ebx
	movl	%ebx, %eax
	andl	%edx, %eax
	orl	%edi, %eax
	je	L6
	fldl	(%esp)
	faddl	LC0
	fldz
	fxch	%st(1)
	fucompp
	fnstsw	%ax
	testb	$69, %ah
	jne	L5
	testl	%edx, %edx
	jle	L8
	movl	$1048576, %eax
	sarl	%cl, %eax
	addl	%eax, %ebp
L8:
	movl	%ebx, %edx
	xorl	%edi, %edi
	xorl	$-1, %edx
	andl	%ebp, %edx
L5:
	movl	%edi, (%esp)
	movl	%edx, 4(%esp)
L6:
	fldl	(%esp)
	addl	$28, %esp
	.cfi_remember_state
	.cfi_def_cfa_offset 20
	popl	%ebx
	.cfi_restore 3
	.cfi_def_cfa_offset 16
	popl	%esi
	.cfi_restore 6
	.cfi_def_cfa_offset 12
	popl	%edi
	.cfi_restore 7
	.cfi_def_cfa_offset 8
	popl	%ebp
	.cfi_restore 5
	.cfi_def_cfa_offset 4
	ret
	.p2align 4,,7
L2:
	.cfi_restore_state
	fstp	%st(0)
	cmpl	$51, %esi
	jle	L9
	cmpl	$1024, %esi
	jne	L6
	fldl	(%esp)
	fadd	%st(0), %st
	fstpl	(%esp)
	jmp	L6
	.p2align 4,,7
L9:
	movl	$-1, 20(%esp)
	leal	-1043(%ebx), %ecx
	shrl	%cl, 20(%esp)
	testl	%edi, 20(%esp)
	je	L6
	fldl	(%esp)
	faddl	LC0
	fldz
	fxch	%st(1)
	fucompp
	fnstsw	%ax
	testb	$69, %ah
	jne	L5
	testl	%edx, %edx
	jle	L29
	cmpl	$20, %esi
	je	L32
	movl	$1075, %ecx
	movl	$1, %eax
	subl	%ebx, %ecx
	sall	%cl, %eax
	addl	%edi, %eax
	jc	L33
L12:
	movl	20(%esp), %edi
	movl	%ebp, %edx
	xorl	$-1, %edi
	movl	%edx, 4(%esp)
	andl	%eax, %edi
	movl	%edi, (%esp)
	jmp	L6
	.p2align 4,,7
L31:
	fldl	LC0
	faddp	%st, %st(1)
	fldz
	fxch	%st(1)
	fucompp
	fnstsw	%ax
	testb	$69, %ah
	jne	L5
	testl	%edx, %edx
	js	L14
	movl	%edi, %eax
	orl	%edx, %eax
	je	L5
	xorl	%edi, %edi
	movl	$1072693248, %edx
	jmp	L5
	.p2align 4,,7
L32:
	incl	%ebp
L29:
	movl	8(%esp), %eax
	jmp	L12
	.p2align 4,,7
L33:
	cmpl	$-2147483648, %edi
	adcl	$0, %ebp
	jmp	L12
	.p2align 4,,7
L14:
	xorl	%edi, %edi
	movl	$-2147483648, %edx
	jmp	L5
	.cfi_endproc
LFE0:
	.p2align 3
LC0:
	.long	-2013235812
	.long	2117592124
	.ident	"GCC: (GNU) 4.7.4"
