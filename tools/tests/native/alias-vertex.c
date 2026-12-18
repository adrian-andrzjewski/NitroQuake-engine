/* Host fixture for actual production alias conversion and textured depth state.
 * Source extraction is performed by test-native-alias-vertex.py.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define VID_GRADES 64
#define R_NATIVE_OVERLAY_TEXTURE_SIDE 256U
#define ALIAS_ONSEAM 0x0020
#define MAXALIASVERTS 2000
#define FXTRUE 1
#define GR_CMP_GREATER 4
#define GR_CMP_GEQUAL 6

typedef struct {
    float sow, tow, oow;
} GrTmuvtx;

typedef struct {
    float x, y, z;
    float r, g, b;
    float ooz, a, oow;
    GrTmuvtx tmuvtx[2];
} GrVertex;

typedef struct finalvert_s {
    int v[6];
    int flags;
    float reserved;
} finalvert_t;

static struct {
    int width, height;
} vid;

static int r_native_frame_grade_intensity_valid;
static unsigned char r_native_frame_grade_intensity[64];
static unsigned checks;
static unsigned depth_function_calls;
static unsigned depth_mask_calls;
static int last_depth_function;
static int last_depth_mask;

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, \
                __LINE__, #expression); \
        return 1; \
    } \
    ++checks; \
} while (0)

#define CHECK_NEAR(actual, expected, tolerance) \
    CHECK(((actual) - (expected) <= (tolerance)) && \
          ((expected) - (actual) <= (tolerance)))

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

static void grDepthBufferFunction(int function)
{
    ++depth_function_calls;
    last_depth_function = function;
}

static void grDepthMask(int enabled)
{
    ++depth_mask_calls;
    last_depth_mask = enabled;
}

static void exercise_textured_depth_state(int opaque_alias, int opaque_lightmap_base)
{
    /* PRODUCTION_DEPTH_BLOCK_INSERTED_HERE */
}

static void fill_vertex(finalvert_t *vertex)
{
    memset(vertex, 0, sizeof(*vertex));
    vertex->v[0] = 320;
    vertex->v[1] = 240;
    vertex->v[2] = 64 << 16;
    vertex->v[3] = 32 << 16;
    vertex->v[4] = 31 << 8;
    vertex->v[5] = 1 << 30;
}

static unsigned conversions;

static int exercise_alias_grade_fit(void)
{
    uint8_t translation[VID_GRADES * 256];
    uint8_t palette[256 * 3];
    uint32_t histogram[256], changed_fullbright_histogram[256];
    uint32_t uniform_histogram[256];
    uint8_t fit[VID_GRADES], changed_fit[VID_GRADES], uniform_fit[VID_GRADES];
    uint8_t skin_a[4] = {32, 64, 200, 255};
    uint8_t skin_b[4] = {32, 64, 200, 224};
    uint16_t source_columns[2] = {0, 1};
    uint8_t sampled_a[VID_GRADES], sampled_b[VID_GRADES];
    unsigned grade, source;
    memset(histogram, 0, sizeof(histogram));
    memset(uniform_histogram, 0, sizeof(uniform_histogram));
    for (source = 0; source < 256; ++source) {
        palette[source * 3] = (uint8_t)source;
        palette[source * 3 + 1] = (uint8_t)source;
        palette[source * 3 + 2] = (uint8_t)source;
        uniform_histogram[source] = source < 224 ? 1U : 0U;
        for (grade = 0; grade < VID_GRADES; ++grade) {
            unsigned target = source;
            if (grade && source < 224) {
                unsigned scale = VID_GRADES - 1U - grade;
                unsigned color_scale = source < 128 ? 1U : 2U;
                target = source * scale * color_scale /
                        ((VID_GRADES - 1U) * 2U);
            }
            translation[grade * 256U + source] = (uint8_t)target;
        }
    }
    histogram[32] = 90U;
    histogram[64] = 90U;
    histogram[200] = 10U;
    histogram[255] = 10000U;
    memcpy(changed_fullbright_histogram, histogram, sizeof(histogram));
    changed_fullbright_histogram[255] = 0U;
    CHECK(frame_alias_grade_fit(translation, palette, histogram, fit));
    CHECK(frame_alias_grade_fit(translation, palette,
            changed_fullbright_histogram, changed_fit));
    CHECK(frame_alias_grade_fit(translation, palette,
            uniform_histogram, uniform_fit));
    CHECK(memcmp(fit, changed_fit, sizeof(fit)) == 0);
    CHECK(fit[0] == 255U);
    CHECK(fit[63] == 0U);
    CHECK(fit[32] > 80U && fit[32] < 100U);
    CHECK(fit[32] < uniform_fit[32]);

    CHECK(frame_alias_grade_prepare(translation, palette, skin_a,
            2U, 2U, 2U, 2U, source_columns, sampled_a));
    CHECK(frame_alias_grade_prepare(translation, palette, skin_b,
            2U, 2U, 2U, 2U, source_columns, sampled_b));
    CHECK(memcmp(sampled_a, sampled_b, sizeof(sampled_a)) == 0);
    return 0;
}

static int count_alias_vertex(GrVertex *out, const finalvert_t *in,
        int seam_corrected, int facesfront, int seamfixup, int viewmodel,
        uint32_t source_width, uint32_t source_height,
        uint32_t texture_width, uint32_t texture_height,
        const uint8_t *grade_intensity)
{
    ++conversions;
    return frame_alias_vertex(out, in, seam_corrected, facesfront, seamfixup,
            viewmodel, source_width, source_height, texture_width, texture_height,
            grade_intensity);
}

static int exercise_alias_vertex_cache(void)
{
    /* PRODUCTION_CACHE_DECLARATIONS_INSERTED_HERE */
    struct { int numtriangles, skinwidth, skinheight, seamfixupX16; } batch;
    struct { int facesfront, vertindex[3]; } face;
    const typeof(batch) *descriptor = &batch;
    const typeof(face) *triangle = &face;
    static const int indices[][3] = {
        {0, 1, 2}, {0, 1, 2}, {0, 1, 2}, {0, 33, 66}, {66, 33, 0}, {0, 1, 2}
    };
    finalvert_t model_vertices[67];
    int test, face_index, i, reuse_vertices, seam_corrected, viewmodel;
    const uint8_t *grade_intensity = NULL;
    uint32_t texture_width = 256, texture_height = 128;

    for (test = 0; test < 4; ++test) {
        for (i = 0; i < 67; ++i) {
            fill_vertex(&model_vertices[i]);
            model_vertices[i].v[0] += i + test;
            model_vertices[i].v[2] += i * 2048;
            model_vertices[i].flags = i % 2 == 0 ? ALIAS_ONSEAM : 0;
        }
        batch.numtriangles = test == 3 ? 1 : (int)(sizeof(indices) / sizeof(indices[0]));
        batch.skinwidth = 128 - test * 8;
        batch.skinheight = 128;
        batch.seamfixupX16 = batch.skinwidth << 15;
        seam_corrected = test >= 2;
        viewmodel = test == 1;
        /* PRODUCTION_CACHE_RESET_INSERTED_HERE */
        for (face_index = 0; face_index < batch.numtriangles; ++face_index) {
            const finalvert_t *input[3];
            GrVertex output[3], expected;
            unsigned before = conversions;
            face.facesfront = face_index != 2 && face_index != 4;
            for (i = 0; i < 3; ++i) {
                face.vertindex[i] = indices[face_index][i];
                input[i] = &model_vertices[face.vertindex[i]];
            }
#define frame_alias_vertex count_alias_vertex
            /* PRODUCTION_CACHE_LOOP_INSERTED_HERE */
#undef frame_alias_vertex
            CHECK(i == 3);
            if (face_index == 0) CHECK(conversions == before + 3);
            if (face_index == 1) CHECK(conversions == before);
            for (i = 0; i < 3; ++i) {
                CHECK(frame_alias_vertex(&expected, input[i], seam_corrected,
                        face.facesfront, batch.seamfixupX16, viewmodel,
                        batch.skinwidth, batch.skinheight, texture_width,
                        texture_height, grade_intensity));
                CHECK(memcmp(&output[i], &expected, sizeof(expected)) == 0);
            }
        }
    }
    return 0;
}

int main(void)
{
    finalvert_t input;
    GrVertex world, viewmodel, scaled, seam, fallback;
    GrVertex untouched;
    uint8_t alias_grades[VID_GRADES];
    unsigned grade;

    vid.width = 640;
    vid.height = 480;
    fill_vertex(&input);
    CHECK(frame_alias_vertex(&fallback, &input, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    CHECK_NEAR(fallback.r, (float)(63 - 31) * (255.0f / 63.0f), 0.001f);
    for (grade = 0; grade < VID_GRADES; ++grade)
        r_native_frame_grade_intensity[grade] = 128U;
    r_native_frame_grade_intensity[31] = 173U;
    r_native_frame_grade_intensity_valid = 1;
    memset(alias_grades, 128, sizeof(alias_grades));
    alias_grades[31] = 73U;
    memset(&world, 0, sizeof(world));
    memset(&viewmodel, 0, sizeof(viewmodel));
    CHECK(frame_alias_vertex(&world, &input, 1, 1, 0, 0,
            128, 128, 256, 128, alias_grades));
    CHECK(frame_alias_vertex(&viewmodel, &input, 1, 1, 0, 1,
            128, 128, 256, 128, alias_grades));
    CHECK_NEAR(world.x, 320.0f, 0.001f);
    CHECK_NEAR(world.y, 240.0f, 0.001f);
    CHECK_NEAR(world.oow, 0.5f, 0.00001f);
    CHECK_NEAR(viewmodel.oow, world.oow / 3.0f, 0.00001f);
    CHECK_NEAR(world.ooz, 32767.5f, 0.01f);
    CHECK_NEAR(world.r, 73.0f, 0.001f);
    CHECK_NEAR(world.g, 73.0f, 0.001f);
    CHECK_NEAR(world.b, 73.0f, 0.001f);
    CHECK_NEAR(viewmodel.r, 173.0f, 0.001f);
    CHECK_NEAR(viewmodel.g, 173.0f, 0.001f);
    CHECK_NEAR(viewmodel.b, 173.0f, 0.001f);
    CHECK_NEAR(viewmodel.ooz, world.ooz, 0.01f);
    CHECK_NEAR(viewmodel.tmuvtx[0].oow, viewmodel.oow, 0.00001f);
    CHECK_NEAR(world.tmuvtx[0].sow / world.oow, 128.0f, 0.001f);
    CHECK_NEAR(world.tmuvtx[0].tow / world.oow, 32.0f, 0.001f);
    CHECK_NEAR(viewmodel.tmuvtx[0].sow / viewmodel.oow,
            world.tmuvtx[0].sow / world.oow, 0.001f);
    CHECK_NEAR(viewmodel.tmuvtx[0].tow / viewmodel.oow,
            world.tmuvtx[0].tow / world.oow, 0.001f);
    CHECK_NEAR(viewmodel.tmuvtx[0].sow, world.tmuvtx[0].sow / 3.0f,
            0.001f);

    /* Long-axis normalization keeps a 2:1 skin's short-axis UVs un-stretched. */
    CHECK(frame_alias_vertex(&scaled, &input, 1, 1, 0, 0,
            256, 128, 256, 128, NULL));
    CHECK_NEAR(scaled.tmuvtx[0].sow / scaled.oow, 64.0f, 0.001f);
    CHECK_NEAR(scaled.tmuvtx[0].tow / scaled.oow, 32.0f, 0.001f);

    /* Back-facing seam vertices add the signed 16.16 half-skin correction. */
    input.flags = ALIAS_ONSEAM;
    CHECK(frame_alias_vertex(&seam, &input, 0, 0, 64 << 16, 0,
            128, 128, 256, 128, NULL));
    CHECK_NEAR(seam.tmuvtx[0].sow / seam.oow, 256.0f, 0.001f);
    input.flags = 0;

    memset(&untouched, 0x5A, sizeof(untouched));
    CHECK(!frame_alias_vertex(&untouched, (const finalvert_t *)0, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    CHECK(!frame_alias_vertex((GrVertex *)0, &input, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    CHECK(((const unsigned char *)&untouched)[0] == 0x5A);
    input.v[5] = 0;
    CHECK(!frame_alias_vertex(&untouched, &input, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    input.v[5] = -1;
    CHECK(!frame_alias_vertex(&untouched, &input, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    fill_vertex(&input);
    vid.width = 0;
    CHECK(!frame_alias_vertex(&untouched, &input, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    vid.width = 640;
    vid.height = 0;
    CHECK(!frame_alias_vertex(&untouched, &input, 1, 1, 0, 0,
            128, 128, 256, 128, NULL));
    vid.height = 480;
    CHECK(!frame_alias_vertex(&untouched, &input, 1, 1, 0, 0,
            0, 128, 256, 128, NULL));
    CHECK(!frame_alias_vertex(&untouched, &input, 1, 1, 0, 0,
            128, 0, 256, 128, NULL));

    depth_function_calls = 0;
    depth_mask_calls = 0;
    exercise_textured_depth_state(1, 0);
    CHECK(depth_function_calls == 1);
    CHECK(depth_mask_calls == 1);
    CHECK(last_depth_function == GR_CMP_GEQUAL);
    CHECK(last_depth_mask == FXTRUE);
    depth_function_calls = 0;
    depth_mask_calls = 0;
    exercise_textured_depth_state(0, 0);
    CHECK(depth_function_calls == 1);
    CHECK(depth_mask_calls == 1);
    CHECK(last_depth_function == GR_CMP_GREATER);
    CHECK(last_depth_mask == FXTRUE);
    CHECK(exercise_alias_vertex_cache() == 0);
    CHECK(exercise_alias_grade_fit() == 0);

    printf("ALIAS_VERTEX_PASS CHECKS=%u\n", checks);
    return 0;
}
