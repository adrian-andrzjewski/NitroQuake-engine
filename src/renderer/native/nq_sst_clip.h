/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned camera-space triangle preparation; no Quake model or device access.
 */
#ifndef NQ_SST_CLIP_H
#define NQ_SST_CLIP_H
#include "nq_sst.h"

#define NQ_SST_CLIP_VERTICES 9U /* triangle + at most one vertex per plane */
#define NQ_SST_CLIP_LIMIT 1048576.0
typedef struct { double x, y, z; } nq_sst_camera_point_t;
typedef struct {
    double near_z, far_z, center_x, center_y, scale_x, scale_y;
    uint32_t left, top, right, bottom;
} nq_sst_projection_t;
typedef struct {
    nq_sst_camera_point_t position;
    double barycentric[3];
} nq_sst_clip_vertex_t;
typedef struct {
    nq_sst_clip_vertex_t vertices[2][NQ_SST_CLIP_VERTICES];
} nq_sst_clip_workspace_t;
typedef struct {
    nq_sst_point_t screen; /* nearest 1/16 pixel, ties toward positive */
    double reciprocal_z, barycentric[3];
} nq_sst_projected_t;
typedef struct {
    uint32_t count;
    int unclipped;
    nq_sst_projected_t vertices[NQ_SST_CLIP_VERTICES];
} nq_sst_polygon_t;
typedef struct {
    nq_sst_polygon_t polygon;
    uint32_t outcodes[3];
} nq_sst_clip_fan_t;

/* Clip near/far and four view planes BEFORE reciprocal division. Camera axes:
 * +X right, +Y up, +Z forward. Explicit view rectangle is within 640x480;
 * center must lie within it, scales in [1/CLIP_LIMIT,4096]. Positions are bounded by
 * CLIP_LIMIT, near >= 1/CLIP_LIMIT and far <= CLIP_LIMIT. NaN/Inf reject.
 * Caller owns distinct workspace/output storage; no heap or large stack array.
 * Output count and unclipped are zero on invalid input or complete clipping.
 * Vertices are undefined then. A nonempty polygon is a fan in input winding.
 * Unclipped is true only when all three input vertices were projected
 * directly in their original order.
 * Weights refer to ORIGINAL camera-space vertices, before perspective division:
 * interpolate attributes with these weights, then form attributes/z.
 * Degenerate input may remain degenerate; raster setup handles zero area.
 * Requires normal C double precision (x87 precision >=53 bits, round nearest).
 * Caller establishes/restores that environment at its coarse render scope.
 * No depth encoding, x87 control-word change, IO or implicit world policy.
 */
nq_sst_result_t NQ_SST_ClipProject(const nq_sst_projection_t *projection,
    const nq_sst_camera_point_t triangle[3], nq_sst_clip_workspace_t *workspace,
    nq_sst_polygon_t *output);

/* Use the same projection and fan storage for one consecutive source fan.
 * Set continued to zero on the first triangle. After an OK result (including
 * complete clipping), continued assumes the next input is (anchor, last
 * tail, new tail). Keep the saved polygon and codes intact between calls.
 * Keep contained fixed throughout a fan. Set it only if a conservative
 * face bound proves all input points are finite, within the camera-space
 * numeric limits, and strictly inside all clip planes.
 * The remaining workspace and arithmetic requirements apply as above. */
nq_sst_result_t NQ_SST_ClipProjectFan(const nq_sst_projection_t *projection,
    const nq_sst_camera_point_t triangle[3], nq_sst_clip_workspace_t *workspace,
    nq_sst_clip_fan_t *fan, int continued, int contained);
#endif
