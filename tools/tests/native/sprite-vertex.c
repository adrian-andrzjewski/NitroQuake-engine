/* Host fixture for the production Glide sprite UV and vertex conversion.
 * Source extraction is performed by test-native-sprite-vertex.py.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define R_NATIVE_OVERLAY_TEXTURE_SIDE 256U
#define R_NATIVE_OVERLAY_SCRATCH_COUNT 9U
#define R_NATIVE_OVERLAY_SCRATCH_ASPECTS 4U
#define R_NATIVE_OVERLAY_SCRATCH_SLOTS \
    (R_NATIVE_OVERLAY_SCRATCH_COUNT * R_NATIVE_OVERLAY_SCRATCH_ASPECTS)
#define R_NATIVE_GLIDE_NEAR_Z 1.0f
#define MAXWORKINGVERTS 20

typedef int GrAspectRatio_t;
#define GR_ASPECT_1x1 0
#define GR_ASPECT_2x1 1
#define GR_ASPECT_4x1 2
#define GR_ASPECT_8x1 3

typedef enum {
    GR_LOD_1, GR_LOD_2, GR_LOD_4, GR_LOD_8, GR_LOD_16,
    GR_LOD_32, GR_LOD_64, GR_LOD_128, GR_LOD_256
} GrLOD_t;

typedef struct {
    uint32_t long_side;
    uint32_t width, height;
    uint32_t slot;
    GrLOD_t lod;
    GrAspectRatio_t aspect;
} r_native_overlay_texture_plan_t;

typedef struct {
    float sow, tow, oow;
} GrTmuvtx;

typedef struct {
    float x, y, z, r, g, b, ooz, a, oow;
    GrTmuvtx tmuvtx[2];
} GrVertex;

typedef struct {
    float u, v, zi, s, t;
} emitpoint_t;

typedef float vec3_t[3];
typedef float vec5_t[5];
static vec3_t r_origin = {128.0f, 64.0f, 32.0f};
static float xscale = 320.0f, yscale = 320.0f;
static float xcenter = 319.5f, ycenter = 215.5f;

#define VectorSubtract(a,b,c) do { \
    (c)[0] = (a)[0] - (b)[0]; (c)[1] = (a)[1] - (b)[1]; \
    (c)[2] = (a)[2] - (b)[2]; \
} while (0)

static void TransformVector(const vec3_t input, vec3_t output)
{
    output[0] = input[1];
    output[1] = input[2];
    output[2] = input[0];
}

static struct {
    int width;
    int height;
} vid;

static unsigned checks;

#define CHECK(value) do { \
    ++checks; \
    if (!(value)) { \
        fprintf(stderr, "check %u failed at %s:%d\n", checks, \
                __FILE__, __LINE__); \
        return 1; \
    } \
} while (0)

#define CHECK_NEAR(actual, expected, tolerance) \
    CHECK(((actual) - (expected) <= (tolerance)) && \
          ((expected) - (actual) <= (tolerance)))

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

static int check_near_winding(void)
{
    vec5_t winding[] = {
        {128.5f, 63.0f, 33.0f, 0.0f, 0.0f},
        {129.5f, 65.0f, 33.0f, 2.0f, 0.0f},
        {129.5f, 65.0f, 31.0f, 2.0f, 2.0f},
        {128.5f, 63.0f, 31.0f, 0.0f, 2.0f}
    };
    emitpoint_t out[MAXWORKINGVERTS + 1];
    GrVertex packed;
    int i;
    CHECK(frame_clip_sprite_near(winding, 4, out) == 4);
    CHECK(out[0].u == xcenter && out[3].u == xcenter);
    CHECK(out[0].v == ycenter - yscale && out[3].v == ycenter + yscale);
    CHECK(out[0].s == 1.0f && out[3].s == 1.0f);
    CHECK(out[0].t == 0.0f && out[3].t == 2.0f);
    CHECK(out[0].zi == 1.0f && out[3].zi == 1.0f);
    for (i = 0; i < 4; ++i) {
        CHECK(frame_sprite_vertex(&packed, &out[i], 128.0f));
        CHECK(packed.ooz <= 65535.0f && packed.ooz > 0.0f);
    }
    winding[0][0] = 129.0f;
    CHECK(frame_clip_sprite_near(winding, 4, out) == 4);
    CHECK(out[0].zi == 1.0f && out[0].s == 0.0f);
    CHECK(out[1].zi < 1.0f && out[1].s == 2.0f);
    for (i = 0; i < 4; ++i) winding[i][0] = 128.5f;
    CHECK(frame_clip_sprite_near(winding, 4, out) == 0);
    winding[3][2] = INFINITY;
    CHECK(frame_clip_sprite_near(winding, 4, out) == -1);
    return 0;
}

int main(void)
{
    GrVertex output, untouched;
    emitpoint_t input;
    r_native_overlay_texture_plan_t plan;
    float uv_scale;

    vid.width = 640;
    vid.height = 480;
    if (check_near_winding()) return 1;
    memset(&input, 0, sizeof(input));
    input.u = 320.0f;
    input.v = 240.0f;
    input.zi = 0.5f;
    input.s = 96.0f;
    input.t = 48.0f;

    CHECK(frame_sprite_uv_scale(96U, 48U, &uv_scale));
    CHECK_NEAR(uv_scale, 2.0f, 0.0001f);
    CHECK(frame_overlay_texture_plan(96U, 48U, &plan));
    CHECK(plan.long_side == 128U);
    CHECK(plan.width == 128U);
    CHECK(plan.height == 64U);
    CHECK(plan.slot == 29U);
    CHECK(plan.lod == GR_LOD_128);
    CHECK(plan.aspect == GR_ASPECT_2x1);
    CHECK(frame_sprite_vertex(&output, &input, uv_scale));
    CHECK_NEAR(output.x, 320.0f, 0.001f);
    CHECK_NEAR(output.y, 240.0f, 0.001f);
    CHECK_NEAR(output.oow, 0.5f, 0.0001f);
    CHECK_NEAR(output.ooz, 32767.5f, 0.01f);
    CHECK_NEAR(output.tmuvtx[0].sow / output.oow, 192.0f, 0.001f);
    CHECK_NEAR(output.tmuvtx[0].tow / output.oow, 96.0f, 0.001f);

    CHECK(frame_sprite_uv_scale(48U, 96U, &uv_scale));
    CHECK_NEAR(uv_scale, 2.0f, 0.0001f);
    CHECK(frame_sprite_uv_scale(64U, 32U, &uv_scale));
    CHECK_NEAR(uv_scale, 4.0f, 0.0001f);
    input.s = 64.0f;
    input.t = 32.0f;
    CHECK(frame_sprite_vertex(&output, &input, uv_scale));
    CHECK_NEAR(output.tmuvtx[0].sow / output.oow, 256.0f, 0.001f);
    CHECK_NEAR(output.tmuvtx[0].tow / output.oow, 128.0f, 0.001f);

    CHECK(frame_sprite_uv_scale(256U, 128U, &uv_scale));
    CHECK_NEAR(uv_scale, 1.0f, 0.0001f);
    CHECK(frame_sprite_uv_scale(1U, 1U, &uv_scale));
    CHECK_NEAR(uv_scale, 256.0f, 0.0001f);
    CHECK(!frame_sprite_uv_scale(0U, 1U, &uv_scale));
    CHECK(!frame_sprite_uv_scale(257U, 1U, &uv_scale));
    CHECK(!frame_sprite_uv_scale(1U, 0U, &uv_scale));
    CHECK(!frame_sprite_uv_scale(1U, 1U, NULL));

    memset(&untouched, 0x5a, sizeof(untouched));
    CHECK(!frame_sprite_vertex(&untouched, &input, 0.0f));
    CHECK(((const unsigned char *)&untouched)[0] == 0x5a);
    CHECK(!frame_sprite_vertex(&untouched, NULL, 1.0f));
    CHECK(!frame_sprite_vertex(NULL, &input, 1.0f));
    input.zi = 0.0f;
    CHECK(!frame_sprite_vertex(&untouched, &input, 1.0f));
    input.zi = 0.5f;
    vid.width = 0;
    CHECK(!frame_sprite_vertex(&untouched, &input, 1.0f));
    vid.width = 640;
    vid.height = 0;
    CHECK(!frame_sprite_vertex(&untouched, &input, 1.0f));

    printf("SPRITE_VERTEX_PASS CHECKS=%u\n", checks);
    return 0;
}
