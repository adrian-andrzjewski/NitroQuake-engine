/* NitroQuake modifications: see Git history for dates and details (notice: 2026-11-18). */
// asm486_particles.s
// Particle update and drawing routines.

#include "asm_i386.h"
#include "renderer/d_ifacea.h"
#include "renderer/asm_draw.h"

.text

#ifdef ASM486_PARTICLE_UPDATE
	.extern C(active_particles)
	.extern C(free_particles)
	.extern C(ramp1)
	.extern C(ramp2)
	.extern C(ramp3)
	.extern C(vright)
	.extern C(vup)
	.extern C(vpn)
	.extern C(xscaleshrink)
	.extern C(yscaleshrink)
	.extern C(r_pright)
	.extern C(r_pup)
	.extern C(r_ppn)
	.extern C(D_DrawParticle)
#ifdef PROFILE486
	.extern C(bench486_profile_frame_active)
#endif

	.section .rodata
	.p2align 2
.Lparticle_five:
	.float 5.0
.Lparticle_ten:
	.float 10.0
.Lparticle_fifteen:
	.float 15.0
.Lparticle_point_zero_five:
	.double 0.05
.Lparticle_four:
	.float 4.0
.Lparticle_one:
	.float 1.0
.Lparticle_six:
	.float 6.0
.Lparticle_eight:
	.float 8.0
.Lparticle_twenty:
	.float 20.0
	.text
	.p2align 4,,15
	.globl C(R_DrawParticles_asm486)
C(R_DrawParticles_asm486):
	pushl	%ebp
	movl	%esp,%ebp
	pushl	%ebx
	pushl	%esi
	pushl	%edi
	subl	$48,%esp

	/* Keep the caller's x87 rounding mode.  Ramp-to-index casts use truncation
	   only around FISTP, then restore it before the next renderer call. */
	fnstcw	-46(%ebp)
	movzwl	-46(%ebp),%eax
	orl	$0x0c00,%eax
	movw	%ax,-48(%ebp)

	/* VectorScale/VectorCopy setup is performed on every invocation, including
	   the empty-list case, as in the C reference. */
	flds	C(vright)
	fmuls	C(xscaleshrink)
	fstps	C(r_pright)
	flds	C(vright)+4
	fmuls	C(xscaleshrink)
	fstps	C(r_pright)+4
	flds	C(vright)+8
	fmuls	C(xscaleshrink)
	fstps	C(r_pright)+8
	flds	C(vup)
	fmuls	C(yscaleshrink)
	fstps	C(r_pup)
	flds	C(vup)+4
	fmuls	C(yscaleshrink)
	fstps	C(r_pup)+4
	flds	C(vup)+8
	fmuls	C(yscaleshrink)
	fstps	C(r_pup)+8
	movl	C(vpn),%eax
	movl	%eax,C(r_ppn)
	movl	C(vpn)+4,%eax
	movl	%eax,C(r_ppn)+4
	movl	C(vpn)+8,%eax
	movl	%eax,C(r_ppn)+8

	flds	8(%ebp)
	fstps	-16(%ebp)			// time
	flds	8(%ebp)
	fsubl	12(%ebp)
	fstpt	-60(%ebp)			// retain C's x87-extended expression
	fldt	-60(%ebp)
	fstps	-20(%ebp)			// rounded frametime local used for movement
	fldt	-60(%ebp)
	fmuls	.Lparticle_fifteen
	fstps	-24(%ebp)			// time3
	fldt	-60(%ebp)
	fmuls	.Lparticle_ten
	fstps	-28(%ebp)			// time2
	fldt	-60(%ebp)
	fmuls	.Lparticle_five
	fstps	-32(%ebp)			// time1
	fldt	-60(%ebp)
	fmuls	20(%ebp)
	fmull	.Lparticle_point_zero_five
	fstps	-36(%ebp)			// grav
	fldt	-60(%ebp)
	fmuls	.Lparticle_four
	fstps	-40(%ebp)			// dvel

#define R_PARTICLE_PRESENT_ASM call C(D_DrawParticle)
#include "r_particle_walk_asm.inc"
#undef R_PARTICLE_PRESENT_ASM

.Lparticle_return:
	fldcw	-46(%ebp)
	leal	-12(%ebp),%esp
	popl	%edi
	popl	%esi
	popl	%ebx
	popl	%ebp
	ret
#endif
