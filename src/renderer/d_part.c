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
// d_part.c: software driver module for drawing particles

#include "common.h"
#include "bspfile.h"
#include "mathlib.h"
#include "zone.h"
#include "cvar.h"
#include "model.h"
#include "d_iface.h"
#include "renderer/d_local.h"
#include "renderer/asm_drawingdriver.h"
#ifdef NQ_NATIVE_3DFX_ENGINE
#include "renderer/r_native_frame.h"
#endif


/*
==============
D_EndParticles
==============
*/
#ifndef ASM486_DRAWING_DRIVER
void D_EndParticles (void)
{
// not used by software driver
}
#endif


/*
==============
D_StartParticles
==============
*/
#ifndef ASM486_DRAWING_DRIVER
void D_StartParticles (void)
{
// not used by software driver
}
#endif


#if !defined(__i386__)
#define D_DRAW_PARTICLE_C_NAME D_DrawParticle
#elif defined(BENCH486) || defined(ASM486_PARTICLE_DRAW_C)
#define D_DRAW_PARTICLE_C_NAME D_DrawParticle_C
#endif

#ifdef D_DRAW_PARTICLE_C_NAME
extern cvar_t developer;

/* Test-only parity trace. The native path emits its own record from the
 * Glide submitter. Require the dedicated diagnostic cvar as well as developer
 * mode so unrelated developer-enabled effects do not print every particle. */
extern cvar_t r_debug_particle_projection;

static void D_TraceSoftwareParticle (int x, int y, int width,
		int aspect_shift, float reciprocal_z, int depth_code,
		unsigned int palette_index)
{
	static int trace_frame = -1;
	static unsigned long trace_index;

	if (trace_frame != r_framecount)
	{
		trace_frame = r_framecount;
		trace_index = 0;
	}
	++trace_index;
	Con_DPrintf ("NQPARTICLE_SOFTWARE_JSON:{\"frame\":%d,\"index\":%lu,"
			"\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,"
			"\"aspectShift\":%d,\"palette\":%u,\"reciprocalZ\":%.9g,"
			"\"depthCode\":%d,\"screenRect\":[%d,%d,%d,%d]}\n",
			r_framecount, trace_index, x, y, width,
			width << aspect_shift, aspect_shift, palette_index,
			(double)reciprocal_z, depth_code, x, y,
			x + width, y + (width << aspect_shift));
}

/* Shared pre-backend trace for live-particle projection diagnosis. */
static void D_TraceParticleInput (particle_t *particle, const vec3_t local,
		const vec3_t transformed, int x, int y, int width,
		int aspect_shift, float reciprocal_z)
{
	static int trace_frame = -1;
	static unsigned long trace_index;

	if (trace_frame != r_framecount)
	{
		trace_frame = r_framecount;
		trace_index = 0;
	}
	++trace_index;
	Con_DPrintf ("NQPARTICLE_INPUT_JSON:{\"frame\":%d,\"index\":%lu,"
			"\"origin\":[%.9g,%.9g,%.9g],"
			"\"viewOrigin\":[%.9g,%.9g,%.9g],"
			"\"viewRight\":[%.9g,%.9g,%.9g],"
			"\"viewUp\":[%.9g,%.9g,%.9g],"
			"\"viewNormal\":[%.9g,%.9g,%.9g],"
			"\"local\":[%.9g,%.9g,%.9g],"
			"\"cameraSpace\":[%.9g,%.9g,%.9g],"
			"\"screen\":[%d,%d],\"width\":%d,\"height\":%d,"
			"\"aspectShift\":%d,\"palette\":%u,\"reciprocalZ\":%.9g}\n",
			r_framecount, trace_index,
			(double)particle->org[0], (double)particle->org[1],
			(double)particle->org[2],
			(double)r_origin[0], (double)r_origin[1], (double)r_origin[2],
			(double)r_pright[0], (double)r_pright[1], (double)r_pright[2],
			(double)r_pup[0], (double)r_pup[1], (double)r_pup[2],
			(double)r_ppn[0], (double)r_ppn[1], (double)r_ppn[2],
			(double)local[0], (double)local[1], (double)local[2],
			(double)transformed[0], (double)transformed[1],
			(double)transformed[2], x, y, width,
			width << aspect_shift, aspect_shift,
			(unsigned int)particle->color, (double)reciprocal_z);
}

/*
==============
D_DrawParticle_C
==============
*/
void D_DRAW_PARTICLE_C_NAME (particle_t *pparticle)
{
	vec3_t	local, transformed;
	float	zi;
	byte	*pdest;
	short	*pz;
	int		i, izi, pix, count, u, v;

// transform point
	VectorSubtract (pparticle->org, r_origin, local);

	transformed[0] = DotProduct(local, r_pright);
	transformed[1] = DotProduct(local, r_pup);
	transformed[2] = DotProduct(local, r_ppn);		

	if (transformed[2] < PARTICLE_Z_CLIP)
		return;

// project the point
// FIXME: preadjust xcenter and ycenter
	zi = 1.0 / transformed[2];
	u = (int)(xcenter + zi * transformed[0] + 0.5);
	v = (int)(ycenter - zi * transformed[1] + 0.5);

	if ((v > d_vrectbottom_particle) || 
		(u > d_vrectright_particle) ||
		(v < d_vrecty) ||
		(u < d_vrectx))
	{
		return;
	}
	pz = d_pzbuffer + (d_zwidth * v) + u;
	pdest = d_viewbuffer + d_scantable[v] + u;
	izi = (int)(zi * 0x8000);

	pix = izi >> d_pix_shift;

	if (pix < d_pix_min)
		pix = d_pix_min;
	else if (pix > d_pix_max)
		pix = d_pix_max;

	if (developer.value != 0.0f &&
		r_debug_particle_projection.value != 0.0f)
		D_TraceParticleInput (pparticle, local, transformed, u, v, pix,
				d_y_aspect_shift, zi);

#ifdef NQ_NATIVE_3DFX_ENGINE
	if (R_NativeFrameIsActive ())
	{
		(void)R_NativeFrameDrawParticle (u, v, pix, d_y_aspect_shift,
				zi, pparticle->color);
		return;
	}
#endif
	if (developer.value != 0.0f &&
		r_debug_particle_projection.value != 0.0f)
		D_TraceSoftwareParticle (u, v, pix, d_y_aspect_shift, zi, izi,
				(unsigned int)pparticle->color);

	switch (pix)
	{
	case 1:
		count = 1 << d_y_aspect_shift;

		for ( ; count ; count--, pz += d_zwidth, pdest += screenwidth)
		{
			if (pz[0] <= izi)
			{
				pz[0] = izi;
				pdest[0] = pparticle->color;
			}
		}
		break;

	case 2:
		count = 2 << d_y_aspect_shift;

		for ( ; count ; count--, pz += d_zwidth, pdest += screenwidth)
		{
			if (pz[0] <= izi)
			{
				pz[0] = izi;
				pdest[0] = pparticle->color;
			}

			if (pz[1] <= izi)
			{
				pz[1] = izi;
				pdest[1] = pparticle->color;
			}
		}
		break;

	case 3:
		count = 3 << d_y_aspect_shift;

		for ( ; count ; count--, pz += d_zwidth, pdest += screenwidth)
		{
			if (pz[0] <= izi)
			{
				pz[0] = izi;
				pdest[0] = pparticle->color;
			}

			if (pz[1] <= izi)
			{
				pz[1] = izi;
				pdest[1] = pparticle->color;
			}

			if (pz[2] <= izi)
			{
				pz[2] = izi;
				pdest[2] = pparticle->color;
			}
		}
		break;

	case 4:
		count = 4 << d_y_aspect_shift;

		for ( ; count ; count--, pz += d_zwidth, pdest += screenwidth)
		{
			if (pz[0] <= izi)
			{
				pz[0] = izi;
				pdest[0] = pparticle->color;
			}

			if (pz[1] <= izi)
			{
				pz[1] = izi;
				pdest[1] = pparticle->color;
			}

			if (pz[2] <= izi)
			{
				pz[2] = izi;
				pdest[2] = pparticle->color;
			}

			if (pz[3] <= izi)
			{
				pz[3] = izi;
				pdest[3] = pparticle->color;
			}
		}
		break;

	default:
		count = pix << d_y_aspect_shift;

		for ( ; count ; count--, pz += d_zwidth, pdest += screenwidth)
		{
			for (i=0 ; i<pix ; i++)
			{
				if (pz[i] <= izi)
				{
					pz[i] = izi;
					pdest[i] = pparticle->color;
				}
			}
		}
		break;
	}
}
#endif

#if defined(__i386__) && defined(ASM486_PARTICLE_DRAW_C)
/* The original C rasterizer is the selectable implementation in this build. */
void D_DrawParticle (particle_t *pparticle)
{
	D_DrawParticle_C (pparticle);
}
#endif

#undef D_DRAW_PARTICLE_C_NAME


/* Independent pinned C algorithms are test-only. */
#if defined(BENCH486) && defined(ASM486_DRAWING_DRIVER)
void D_EndParticles_Driver_C (void)
{
// not used by software driver
}
#endif

#if defined(BENCH486) && defined(ASM486_DRAWING_DRIVER)
void D_StartParticles_Driver_C (void)
{
// not used by software driver
}
#endif
