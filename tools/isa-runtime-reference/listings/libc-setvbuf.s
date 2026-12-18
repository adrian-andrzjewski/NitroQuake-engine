	.file	"setvbuf.c"
	.section .text
	.p2align 4,,15
	.globl	_setvbuf
_setvbuf:
LFB8:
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
	movl	48(%esp), %ebx
	movl	52(%esp), %edi
	movl	56(%esp), %esi
	testl	%ebx, %ebx
	je	L34
	movl	%ebx, (%esp)
	call	_fflush
	cmpl	$2, %esi
	je	L12
	cmpl	$4, %esi
	je	L4
	cmpl	$1, %esi
	je	L4
L34:
	addl	$28, %esp
	.cfi_remember_state
	.cfi_def_cfa_offset 20
	orl	$-1, %eax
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
L4:
	.cfi_restore_state
	movl	60(%esp), %eax
	testl	%eax, %eax
	je	L34
	xorl	%ebp, %ebp
	testl	%edi, %edi
	je	L38
L7:
	movl	60(%esp), %eax
	movl	%eax, 28(%ebx)
L5:
	movl	8(%ebx), %ecx
	movl	16(%ebx), %eax
	testl	%ecx, %ecx
	je	L8
	testb	$32, %al
	jne	L39
L8:
	andl	$-4104, %eax
	movl	$0, (%ebx)
	orl	%esi, %eax
	cmpl	$2, %esi
	movl	%eax, 16(%ebx)
	je	L9
	testl	%ebp, %ebp
	je	L10
	orl	$32, %eax
	movl	%eax, 16(%ebx)
L10:
	movl	60(%esp), %eax
	movl	%edi, 8(%ebx)
	movl	%eax, 12(%ebx)
	movl	%edi, 4(%ebx)
	addl	$28, %esp
	.cfi_remember_state
	.cfi_def_cfa_offset 20
	xorl	%eax, %eax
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
L12:
	.cfi_restore_state
	xorl	%ebp, %ebp
	jmp	L5
	.p2align 4,,7
L9:
	movl	$0, 8(%ebx)
	movl	$0, 12(%ebx)
	addl	$28, %esp
	.cfi_remember_state
	.cfi_def_cfa_offset 20
	xorl	%eax, %eax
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
L39:
	.cfi_restore_state
	movl	%ecx, (%esp)
	call	_free
	movl	16(%ebx), %eax
	jmp	L8
	.p2align 4,,7
L38:
	movl	60(%esp), %eax
	movl	%eax, (%esp)
	call	_malloc
	movl	%eax, %edi
	testl	%eax, %eax
	je	L34
	movw	$1, %bp
	jmp	L7
	.cfi_endproc
LFE8:
	.ident	"GCC: (GNU) 4.7.4"
