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
/* NitroQuake 2026-11-20: extracted from r_part.c with a direct presentation
 * binding. List, update, arithmetic and profiling order are preserved. */

/* Shared C statement template; intentionally no include guard.
 * Requires the engine particle/ramp globals and the wrapper's p/link/i,
 * time/frametime, time1/time2/time3, grav and dvel locals. Presentation sees
 * each live particle BEFORE its update. It must not mutate list ownership,
 * simulation fields, frame-profiling state or the x87 environment.
 * Define R_PARTICLE_PRESENT(p) to a direct backend presentation operation.
 * Projection, frame bracketing and update-factor setup belong to the wrapper.
 * Do not move this into a global update-all/draw-all schedule.
 */
#ifndef R_PARTICLE_PRESENT
#error R_PARTICLE_PRESENT must be bound by the traversal owner
#endif

	link = &active_particles;
	while ((p = *link) != NULL)
	{
		if (p->die < time)
		{
			*link = p->next;
			p->next = free_particles;
			free_particles = p;
			continue;
		}

#ifdef PROFILE486
		if (bench486_profile_frame_active)
		{
			bench486_particle_count++;
			if (p->type == pt_grav)
				bench486_gib_trail_particles++;
		}
#endif
		R_PARTICLE_PRESENT (p);
		/* Gib trails have zero horizontal velocity.  Avoid two zero-valued
		   multiply/adds for every live blood particle on 486-class CPUs. */
#ifdef ASM486_GIB_TRAIL_SKIP_ZERO_XY
		if (p->type == pt_grav)
		{
			p->org[2] += p->vel[2]*frametime;
#ifdef QUAKE2
			p->vel[2] -= grav * 20;
#else
			p->vel[2] -= grav;
#endif
			link = &p->next;
			continue;
		}
#endif

		p->org[0] += p->vel[0]*frametime;
		p->org[1] += p->vel[1]*frametime;
		p->org[2] += p->vel[2]*frametime;

		switch (p->type)
		{
		case pt_static:
			break;
		case pt_fire:
			p->ramp += time1;
			if (p->ramp >= 6)
				p->die = -1;
			else
				p->color = ramp3[(int)p->ramp];
			p->vel[2] += grav;
			break;

		case pt_explode:
			p->ramp += time2;
			if (p->ramp >=8)
				p->die = -1;
			else
				p->color = ramp1[(int)p->ramp];
			for (i=0 ; i<3 ; i++)
				p->vel[i] += p->vel[i]*dvel;
			p->vel[2] -= grav;
			break;

		case pt_explode2:
			p->ramp += time3;
			if (p->ramp >=8)
				p->die = -1;
			else
				p->color = ramp2[(int)p->ramp];
			for (i=0 ; i<3 ; i++)
				p->vel[i] -= p->vel[i]*frametime;
			p->vel[2] -= grav;
			break;

		case pt_blob:
			for (i=0 ; i<3 ; i++)
				p->vel[i] += p->vel[i]*dvel;
			p->vel[2] -= grav;
			break;

		case pt_blob2:
			for (i=0 ; i<2 ; i++)
				p->vel[i] -= p->vel[i]*dvel;
			p->vel[2] -= grav;
			break;

		case pt_grav:
#ifdef QUAKE2
			p->vel[2] -= grav * 20;
			break;
#endif
		case pt_slowgrav:
			p->vel[2] -= grav;
			break;
		}
		link = &p->next;
	}
