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
/* NitroQuake 2026-11-20: extracted from asm486_particles.s with a direct
 * compile-time presentation instruction; original traversal order retained. */

/* Shared assembly statement template; intentionally no include guard.
 * Instantiate once per translation unit (local .Lparticle_* labels).
 * Requires the wrapper's constants, globals, stack frame and .Lparticle_return:
 *   ESI = link, EBX = particle during a live iteration; EBP owns the frame.
 *   -16 time, -20 rounded dt, -24/-28/-32 time3/2/1, -36 gravity, -40 dvel,
 *   -44 integer scratch, -46 incoming CW, -48 truncating CW, -60 extended dt.
 * PROFILE486 adds the wrapper's counter pointers at +24/+28.
 * Bind R_PARTICLE_PRESENT_ASM to a direct cdecl call instruction. The pointer
 * is pushed here, consumed before stepping, and removed here. The callee must
 * preserve EBX/ESI/EDI/EBP, ESP, x87 control word/stack, particle simulation,
 * list ownership and profiling state. Do not retain a particle pointer for
 * deferred observation: its fields change immediately after presentation.
 * The wrapper owns projection, factor setup, frame bracketing and restoration.
 */
#ifndef R_PARTICLE_PRESENT_ASM
#error R_PARTICLE_PRESENT_ASM must be bound by the traversal owner
#endif

	leal	C(active_particles),%esi	// link = &active_particles
.Lparticle_loop:
	movl	(%esi),%ebx
	testl	%ebx,%ebx
	jz	.Lparticle_return

	/* C: if (p->die < time), with unordered comparisons taking the live path. */
	flds	-16(%ebp)
	fcomps	pt_die(%ebx)
	fnstsw	%ax
	sahf
	jp	.Lparticle_live
	ja	.Lparticle_remove
	jmp	.Lparticle_live

.Lparticle_remove:
	movl	pt_next(%ebx),%eax
	movl	%eax,(%esi)
	movl	C(free_particles),%eax
	movl	%eax,pt_next(%ebx)
	movl	%ebx,C(free_particles)
	jmp	.Lparticle_loop

.Lparticle_live:
#ifdef PROFILE486
	movl	24(%ebp),%eax
	addl	$1,(%eax)
	cmpb	$PT_GRAV,pt_type(%ebx)
	jne	.Lparticle_profile_done
	movl	28(%ebp),%eax
	addl	$1,(%eax)
.Lparticle_profile_done:
#endif
	pushl	%ebx
	R_PARTICLE_PRESENT_ASM
	addl	$4,%esp

	/* The optional reference optimization avoids two zero-velocity updates
	   for pt_grav blood trails. */
#ifdef ASM486_GIB_TRAIL_SKIP_ZERO_XY
	cmpb	$PT_GRAV,pt_type(%ebx)
	jne	.Lparticle_move_all
	flds	pt_vel+8(%ebx)
	fmuls	-20(%ebp)
	fadds	pt_org+8(%ebx)
	fstps	pt_org+8(%ebx)
#ifdef QUAKE2
	flds	pt_vel+8(%ebx)
	flds	-36(%ebp)
	fmuls	.Lparticle_twenty
	fsubrp	%st,%st(1)
#else
	flds	pt_vel+8(%ebx)
	fsubs	-36(%ebp)
#endif
	fstps	pt_vel+8(%ebx)
	leal	pt_next(%ebx),%esi
	jmp	.Lparticle_loop
.Lparticle_move_all:
#endif

	/* All live particles move before their type-specific velocity update. */
	flds	pt_vel(%ebx)
	fmuls	-20(%ebp)
	fadds	pt_org(%ebx)
	fstps	pt_org(%ebx)
	flds	pt_vel+4(%ebx)
	fmuls	-20(%ebp)
	fadds	pt_org+4(%ebx)
	fstps	pt_org+4(%ebx)
	flds	pt_vel+8(%ebx)
	fmuls	-20(%ebp)
	fadds	pt_org+8(%ebx)
	fstps	pt_org+8(%ebx)

	cmpb	$PT_STATIC,pt_type(%ebx)
	je	.Lparticle_next
	cmpb	$PT_FIRE,pt_type(%ebx)
	je	.Lparticle_fire
	cmpb	$PT_EXPLODE,pt_type(%ebx)
	je	.Lparticle_explode
	cmpb	$PT_EXPLODE2,pt_type(%ebx)
	je	.Lparticle_explode2
	cmpb	$PT_BLOB,pt_type(%ebx)
	je	.Lparticle_blob
	cmpb	$PT_BLOB2,pt_type(%ebx)
	je	.Lparticle_blob2
	cmpb	$PT_GRAV,pt_type(%ebx)
	je	.Lparticle_grav
	cmpb	$PT_SLOWGRAV,pt_type(%ebx)
	je	.Lparticle_slowgrav
	jmp	.Lparticle_next

.Lparticle_fire:
	flds	pt_ramp(%ebx)
	fadds	-32(%ebp)
	fstps	pt_ramp(%ebx)
	flds	pt_ramp(%ebx)
	fcomps	.Lparticle_six
	fnstsw	%ax
	sahf
	jp	.Lparticle_fire_color
	jae	.Lparticle_ramp_dead
.Lparticle_fire_color:
	flds	pt_ramp(%ebx)
	fldcw	-48(%ebp)
	fistpl	-44(%ebp)
	fldcw	-46(%ebp)
	movl	-44(%ebp),%eax
	movb	C(ramp3)(,%eax,4),%al
	movb	%al,pt_color(%ebx)
	jmp	.Lparticle_fire_gravity

.Lparticle_ramp_dead:
	movl	$0xbf800000,pt_die(%ebx)
.Lparticle_fire_gravity:
	flds	pt_vel+8(%ebx)
	fadds	-36(%ebp)
	fstps	pt_vel+8(%ebx)
	jmp	.Lparticle_next

.Lparticle_explode:
	flds	pt_ramp(%ebx)
	fadds	-28(%ebp)
	fstps	pt_ramp(%ebx)
	flds	pt_ramp(%ebx)
	fcomps	.Lparticle_eight
	fnstsw	%ax
	sahf
	jp	.Lparticle_explode_color
	jae	.Lparticle_ramp_dead_explode
.Lparticle_explode_color:
	flds	pt_ramp(%ebx)
	fldcw	-48(%ebp)
	fistpl	-44(%ebp)
	fldcw	-46(%ebp)
	movl	-44(%ebp),%eax
	movb	C(ramp1)(,%eax,4),%al
	movb	%al,pt_color(%ebx)
	jmp	.Lparticle_explode_velocity
.Lparticle_ramp_dead_explode:
	movl	$0xbf800000,pt_die(%ebx)
.Lparticle_explode_velocity:
	/* GCC -ffast-math folds v += v*dvel into v *= 1+dvel. */
	flds	-40(%ebp)
	fadds	.Lparticle_one
	fld	%st(0)
	fmuls	pt_vel(%ebx)
	fstps	pt_vel(%ebx)
	fld	%st(0)
	fmuls	pt_vel+4(%ebx)
	fstps	pt_vel+4(%ebx)
	fld	%st(0)
	fmuls	pt_vel+8(%ebx)
	/* C retains the Z product in x87 precision through the gravity subtraction. */
	fsubs	-36(%ebp)
	fstps	pt_vel+8(%ebx)
	fstp	%st(0)
	jmp	.Lparticle_next

.Lparticle_explode2:
	flds	pt_ramp(%ebx)
	fadds	-24(%ebp)
	fstps	pt_ramp(%ebx)
	flds	pt_ramp(%ebx)
	fcomps	.Lparticle_eight
	fnstsw	%ax
	sahf
	jp	.Lparticle_explode2_color
	jae	.Lparticle_ramp_dead_explode2
.Lparticle_explode2_color:
	flds	pt_ramp(%ebx)
	fldcw	-48(%ebp)
	fistpl	-44(%ebp)
	fldcw	-46(%ebp)
	movl	-44(%ebp),%eax
	movb	C(ramp2)(,%eax,4),%al
	movb	%al,pt_color(%ebx)
	jmp	.Lparticle_explode2_velocity
.Lparticle_ramp_dead_explode2:
	movl	$0xbf800000,pt_die(%ebx)
.Lparticle_explode2_velocity:
	/* Match GCC's v *= 1-frametime sequence, retaining the x87 value. */
	fldt	-60(%ebp)
	fld1
	fsubp	%st,%st(1)
	fld	%st(0)
	fmuls	pt_vel(%ebx)
	fstps	pt_vel(%ebx)
	fld	%st(0)
	fmuls	pt_vel+4(%ebx)
	fstps	pt_vel+4(%ebx)
	fld	%st(0)
	fmuls	pt_vel+8(%ebx)
	/* Match C's single final store after the following gravity subtraction. */
	fsubs	-36(%ebp)
	fstps	pt_vel+8(%ebx)
	fstp	%st(0)
	jmp	.Lparticle_next

.Lparticle_blob:
	/* GCC -ffast-math folds v += v*dvel into v *= 1+dvel. */
	flds	-40(%ebp)
	fadds	.Lparticle_one
	fld	%st(0)
	fmuls	pt_vel(%ebx)
	fstps	pt_vel(%ebx)
	fld	%st(0)
	fmuls	pt_vel+4(%ebx)
	fstps	pt_vel+4(%ebx)
	fld	%st(0)
	fmuls	pt_vel+8(%ebx)
	/* C retains the Z product in x87 precision through the gravity subtraction. */
	fsubs	-36(%ebp)
	fstps	pt_vel+8(%ebx)
	fstp	%st(0)
	jmp	.Lparticle_next

.Lparticle_blob2:
	/* Match GCC's v *= 1-dvel sequence. */
	flds	-40(%ebp)
	fld1
	fsubp	%st,%st(1)
	fld	%st(0)
	fmuls	pt_vel(%ebx)
	fstps	pt_vel(%ebx)
	fld	%st(0)
	fmuls	pt_vel+4(%ebx)
	fstps	pt_vel+4(%ebx)
	fstp	%st(0)
	flds	pt_vel+8(%ebx)
	fsubs	-36(%ebp)
	fstps	pt_vel+8(%ebx)
	jmp	.Lparticle_next

.Lparticle_grav:
#ifdef QUAKE2
	flds	pt_vel+8(%ebx)
	flds	-36(%ebp)
	fmuls	.Lparticle_twenty
	fsubrp	%st,%st(1)
	fstps	pt_vel+8(%ebx)
	jmp	.Lparticle_next
#else
	jmp	.Lparticle_slowgrav
#endif
.Lparticle_slowgrav:
	flds	pt_vel+8(%ebx)
	fsubs	-36(%ebp)
	fstps	pt_vel+8(%ebx)

.Lparticle_next:
	leal	pt_next(%ebx),%esi
	jmp	.Lparticle_loop
