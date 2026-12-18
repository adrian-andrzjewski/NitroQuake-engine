/* SPDX-License-Identifier: GPL-2.0-or-later
 * Independently written convex clipping and perspective projection.
 */
#include "nq_sst_clip.h"
#include <stddef.h>

#if defined(__GNUC__)
/* The DOS build disables implicit library builtins. Keep this inline. */
#define clip_magnitude __builtin_fabs
#else
#include <math.h>
#define clip_magnitude fabs
#endif

static double distance(const nq_sst_projection_t *p, const nq_sst_camera_point_t *v, unsigned plane)
{
    switch (plane) {
    case 0: return v->z - p->near_z;
    case 1: return p->far_z - v->z;
    case 2: return p->scale_x * v->x + (p->center_x - p->left) * v->z;
    case 3: return (p->right - p->center_x) * v->z - p->scale_x * v->x;
    case 4: return (p->center_y - p->top) * v->z - p->scale_y * v->y;
    default: return (p->bottom - p->center_y) * v->z + p->scale_y * v->y;
    }
}

static int after(const nq_sst_camera_point_t *a, const nq_sst_camera_point_t *b)
{
    if (a->x != b->x) return a->x > b->x;
    if (a->y != b->y) return a->y > b->y;
    return a->z > b->z;
}

static void intersect(const nq_sst_projection_t *p, const nq_sst_clip_vertex_t *a,
    const nq_sst_clip_vertex_t *b, double da, double db, unsigned plane,
    nq_sst_clip_vertex_t *out)
{
    double t;
    unsigned i;
    /* Canonical endpoint order gives shared edges the same position arithmetic
     * even when adjacent triangles traverse them in opposite directions. */
    if (after(&a->position, &b->position)) {
        const nq_sst_clip_vertex_t *swap = a;
        double distance_swap = da;
        a = b; b = swap; da = db; db = distance_swap;
    }
    /* Interpolate from the endpoint nearest the plane. Opposite signs then
     * give t <= 1/2; forming a near-endpoint result does not subtract almost
     * the complete edge from a distant origin. Canonical order above still
     * resolves equal-distance ties identically for reversed shared edges. */
    if ((da < 0 ? -da : da) > (db < 0 ? -db : db)) {
        const nq_sst_clip_vertex_t *swap = a;
        double distance_swap = da;
        a = b; b = swap; da = db; db = distance_swap;
    }
    t = da / (da - db); /* endpoints on different sides; denominator nonzero */
    out->position.x = a->position.x + t * (b->position.x - a->position.x);
    out->position.y = a->position.y + t * (b->position.y - a->position.y);
    out->position.z = a->position.z + t * (b->position.z - a->position.z);
    for (i = 0; i < 3; ++i)
        out->barycentric[i] = a->barycentric[i] + t * (b->barycentric[i] - a->barycentric[i]);
    /* Snap the intersected coordinate to its plane to avoid amplification of
     * cancellation by reciprocal projection, especially at a small near plane. */
    switch (plane) {
    case 0: out->position.z = p->near_z; break;
    case 1: out->position.z = p->far_z; break;
    case 2: out->position.x = (p->left - p->center_x) * out->position.z / p->scale_x; break;
    case 3: out->position.x = (p->right - p->center_x) * out->position.z / p->scale_x; break;
    case 4: out->position.y = (p->center_y - p->top) * out->position.z / p->scale_y; break;
    default: out->position.y = (p->center_y - p->bottom) * out->position.z / p->scale_y; break;
    }
}

static nq_sst_result_t clip_project(const nq_sst_projection_t *p,
    const nq_sst_camera_point_t triangle[3], nq_sst_clip_workspace_t *w,
    nq_sst_polygon_t *out, uint32_t *outcodes, int continued, int contained)
{
    uint32_t i = 0, j, count = 3, next, bank = 0, plane, outside = 0, common = 63;
    int reuse_projection;
    if (!out) return NQ_SST_INVALID;
    reuse_projection = continued && out->unclipped;
    out->count = 0;
    out->unclipped = 0;
    if (!p || !triangle || !w) return NQ_SST_INVALID;
    if (!continued && (p->left >= p->right || p->top >= p->bottom ||
        p->right > 640 || p->bottom > 480 ||
        !(p->near_z >= 1.0 / NQ_SST_CLIP_LIMIT && p->far_z > p->near_z && p->far_z <= NQ_SST_CLIP_LIMIT) ||
        !(p->scale_x >= 1.0 / NQ_SST_CLIP_LIMIT && p->scale_x <= 4096 &&
          p->scale_y >= 1.0 / NQ_SST_CLIP_LIMIT && p->scale_y <= 4096) ||
        !(p->center_x >= p->left && p->center_x <= p->right &&
          p->center_y >= p->top && p->center_y <= p->bottom))) return NQ_SST_INVALID;
    if (!contained) {
        if (continued) {
            outcodes[1] = outcodes[2];
            outside = outcodes[0] | outcodes[1];
            common = outcodes[0] & outcodes[1];
            i = 2;
        }
        for (; i < 3; ++i) {
            const nq_sst_camera_point_t *v = &triangle[i];
            uint32_t code = 0;
            if (!(clip_magnitude(v->x) <= NQ_SST_CLIP_LIMIT &&
                  clip_magnitude(v->y) <= NQ_SST_CLIP_LIMIT &&
                  clip_magnitude(v->z) <= NQ_SST_CLIP_LIMIT)) return NQ_SST_INVALID;
            if (distance(p, v, 0U) < 0.0) code |= 1U << 0;
            if (distance(p, v, 1U) < 0.0) code |= 1U << 1;
            if (distance(p, v, 2U) < 0.0) code |= 1U << 2;
            if (distance(p, v, 3U) < 0.0) code |= 1U << 3;
            if (distance(p, v, 4U) < 0.0) code |= 1U << 4;
            if (distance(p, v, 5U) < 0.0) code |= 1U << 5;
            if (outcodes) outcodes[i] = code;
            outside |= code; common &= code;
        }
        if (common) return NQ_SST_OK;
    }
    if (outside) {
        for (i = 0; i < 3; ++i) {
            w->vertices[0][i].position = triangle[i];
            for (j = 0; j < 3; ++j)
                w->vertices[0][i].barycentric[j] = i == j ? 1.0 : 0.0;
        }
        for (plane = 0; plane < 6; ++plane) {
            const nq_sst_clip_vertex_t *a;
            double a_distance;
            int a_in;
            /* A convex combination cannot leave a plane containing all
             * original vertices. */
            if (!(outside & (1U << plane))) continue;
            next = 0;
            a = &w->vertices[bank][count - 1U];
            a_distance = distance(p, &a->position, plane);
            a_in = a_distance >= 0;
            for (i = 0; i < count; ++i) {
                const nq_sst_clip_vertex_t *b = &w->vertices[bank][i];
                double b_distance = distance(p, &b->position, plane);
                int b_in = b_distance >= 0;
                if (a_in != b_in) {
                    if (next == NQ_SST_CLIP_VERTICES) return NQ_SST_INVALID;
                    intersect(p, a, b, a_distance, b_distance, plane,
                        &w->vertices[bank ^ 1U][next++]);
                }
                if (b_in) {
                    if (next == NQ_SST_CLIP_VERTICES) return NQ_SST_INVALID;
                    w->vertices[bank ^ 1U][next++] = *b;
                }
                /* The next edge starts at this unchanged input vertex. */
                a = b;
                a_distance = b_distance;
                a_in = b_in;
            }
            if (next < 3) return NQ_SST_OK;
            count = next; bank ^= 1U;
        }
    }
    i = 0;
    if (!outside && reuse_projection) {
        /* Preserve vertex 1's barycentric basis for this input slot. */
        out->vertices[1].screen = out->vertices[2].screen;
        out->vertices[1].reciprocal_z = out->vertices[2].reciprocal_z;
        i = 2;
    }
    for (; i < count; ++i) {
        const nq_sst_clip_vertex_t *v = outside ? &w->vertices[bank][i] : NULL;
        const nq_sst_camera_point_t *position = v ? &v->position : &triangle[i];
        double zi, x, y;
        if (!(position->z > 0)) return NQ_SST_INVALID;
        zi = 1.0 / position->z;
        x = p->center_x + p->scale_x * position->x * zi;
        y = p->center_y - p->scale_y * position->y * zi;
        /* Reject invalid arithmetic before any floating-to-integer cast.
         * Only small intersection/projection roundoff is clamped below. */
        if (!(zi >= 1.0 / NQ_SST_CLIP_LIMIT && zi <= NQ_SST_CLIP_LIMIT &&
              x >= p->left - 1e-7 && x <= p->right + 1e-7 &&
              y >= p->top - 1e-7 && y <= p->bottom + 1e-7)) return NQ_SST_INVALID;
        if (x < p->left) x = p->left;
        if (x > p->right) x = p->right;
        if (y < p->top) y = p->top;
        if (y > p->bottom) y = p->bottom;
        out->vertices[i].screen.x = (int32_t)(x * 16.0 + 0.5);
        out->vertices[i].screen.y = (int32_t)(y * 16.0 + 0.5);
        out->vertices[i].reciprocal_z = zi;
        if (v) {
            for (j = 0; j < 3; ++j)
                out->vertices[i].barycentric[j] = v->barycentric[j];
        } else {
            for (j = 0; j < 3; ++j)
                out->vertices[i].barycentric[j] = i == j ? 1.0 : 0.0;
        }
    }
    out->count = count;
    out->unclipped = outside == 0U;
    return NQ_SST_OK;
}

nq_sst_result_t NQ_SST_ClipProject(const nq_sst_projection_t *p,
    const nq_sst_camera_point_t triangle[3], nq_sst_clip_workspace_t *w,
    nq_sst_polygon_t *out)
{
    return clip_project(p, triangle, w, out, NULL, 0, 0);
}

nq_sst_result_t NQ_SST_ClipProjectFan(const nq_sst_projection_t *p,
    const nq_sst_camera_point_t triangle[3], nq_sst_clip_workspace_t *w,
    nq_sst_clip_fan_t *fan, int continued, int contained)
{
    if (!fan) return NQ_SST_INVALID;
    return clip_project(p, triangle, w, &fan->polygon, fan->outcodes, continued, contained);
}
