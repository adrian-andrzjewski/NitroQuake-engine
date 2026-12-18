/* SPDX-License-Identifier: GPL-2.0-or-later
 * Opt-in raster/lightmap trace telemetry for the owned frame path.
 * Moved verbatim from r_native_frame.c (NB-16 first seam): diagnostic
 * JSON records only; owns no device, submission or presentation state.
 */
/* quakedef.h first, exactly as in r_native_frame.c: it has no include
 * guard and pulls in the unguarded bspfile.h/d_iface.h once, in order. */
#include "quakedef.h"
#include "renderer/r_native_raster_trace.h"
#include "renderer/r_native_frame.h"
#include "renderer/r_native_sst_raster.h"
#include "renderer/r_local.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Both diagnostic consumers preserve exact binary32 inputs, not rounded text. */
void frame_light_input_record_from(const char *prefix, int slot,
        const dlight_t *light)
{
    uint32_t words[5];
    memcpy(words, light->origin, sizeof(light->origin));
    memcpy(words + 3, &light->radius, sizeof(light->radius));
    memcpy(words + 4, &light->minlight, sizeof(light->minlight));
    Con_Printf("%s:{\"schemaVersion\":1,\"frame\":%d,\"slot\":%d,\"originBits\":[%lu,%lu,%lu],\"radiusBits\":%lu,\"minlightBits\":%lu}\n",
            prefix, r_framecount, slot, (unsigned long)words[0],
            (unsigned long)words[1], (unsigned long)words[2],
            (unsigned long)words[3], (unsigned long)words[4]);
}

void frame_light_input_record(const char *prefix, int slot)
{
    frame_light_input_record_from(prefix, slot, &cl_dlights[slot]);
}

#ifdef NQ_DOS_SST1
/* Submitted BSP planes for one selected developer LFB capture only.
 * Mode 1 preserves the world-only schema; mode 2 includes brush draw order. */
cvar_t r_native_raster_trace = {"r_native_raster_trace", "0"};
int r_native_raster_trace_registered;
int r_native_raster_trace_frame = -1;
int r_native_raster_trace_mode;
uint32_t r_native_raster_trace_sequence, r_native_raster_trace_face;
static uint32_t r_native_raster_lightmap_faces;

void frame_raster_trace_surface(const model_t *model, uint32_t face,
        const texture_t *texture, int pass)
{
    int texture_index;
    if (r_native_raster_trace_frame < 0 || r_native_raster_trace_mode != 2)
        return;
    texture_index = -1;
    if (model && model->textures)
        for (texture_index = 0; texture_index < model->numtextures; ++texture_index)
            if (model->textures[texture_index] == texture) break;
    Con_DPrintf("NQRASTER_SURFACE_JSON:{\"frame\":%d,\"pass\":%d,\"face\":%lu,\"textureIndex\":%d}\n",
            r_native_raster_trace_frame, pass, (unsigned long)face, texture_index);
}

static void frame_world_lightmap_begin(void)
{
    char line[1024];
    uint32_t active = 0U;
    int slot, length;
    for (slot = 0; slot < MAX_DLIGHTS; ++slot)
        if (cl_dlights[slot].die >= cl.time && cl_dlights[slot].radius != 0.0f)
            active |= 1U << slot;
    r_native_raster_lightmap_faces = 0U;
    length = sprintf(line, "NQWORLD_LIGHTMAP_BEGIN_JSON:{\"schemaVersion\":1,\"frame\":%d,\"worldSpace\":%d,\"ambient\":%d,\"activeBits\":%lu,\"styleValues\":[",
            r_framecount, r_native_lightmap_lights == cl_dlights,
            r_refdef.ambientlight, (unsigned long)active);
    for (slot = 0; slot < MAX_LIGHTSTYLES; ++slot)
        length += sprintf(line + length, "%s%d", slot ? "," : "", d_lightstylevalue[slot]);
    sprintf(line + length, "]}");
    Con_DPrintf("%s\n", line);
    for (slot = 0; slot < MAX_DLIGHTS; ++slot)
        if (active & (1U << slot)) frame_light_input_record("NQWORLD_LIGHTMAP_LIGHT_JSON", slot);
}

void frame_world_lightmap_surface(const model_t *model, uint32_t face)
{
    const msurface_t *surface;
    int dynamic;
    if (r_native_raster_trace_frame < 0 || !model || model != cl.worldmodel ||
            !model->surfaces || model->numsurfaces <= 0 || face >= (uint32_t)model->numsurfaces)
        return;
    surface = &model->surfaces[face];
    dynamic = surface->dlightframe == r_framecount;
    Con_DPrintf("NQWORLD_LIGHTMAP_FACE_JSON:{\"frame\":%d,\"face\":%lu,\"textureMins\":[%d,%d],\"extents\":[%d,%d],\"dynamicLight\":%d,\"dlightBits\":%lu}\n",
            r_framecount, (unsigned long)face,
            (int)surface->texturemins[0], (int)surface->texturemins[1],
            (int)surface->extents[0], (int)surface->extents[1], dynamic,
            (unsigned long)(dynamic ? (uint32_t)surface->dlightbits : 0U));
    ++r_native_raster_lightmap_faces;
}

static void frame_raster_trace_record(void *context, const rnb_raster_trace_t *record)
{
    /* Fixed arrays contain 43 uint32 words; even ten digits each leave the
     * complete machine-readable record below this bound. No asset text enters. */
    char line[1024];
    int length;
    unsigned i, p;
    (void)context;
    length = sprintf(line, "NQRASTER_TRIANGLE_JSON:{\"frame\":%d,\"seq\":%lu,\"face\":%lu,\"usedPlanes\":%lu,\"command\":%lu,\"state\":[",
            r_native_raster_trace_frame, (unsigned long)++r_native_raster_trace_sequence,
            (unsigned long)r_native_raster_trace_face,
            (unsigned long)record->used_planes, (unsigned long)record->command);
    for (i = 0; i < 13; ++i)
        length += sprintf(line + length, "%s%lu", i ? "," : "", (unsigned long)record->state[i]);
    length += sprintf(line + length, "],\"xy\":[");
    for (i = 0; i < 6; ++i)
        length += sprintf(line + length, "%s%lu", i ? "," : "", (unsigned long)record->xy[i]);
    length += sprintf(line + length, "],\"planes\":[");
    for (p = 0; p < 8; ++p)
        for (i = 0; i < 3; ++i)
            length += sprintf(line + length, "%s%lu", p || i ? "," : "",
                    (unsigned long)record->planes[p][i]);
    sprintf(line + length, "]}");
    Con_DPrintf("%s\n", line);
}

void frame_raster_trace_end(int result)
{
    RNB_RasterTraceSet(NULL, NULL);
    if (r_native_raster_trace_frame >= 0) {
        Con_DPrintf("NQWORLD_LIGHTMAP_END_JSON:{\"frame\":%d,\"faces\":%lu,\"result\":%d}\n",
                r_native_raster_trace_frame,
                (unsigned long)r_native_raster_lightmap_faces, result);
        Con_DPrintf("NQRASTER_END_JSON:{\"frame\":%d,\"triangles\":%lu,\"result\":%d}\n",
                r_native_raster_trace_frame,
                (unsigned long)r_native_raster_trace_sequence, result);
    }
    r_native_raster_trace_frame = -1;
    r_native_raster_trace_mode = 0;
}

void frame_raster_trace_begin(void)
{
    frame_raster_trace_end(-1);
    if ((r_native_raster_trace.value != 1.0f && r_native_raster_trace.value != 2.0f) ||
            !R_NativeFrameAliasTraceEnabled()) return;
    r_native_raster_trace_frame = r_framecount;
    r_native_raster_trace_mode = (int)r_native_raster_trace.value;
    r_native_raster_trace_sequence = 0U;
    r_native_raster_trace_face = UINT32_MAX;
    Con_DPrintf("NQRASTER_BEGIN_JSON:{\"schemaVersion\":%d,\"frame\":%d,\"scope\":\"%s\"}\n",
            r_native_raster_trace_mode, r_framecount,
            r_native_raster_trace_mode == 2 ? "submitted-owned-bsp-triangles" : "submitted-owned-world-triangles");
    frame_world_lightmap_begin();
    RNB_RasterTraceSet(frame_raster_trace_record, NULL);
}
#endif
