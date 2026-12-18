 .file "D:\\Project\\NitroQuake\\quake\\tools\\isa-runtime-reference\\primary\\djgpp\\src\\libc\\dpmi\\api\\d0001.S"
 .comm ___dpmi_error,2
 .text
 .globl ___dpmi_free_ldt_descriptor; ___dpmi_free_ldt_descriptor:
 pushl %ebp; movl %esp,%ebp; pushl %ebx;
 movl 8(%ebp), %ebx
 movw $(0x0001),%ax; int $0x31; jnc L_noerror; movw %ax,___dpmi_error; movl $-1,%eax; jmp L_leave; L_noerror:
 xorl %eax,%eax
 L_leave: popl %ebx; movl %ebp,%esp; popl %ebp; ret
