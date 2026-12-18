	.file	"assert.c"
	.section .text
	.p2align 2
LC0:
	.ascii "Assertion failed at %s line %d\0"
LC1:
	.ascii ", function %s\0"
LC2:
	.ascii ": %s\12\0"
	.p2align 4,,15
	.globl	___dj_assert
___dj_assert:
LFB0:
	.cfi_startproc
	pushl	%ebx
	.cfi_def_cfa_offset 8
	.cfi_offset 3, -8
	subl	$24, %esp
	.cfi_def_cfa_offset 32
	movl	40(%esp), %eax
	movl	44(%esp), %ebx
	movl	%eax, 12(%esp)
	movl	36(%esp), %eax
	movl	%eax, 8(%esp)
	movl	$LC0, 4(%esp)
	movl	$___dj_stderr, (%esp)
	call	_fprintf
	testl	%ebx, %ebx
	je	L2
	movl	%ebx, 8(%esp)
	movl	$LC1, 4(%esp)
	movl	$___dj_stderr, (%esp)
	call	_fprintf
L2:
	movl	32(%esp), %eax
	movl	$LC2, 4(%esp)
	movl	%eax, 8(%esp)
	movl	$___dj_stderr, (%esp)
	call	_fprintf
	movl	$288, (%esp)
	call	_raise
	movl	$1, (%esp)
	call	_exit
	.cfi_endproc
LFE0:
	.ident	"GCC: (GNU) 4.7.4"
