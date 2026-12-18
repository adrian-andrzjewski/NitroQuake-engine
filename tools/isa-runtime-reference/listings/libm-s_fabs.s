	.file	"s_fabs.c"
	.section .text
	.p2align 4,,15
	.globl	_fabs
_fabs:
LFB0:
	.cfi_startproc
	subl	$12, %esp
	.cfi_def_cfa_offset 16
	movl	20(%esp), %edx
	movl	16(%esp), %eax
	andl	$2147483647, %edx
	movl	%eax, (%esp)
	movl	%edx, 4(%esp)
	fldl	(%esp)
	addl	$12, %esp
	.cfi_def_cfa_offset 4
	ret
	.cfi_endproc
LFE0:
	.ident	"GCC: (GNU) 4.7.4"
