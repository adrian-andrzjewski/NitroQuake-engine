/* Production frame_camera projection scaling contract. */
/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

#include "r_native_frame.h"

typedef struct {
    int x, y, width, height;
} test_vrect_t;

typedef struct {
    double horizontalFieldOfView;
    test_vrect_t vrect;
} test_refdef_t;

typedef struct {
    int width, height;
} test_viddef_t;

typedef struct {
    double near_z, far_z, center_x, center_y, scale_x, scale_y;
    uint32_t left, top, right, bottom;
} test_projection_t;
typedef test_projection_t nq_sst_projection_t;

#define R_NATIVE_FACE_CLIP_PLANES 6U
#define NQ_SST_CLIP_LIMIT 1048576.0
#define CONTENTS_WATER -3
#define CONTENTS_SLIME -4
#define CONTENTS_LAVA -5
#define CYCLE 128
#define AMP (8 * 0x10000)

typedef struct {
    double origin[3], right[3], up[3], forward[3];
    test_projection_t projection;
} r_native_bsp_camera_t;

static test_refdef_t r_refdef;
static test_viddef_t vid;
static float xscale, yscale, xcenter, ycenter;
static float aliasxscale, aliasyscale, xscaleshrink, yscaleshrink;
static double r_origin[3], vright[3], vup[3], vpn[3];
static unsigned checks;
typedef struct { float normal[3], dist; } mplane_t;
typedef mplane_t clipplane_t;
static mplane_t screenedge[4];
static clipplane_t view_clipplanes[4];
static struct { float value; } r_waterwarp;
static struct { double time; } cl;
static int sintable[CYCLE];
static unsigned frustum_transforms, frustum_indexes;

static void VectorNormalize(float normal[3])
{
    float length = (float)sqrt(normal[0] * normal[0] +
            normal[1] * normal[1] + normal[2] * normal[2]);
    unsigned axis;
    for (axis = 0; axis < 3U; ++axis) normal[axis] /= length;
}

static void R_TransformFrustum(void)
{
    ++frustum_transforms;
    memcpy(view_clipplanes, screenedge, sizeof(view_clipplanes));
}

static void R_SetUpFrustumIndexes(void)
{
    ++frustum_indexes;
}

static int frame_finite(double value)
{
    return value == value && value <= 1.7976931348623157e+308 &&
            value >= -1.7976931348623157e+308;
}

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { \
        fprintf(stderr, "camera projection check failed at line %d: %s\n", \
                __LINE__, #condition); \
        return 1; \
    } \
} while (0)

/* PRODUCTION_FUNCTION_INSERTED_HERE */

static void reset_case(int width, int height, int x, int y,
        int view_width, int view_height, float xs, float ys,
        float xc, float yc)
{
    r_refdef.horizontalFieldOfView = 2.0;
    r_refdef.vrect.x = x;
    r_refdef.vrect.y = y;
    r_refdef.vrect.width = view_width;
    r_refdef.vrect.height = view_height;
    vid.width = width;
    vid.height = height;
    xscale = xs;
    yscale = ys;
    xcenter = xc;
    ycenter = yc;
    r_origin[0] = 10.0; r_origin[1] = 20.0; r_origin[2] = 30.0;
    vright[0] = 1.0; vright[1] = 0.0; vright[2] = 0.0;
    vup[0] = 0.0; vup[1] = 1.0; vup[2] = 0.0;
    vpn[0] = 0.0; vpn[1] = 0.0; vpn[2] = 1.0;
}

static int check_face_bounds(void)
{
    static const int16_t points[6][3] = {
        {0, 0, 0}, {-50, 0, 10}, {50, 0, 10},
        {0, 50, 10}, {0, -50, 10}, {0, 0, 32767}
    };
    r_native_bsp_camera_t camera = {
        {0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1},
        {1.0, 65536.0, 320.0, 240.0, 320.0, 320.0, 4, 2, 636, 478}
    };
    r_native_frame_face_plane_t planes[6];
    r_native_frame_face_bounds_t box = {{0}, 1, 1, 0};
    unsigned axis, test;
    for (test = 0U; test < 6U; ++test) {
        if (test == 5U) {
            camera.origin[2] = -32768.0;
            camera.forward[2] = 2.0;
        }
        for (axis = 0U; axis < 3U; ++axis)
            box.corner[axis] = box.corner[axis + 3U] = points[test][axis];
        CHECK(frame_face_planes(&camera, planes));
        CHECK(frame_face_classify(&box, planes) == -1 && box.first_plane == test);
    }
    camera.origin[2] = 0.0;
    camera.forward[2] = 1.0;
    box.corner[0] = box.corner[3] = -9;
    box.corner[1] = box.corner[4] = 0;
    box.corner[2] = box.corner[5] = 10;
    camera.origin[0] = 0.875;
    CHECK(frame_face_planes(&camera, planes) && frame_face_classify(&box, planes) == 0);
    camera.origin[0] += 1.0 / 4096.0;
    CHECK(frame_face_planes(&camera, planes) && frame_face_classify(&box, planes) == 0);
    camera.origin[0] = 0.875 + 1.0 / 1024.0;
    CHECK(frame_face_planes(&camera, planes) && frame_face_classify(&box, planes) == -1);
    camera.origin[0] = 0.0;
    box.corner[0] = box.corner[3] = 0;
    box.corner[2] = box.corner[5] = 2;
    camera.origin[2] = 0.75;
    CHECK(frame_face_planes(&camera, planes) && frame_face_classify(&box, planes) == 0);
    camera.origin[2] -= 1.0 / 4096.0;
    CHECK(frame_face_planes(&camera, planes) && frame_face_classify(&box, planes) == 1);
    camera.origin[2] += 2.0 / 4096.0;
    CHECK(frame_face_planes(&camera, planes) && frame_face_classify(&box, planes) == 0);
    camera.origin[0] = 32768.0;
    CHECK(!frame_face_planes(&camera, planes));
    return 0;
}

static int check_liquid_projection(void)
{
    static const mplane_t base[4] = {
        {{-1.0f, 0.0f, 1.0f}, 0.0f}, {{1.0f, 0.0f, 1.0f}, 0.0f},
        {{0.0f, -1.0f, 1.0f}, 0.0f}, {{0.0f, 1.0f, 1.0f}, 0.0f}
    };
    clipplane_t old_world[4];
    r_native_bsp_camera_t camera;
    int contents;
    unsigned step;
    reset_case(640, 480, 4, 0, 632, 432, 316.0f, 316.0f, 319.5f, 215.5f);
    memcpy(screenedge, base, sizeof(screenedge));
    memset(view_clipplanes, 0, sizeof(view_clipplanes));
    view_clipplanes[0].dist = 7.0f;
    memcpy(old_world, view_clipplanes, sizeof(old_world));
    aliasxscale = aliasyscale = 158.0f;
    xscaleshrink = yscaleshrink = 313.0f;
    for (step = 0U; step < CYCLE; ++step)
        sintable[step] = (int)(AMP + sin(step * 3.14159 * 2 / CYCLE) * AMP);
    frame_begin_liquid_projection(CONTENTS_WATER);
    CHECK(!frustum_transforms);
    r_waterwarp.value = 1.0f;
    frame_begin_liquid_projection(-1);
    frame_begin_liquid_projection(-6);
    cl.time = 1e100;
    frame_begin_liquid_projection(CONTENTS_WATER);
    cl.time = 0.0;
    CHECK(!frustum_transforms && xscale == 316.0f && yscale == 316.0f);

    for (contents = CONTENTS_WATER; contents >= CONTENTS_LAVA; --contents) {
        frame_begin_liquid_projection(contents);
        CHECK(frame_camera(&camera));
        CHECK(camera.projection.left == 4U && camera.projection.right == 636U &&
              camera.projection.top == 0U && camera.projection.bottom == 432U);
        CHECK(camera.projection.center_x == 320.0 && camera.projection.center_y == 216.0);
        CHECK(fabs(camera.projection.scale_x - 316.0 / 0.97) < 0.0001 &&
              fabs(camera.projection.scale_y - 316.0 / 1.03) < 0.0001);
        CHECK(aliasxscale * 2.0f == xscale && aliasyscale * 2.0f == yscale);
        CHECK(fabs(xscaleshrink - 313.0 / 0.97) < 0.0001 &&
              fabs(yscaleshrink - 313.0 / 1.03) < 0.0001);
        CHECK(fabs(screenedge[0].normal[0] / screenedge[0].normal[2] + 1.0 / 0.97) < 0.00001);
        CHECK(fabs(screenedge[2].normal[1] / screenedge[2].normal[2] + 1.0 / 1.03) < 0.00001);
        CHECK(fabs(screenedge[0].normal[0] * screenedge[0].normal[0] +
                   screenedge[0].normal[2] * screenedge[0].normal[2] - 1.0) < 0.00001);
        CHECK(fabs(screenedge[2].normal[1] * screenedge[2].normal[1] +
                   screenedge[2].normal[2] * screenedge[2].normal[2] - 1.0) < 0.00001);
        CHECK(!memcmp(view_clipplanes, screenedge, sizeof(view_clipplanes)));
        R_NativeFrameRestoreProjection();
        CHECK(xscale == 316.0f && yscale == 316.0f &&
              aliasxscale == 158.0f && aliasyscale == 158.0f &&
              xscaleshrink == 313.0f && yscaleshrink == 313.0f);
        CHECK(!memcmp(screenedge, base, sizeof(screenedge)) &&
              !memcmp(view_clipplanes, old_world, sizeof(view_clipplanes)));
    }
    CHECK(frustum_transforms == 3U && frustum_indexes == 6U);
    R_NativeFrameRestoreProjection();
    CHECK(frustum_indexes == 6U);
    cl.time = 3.141592653589793;
    frame_begin_liquid_projection(CONTENTS_WATER);
    CHECK(xscale > 316.0f / 0.97f && yscale < 316.0f / 1.03f);
    R_NativeFrameRestoreProjection();
    return 0;
}

int main(void)
{
    r_native_bsp_camera_t camera;

    /* 320x200 VGA with 0.833 pixel aspect and a 312x198 software viewport. */
    reset_case(320, 200, 4, 1, 312, 198, 156.0f, 130.0f,
            159.5f, 99.5f);
    CHECK(frame_camera(&camera));
    CHECK(camera.projection.center_x == 320.0);
    CHECK(camera.projection.center_y == 240.0);
    CHECK(camera.projection.scale_x == 312.0);
    CHECK(camera.projection.scale_y == 312.0);
    CHECK(camera.projection.left == 8U && camera.projection.top == 2U);
    CHECK(camera.projection.right == 632U && camera.projection.bottom == 478U);
    CHECK(camera.projection.near_z == 1.0 &&
            camera.projection.far_z == 65536.0);
    CHECK(camera.origin[0] == 10.0 && camera.right[0] == 1.0 &&
            camera.up[1] == 1.0 && camera.forward[2] == 1.0);

    /* 320x240 VGA maps 1:1 to a full 640x480 device viewport. */
    reset_case(320, 240, 0, 0, 320, 240, 160.0f, 160.0f,
            159.5f, 119.5f);
    CHECK(frame_camera(&camera));
    CHECK(camera.projection.center_x == 320.0 &&
            camera.projection.center_y == 240.0);
    CHECK(camera.projection.scale_x == 320.0 &&
            camera.projection.scale_y == 320.0);
    CHECK(camera.projection.left == 0U && camera.projection.top == 0U &&
            camera.projection.right == 640U && camera.projection.bottom == 480U);

    /* A reduced software view remains centered and retains its FOV. */
    reset_case(320, 200, 80, 50, 160, 100, 80.0f,
            66.666664f, 159.5f, 99.5f);
    CHECK(frame_camera(&camera));
    CHECK(camera.projection.center_x == 320.0 &&
            camera.projection.center_y == 240.0);
    CHECK(camera.projection.scale_x == 160.0);
    CHECK(camera.projection.scale_y > 159.999 &&
            camera.projection.scale_y < 160.001);
    CHECK(camera.projection.left == 160U && camera.projection.top == 120U &&
            camera.projection.right == 480U && camera.projection.bottom == 360U);

    /* Invalid viewport and scale state fails before projection submission. */
    reset_case(320, 200, 300, 1, 32, 198, 156.0f, 130.0f,
            159.5f, 99.5f);
    CHECK(!frame_camera(&camera));
    reset_case(320, 200, 4, 1, 312, 198, 0.0f, 130.0f,
            159.5f, 99.5f);
    CHECK(!frame_camera(&camera));

    if (check_face_bounds() || check_liquid_projection()) return 1;
    printf("CAMERA_PROJECTION_PASS CHECKS=%u\n", checks);
    return 0;
}
