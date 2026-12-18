/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define R_NATIVE_SKY_GRID_MAX_DIVISIONS 32
#define SKY_MAX_TRIANGLES (R_NATIVE_SKY_GRID_MAX_DIVISIONS * \
        R_NATIVE_SKY_GRID_MAX_DIVISIONS)

typedef struct {
    float sow, tow, oow;
} GrTmuVertex;

typedef struct {
    float x, y, z, r, g, b, a, oow, ooz;
    GrTmuVertex tmuvtx[1];
} GrVertex;

typedef struct {
    int32_t x, y;
} sky_screen_point_t;

typedef struct {
    sky_screen_point_t screen;
} nq_sst_textured_vertex_t;

typedef struct {
    unsigned triangles;
    unsigned sky_triangles;
} r_native_frame_sink_t;

typedef struct {
    int width, height;
} sky_rect_t;

typedef struct {
    sky_rect_t vrect;
} sky_refdef_t;

typedef struct {
    int width, height;
} sky_video_t;

static sky_video_t vid;
static sky_refdef_t r_refdef;
static float vpn[3], vright[3], vup[3];
float skytime, skyspeed;
static unsigned sky_vertex_calls;
static unsigned capture_count;
static unsigned capture_overflow;
static GrVertex captured[SKY_MAX_TRIANGLES][3];
static GrVertex reference[SKY_MAX_TRIANGLES][3];
static int capture_reference;
static int r_native_frame_sky_used;

/* Model reservation, generation changes, and upload for the sky fault test. */
typedef uint8_t byte;
typedef int GrMipMapId_t;
enum { GR_NULL_MIPMAP_HANDLE = -1, GR_TMU0, GR_MIPMAPLEVELMASK_BOTH,
    GR_TEXFMT_RGB_565, GR_MIPMAP_DISABLE, GR_LOD_128, GR_ASPECT_1x1,
    GR_TEXTURECLAMP_WRAP, GR_TEXTUREFILTER_POINT_SAMPLED, FXFALSE,
    R_NATIVE_TEXTURE_CLASS_SKY, SKY_TEST_HANDLE };
typedef struct { unsigned width, height, offsets[4]; } texture_t;
typedef struct { texture_t texture; byte pixels[256U * 128U]; } fixture_sky_t;
static fixture_sky_t sky_a = {{256, 128, {sizeof(texture_t)}}, {0}};
static fixture_sky_t sky_b = {{256, 128, {sizeof(texture_t)}}, {0}};
static byte sky_palette[768];
static byte *host_basepal = sky_palette;
static uint16_t r_native_frame_sky_pixels[128U * 128U];
static GrMipMapId_t r_native_frame_sky_mipmap = GR_NULL_MIPMAP_HANDLE;
static uint32_t r_native_frame_arena_generation, r_native_frame_sky_generation;
static uint32_t r_native_frame_sky_palette_hash, r_native_frame_sky_hash_value;
static int r_framecount, r_native_frame_sky_hash_frame = -1;
static unsigned r_native_frame_sky_phase;
static int r_native_frame_sky_allocation_blocked;
static int r_native_frame_idle_failed;
static const texture_t *r_native_frame_sky_source;
static const byte *r_native_frame_sky_hash_palette;
static unsigned sky_rejections, sky_attempts, sky_resets, sky_uploads, sky_drains;

static void grSstIdle(void) { ++sky_drains; }

static int frame_wait_idle(const char *cause)
{
    (void)cause;
    grSstIdle();
    return 1;
}

static GrMipMapId_t frame_texture_allocate(int resource_class, ...)
{
    assert(resource_class == R_NATIVE_TEXTURE_CLASS_SKY);
    ++sky_attempts;
    if (sky_rejections) {
        --sky_rejections;
        return GR_NULL_MIPMAP_HANDLE;
    }
    return SKY_TEST_HANDLE;
}

static int frame_texture_cache_reset(int drain, const char *cause)
{
    assert(drain && strcmp(cause, "sky-allocation-failed") == 0);
    ++sky_resets;
    ++r_native_frame_arena_generation;
    r_native_frame_sky_mipmap = GR_NULL_MIPMAP_HANDLE;
    return 1;
}

static void guTexDownloadMipMap(GrMipMapId_t handle, const void *pixels,
        const void *table)
{
    assert(handle == SKY_TEST_HANDLE && pixels == r_native_frame_sky_pixels && !table);
    ++sky_uploads;
}

static int frame_finite(double value);
static double frame_sky_sqrt(double value);
static int frame_sky_vertex(float x, float y, GrVertex *vertex);
static void frame_sky_grid_point(const float points[3][2], int i, int j,
        int divisions, float *x, float *y);
static int frame_sky_draw_vertices(r_native_frame_sink_t *sink,
        const GrVertex *a, const GrVertex *b, const GrVertex *c);
static int frame_sky_grid_vertices(const float points[3][2], int row,
        int divisions, GrVertex *vertices);
static int frame_sky_draw_triangle(r_native_frame_sink_t *sink,
        const nq_sst_textured_vertex_t triangle[3]);

static void grDrawTriangle(const GrVertex *a, const GrVertex *b,
        const GrVertex *c)
{
    GrVertex (*target)[3] = capture_reference ? reference : captured;
    if (capture_count >= SKY_MAX_TRIANGLES) {
        capture_overflow = 1;
        return;
    }
    target[capture_count][0] = *a;
    target[capture_count][1] = *b;
    target[capture_count][2] = *c;
    ++capture_count;
}

static void frame_submit_triangle_profiled(const GrVertex *a, const GrVertex *b,
        const GrVertex *c)
{
    grDrawTriangle(a, b, c);
}

/* This is the previous uncached emission loop, retained as the exact oracle. */
static int reference_draw_one(float ax, float ay, float bx, float by,
        float cx, float cy)
{
    GrVertex a, b, c;
    if (!frame_sky_vertex(ax, ay, &a) || !frame_sky_vertex(bx, by, &b) ||
        !frame_sky_vertex(cx, cy, &c))
        return 0;
    grDrawTriangle(&a, &b, &c);
    return 1;
}

static int reference_draw_triangle(const nq_sst_textured_vertex_t triangle[3])
{
    float points[3][2];
    double longest = 0.0;
    int divisions, edge, i, j;
    for (edge = 0; edge < 3; ++edge) {
        int next = (edge + 1) % 3;
        double x = (double)triangle[next].screen.x -
                (double)triangle[edge].screen.x;
        double y = (double)triangle[next].screen.y -
                (double)triangle[edge].screen.y;
        double length;
        if (x < 0.0) x = -x;
        if (y < 0.0) y = -y;
        length = (x + y) / 16.0;
        if (!frame_finite(length)) return 0;
        if (length > longest) longest = length;
        points[edge][0] = (float)triangle[edge].screen.x / 16.0f;
        points[edge][1] = (float)triangle[edge].screen.y / 16.0f;
    }
    divisions = (int)(longest / 32.0);
    if ((double)divisions * 32.0 < longest) ++divisions;
    if (divisions < 1) divisions = 1;
    if (divisions > 32) divisions = 32;
    for (j = 0; j < divisions; ++j) {
        for (i = 0; i < divisions - j; ++i) {
            float x00, y00, x10, y10, x01, y01;
            frame_sky_grid_point(points, i, j, divisions, &x00, &y00);
            frame_sky_grid_point(points, i + 1, j, divisions, &x10, &y10);
            frame_sky_grid_point(points, i, j + 1, divisions, &x01, &y01);
            if (!reference_draw_one(x00, y00, x10, y10, x01, y01))
                return 0;
            if (i + j + 2 <= divisions) {
                float x11, y11;
                frame_sky_grid_point(points, i + 1, j + 1, divisions,
                        &x11, &y11);
                if (!reference_draw_one(x10, y10, x11, y11, x01, y01))
                    return 0;
            }
        }
    }
    return 1;
}

/* PRODUCTION_SKY_GRID_HELPERS_INSERTED_HERE */

static void check_allocation_recovery(void)
{
    GrMipMapId_t handle = GR_NULL_MIPMAP_HANDLE;
    int uploaded = 1;
    unsigned i;
    sky_rejections = 2;
    assert(!frame_sky_texture_upload(&sky_a.texture, &handle, &uploaded));
    assert(handle == GR_NULL_MIPMAP_HANDLE && !uploaded);
    for (i = 0; i < 20; ++i)
        assert(!frame_sky_texture_upload(&sky_a.texture, &handle, &uploaded));
    assert(sky_attempts == 2 && sky_resets == 1 && sky_uploads == 0);

    /* Match frame_render's rearm before the new view. */
    ++r_framecount;
    r_native_frame_sky_allocation_blocked = 0;
    assert(frame_sky_texture_upload(&sky_a.texture, &handle, &uploaded));
    assert(handle == SKY_TEST_HANDLE && uploaded);
    assert(frame_sky_texture_upload(&sky_a.texture, &handle, &uploaded) && !uploaded);
    assert(sky_attempts == 3 && sky_resets == 1 && sky_uploads == 1);

    ++r_native_frame_arena_generation;
    sky_rejections = 1;
    assert(frame_sky_texture_upload(&sky_a.texture, &handle, &uploaded));
    assert(handle == SKY_TEST_HANDLE && uploaded);
    assert(sky_attempts == 5 && sky_resets == 2 && sky_uploads == 2);
    assert(!r_native_frame_sky_allocation_blocked);
    puts("SKY_ALLOCATION_RECOVERY_PASS persistent_retry=bounded next_frame=ready transient=ready");
}

static void check_material_composition(void)
{
    GrMipMapId_t handle;
    int uploaded;
    unsigned x, y, phase;
    sky_palette[3] = 255;
    sky_palette[7] = 255;
    sky_palette[11] = 255;
    for (y = 0; y < 128U; ++y) {
        memset(sky_a.pixels + y * 256U + 128U, 1, 128);
        memset(sky_b.pixels + y * 256U + 128U, 2, 128);
        for (x = 0; x < 128U; ++x)
            sky_a.pixels[y * 256U + x] = ((x + 3U * y) % 7U) ? 0 : 3;
    }
    ++r_framecount;
    skyspeed = 1.0f;
    for (phase = 0; phase < 128U; ++phase) {
        skytime = (float)phase;
        assert(frame_sky_texture_upload(&sky_a.texture, &handle, &uploaded) && uploaded);
        for (y = 0; y < 128U; ++y)
            for (x = 0; x < 128U; ++x) {
                unsigned sample = (x + phase) % 128U + 3U * ((y + phase) % 128U);
                assert(r_native_frame_sky_pixels[y * 128U + x] ==
                       (sample % 7U ? 0xf800U : 0x001fU));
            }
    }
    r_native_frame_sky_used = 1;
    assert(frame_sky_texture_upload(&sky_b.texture, &handle, &uploaded) && uploaded);
    assert(sky_drains == 1 && r_native_frame_sky_pixels[0] == 0x07e0U);
    skytime += 128.0f;
    assert(frame_sky_texture_upload(&sky_b.texture, &handle, &uploaded) && !uploaded);
    ++r_native_frame_arena_generation;
    sky_b.pixels[128] = 1;
    assert(frame_sky_texture_upload(&sky_b.texture, &handle, &uploaded) && uploaded);
    assert(r_native_frame_sky_pixels[0] == 0xf800U);
    sky_b.texture.offsets[0] = 0;
    assert(!frame_sky_texture_upload(&sky_b.texture, &handle, &uploaded));
    puts("SKY_MATERIAL_PASS phases=128 texels_per_phase=16384 same_phase_switch=ready reload=ready");
}

static int run_case(int case_number, const int32_t coordinates[6])
{
    nq_sst_textured_vertex_t triangle[3];
    r_native_frame_sink_t sink;
    unsigned optimized_calls, optimized_triangles, reference_calls;
    int divisions, i;
    for (i = 0; i < 3; ++i) {
        triangle[i].screen.x = coordinates[i * 2];
        triangle[i].screen.y = coordinates[i * 2 + 1];
    }
    memset(&sink, 0, sizeof(sink));
    capture_count = capture_overflow = sky_vertex_calls = 0U;
    capture_reference = 0;
    r_native_frame_sky_used = 0;
    if (!frame_sky_draw_triangle(&sink, triangle) || capture_overflow ||
        !r_native_frame_sky_used || sink.triangles != capture_count ||
        sink.sky_triangles != capture_count)
        return case_number * 10 + 1;
    optimized_calls = sky_vertex_calls;
    optimized_triangles = capture_count;
    if (!optimized_triangles || optimized_triangles > SKY_MAX_TRIANGLES)
        return case_number * 10 + 2;

    capture_count = capture_overflow = sky_vertex_calls = 0U;
    capture_reference = 1;
    if (!reference_draw_triangle(triangle) || capture_overflow ||
        capture_count != optimized_triangles)
        return case_number * 10 + 3;
    reference_calls = sky_vertex_calls;
    if (memcmp(captured, reference,
                optimized_triangles * sizeof(captured[0])) != 0)
        return case_number * 10 + 4;
    divisions = 1;
    while ((unsigned)(divisions * divisions) < optimized_triangles)
        ++divisions;
    if ((unsigned)(divisions * divisions) != optimized_triangles ||
        optimized_calls != (unsigned)((divisions + 1) * (divisions + 2) / 2) ||
        reference_calls != optimized_triangles * 3U ||
        (divisions > 1 && optimized_calls >= reference_calls))
        return case_number * 10 + 5;
    printf("SKY_GRID_CASE=%d TRIANGLES=%u VERTICES=%u->%u\n", case_number,
            optimized_triangles, reference_calls, optimized_calls);
    return 0;
}

int main(void)
{
    static const int32_t cases[][6] = {
        {0, 0, 16 * 320, 0, 0, 16 * 240},
        {0, 0, 16 * 640, 0, 0, 16 * 480},
        {16 * 4, 16 * 8, 16 * 29, 16 * 12, 16 * 10, 16 * 30},
        {-16 * 38, 16 * 70, 16 * 588, 16 * 19, 16 * 101, 16 * 422},
        {16 * 51, -16 * 34, 16 * 603, 16 * 455, -16 * 11, 16 * 211},
        {0, 0, 0, 0, 0, 0}
    };
    unsigned i;
    vid.width = 640;
    vid.height = 480;
    r_refdef.vrect.width = 632;
    r_refdef.vrect.height = 432;
    vpn[0] = 1.0f; vpn[1] = 0.0f; vpn[2] = 0.0f;
    vright[0] = 0.0f; vright[1] = 1.0f; vright[2] = 0.0f;
    vup[0] = 0.0f; vup[1] = 0.0f; vup[2] = 1.0f;
    skytime = 97.0f;
    skyspeed = 8.0f;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        int result = run_case((int)i + 1, cases[i]);
        if (result) {
            fprintf(stderr, "sky grid case failed: %d\n", result);
            return 1;
        }
    }
    puts("SKY_GRID_CACHE_PASS cases=6 exact_triangle_stream=yes");
    check_allocation_recovery();
    check_material_composition();
    return 0;
}
