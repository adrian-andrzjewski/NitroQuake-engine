/*
Copyright (C) 1996-1997 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
/* NitroQuake modifications: see Git history for dates and details (notice: 2026-11-18). */
/* Shared existing leaf marking; extracted without arithmetic/ABI changes (2026-11-20). */
.text
.p2align 3
/* R_MarkLeaves: Mark visible leaves and parent chains once per changed view leaf; preserve early termination at an already marked node.
 * Callee registers used: %ebp, %ebx, %edi, %esi.
 * Stack reservations (bytes; includes call argument areas): 20.
 * Each return restores its entry ESP and all saved callee registers. */
	.globl	_R_MarkLeaves
_R_MarkLeaves:
/* src/renderer/r_main.c:499: 	if (r_oldviewleaf == r_viewleaf) */
	movl	_r_viewleaf, %eax	# r_viewleaf, r_viewleaf.64_2
/* src/renderer/r_main.c:499: 	if (r_oldviewleaf == r_viewleaf) */
	cmpl	%eax, _r_oldviewleaf	# r_viewleaf.64_2, r_oldviewleaf
	je	L71	#,
/* src/renderer/r_main.c:494: { */
	pushl	%ebp	#
	pushl	%edi	#
	pushl	%esi	#
	pushl	%ebx	#
	subl	$20, %esp	#,
/* src/renderer/r_main.c:502: 	r_visframecount++; */
	incl	_r_visframecount	# r_visframecount
/* src/renderer/r_main.c:503: 	r_oldviewleaf = r_viewleaf; */
	movl	%eax, _r_oldviewleaf	# r_viewleaf.64_2, r_oldviewleaf
/* src/renderer/r_main.c:505: 	vis = Mod_LeafPVS (r_viewleaf, cl.worldmodel); */
	movl	_cl+2692, %edx	# cl.worldmodel,
	pushl	%edx	#
	pushl	%eax	# r_viewleaf.64_2
	call	_Mod_LeafPVS	#
	movl	%eax, %ebx	# tmp123, vis
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	movl	_cl+2692, %esi	# cl.worldmodel, _41
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	movl	136(%esi), %edi	# _38->numleafs, prephitmp_59
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	addl	$16, %esp	#,
	testl	%edi, %edi	# prephitmp_59
	jle	L58	#,
/* src/renderer/r_main.c:514: 				if (node->visframe == r_visframecount) */
	movl	_r_visframecount, %edx	# r_visframecount, r_visframecount.69_19
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	xorl	%eax, %eax	# i
	jmp	L64	#
	.p2align 4
	.p2align 3
L75:
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	movl	%ecx, %eax	# i, i
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	cmpl	%edi, %ecx	# prephitmp_59, i
	jge	L58	#,
L64:
/* src/renderer/r_main.c:509: 		if (vis[i>>3] & (1<<(i&7))) */
	movl	%eax, %ecx	# i, tmp108
	sarl	$3, %ecx	#, tmp108
/* src/renderer/r_main.c:509: 		if (vis[i>>3] & (1<<(i&7))) */
	movzbl	(%ebx,%ecx), %ebp	# *_8, *_8
	andl	$255, %ebp	#, *_8
/* src/renderer/r_main.c:509: 		if (vis[i>>3] & (1<<(i&7))) */
	movl	%eax, %ecx	# i, tmp111
	andl	$7, %ecx	#, tmp111
/* src/renderer/r_main.c:509: 		if (vis[i>>3] & (1<<(i&7))) */
	sarl	%cl, %ebp	# tmp111, tmp112
/* src/renderer/r_main.c:511: 			node = (mnode_t *)&cl.worldmodel->leafs[i+1]; */
	leal	1(%eax), %ecx	#, i
/* src/renderer/r_main.c:509: 		if (vis[i>>3] & (1<<(i&7))) */
	andl	$1, %ebp	#, tmp112
	je	L75	#,
/* src/renderer/r_main.c:511: 			node = (mnode_t *)&cl.worldmodel->leafs[i+1]; */
	leal	2(%eax,%eax), %edi	#, tmp116
	leal	1(%eax,%edi), %eax	#, tmp117
	sall	$4, %eax	#, tmp118
/* src/renderer/r_main.c:511: 			node = (mnode_t *)&cl.worldmodel->leafs[i+1]; */
	addl	140(%esi), %eax	# _41->leafs, node
	jmp	L63	#
	.p2align 4
	.p2align 3
L62:
/* src/renderer/r_main.c:516: 				node->visframe = r_visframecount; */
	movl	%edx, 4(%eax)	# r_visframecount.69_19, node_22->visframe
/* src/renderer/r_main.c:517: 				node = node->parent; */
	movl	20(%eax), %eax	# node_22->parent, node
/* src/renderer/r_main.c:518: 			} while (node); */
	testl	%eax, %eax	# node
	je	L74	#,
L63:
/* src/renderer/r_main.c:514: 				if (node->visframe == r_visframecount) */
	cmpl	%edx, 4(%eax)	# r_visframecount.69_19, node_22->visframe
	jne	L62	#,
L74:
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	movl	_cl+2692, %esi	# cl.worldmodel, _41
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	movl	136(%esi), %edi	#, prephitmp_59
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	movl	%ecx, %eax	# i, i
/* src/renderer/r_main.c:507: 	for (i=0 ; i<cl.worldmodel->numleafs ; i++) */
	cmpl	%edi, %ecx	# prephitmp_59, i
	jl	L64	#,
L58:
/* src/renderer/r_main.c:521: } */
	addl	$12, %esp	#,
	popl	%ebx	#
	popl	%esi	#
	popl	%edi	#
	popl	%ebp	#
	ret
	.p2align 4
	.p2align 3
L71:
	ret
	.p2align 3
