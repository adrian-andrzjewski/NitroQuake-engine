/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party checked BSP traversal and owned SST-1 face submission bridge.
 */
#include "r_native_bsp.h"
#include "r_native_world_uv.h"
#include "render.h"
#include <float.h>
#include <stddef.h>

#define ALIGNOF(type) offsetof(struct { char byte; type value; }, value)
#define REQUIRE(name, test) typedef char name[(test) ? 1 : -1]
REQUIRE(compatible_engine_references, __builtin_types_compatible_p(int32_t, int));
REQUIRE(compatible_edge_endpoints,
    __builtin_types_compatible_p(uint16_t, __typeof__(((medge_t *)0)->v[0])));
REQUIRE(borrowable_edge_records, offsetof(medge_t, v) == 0 &&
    sizeof(((medge_t *)0)->v) == 4 && sizeof(medge_t) == 8);

static int span(const void *p, uint32_t bytes, uint32_t alignment)
{
    return p && bytes && (uintptr_t)p % alignment == 0 &&
        (uintptr_t)bytes <= UINTPTR_MAX - (uintptr_t)p;
}

static int overlap(const void *a, uint32_t an, const void *b, uint32_t bn)
{
    return (uintptr_t)a < (uintptr_t)b + bn && (uintptr_t)b < (uintptr_t)a + an;
}

nq_bsp_result_t R_NativeBSP_FaceView(const model_t *m, uint32_t index,
                                   r_native_bsp_face_t *output)
{
    uint32_t surface_bytes, vertex_bytes, edge_bytes, reference_bytes;
    const msurface_t *surface;
    r_native_bsp_face_t result = {0};
    if (!span(m, sizeof(*m), ALIGNOF(model_t)) ||
        !span(output, sizeof(*output), ALIGNOF(r_native_bsp_face_t)))
        return NQ_BSP_INVALID;
    if (m->type != mod_brush || m->numsurfaces <= 0 || m->numedges <= 0 ||
        m->numsurfedges <= 0 || m->numvertexes < 3 ||
        (uint32_t)m->numvertexes > NQ_BSP_MAX_VERTEXES ||
        (uint32_t)m->numsurfaces > UINT32_MAX / sizeof(*m->surfaces) ||
        (uint32_t)m->numedges > UINT32_MAX / sizeof(*m->edges) ||
        (uint32_t)m->numsurfedges > UINT32_MAX / sizeof(*m->surfedges) ||
        m->firstmodelsurface < 0 || m->nummodelsurfaces <= 0 ||
        m->firstmodelsurface >= m->numsurfaces ||
        m->nummodelsurfaces > m->numsurfaces - m->firstmodelsurface ||
        index < (uint32_t)m->firstmodelsurface ||
        index - (uint32_t)m->firstmodelsurface >= (uint32_t)m->nummodelsurfaces)
        return NQ_BSP_INVALID;
    surface_bytes = (uint32_t)m->numsurfaces * sizeof(*m->surfaces);
    vertex_bytes = (uint32_t)m->numvertexes * sizeof(*m->vertexes);
    edge_bytes = (uint32_t)m->numedges * sizeof(*m->edges);
    reference_bytes = (uint32_t)m->numsurfedges * sizeof(*m->surfedges);
    if (!span(m->surfaces, surface_bytes, ALIGNOF(msurface_t)) ||
        !span(m->vertexes, vertex_bytes, ALIGNOF(mvertex_t)) ||
        !span(m->edges, edge_bytes, ALIGNOF(medge_t)) ||
        !span(m->surfedges, reference_bytes, ALIGNOF(int))) return NQ_BSP_INVALID;
    if (overlap(output, sizeof(*output), m, sizeof(*m)) ||
        overlap(output, sizeof(*output), m->surfaces, surface_bytes) ||
        overlap(output, sizeof(*output), m->vertexes, vertex_bytes) ||
        overlap(output, sizeof(*output), m->edges, edge_bytes) ||
        overlap(output, sizeof(*output), m->surfedges, reference_bytes))
        return NQ_BSP_OVERLAP;
    surface = &m->surfaces[index];
    if (surface->firstedge < 0 || surface->numedges < 3 ||
        (uint32_t)surface->numedges > NQ_BSP_MAX_FACE_EDGES ||
        surface->firstedge > m->numsurfedges ||
        surface->numedges > m->numsurfedges - surface->firstedge)
        return NQ_BSP_INVALID;
    result.topology.edges = m->edges;
    result.topology.edge_count = (uint32_t)m->numedges;
    result.topology.edge_stride = sizeof(*m->edges);
    result.topology.surfedges = m->surfedges;
    result.topology.surfedge_count = (uint32_t)m->numsurfedges;
    result.topology.vertex_count = (uint32_t)m->numvertexes;
    result.first = (uint32_t)surface->firstedge;
    result.count = (uint32_t)surface->numedges;
    *output = result;
    return NQ_BSP_OK;
}

static int member(const void *item, const void *base, uint32_t count,
                  uint32_t stride, uint32_t alignment)
{
    uint32_t bytes;
    uintptr_t offset;
    if (!count || !stride || count > UINT32_MAX / stride) return 0;
    bytes = count * stride;
    if (!span(base, bytes, alignment) || !span(item, stride, alignment)) return 0;
    if ((uintptr_t)item < (uintptr_t)base) return 0;
    offset = (uintptr_t)item - (uintptr_t)base;
    return offset < bytes && offset % stride == 0U && stride <= bytes - offset;
}

static int finite_number(double value)
{
    return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

static int scaled_i32(double value, double scale, int32_t *output)
{
    double scaled = value * scale;
    scaled = scaled >= 0.0 ? scaled + 0.5 : scaled - 0.5;
    /* Ordered bounds also reject NaN and infinity before the cast. */
    if (!(scaled >= (double)INT32_MIN && scaled <= (double)INT32_MAX)) return 0;
    *output = (int32_t)scaled;
    return 1;
}

typedef struct {
    const model_t *model;
    const msurface_t *surface;
    const mtexinfo_t *texinfo;
    const texture_t *texture;
    uint32_t surface_index;
    const r_native_bsp_camera_t *camera;
    r_native_bsp_workspace_t *workspace;
    r_native_bsp_transform_cache_t *transforms;
    r_native_bsp_triangle_sink_t sink;
    void *sink_context;
    double depth_scale, depth_offset, uv_scale;
    nq_sst_camera_point_t camera_points[3];
    nq_sst_clip_fan_t clip_fan;
    double coordinates[3][2], lightmap_coordinates[3][2];
    double texture_shift[2];
    r_native_bsp_textured_vertex_t output[3];
    int fan_started;
    int contained;
    int project_depth;
    int texture_cropped;
    uint32_t emitted;
    uint32_t failure_stage;
    nq_bsp_result_t failure;
} r_native_bsp_visit_t;

static int prepare_source_uv(r_native_bsp_visit_t *visit, unsigned i,
        uint32_t vertex)
{
    const float *position = visit->model->vertexes[vertex].position;
    unsigned axis;
    for (axis = 0; axis < 2U; ++axis) {
        const float *row = visit->texinfo->vecs[axis];
        visit->coordinates[i][axis] = (double)position[0] * row[0] +
            (double)position[1] * row[1] + (double)position[2] * row[2] +
            row[3] - visit->surface->texturemins[axis];
        if (!finite_number(visit->coordinates[i][axis])) {
            visit->failure_stage = 2U;
            visit->failure = NQ_BSP_INVALID;
            return 0;
        }
    }
    return 1;
}

static void normalize_source_uv(r_native_bsp_visit_t *visit, unsigned i)
{
    visit->lightmap_coordinates[i][0] = visit->coordinates[i][0] / 16.0;
    visit->lightmap_coordinates[i][1] = visit->coordinates[i][1] / 16.0;
    if (!visit->texture_cropped) {
        visit->coordinates[i][0] -= visit->texture_shift[0];
        visit->coordinates[i][1] -= visit->texture_shift[1];
    }
}

/* Non-cropped faces use only the Glide power-of-two dimensions. Scaling
 * by the exact reciprocal keeps the quotient and its truncation unchanged. */
static double repeat_reciprocal(uint32_t period)
{
    switch (period) {
    case 16U: return 1.0 / 16.0;
    case 32U: return 1.0 / 32.0;
    case 64U: return 1.0 / 64.0;
    case 128U: return 1.0 / 128.0;
    case 256U: return 1.0 / 256.0;
    default: return 0.0;
    }
}

static int prepare_source_triangle(void *opaque, const nq_bsp_triangle_t *indices)
{
    r_native_bsp_visit_t *visit = (r_native_bsp_visit_t *)opaque;
    nq_sst_camera_point_t *camera_points = visit->camera_points;
    r_native_bsp_transform_cache_t *transforms = visit->transforms;
    double (*coordinates)[2] = visit->coordinates;
    double (*lightmap_coordinates)[2] = visit->lightmap_coordinates;
    nq_sst_polygon_t *polygon = &visit->clip_fan.polygon;
    r_native_bsp_textured_vertex_t *output = visit->output;
    int continued = visit->fan_started;
    uint32_t i, axis, first = continued ? 2U : 0U;
    int previous_unclipped = continued && polygon->unclipped;
    int previous_has_uv = continued && polygon->count != 0U;
    int reuse_edge;
    nq_sst_result_t clipped;
    /* The validated face visitor emits (v0, vi, vi+1). Keep the anchor
     * and promote the previous last vertex even if it was clipped away. */
    if (continued) camera_points[1] = camera_points[2];
    for (i = first; i < 3U; ++i) {
        uint32_t vertex = indices->vertex[i];
        uint32_t slot = (vertex ^ (vertex >> 5)) & (R_NATIVE_BSP_TRANSFORM_SLOTS - 1U);
        const float *position = visit->model->vertexes[vertex].position;
        if (transforms && transforms->vertex_keys[slot] == vertex + 1U) {
            camera_points[i] = transforms->points[slot];
        } else {
            double relative[3];
            if (!finite_number(position[0]) || !finite_number(position[1]) ||
                !finite_number(position[2])) {
                visit->failure_stage = 1U;
                visit->failure = NQ_BSP_INVALID;
                return 0;
            }
            for (axis = 0; axis < 3U; ++axis)
                relative[axis] = (double)position[axis] - visit->camera->origin[axis];
            camera_points[i].x = relative[0] * visit->camera->right[0] +
                relative[1] * visit->camera->right[1] + relative[2] * visit->camera->right[2];
            camera_points[i].y = relative[0] * visit->camera->up[0] +
                relative[1] * visit->camera->up[1] + relative[2] * visit->camera->up[2];
            camera_points[i].z = relative[0] * visit->camera->forward[0] +
                relative[1] * visit->camera->forward[1] + relative[2] * visit->camera->forward[2];
            if (transforms) {
                transforms->points[slot] = camera_points[i];
                transforms->vertex_keys[slot] = vertex + 1U;
            }
        }
        if (!i && !prepare_source_uv(visit, 0U, vertex)) return 0;
    }
    /* Glide's signed 14.18 coordinates cannot carry the arbitrarily large
     * tile origin stored on Quake's special surfaces (for example
     * texturemins=-8192 on the e3m1 slime basin). Translate the complete
     * face's source triangles by the anchor's integral repeat period.
     * This preserves its gradients and sampled texels while keeping the
     * fixed-point values in range. Turbulent UVs also use the 128-entry
     * sine-table phase, so their translation period is 128 source texels. */
    if (!continued && !visit->texture_cropped) {
        uint32_t period_s = (visit->surface->flags & SURF_DRAWTURB) ?
                128U : visit->texture->width;
        uint32_t period_t = (visit->surface->flags & SURF_DRAWTURB) ?
                128U : visit->texture->height;
        uint32_t periods[2];
        periods[0] = period_s;
        periods[1] = period_t;
        for (axis = 0; axis < 2U; ++axis) {
            double reciprocal = repeat_reciprocal(periods[axis]);
            double tile_value;
            int32_t tile;
            if (!reciprocal) {
                visit->failure_stage = 8U;
                visit->failure = NQ_BSP_INVALID;
                return 0;
            }
            tile_value = coordinates[0][axis] * reciprocal;
            if (!(tile_value >= (double)INT32_MIN && tile_value <= (double)INT32_MAX)) {
                visit->failure_stage = 8U;
                visit->failure = NQ_BSP_INVALID;
                return 0;
            }
            tile = (int32_t)tile_value;
            visit->texture_shift[axis] = (double)tile * (double)periods[axis];
        }
    }
    if (!continued) normalize_source_uv(visit, 0U);
    visit->fan_started = 1;

    clipped = NQ_SST_ClipProjectFan(&visit->camera->projection, camera_points,
        &visit->workspace->clipping, &visit->clip_fan, continued, visit->contained);
    if (clipped != NQ_SST_OK) {
        visit->failure_stage = 3U;
        visit->failure = NQ_BSP_INVALID;
        return 0;
    }
    if (!polygon->count) return 1;
    /* A rejected triangle keeps its camera edge for clipping the next
     * member of the fan. Prepare that edge's UVs if it becomes visible. */
    if (previous_has_uv) {
        coordinates[1][0] = coordinates[2][0];
        coordinates[1][1] = coordinates[2][1];
        lightmap_coordinates[1][0] = lightmap_coordinates[2][0];
        lightmap_coordinates[1][1] = lightmap_coordinates[2][1];
    } else {
        if (!prepare_source_uv(visit, 1U, indices->vertex[1])) return 0;
        normalize_source_uv(visit, 1U);
    }
    if (!prepare_source_uv(visit, 2U, indices->vertex[2])) return 0;
    normalize_source_uv(visit, 2U);
    /* Consecutive unclipped triangles retain the same source anchor and
     * promote the previous tail. A clipped polygon can change their slots. */
    reuse_edge = polygon->unclipped && previous_unclipped;
    if (reuse_edge) output[1] = output[2];
    for (i = 1U; i + 1U < polygon->count; ++i) {
        const uint32_t polygon_indices[3] = {0U, i, i + 1U};
        uint32_t j, k;
        /* Projected attributes also share two vertices within this fan. */
        if (i > 1U) output[1] = output[2];
        for (j = i == 1U && !reuse_edge ? 0U : 2U; j < 3U; ++j) {
            const nq_sst_projected_t *projected = &polygon->vertices[polygon_indices[j]];
            double s = 0.0, t = 0.0, light_s = 0.0, light_t = 0.0;
            double reciprocal_fixed;
            if (polygon->unclipped) {
                s = coordinates[j][0];
                t = coordinates[j][1];
                light_s = lightmap_coordinates[j][0];
                light_t = lightmap_coordinates[j][1];
            } else {
                for (k = 0; k < 3U; ++k) {
                    s += projected->barycentric[k] * coordinates[k][0];
                    t += projected->barycentric[k] * coordinates[k][1];
                    light_s += projected->barycentric[k] * lightmap_coordinates[k][0];
                    light_t += projected->barycentric[k] * lightmap_coordinates[k][1];
                }
            }
            s *= visit->uv_scale;
            t *= visit->uv_scale;
            output[j].raster.screen = projected->screen;
            if (!scaled_i32(s * projected->reciprocal_z, 262144.0,
                            &output[j].raster.s_over_w_14_18) ||
                !scaled_i32(t * projected->reciprocal_z, 262144.0,
                            &output[j].raster.t_over_w_14_18)) {
                visit->failure_stage = 4U;
                visit->workspace->failure_vertex = j;
                visit->workspace->failure_s = s;
                visit->workspace->failure_t = t;
                visit->workspace->failure_reciprocal_z =
                        projected->reciprocal_z;
                visit->workspace->failure_uv_scale = visit->uv_scale;
                for (k = 0; k < 3U; ++k) {
                    visit->workspace->failure_barycentric[k] =
                            projected->barycentric[k];
                    visit->workspace->failure_source_coordinates[k][0] =
                            coordinates[k][0];
                    visit->workspace->failure_source_coordinates[k][1] =
                            coordinates[k][1];
                }
                visit->failure = NQ_BSP_INVALID;
                return 0;
            }
            if (!scaled_i32(light_s * projected->reciprocal_z, 262144.0,
                            &output[j].light_s_over_w_14_18) ||
                !scaled_i32(light_t * projected->reciprocal_z, 262144.0,
                            &output[j].light_t_over_w_14_18)) {
                visit->failure_stage = 9U;
                visit->workspace->failure_vertex = j;
                visit->workspace->failure_s = light_s;
                visit->workspace->failure_t = light_t;
                visit->workspace->failure_reciprocal_z =
                        projected->reciprocal_z;
                visit->failure = NQ_BSP_INVALID;
                return 0;
            }
            reciprocal_fixed = projected->reciprocal_z * 1073741824.0;
            if (!(reciprocal_fixed > 0.0 && reciprocal_fixed <= (double)INT32_MAX)) {
                visit->failure_stage = 5U;
                visit->failure = NQ_BSP_INVALID;
                return 0;
            }
            output[j].raster.reciprocal_w_2_30 = (uint32_t)(reciprocal_fixed + 0.5);
            if (visit->project_depth) {
                double depth = projected->reciprocal_z * visit->depth_scale +
                    visit->depth_offset;
                /* The rounded clipped reciprocal can differ from the x87
                 * endpoint calculation. Allow only sub-quantum error. */
                if (!(depth >= -0.5 && depth < 65535.5)) {
                    visit->failure_stage = 6U;
                    visit->failure = NQ_BSP_INVALID;
                    return 0;
                }
                if (depth < 0.0) depth = 0.0;
                else if (depth > 65535.0) depth = 65535.0;
                output[j].raster.depth_z = (uint32_t)(depth + 0.5);
            }
        }
        visit->workspace->retains_projected_edge = i > 1U || reuse_edge;
        if (!visit->sink(visit->sink_context, visit->surface_index,
                visit->surface, visit->texinfo, visit->texture, output)) {
            visit->failure_stage = 7U;
            visit->failure = NQ_BSP_STOPPED;
            return 0;
        }
        ++visit->emitted;
    }
    return 1;
}

int R_NativeBSP_TextureMember(const model_t *model, const texture_t *texture)
{
    uint32_t i;
    if (!texture) return 0;
    if (texture == r_notexture_mip) return 1;
    if (model->numtextures <= 0 ||
        (uint32_t)model->numtextures > UINT32_MAX / sizeof(*model->textures) ||
        !span(model->textures, (uint32_t)model->numtextures * sizeof(*model->textures),
            ALIGNOF(texture_t *)))
        return 0;
    for (i = 0; i < (uint32_t)model->numtextures; ++i)
        if (model->textures[i] == texture) return 1;
    return 0;
}

int R_NativeBSP_TextureMemberCached(const model_t *model, const texture_t *texture,
    r_native_bsp_transform_cache_t *cache)
{
    uintptr_t key;
    unsigned slot;

    if (!cache || !texture)
        return R_NativeBSP_TextureMember(model, texture);
    key = (uintptr_t)texture;
    slot = ((key >> 4) ^ (key >> 11)) & (R_NATIVE_BSP_TEXTURE_MEMBER_SLOTS - 1U);
    if (cache->texture_members[slot].texture == texture &&
        cache->texture_members[slot].model == model)
        return 1;
    if (!R_NativeBSP_TextureMember(model, texture))
        return 0;
    cache->texture_members[slot].model = model;
    cache->texture_members[slot].texture = texture;
    return 1;
}

static nq_bsp_result_t visit_textured_face(const model_t *m,
    uint32_t index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    r_native_bsp_triangle_sink_t sink, void *context, uint32_t *emitted,
    int project_depth, r_native_bsp_transform_cache_t *transforms, int contained,
    int ring_validated)
{
    r_native_bsp_face_t face;
    r_native_bsp_visit_t visit;
    const msurface_t *surface;
    const mtexinfo_t *texinfo;
    const texture_t *texture;
    r_native_world_texture_view_t texture_view;
    uint32_t texinfo_bytes, texture_bytes = 0U, i, source_triangles = UINT32_MAX;
    nq_bsp_result_t result;
    double reciprocal_far = 0.0, reciprocal_span = 0.0;
    if (!span(camera, sizeof(*camera), ALIGNOF(r_native_bsp_camera_t)) ||
        !span(workspace, sizeof(*workspace), ALIGNOF(r_native_bsp_workspace_t)) ||
        !span(emitted, sizeof(*emitted), ALIGNOF(uint32_t)) || !sink)
        return NQ_BSP_INVALID;
    workspace->failure_stage = 0U;
    workspace->failure_vertex = 0U;
    workspace->failure_s = 0.0;
    workspace->failure_t = 0.0;
    workspace->failure_reciprocal_z = 0.0;
    workspace->failure_uv_scale = 0.0;
    for (i = 0U; i < 3U; ++i) {
        workspace->failure_barycentric[i] = 0.0;
        workspace->failure_source_coordinates[i][0] = 0.0;
        workspace->failure_source_coordinates[i][1] = 0.0;
    }
    result = R_NativeBSP_FaceView(m, index, &face);
    if (result != NQ_BSP_OK) return result;
    surface = &m->surfaces[index];
    if (surface->flags & (SURF_DRAWSPRITE | SURF_DRAWBACKGROUND) ||
        ((surface->flags & SURF_DRAWTILED) &&
         !(surface->flags & (SURF_DRAWTURB | SURF_DRAWSKY))))
        return NQ_BSP_UNSUPPORTED;
    if (m->numtexinfo <= 0 || (uint32_t)m->numtexinfo > UINT32_MAX / sizeof(*m->texinfo))
        return NQ_BSP_INVALID;
    texinfo_bytes = (uint32_t)m->numtexinfo * (uint32_t)sizeof(*m->texinfo);
    if (!span(m->texinfo, texinfo_bytes, ALIGNOF(mtexinfo_t)))
        return NQ_BSP_INVALID;
    if (m->textures) {
        if (m->numtextures <= 0 || (uint32_t)m->numtextures > UINT32_MAX / sizeof(*m->textures))
            return NQ_BSP_INVALID;
        texture_bytes = (uint32_t)m->numtextures * sizeof(*m->textures);
        if (!span(m->textures, texture_bytes, ALIGNOF(texture_t *))) return NQ_BSP_INVALID;
    }
    texinfo = surface->texinfo;
    if (!member(texinfo, m->texinfo, (uint32_t)m->numtexinfo,
                sizeof(*m->texinfo), ALIGNOF(mtexinfo_t))) return NQ_BSP_INVALID;
    texture = animated_texture ? animated_texture : texinfo->texture;
    if (!span(texture, sizeof(*texture), ALIGNOF(texture_t)) ||
        !R_NativeBSP_TextureMemberCached(m, texture, transforms)) return NQ_BSP_INVALID;
    if (!r_native_world_texture_view(texture->width, texture->height,
            surface->texturemins[0], surface->texturemins[1],
            surface->extents[0], surface->extents[1], &texture_view) ||
        !r_native_world_uv_scale(texture_view.width, texture_view.height,
            &visit.uv_scale, 0))
        return NQ_BSP_UNSUPPORTED;
    /* Quake's software turbulent mapper samples the first 64x64 texels and
     * wraps with & 63 regardless of the texture's declared dimensions. Keep
     * the hardware path on that original contract instead of silently
     * changing the water pattern for malformed/nonstandard assets. */
    if ((surface->flags & SURF_DRAWTURB) &&
        (texture->width != 64U || texture->height != 64U))
        return NQ_BSP_UNSUPPORTED;
    if (overlap(workspace, sizeof(*workspace), m, sizeof(*m)) ||
        overlap(workspace, sizeof(*workspace), m->surfaces,
            (uint32_t)m->numsurfaces * (uint32_t)sizeof(*m->surfaces)) ||
        overlap(workspace, sizeof(*workspace), m->vertexes,
            (uint32_t)m->numvertexes * (uint32_t)sizeof(*m->vertexes)) ||
        overlap(workspace, sizeof(*workspace), m->edges,
            (uint32_t)m->numedges * (uint32_t)sizeof(*m->edges)) ||
        overlap(workspace, sizeof(*workspace), m->surfedges,
            (uint32_t)m->numsurfedges * (uint32_t)sizeof(*m->surfedges)) ||
        overlap(workspace, sizeof(*workspace), m->texinfo, texinfo_bytes) ||
        overlap(workspace, sizeof(*workspace), m->textures, texture_bytes) ||
        overlap(workspace, sizeof(*workspace), texture, sizeof(*texture)) ||
        overlap(workspace, sizeof(*workspace), camera, sizeof(*camera)) ||
        overlap(emitted, sizeof(*emitted), m, sizeof(*m)) ||
        overlap(emitted, sizeof(*emitted), m->surfaces,
            (uint32_t)m->numsurfaces * (uint32_t)sizeof(*m->surfaces)) ||
        overlap(emitted, sizeof(*emitted), m->vertexes,
            (uint32_t)m->numvertexes * (uint32_t)sizeof(*m->vertexes)) ||
        overlap(emitted, sizeof(*emitted), m->edges,
            (uint32_t)m->numedges * (uint32_t)sizeof(*m->edges)) ||
        overlap(emitted, sizeof(*emitted), m->surfedges,
            (uint32_t)m->numsurfedges * (uint32_t)sizeof(*m->surfedges)) ||
        overlap(emitted, sizeof(*emitted), m->texinfo, texinfo_bytes) ||
        overlap(emitted, sizeof(*emitted), m->textures, texture_bytes) ||
        overlap(emitted, sizeof(*emitted), workspace, sizeof(*workspace)) ||
        overlap(emitted, sizeof(*emitted), camera, sizeof(*camera)) ||
        overlap(emitted, sizeof(*emitted), texture, sizeof(*texture)))
        return NQ_BSP_OVERLAP;
    /* Glide uses clip-space reciprocal W directly. The bounded,
     * well-separated case guarantees finite reciprocals with a positive
     * span. Keep the full check for other inputs and the affine depth path. */
    if (project_depth ||
        !(camera->projection.near_z >= 1.0 / NQ_SST_CLIP_LIMIT &&
          camera->projection.far_z <= NQ_SST_CLIP_LIMIT &&
          camera->projection.far_z >= 2.0 * camera->projection.near_z)) {
        double reciprocal_near;
        if (!finite_number(camera->projection.near_z) ||
            !finite_number(camera->projection.far_z) ||
            camera->projection.near_z <= 0.0 ||
            camera->projection.far_z <= camera->projection.near_z)
            return NQ_BSP_INVALID;
        reciprocal_near = 1.0 / camera->projection.near_z;
        reciprocal_far = 1.0 / camera->projection.far_z;
        reciprocal_span = reciprocal_near - reciprocal_far;
        if (!finite_number(reciprocal_near) || !finite_number(reciprocal_far) ||
            !finite_number(reciprocal_span) || reciprocal_span <= 0.0)
            return NQ_BSP_INVALID;
    }
    visit.model = m;
    visit.surface = surface;
    visit.texinfo = texinfo;
    visit.texture = texture;
    visit.surface_index = index;
    visit.camera = camera;
    visit.workspace = workspace;
    visit.transforms = transforms;
    visit.sink = sink;
    visit.sink_context = context;
    visit.fan_started = 0;
    visit.contained = contained;
    visit.texture_cropped = texture_view.cropped;
    visit.emitted = 0U;
    visit.project_depth = project_depth;
    if (project_depth) {
        visit.depth_scale = 65535.0 / reciprocal_span;
        visit.depth_offset = -reciprocal_far * visit.depth_scale;
        if (!finite_number(visit.depth_scale) || !finite_number(visit.depth_offset))
            return NQ_BSP_INVALID;
    } else {
        for (i = 0; i < 3U; ++i)
            visit.output[i].raster.depth_z = 0U;
    }
    visit.failure_stage = 0U;
    visit.failure = NQ_BSP_OK;
    if (ring_validated)
        result = NQ_BSP_FaceVisitValidatedRing(&face.topology, face.first, face.count,
                &workspace->topology, prepare_source_triangle, &visit, &source_triangles);
    else
        result = NQ_BSP_FaceVisit(&face.topology, face.first, face.count,
                &workspace->topology, prepare_source_triangle, &visit, &source_triangles);
    workspace->failure_stage = visit.failure_stage;
    if (result == NQ_BSP_STOPPED && visit.failure != NQ_BSP_OK)
        result = visit.failure;
    if (source_triangles != UINT32_MAX)
        *emitted = visit.emitted;
    return result;
}

nq_bsp_result_t R_NativeBSP_VisitTexturedFace(const model_t *model,
    uint32_t surface_index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    r_native_bsp_triangle_sink_t sink, void *context, uint32_t *emitted)
{
    return visit_textured_face(model, surface_index, animated_texture, camera,
            workspace, sink, context, emitted, 1, NULL, 0, 0);
}

typedef struct {
    nq_sst_device_t *device;
    const nq_sst_sampling_t *sampling;
    nq_sst_result_t result;
} r_native_bsp_sst_sink_t;

static int submit_sst_base_triangle(void *context, uint32_t surface_index,
    const msurface_t *surface, const mtexinfo_t *texinfo,
    const texture_t *texture,
    const r_native_bsp_textured_vertex_t source[3])
{
    static const int unsupported_surface_flags = SURF_DRAWSKY | SURF_DRAWTURB |
        SURF_DRAWTILED | SURF_DRAWBACKGROUND | SURF_DRAWSPRITE;
    r_native_bsp_sst_sink_t *sink = (r_native_bsp_sst_sink_t *)context;
    nq_sst_textured_vertex_t vertices[3];
    unsigned i;
    (void)surface_index;
    (void)texinfo;
    if (!sink || !sink->device || !sink->sampling || !surface || !texture ||
        !source) {
        if (sink) sink->result = NQ_SST_INVALID;
        return 0;
    }
    if ((surface->flags & unsupported_surface_flags) || texture->name[0] == '{') {
        sink->result = NQ_SST_UNSUPPORTED;
        return 0;
    }
    for (i = 0U; i < 3U; ++i)
        vertices[i] = source[i].raster;
    sink->result = NQ_SST_TexturedTriangle(sink->device, sink->sampling,
            vertices, NQ_SST_DEPTH_GREATER);
    return sink->result == NQ_SST_OK;
}

nq_bsp_result_t R_NativeBSP_SubmitBaseTextureFaceSST1(const model_t *model,
    uint32_t surface_index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    nq_sst_device_t *device, const nq_sst_sampling_t *sampling,
    nq_sst_result_t *raster_result, uint32_t *submitted)
{
    r_native_bsp_sst_sink_t sink;
    uint32_t accepted = 0U;
    nq_bsp_result_t result;
    if (!raster_result || !submitted) return NQ_BSP_INVALID;
    *raster_result = NQ_SST_OK;
    *submitted = 0U;
    if (!device || !sampling) {
        *raster_result = NQ_SST_INVALID;
        return NQ_BSP_INVALID;
    }
    sink.device = device;
    sink.sampling = sampling;
    sink.result = NQ_SST_OK;
    result = R_NativeBSP_VisitTexturedFace(model, surface_index,
            animated_texture, camera, workspace, submit_sst_base_triangle,
            &sink, &accepted);
    *raster_result = sink.result;
    *submitted = accepted;
    return result;
}

nq_bsp_result_t R_NativeBSP_VisitGlideFace(const model_t *model,
    uint32_t surface_index, const texture_t *animated_texture,
    const r_native_bsp_camera_t *camera, r_native_bsp_workspace_t *workspace,
    r_native_bsp_transform_cache_t *transforms, int contained, int ring_validated,
    r_native_bsp_triangle_sink_t sink, void *context, uint32_t *emitted)
{
    return visit_textured_face(model, surface_index, animated_texture, camera,
            workspace, sink, context, emitted, 0, transforms, contained, ring_validated);
}
