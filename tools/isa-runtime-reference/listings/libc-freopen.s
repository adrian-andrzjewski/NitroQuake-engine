	.file	"freopen.c"
	.section .text
	.p2align 4,,15
	.globl	_freopen
_freopen:
LFB13:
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
	subl	$44, %esp
	.cfi_def_cfa_offset 64
	movl	68(%esp), %ebp
	movl	64(%esp), %esi
	movl	72(%esp), %ebx
	testl	%ebp, %ebp
	je	L42
	testl	%esi, %esi
	je	L42
	testl	%ebx, %ebx
	je	L42
	movb	1(%ebp), %al
	cmpb	$43, %al
	je	L22
	xorl	%edi, %edi
	testb	%al, %al
	jne	L45
L6:
	movl	20(%ebx), %eax
	movl	%ebx, (%esp)
	movl	%eax, 28(%esp)
	call	_fclose
	movb	0(%ebp), %al
	cmpb	$114, %al
	je	L8
	cmpb	$119, %al
	je	L9
	cmpb	$97, %al
	je	L46
L42:
	xorl	%ebx, %ebx
L32:
	addl	$44, %esp
	.cfi_remember_state
	.cfi_def_cfa_offset 20
	movl	%ebx, %eax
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
L45:
	.cfi_restore_state
	cmpb	$43, 2(%ebp)
	sete	%al
	andl	$255, %eax
	movl	%eax, %edi
	jmp	L6
	.p2align 4,,7
L9:
	cmpl	$1, %edi
	sbbl	%ecx, %ecx
	addl	$2306, %ecx
L10:
	movb	1(%ebp), %al
	cmpb	$43, %al
	je	L47
L11:
	cmpb	$116, %al
	je	L48
L12:
	cmpb	$98, %al
	je	L49
	movl	__fmode, %eax
	andl	$12, %eax
	orl	%ecx, %eax
L13:
	movl	%esi, (%esp)
	movl	$438, 8(%esp)
	movl	%eax, 4(%esp)
	call	___open
	movl	%eax, %esi
	testl	%eax, %eax
	js	L42
	cmpl	28(%esp), %eax
	jne	L50
L15:
	movl	$0, (%ebx)
	movl	%esi, 20(%ebx)
	movl	$0, 12(%ebx)
	testl	%edi, %edi
	je	L16
	movl	$512, 16(%ebx)
L17:
	cmpb	$97, 0(%ebp)
	je	L51
L19:
	movl	___fd_properties, %eax
	movl	$0, 4(%ebx)
	movl	$0, 8(%ebx)
	testl	%eax, %eax
	je	L32
	movl	(%eax,%esi,4), %eax
	testl	%eax, %eax
	je	L32
	testb	$32, 8(%eax)
	je	L32
	movl	16(%ebx), %eax
	andl	$-537, %eax
	orl	$64, %eax
	movl	%eax, 16(%ebx)
	addl	$44, %esp
	.cfi_remember_state
	.cfi_def_cfa_offset 20
	movl	%ebx, %eax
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
L46:
	.cfi_restore_state
	cmpl	$1, %edi
	movb	1(%ebp), %al
	sbbl	%ecx, %ecx
	addl	$4354, %ecx
	cmpb	$43, %al
	jne	L11
L47:
	movb	2(%ebp), %al
	cmpb	$116, %al
	jne	L12
L48:
	movl	%ecx, %eax
	orl	$8, %eax
	jmp	L13
	.p2align 4,,7
L16:
	cmpb	$114, 0(%ebp)
	setne	%al
	andl	$255, %eax
	leal	8(,%eax,8), %eax
	movl	%eax, 16(%ebx)
	jmp	L17
	.p2align 4,,7
L22:
	movl	$1, %edi
	jmp	L6
	.p2align 4,,7
L8:
	movl	%edi, %ecx
	negl	%ecx
	andl	$2, %ecx
	jmp	L10
	.p2align 4,,7
L50:
	movl	28(%esp), %eax
	subl	$0, %eax
	js	L15
	movl	28(%esp), %eax
	movl	%esi, (%esp)
	movl	%eax, 4(%esp)
	call	___dup2
	movl	%esi, (%esp)
	call	__close
	movl	28(%esp), %esi
	jmp	L15
	.p2align 4,,7
L49:
	movl	%ecx, %eax
	orl	$4, %eax
	jmp	L13
	.p2align 4,,7
L51:
	movl	$2, 12(%esp)
	movl	$0, 4(%esp)
	movl	$0, 8(%esp)
	movl	%esi, (%esp)
	call	___llseek
	jmp	L19
	.cfi_endproc
LFE13:
	.ident	"GCC: (GNU) 4.7.4"
