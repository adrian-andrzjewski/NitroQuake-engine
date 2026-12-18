/* SPDX-License-Identifier: GPL-2.0-or-later
 * Opt-in raster/lightmap trace telemetry for the owned frame path.
 * Diagnostic JSON records only; no device or submission ownership.
 */
#ifndef R_NATIVE_RASTER_TRACE_H
#define R_NATIVE_RASTER_TRACE_H

/* Precondition: quakedef.h is included first (it has no include guard and
 * pulls in the unguarded bspfile.h/d_iface.h exactly once, in frame.c
 * order). Only guarded leaf headers may follow it here. */
#include <stdint.h>
#include "mathlib.h"
#include "zone.h"
#include "model.h"
#include "client.h"
#include "cvar.h"

/* Exact binary32 light-input records shared by brush/lightmap telemetry.
 * Unconditional: frame-TU callers are not SST-1 gated. */
void frame_light_input_record_from(const char *prefix, int slot,
        const dlight_t *light);
void frame_light_input_record(const char *prefix, int slot);

#ifdef NQ_DOS_SST1
/* Submitted-triangle and world-lightmap JSON trace state. The frame and
 * face fields are read/written by the BSP submit call sites in
 * r_native_frame.c; the cvar is registered by the frame start path. */
extern cvar_t r_native_raster_trace;
extern int r_native_raster_trace_registered;
extern int r_native_raster_trace_frame;
extern int r_native_raster_trace_mode;
extern uint32_t r_native_raster_trace_sequence, r_native_raster_trace_face;

/* Begin/end one traced view (end is idempotent, also used on release). */
void frame_raster_trace_begin(void);
void frame_raster_trace_end(int result);
/* Per-face records for the currently traced frame, if any. */
void frame_raster_trace_surface(const model_t *model, uint32_t face,
        const texture_t *texture, int pass);
void frame_world_lightmap_surface(const model_t *model, uint32_t face);
#endif

#endif
