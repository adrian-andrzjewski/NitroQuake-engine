/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define CONTENTS_SOLID (-2)
#define LEAVES 32
#define ORDINARY_FACES 257
#define MAX_LEAF_MARKS 24

typedef struct {
    float normal[3], dist;
    uint8_t type, signbits, padding[2];
} mplane_t;
typedef struct { uint32_t flags; const mplane_t *plane; } msurface_t;
typedef struct {
    int visframe, contents, nummarksurfaces;
    int *efrags;
    msurface_t **firstmarksurface;
} mleaf_t;
typedef struct {
    int numleafs, numsurfaces, nummarksurfaces;
    mleaf_t *leafs;
    msurface_t *surfaces;
    msurface_t **marksurfaces;
    int numplanes;
    mplane_t *planes;
} model_t;

static msurface_t surfaces[MAX_MAP_FACES];
static msurface_t *marks[MAX_MAP_FACES];
static mleaf_t leaves[LEAVES + 1];
static int efrags[LEAVES + 1], visited[LEAVES], visit_count;
static uint32_t member_checks;
static int r_visframecount;
static unsigned failure;
static model_t world = {LEAVES, ORDINARY_FACES, 0, leaves, surfaces, marks, 0, NULL};

static void R_StoreEfrags(int **entry)
{
    assert(visit_count < LEAVES);
    visited[visit_count++] = **entry;
}

static int frame_render_scene_failure(const char *phase, uint32_t reason,
        uint32_t leaf, uint32_t surface, uint32_t count)
{
    (void)phase; (void)leaf; (void)surface; (void)count;
    failure = reason;
    return -1;
}

/* PRODUCTION */

static void check_view(void)
{
    uint8_t seen[(MAX_MAP_FACES + 7) / 8] = {0};
    unsigned count = 0;
    int frags = 0, i, j;
    for (i = 1; i <= world.numleafs; ++i) {
        const mleaf_t *leaf = &leaves[i];
        if (leaf->visframe != r_visframecount || leaf->contents == CONTENTS_SOLID)
            continue;
        if (leaf->efrags) assert(visited[frags++] == *leaf->efrags);
        for (j = 0; j < leaf->nummarksurfaces; ++j) {
            unsigned expected = (unsigned)(leaf->firstmarksurface[j] - surfaces);
            unsigned flag = 1U << (expected & 7U);
            if (seen[expected >> 3] & flag) continue;
            seen[expected >> 3] |= flag;
            assert(count < r_native_frame_pvs_face_count);
            assert(r_native_frame_pvs_faces[count++] == expected);
        }
    }
    assert(frags == visit_count && count == r_native_frame_pvs_face_count);
    visit_count = 0;
}

static uint32_t rng = 0x73737431U;
static unsigned next(unsigned limit)
{
    rng = rng * 1664525U + 1013904223U;
    return (rng >> 8) % limit;
}

static void check_plane_sides(void)
{
    mplane_t planes[R_NATIVE_WORLD_PLANE_SLOTS + 1U] = {0};
    const double view[] = {1.0, 0.0, 0.0};
    const double brush_view[] = {-1.0, 0.0, 0.0};
    const double positions[] = {-1.0, -BACKFACE_EPSILON, -0.0, BACKFACE_EPSILON, 1.0};
    msurface_t surface = {0, planes};
    r_native_frame_plane_side_t *cache = r_native_frame_world_plane_sides;
    unsigned i, j, expected_checks = member_checks;

    world.planes = planes;
    world.numplanes = sizeof(planes) / sizeof(planes[0]);
    planes[0].normal[0] = 1.0f;
    for (i = 0; i < sizeof(positions) / sizeof(positions[0]); ++i) {
        double camera[3] = {positions[i], 0.0, 0.0};
        memset(cache, 0, sizeof(r_native_frame_world_plane_sides));
        for (j = 0; j < 32U; ++j) {
            surface.flags = 0;
            assert(frame_face_visible(&world, &surface, camera, cache) ==
                   (positions[i] > BACKFACE_EPSILON));
            surface.flags = SURF_PLANEBACK;
            assert(frame_face_visible(&world, &surface, camera, cache) ==
                   (positions[i] < -BACKFACE_EPSILON));
        }
        assert(member_checks == ++expected_checks);
    }
    assert(frame_face_visible(&world, &surface, brush_view, NULL) == 1);
    assert(member_checks == ++expected_checks);
    surface.flags = 0;
    surface.plane = &planes[R_NATIVE_WORLD_PLANE_SLOTS];
    planes[R_NATIVE_WORLD_PLANE_SLOTS].dist = 1.0f;
    assert(frame_face_visible(&world, &surface, view, cache) == 0);
    surface.plane = planes;
    assert(frame_face_visible(&world, &surface, view, cache) == 1);
    assert(member_checks == expected_checks + 2U);
    surface.plane = planes + world.numplanes;
    assert(frame_face_visible(&world, &surface, view, cache) == -1);
    surface.plane = NULL;
    assert(frame_face_visible(&world, &surface, view, cache) == -1);
    planes[1].dist = NAN;
    surface.plane = &planes[1];
    assert(frame_face_visible(&world, &surface, view, cache) == -1);
    assert(frame_face_visible(&world, &surface, view, cache) == -1);
    printf("Plane cache PASS, 320 orientation checks, view changes, collision and bad planes\n");
}

int main(void)
{
    unsigned generation, i, j, marks_before;
    for (generation = 1; generation <= 512U; ++generation) {
        r_visframecount = (int)generation;
        world.nummarksurfaces = 0;
        for (i = 1; i <= LEAVES; ++i) {
            mleaf_t *leaf = &leaves[i];
            leaf->visframe = next(3) ? r_visframecount : r_visframecount - 1;
            leaf->contents = next(7) ? -1 : CONTENTS_SOLID;
            leaf->nummarksurfaces = (int)next(MAX_LEAF_MARKS);
            leaf->firstmarksurface = &marks[world.nummarksurfaces];
            leaf->efrags = next(3) ? &efrags[i] : NULL;
            efrags[i] = (int)i;
            for (j = 0; j < (unsigned)leaf->nummarksurfaces; ++j)
                marks[world.nummarksurfaces++] = &surfaces[next(ORDINARY_FACES)];
        }
        assert(frame_collect_visible_faces(&world) == 1);
        check_view();
        marks_before = member_checks;
        for (i = 1; i <= LEAVES; ++i) {
            leaves[i].efrags = next(2) ? &efrags[i] : NULL;
            efrags[i] = (int)(i * 100U);
        }
        assert(frame_collect_visible_faces(&world) == 1);
        assert(member_checks == marks_before);
        check_view();
    }
    r_native_frame_pvs_valid = 0;
    world.numleafs = 1;
    world.numsurfaces = world.nummarksurfaces = MAX_MAP_FACES;
    leaves[1].visframe = r_visframecount;
    leaves[1].contents = -1;
    leaves[1].efrags = NULL;
    leaves[1].firstmarksurface = marks;
    leaves[1].nummarksurfaces = MAX_MAP_FACES;
    for (i = 0; i < MAX_MAP_FACES; ++i)
        marks[i] = &surfaces[MAX_MAP_FACES - 1U - i];
    assert(frame_collect_visible_faces(&world) == 1);
    check_view();

    ++r_visframecount;
    leaves[1].visframe = r_visframecount;
    leaves[1].nummarksurfaces = -1;
    assert(frame_collect_visible_faces(&world) < 0 && failure == 2U);
    assert(!r_native_frame_pvs_valid);
    leaves[1].nummarksurfaces = MAX_MAP_FACES;
    leaves[1].firstmarksurface = marks + 1;
    assert(frame_collect_visible_faces(&world) < 0 && failure == 3U);
    assert(!r_native_frame_pvs_valid);
    leaves[1].firstmarksurface = marks;
    marks[0] = surfaces + MAX_MAP_FACES;
    assert(frame_collect_visible_faces(&world) < 0 && failure == 4U);
    assert(!r_native_frame_pvs_valid);
    printf("PVS oracle PASS, 512 cold/warm pairs, %u surface slots, 3 invalid cases\n",
           MAX_MAP_FACES);
    check_plane_sides();
    return 0;
}
