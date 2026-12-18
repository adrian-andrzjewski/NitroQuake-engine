/* SPDX-License-Identifier: GPL-2.0-or-later
 * Engine-owned BSP borrowing/submission boundary; no vendor ABI is exposed.
 */
#ifndef R_NATIVE_BSP_H
#define R_NATIVE_BSP_H
#include "common.h"
#include "mathlib.h"
#include "zone.h"
#include "bspfile.h"
#include "model.h"
#include "native/nq_bsp.h"
#include "native/nq_sst_clip.h"
#include "native/nq_sst_sampling.h"

typedef struct {
    nq_bsp_topology_t topology;
    uint32_t first, count;
} r_native_bsp_face_t;

typedef struct {
    double origin[3];
    double right[3], up[3], forward[3];
    nq_sst_projection_t projection;
} r_native_bsp_camera_t;

#define R_NATIVE_BSP_TRANSFORM_SLOTS 128U
#define R_NATIVE_BSP_TEXTURE_MEMBER_SLOTS 64U
typedef struct {
    uint32_t vertex_keys[R_NATIVE_BSP_TRANSFORM_SLOTS];
    nq_sst_camera_point_t points[R_NATIVE_BSP_TRANSFORM_SLOTS];
    struct {
        const model_t *model;
        const texture_t *texture;
    } texture_members[R_NATIVE_BSP_TEXTURE_MEMBER_SLOTS];
} r_native_bsp_transform_cache_t;

typedef struct {
    nq_bsp_workspace_t topology;
    nq_sst_clip_workspace_t clipping;
    uint32_t failure_stage; /* zero on success; diagnostic code after rejection */
    uint32_t failure_vertex;
    double failure_s, failure_t, failure_reciprocal_z, failure_uv_scale;
    double failure_barycentric[3];
    double failure_source_coordinates[3][2];
    /* During the sink call, corners 0 and 1 match the previous call's
     * corners 0 and 2 within this visit. */
    int retains_projected_edge;
} r_native_bsp_workspace_t;

/* The raster UVs may be shifted by whole texture periods to fit Glide's
 * signed 14.18 coordinates. Lightmap UVs must remain face-local, so carry the
 * clipped, perspective-correct lightmap sample coordinates independently. */
typedef struct {
    nq_sst_textured_vertex_t raster;
    int32_t light_s_over_w_14_18; /* Quake lightmap samples, not base texels */
    int32_t light_t_over_w_14_18;
} r_native_bsp_textured_vertex_t;

/* Consume each already-clipped device triangle before returning. Surface,
 * texinfo and texture pointers borrow the live model and must not be retained.
 * Return nonzero to continue; zero stops the face and is returned as STOPPED. */
typedef int (*r_native_bsp_triangle_sink_t)(void *context, uint32_t surface_index,
    const msurface_t *surface, const mtexinfo_t *texinfo, const texture_t *texture,
    const r_native_bsp_textured_vertex_t triangle[3]);

/* Select a GLOBAL surface index inside this brush model's submodel range.
 * Validate signed counts/ranges and complete nonwrapping table spans before
 * borrowing edges/surfedges. No cast between incompatible reference types.
 * Uses actual engine types; compile with the qualified freestanding type
 * contract. All declared storage must be valid, stable and aligned. This is
 * not a disk parser, allocation verifier or model loader safety check.
 *
 * On success output borrows map data; consume it with NQ_BSP_FaceTriangles
 * before any model/cache/hunk change. That helper separately validates the
 * oriented ring. Planarity/convexity, positions, visibility, materials and
 * winding/plane-side policy remain caller responsibilities. No special-surface
 * policy, engine hook, allocation, GPU IO or resource lifetime is introduced.
 *
 * Output must not overlap model or its complete surface/vertex/edge/reference
 * tables. Other engine storage is not inspected: caller keeps it disjoint too.
 * Every rejection leaves output and all inputs unchanged. No hidden scratch.
 */
nq_bsp_result_t R_NativeBSP_FaceView(const model_t *model, uint32_t surface_index,
                                   r_native_bsp_face_t *output);

/* Accept a model texture or the engine-owned missing-texture checkerboard. */
int R_NativeBSP_TextureMember(const model_t *model, const texture_t *texture);

/* Reuse successful membership checks while model texture tables stay fixed.
 * Clear texture_members before each view. A null cache performs a full check. */
int R_NativeBSP_TextureMemberCached(const model_t *model, const texture_t *texture,
    r_native_bsp_transform_cache_t *cache);

/* Visit one ordinary opaque brush face from actual loaded Quake model tables.
 * Resolve animation before the call by passing the desired model texture, or
 * pass NULL to use texinfo->texture. Quake texel coordinates are translated
 * by texturemins then scaled to Glide's aspect-adjusted 256-unit long-axis
 * domain. Camera axes are unit +right/+up/+forward vectors; projection selects
 * the clipped view.
 * Z depth is affine in reciprocal camera depth: near=65535, far=0. The caller
 * must clear to zero and select a matching greater-depth test. This call does
 * not cull, choose LOD/filter policy, upload textures, or add lightmaps.
 * Caller establishes x87 >=53-bit nearest mode and owns stable, nonoverlapping
 * workspaces for the duration of the call. Callbacks run synchronously and
 * must not allocate/reload engine models or retain any borrowed pointer.
 * Sky faces use this visitor only for their clipped geometry; the sink must
 * supply Quake screen-ray coordinates and the generated 128x128 composite.
 * Sprite, background, and non-turbulent tiled faces return UNSUPPORTED before
 * invoking the sink. Turbulent faces are accepted only with a 64x64 source
 * texture; their time-varying warp remains a sink responsibility.
 * Malformed source data invokes no sink; a clip or sink failure after earlier
 * emissions can leave those GPU writes in place, and *emitted is set to the
 * number accepted before failure. */
nq_bsp_result_t R_NativeBSP_VisitTexturedFace(const model_t *model,
    uint32_t surface_index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    r_native_bsp_triangle_sink_t sink, void *context, uint32_t *emitted);

/* Submit one opaque base-textured BSP face to the owned SST-1 triangle
 * primitive. The caller must upload the selected texture, establish matching
 * sampling state, clear depth, and own a live MODE_READY device. This path
 * does not apply lightmaps/fullbrights or handle sky, turbulent, tiled,
 * background, sprite, or masked surfaces. It uses Quake camera depth with
 * NQ_SST_DEPTH_GREATER (near=65535, far=0). raster_result reports a device
 * result when traversal stops in the sink; traversal returns the BSP result.
 * A later triangle failure can leave earlier triangles on screen. Inputs and
 * workspaces remain borrowed for the synchronous call.
 */
nq_bsp_result_t R_NativeBSP_SubmitBaseTextureFaceSST1(const model_t *model,
    uint32_t surface_index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    nq_sst_device_t *device, const nq_sst_sampling_t *sampling,
    nq_sst_result_t *raster_result, uint32_t *submitted);

/* Glide derives ooz from reciprocal W. This variant leaves depth_z zero.
 * An optional cache is caller-owned and disjoint from other inputs and
 * outputs. Zero vertex_keys and texture_members before each view. Reuse it
 * only while model tables, camera and floating-point environment stay fixed.
 * contained requires a caller proof that every vertex of the static face
 * is within the camera-space numeric limits and strictly inside all six
 * clip planes. Otherwise set it to zero. ring_validated is true only while a
 * successful prior visit describes the same immutable model face and ring. */
nq_bsp_result_t R_NativeBSP_VisitGlideFace(const model_t *model,
    uint32_t surface_index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    r_native_bsp_transform_cache_t *transforms, int contained, int ring_validated,
    r_native_bsp_triangle_sink_t sink, void *context, uint32_t *emitted);
#endif
