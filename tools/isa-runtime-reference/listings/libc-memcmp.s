	.file	"memcmp.c"
	.section .text
	.p2align 4,,15
	.globl	_memcmp
_memcmp:
LFB0:
	.cfi_startproc
	pushl	%esi
	.cfi_def_cfa_offset 8
	.cfi_offset 6, -8
	pushl	%ebx
	.cfi_def_cfa_offset 12
	.cfi_offset 3, -12
	movl	20(%esp), %edx
	xorl	%eax, %eax
	testl	%edx, %edx
	je	L2
	movl	16(%esp), %esi
	movl	12(%esp), %ecx
	.p2align 4,,7
L4:
	movb	(%ecx), %al
	movb	(%esi), %bl
	incl	%ecx
	incl	%esi
	cmpb	%bl, %al
	jne	L10
	decl	%edx
	jne	L4
	xorl	%eax, %eax
L2:
	popl	%ebx
	.cfi_remember_state
	.cfi_restore 3
	.cfi_def_cfa_offset 8
	popl	%esi
	.cfi_restore 6
	.cfi_def_cfa_offset 4
	ret
	.p2align 4,,7
L10:
	.cfi_restore_state
	andl	$255, %ebx
	andl	$255, %eax
	subl	%ebx, %eax
	popl	%ebx
	.cfi_restore 3
	.cfi_def_cfa_offset 8
	popl	%esi
	.cfi_restore 6
	.cfi_def_cfa_offset 4
	ret
	.cfi_endproc
LFE0:
	.ident	"GCC: (GNU) 4.7.4"
