/* C89 host regression for world texture aspect coordinates.
 * Exercises the production conversion helper and BSP face visitor.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "renderer/r_native_bsp.h"
#include "renderer/r_native_sst_texture.h"
#include "renderer/r_native_texture_phase.h"
#include "renderer/r_native_world_uv.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>

static model_t model;
static msurface_t surfaces[1];
static mvertex_t vertices[4];
static medge_t edges[4];
static int surfedges[4];
static mtexinfo_t texinfo[1];
static texture_t texture[1];
static texture_t *texture_refs[1];
texture_t *r_notexture_mip;
static r_native_bsp_workspace_t workspace;
static r_native_bsp_camera_t camera;
static r_native_bsp_textured_vertex_t triangles[8][3];
static uint32_t triangle_count;
static uint32_t reused_edges;
static unsigned checks;

enum {
    sst_texture_payload_bytes = 174080U,
    sst_texture_word_capacity = sst_texture_payload_bytes / sizeof(uint32_t),
    sst_texture_source_bytes = 5440U
};

static union {
    uint32_t alignment;
    uint8_t bytes[sizeof(texture_t) + sst_texture_source_bytes];
} sst_texture_source;
static uint8_t sst_texture_payload[sst_texture_payload_bytes];
static uint32_t sst_texture_words[sst_texture_word_capacity];
static nq_sst_allocation_t sst_arena_slots[128];
static nq_sst_arena_t sst_arena;

typedef struct {
    uint32_t reads, writes;
    uint32_t offset[128], value[128];
    uint32_t upload_reads, upload_drains, tmu_spans, tmu_words;
} sst_fixture_t;

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "BSP_UV_ASPECT_FAIL=LINE%u\n", (unsigned)__LINE__); \
        return 0; \
    } \
    ++checks; \
} while (0)

static int setup(uint32_t width, uint32_t height);

static int near(double actual, double expected)
{
    double difference = actual - expected;
    if (difference < 0.0) difference = -difference;
    return difference < 0.000001;
}

static int sst_read32(void *context, uint32_t offset, uint32_t *value)
{
    sst_fixture_t *fixture = (sst_fixture_t *)context;
    if (!fixture || !value || offset != 0U) return -1;
    ++fixture->reads;
    *value = 63U;
    return 0;
}

static int sst_write32(void *context, uint32_t offset, uint32_t value)
{
    sst_fixture_t *fixture = (sst_fixture_t *)context;
    if (!fixture || fixture->writes >= 128U) return -1;
    fixture->offset[fixture->writes] = offset;
    fixture->value[fixture->writes] = value;
    ++fixture->writes;
    return 0;
}

static int sst_upload_read32(void *context, uint32_t offset, uint32_t *value)
{
    sst_fixture_t *fixture = (sst_fixture_t *)context;
    if (!fixture || !value) return -1;
    if (offset != 0x300U && offset != 0x304U && offset != 0x30cU)
        return -1;
    ++fixture->upload_reads;
    *value = 0U;
    return 0;
}

static int sst_tmu_span(void *context, uint32_t offset,
        const uint32_t *words, uint32_t count)
{
    sst_fixture_t *fixture = (sst_fixture_t *)context;
    if (!fixture || (offset & 3U) || offset > 0x200000U ||
        count > (0x200000U - offset) / 4U || (count && !words))
        return -1;
    ++fixture->tmu_spans;
    fixture->tmu_words += count;
    return 0;
}

static int sst_upload_drain(void *context)
{
    sst_fixture_t *fixture = (sst_fixture_t *)context;
    if (!fixture) return -1;
    ++fixture->upload_drains;
    return 0;
}

static int sst_upload_write32(void *context, uint32_t offset, uint32_t value)
{
    return sst_write32(context, offset, value);
}

static int visitor_sst_submit(void)
{
    sst_fixture_t fixture;
    nq_sst_device_t device;
    nq_sst_io_t io;
    nq_sst_upload_io_t upload_io;
    r_native_sst_texture_workspace_t texture_workspace;
    nq_tex_palette_t palette;
    nq_sst_sampling_t sampling_before;
    texture_t *source_texture = (texture_t *)sst_texture_source.bytes;
    nq_sst_handle_t texture_handle;
    nq_sst_sampling_t sampling;
    nq_sst_result_t raster_result = NQ_SST_INVALID;
    nq_sst_allocation_t allocation;
    nq_tex_plan_t filler_plan;
    uint32_t source_offset, mip, palette_index;
    uint32_t submitted = UINT_MAX, triangles_started = 0U, depth_starts = 0U;
    uint32_t i, high_base_writes = 0U;
    nq_sst_handle_t filler_handle;

    CHECK(setup(64U, 64U));
    memset(&fixture, 0, sizeof(fixture));
    memset(&device, 0, sizeof(device));
    memset(&io, 0, sizeof(io));
    memset(&upload_io, 0, sizeof(upload_io));
    memset(&texture_workspace, 0, sizeof(texture_workspace));
    memset(&palette, 0, sizeof(palette));
    memset(&sst_arena, 0, sizeof(sst_arena));
    memset(sst_texture_source.bytes, 0, sizeof(sst_texture_source.bytes));
    memset(sst_texture_payload, 0, sizeof(sst_texture_payload));
    memset(sst_texture_words, 0, sizeof(sst_texture_words));
    memcpy(source_texture->name, "med3_0", 7U);
    source_texture->width = 64U;
    source_texture->height = 64U;
    source_offset = (uint32_t)sizeof(*source_texture);
    for (mip = 0U; mip < 4U; ++mip) {
        uint32_t side = 64U >> mip;
        uint32_t bytes = side * side;
        source_texture->offsets[mip] = (int)source_offset;
        memset(sst_texture_source.bytes + source_offset, (int)(32U + mip * 24U), bytes);
        source_offset += bytes;
    }
    CHECK(source_offset == sizeof(*source_texture) + sst_texture_source_bytes);
    for (palette_index = 0U; palette_index < 256U; ++palette_index) {
        palette.rgb[palette_index][0] = (uint8_t)palette_index;
        palette.rgb[palette_index][1] = (uint8_t)(255U - palette_index);
        palette.rgb[palette_index][2] = (uint8_t)(palette_index ^ 0x55U);
    }
    CHECK(NQ_SST_ArenaInit(&sst_arena, sst_arena_slots, 128U,
            0x200000U) == NQ_TEX_OK);
    upload_io.context = &fixture;
    upload_io.mmio_read = sst_upload_read32;
    upload_io.mmio_write = sst_upload_write32;
    upload_io.tmu_span = sst_tmu_span;
    upload_io.drain = sst_upload_drain;
    io.context = &fixture;
    io.read32 = sst_read32;
    io.write32 = sst_write32;
    device.io = io;
    device.read_budget = 64U;
    device.state = NQ_SST_MODE_READY;
    device.owns_control = 1;
    device.tmu_link_owned = 1;
    device.depth_ready = 1;
    device.draw_buffer = NQ_SST_BUFFER_BACK;
    texture_handle.owner = &sst_arena;
    texture_handle.generation = 77U;
    texture_handle.index = 88U;
    memset(&sampling, 0x5a, sizeof(sampling));
    memcpy(&sampling_before, &sampling, sizeof(sampling));
    CHECK(R_NativeSSTTextureUpload(source_texture,
            (uint32_t)sizeof(sst_texture_source.bytes), &palette, 1,
            &device, &upload_io, &sst_arena, 0x200000U,
            &texture_workspace, sst_texture_payload, 1U,
            sst_texture_words, sst_texture_word_capacity, &texture_handle,
            &sampling) == NQ_SST_INVALID);
    CHECK(texture_handle.owner == &sst_arena &&
            texture_handle.generation == 77U && texture_handle.index == 88U);
    CHECK(!memcmp(&sampling, &sampling_before, sizeof(sampling)));
    CHECK(sst_arena.count == 0U && fixture.writes == 0U &&
            fixture.tmu_spans == 0U && fixture.upload_drains == 0U);
    device.state = NQ_SST_FAULT;
    CHECK(R_NativeSSTTextureUpload(source_texture,
            (uint32_t)sizeof(sst_texture_source.bytes), &palette, 1,
            &device, &upload_io, &sst_arena, 0x200000U,
            &texture_workspace, sst_texture_payload,
            sizeof(sst_texture_payload), sst_texture_words,
            sst_texture_word_capacity, &texture_handle, &sampling) ==
            NQ_SST_STATE_ERROR);
    CHECK(sst_arena.count == 0U && fixture.writes == 0U &&
            fixture.tmu_spans == 0U && fixture.upload_drains == 0U);
    device.state = NQ_SST_MODE_READY;
    upload_io.tmu_span = NULL;
    CHECK(R_NativeSSTTextureUpload(source_texture,
            (uint32_t)sizeof(sst_texture_source.bytes), &palette, 1,
            &device, &upload_io, &sst_arena, 0x200000U,
            &texture_workspace, sst_texture_payload,
            sizeof(sst_texture_payload), sst_texture_words,
            sst_texture_word_capacity, &texture_handle, &sampling) ==
            NQ_SST_INVALID);
    CHECK(sst_arena.count == 0U && fixture.writes == 0U &&
            fixture.tmu_spans == 0U && fixture.upload_drains == 0U);
    upload_io.tmu_span = sst_tmu_span;
    CHECK(R_NativeSSTTextureUpload(source_texture,
            (uint32_t)sizeof(sst_texture_source.bytes), &palette, 1,
            &device, &upload_io, &sst_arena, 0x100000U,
            &texture_workspace, sst_texture_payload,
            sizeof(sst_texture_payload), sst_texture_words,
            sst_texture_word_capacity, &texture_handle, &sampling) ==
            NQ_SST_INVALID);
    CHECK(sst_arena.count == 0U && fixture.writes == 0U &&
            fixture.tmu_spans == 0U && fixture.upload_drains == 0U);
    CHECK(NQ_TexturePlan(256U, 256U, 1U, NQ_TEX_RGB565,
            &filler_plan) == NQ_TEX_OK);
    for (i = 0U; i < 10U; ++i)
        CHECK(NQ_SST_ArenaReserve(&sst_arena, &filler_plan,
                &filler_handle) == NQ_TEX_OK);
    CHECK(sst_arena.cursor > 0x100000U && sst_arena.count == 10U);
    CHECK(R_NativeSSTTextureUpload(source_texture,
            (uint32_t)sizeof(sst_texture_source.bytes), &palette, 1,
            &device, &upload_io, &sst_arena, 0x200000U,
            &texture_workspace, sst_texture_payload,
            sizeof(sst_texture_payload), sst_texture_words,
            sst_texture_word_capacity, &texture_handle, &sampling) ==
            NQ_SST_OK);
    CHECK(NQ_SST_ArenaResolve(&sst_arena, &texture_handle, &allocation) ==
            NQ_TEX_OK);
    CHECK(sampling.base_word == allocation.base_word &&
            sampling.base_word > 0x1ffffU &&
            sampling.base_word <= NQ_SST_TEXBASE_MAX_2MIB_WORD && sampling.lod ==
            texture_workspace.download.first_lod);
    CHECK(allocation.begin > 0x100000U && allocation.end <= 0x200000U);
    CHECK((sampling.textureMode & (15U << 8)) == (10U << 8));
    CHECK(sampling.bilinear && (sampling.textureMode &
            NQ_SST_TEXTURE_PERSPECTIVE));
    CHECK(texture_workspace.download.count == 4U &&
            texture_workspace.download.words == 2720U);
    CHECK(fixture.upload_reads == 3U && fixture.tmu_spans == 120U &&
            fixture.tmu_words == 2720U &&
            fixture.upload_drains == 3U);
    for (i = 0U; i < fixture.writes; ++i)
        if (fixture.offset[i] == 0x30cU &&
                fixture.value[i] == allocation.base_word) ++high_base_writes;
    CHECK(high_base_writes == 1U);
    texture[0] = *source_texture;
    CHECK(R_NativeBSP_SubmitBaseTextureFaceSST1(&model, 0U, NULL, &camera,
            &workspace, &device, &sampling, &raster_result, &submitted) ==
            NQ_BSP_OK);
    CHECK(raster_result == NQ_SST_OK && submitted == 2U);
    CHECK(fixture.reads > 0U && fixture.writes == 72U);
    CHECK(device.depth_encoding == NQ_SST_DEPTH_ENCODING_Z);
    for (i = 0U; i < fixture.writes; ++i) {
        if (fixture.offset[i] == 0x080U) ++triangles_started;
        if (fixture.offset[i] == 0x02cU && fixture.value[i] != 0U)
            ++depth_starts;
    }
    CHECK(triangles_started == 2U && depth_starts == 2U);

    CHECK(setup(64U, 64U));
    memset(&fixture, 0, sizeof(fixture));
    memset(&device, 0, sizeof(device));
    io.context = &fixture;
    device.io = io;
    device.read_budget = 64U;
    device.state = NQ_SST_MODE_READY;
    device.owns_control = 1;
    device.depth_ready = 1;
    device.draw_buffer = NQ_SST_BUFFER_BACK;
    CHECK(NQ_SST_SamplingDefault(&sampling, 1U, 0U, 1) == NQ_SST_OK);
    CHECK(NQ_SST_SamplingSetGeometry(&sampling, 64U, 64U) == NQ_SST_OK);
    CHECK(NQ_SST_SamplingSetPerspective(&sampling, 1) == NQ_SST_OK);
    texture[0].name[0] = '{';
    raster_result = NQ_SST_OK;
    submitted = UINT_MAX;
    CHECK(R_NativeBSP_SubmitBaseTextureFaceSST1(&model, 0U, NULL, &camera,
            &workspace, &device, &sampling, &raster_result, &submitted) ==
            NQ_BSP_STOPPED);
    CHECK(raster_result == NQ_SST_UNSUPPORTED && submitted == 0U);
    CHECK(fixture.reads == 0U && fixture.writes == 0U);
    return 1;
}

static int helper_shape(uint32_t width, uint32_t height,
        double expected_s, double expected_t)
{
    double to_glide, to_texel, s, t, recovered_s, recovered_t;
    CHECK(r_native_world_uv_scale(width, height, &to_glide, &to_texel));
    CHECK(near((double)width * to_glide, expected_s));
    CHECK(near((double)height * to_glide, expected_t));
    s = (double)width * 0.375;
    t = (double)height * 0.625;
    recovered_s = s * to_glide * to_texel;
    recovered_t = t * to_glide * to_texel;
    CHECK(near(recovered_s, s));
    CHECK(near(recovered_t, t));
    return 1;
}

static int render_capture(void *context, uint32_t surface_index,
        const msurface_t *surface, const mtexinfo_t *face_texinfo,
        const texture_t *face_texture,
        const r_native_bsp_textured_vertex_t triangle[3])
{
    (void)context;
    if (surface_index != 0U || surface != &surfaces[0] ||
        face_texinfo != &texinfo[0] || face_texture != &texture[0] ||
        triangle_count >= 8U)
        return 0;
    if (workspace.retains_projected_edge) {
        if (!triangle_count ||
            memcmp(&triangles[triangle_count - 1U][0], &triangle[0], sizeof(triangle[0])) ||
            memcmp(&triangles[triangle_count - 1U][2], &triangle[1], sizeof(triangle[1])))
            return 0;
        ++reused_edges;
    }
    memcpy(triangles[triangle_count], triangle, sizeof(triangles[0]));
    ++triangle_count;
    return 1;
}

static int setup(uint32_t width, uint32_t height)
{
    static const float positions[4][3] = {
        {-1.0f, -1.0f, 4.0f}, {1.0f, -1.0f, 4.0f},
        {1.0f, 1.0f, 4.0f}, {-1.0f, 1.0f, 4.0f}
    };
    uint32_t i;
    memset(&model, 0, sizeof(model));
    memset(surfaces, 0, sizeof(surfaces));
    memset(vertices, 0, sizeof(vertices));
    memset(edges, 0, sizeof(edges));
    memset(surfedges, 0, sizeof(surfedges));
    memset(texinfo, 0, sizeof(texinfo));
    memset(texture, 0, sizeof(texture));
    memset(&workspace, 0, sizeof(workspace));
    memset(&camera, 0, sizeof(camera));
    memset(triangles, 0, sizeof(triangles));
    triangle_count = 0U;
    reused_edges = 0U;

    model.type = mod_brush;
    model.surfaces = surfaces;
    model.numsurfaces = 1;
    model.firstmodelsurface = 0;
    model.nummodelsurfaces = 1;
    model.vertexes = vertices;
    model.numvertexes = 4;
    model.edges = edges;
    model.numedges = 4;
    model.surfedges = surfedges;
    model.numsurfedges = 4;
    model.texinfo = texinfo;
    model.numtexinfo = 1;
    model.textures = texture_refs;
    model.numtextures = 1;
    texture_refs[0] = &texture[0];

    texture[0].width = width;
    texture[0].height = height;
    surfaces[0].extents[0] = (int)width;
    surfaces[0].extents[1] = (int)height;
    texinfo[0].texture = &texture[0];
    texinfo[0].vecs[0][0] = (float)width * 0.5f;
    texinfo[0].vecs[0][3] = (float)width * 0.5f;
    texinfo[0].vecs[1][1] = (float)height * 0.5f;
    texinfo[0].vecs[1][3] = (float)height * 0.5f;
    surfaces[0].firstedge = 0;
    surfaces[0].numedges = 4;
    surfaces[0].texinfo = &texinfo[0];
    for (i = 0; i < 4U; ++i) {
        edges[i].v[0] = (uint16_t)i;
        edges[i].v[1] = (uint16_t)((i + 1U) % 4U);
        surfedges[i] = (int)i;
        memcpy(vertices[i].position, positions[i], sizeof(positions[i]));
    }

    camera.right[0] = 1.0;
    camera.up[1] = 1.0;
    camera.forward[2] = 1.0;
    camera.projection.near_z = 1.0;
    camera.projection.far_z = 100.0;
    camera.projection.center_x = 320.0;
    camera.projection.center_y = 240.0;
    camera.projection.scale_x = 64.0;
    camera.projection.scale_y = 64.0;
    camera.projection.left = 0;
    camera.projection.top = 0;
    camera.projection.right = 640;
    camera.projection.bottom = 480;
    return NQ_BSP_WorkspaceInit(&workspace.topology) == NQ_BSP_OK;
}

static int visitor_shape(uint32_t width, uint32_t height,
        uint32_t expected_s, uint32_t expected_t)
{
    uint32_t emitted = UINT_MAX;
    int32_t min_s = INT_MAX, max_s = INT_MIN;
    int32_t min_t = INT_MAX, max_t = INT_MIN;
    int32_t min_light_s = INT_MAX, max_light_s = INT_MIN;
    int32_t min_light_t = INT_MAX, max_light_t = INT_MIN;
    uint32_t i, j;
    CHECK(setup(width, height));
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    CHECK(reused_edges == 1U);
    CHECK(!memcmp(&triangles[0][0], &triangles[1][0], sizeof(triangles[0][0])));
    CHECK(!memcmp(&triangles[0][2], &triangles[1][1], sizeof(triangles[0][2])));
    for (i = 0; i < triangle_count; ++i) for (j = 0; j < 3U; ++j) {
        const r_native_bsp_textured_vertex_t *vertex = &triangles[i][j];
        if (vertex->raster.s_over_w_14_18 < min_s) min_s = vertex->raster.s_over_w_14_18;
        if (vertex->raster.s_over_w_14_18 > max_s) max_s = vertex->raster.s_over_w_14_18;
        if (vertex->raster.t_over_w_14_18 < min_t) min_t = vertex->raster.t_over_w_14_18;
        if (vertex->raster.t_over_w_14_18 > max_t) max_t = vertex->raster.t_over_w_14_18;
        if (vertex->light_s_over_w_14_18 < min_light_s) min_light_s = vertex->light_s_over_w_14_18;
        if (vertex->light_s_over_w_14_18 > max_light_s) max_light_s = vertex->light_s_over_w_14_18;
        if (vertex->light_t_over_w_14_18 < min_light_t) min_light_t = vertex->light_t_over_w_14_18;
        if (vertex->light_t_over_w_14_18 > max_light_t) max_light_t = vertex->light_t_over_w_14_18;
    }
    /* z=4 gives oow=1/4, so 65536 interpolant units represent one Glide UV. */
    CHECK(min_s == 0 && min_t == 0);
    CHECK(max_s == (int32_t)(expected_s * 65536U));
    CHECK(max_t == (int32_t)(expected_t * 65536U));
    CHECK(min_light_s == 0 && min_light_t == 0);
    CHECK(max_light_s == (int32_t)(width * 4096U));
    CHECK(max_light_t == (int32_t)(height * 4096U));
    return 1;
}

static int visitor_repeat_boundaries(void)
{
    uint32_t period, emitted;
    int sign, fraction;

    for (period = 16U; period <= 256U; period <<= 1) {
        for (sign = -1; sign <= 1; sign += 2) {
            for (fraction = -1; fraction <= 1; ++fraction) {
                double offset = sign * 2.0 * period + fraction * 0.25;
                double local = offset - (int32_t)(offset / period) * (double)period;
                int32_t s = (int32_t)(local * (256.0 / period) * 65536.0);
                CHECK(setup(period, period));
                texinfo[0].vecs[0][3] += (float)offset;
                texinfo[0].vecs[1][3] -= (float)offset;
                CHECK(R_NativeBSP_VisitGlideFace(&model, 0, NULL, &camera, &workspace,
                        NULL, 0, 0, render_capture, NULL, &emitted) == NQ_BSP_OK);
                CHECK(emitted == 2U && triangle_count == 2U);
                CHECK(triangles[0][0].raster.s_over_w_14_18 == s);
                CHECK(triangles[0][0].raster.t_over_w_14_18 == -s);
                CHECK(triangles[0][0].light_s_over_w_14_18 == (int32_t)(offset * 4096.0));
            }
        }
    }
    return 1;
}

static int visitor_glide_clip_ranges(void)
{
    r_native_bsp_textured_vertex_t expected[2][3];
    uint32_t emitted;

    CHECK(setup(64U, 64U));
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, NULL, &camera, &workspace,
            NULL, 0, 0, render_capture, NULL, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    memcpy(expected, triangles, sizeof(expected));

    camera.projection.near_z = 3.5;
    camera.projection.far_z = 4.5;
    triangle_count = 0U;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, NULL, &camera, &workspace,
            NULL, 0, 0, render_capture, NULL, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    CHECK(!memcmp(expected, triangles, sizeof(expected)));

    camera.projection.near_z = 4.5;
    triangle_count = 0U;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, NULL, &camera, &workspace,
            NULL, 0, 0, render_capture, NULL, &emitted) == NQ_BSP_INVALID);
    CHECK(triangle_count == 0U);
    camera.projection.near_z = 0.5 / NQ_SST_CLIP_LIMIT;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, NULL, &camera, &workspace,
            NULL, 0, 0, render_capture, NULL, &emitted) == NQ_BSP_INVALID);
    CHECK(triangle_count == 0U);
    return 1;
}

static int visitor_crop_shape(int32_t min_s, int32_t min_t,
        int32_t extent_s, int32_t extent_t, uint32_t expected_s,
        uint32_t expected_t)
{
    r_native_world_texture_view_t view;
    uint32_t emitted = UINT_MAX;
    int32_t min_s_uv = INT_MAX, max_s_uv = INT_MIN;
    int32_t min_t_uv = INT_MAX, max_t_uv = INT_MIN;
    int32_t min_light_s = INT_MAX, max_light_s = INT_MIN;
    int32_t min_light_t = INT_MAX, max_light_t = INT_MIN;
    uint32_t i, j;
    CHECK(setup(288U, 64U));
    surfaces[0].texturemins[0] = min_s;
    surfaces[0].texturemins[1] = min_t;
    surfaces[0].extents[0] = (int)extent_s;
    surfaces[0].extents[1] = (int)extent_t;
    texinfo[0].vecs[0][0] = (float)extent_s * 0.5f;
    texinfo[0].vecs[0][3] = (float)min_s + (float)extent_s * 0.5f;
    texinfo[0].vecs[1][1] = (float)extent_t * 0.5f;
    texinfo[0].vecs[1][3] = (float)min_t + (float)extent_t * 0.5f;
    CHECK(r_native_world_texture_view(288U, 64U,
            surfaces[0].texturemins[0], surfaces[0].texturemins[1],
            surfaces[0].extents[0], surfaces[0].extents[1], &view));
    CHECK(view.cropped && view.width == expected_s && view.height == expected_t);
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    for (i = 0; i < triangle_count; ++i) for (j = 0; j < 3U; ++j) {
        const r_native_bsp_textured_vertex_t *vertex = &triangles[i][j];
        if (vertex->raster.s_over_w_14_18 < min_s_uv) min_s_uv = vertex->raster.s_over_w_14_18;
        if (vertex->raster.s_over_w_14_18 > max_s_uv) max_s_uv = vertex->raster.s_over_w_14_18;
        if (vertex->raster.t_over_w_14_18 < min_t_uv) min_t_uv = vertex->raster.t_over_w_14_18;
        if (vertex->raster.t_over_w_14_18 > max_t_uv) max_t_uv = vertex->raster.t_over_w_14_18;
        if (vertex->light_s_over_w_14_18 < min_light_s) min_light_s = vertex->light_s_over_w_14_18;
        if (vertex->light_s_over_w_14_18 > max_light_s) max_light_s = vertex->light_s_over_w_14_18;
        if (vertex->light_t_over_w_14_18 < min_light_t) min_light_t = vertex->light_t_over_w_14_18;
        if (vertex->light_t_over_w_14_18 > max_light_t) max_light_t = vertex->light_t_over_w_14_18;
    }
    CHECK(min_s_uv == 0 && min_t_uv == 0);
    CHECK(max_s_uv == (int32_t)(extent_s * (256U /
            (expected_s > expected_t ? expected_s : expected_t)) * 65536U));
    CHECK(max_t_uv == (int32_t)(extent_t * (256U /
            (expected_s > expected_t ? expected_s : expected_t)) * 65536U));
    CHECK(min_light_s == 0 && min_light_t == 0);
    CHECK(max_light_s == extent_s * 4096 && max_light_t == extent_t * 4096);
    return 1;
}

static int visitor_large_tile_origin(int turbulent)
{
    uint32_t emitted = UINT_MAX;
    int32_t min_s = INT_MAX, max_s = INT_MIN;
    int32_t min_t = INT_MAX, max_t = INT_MIN;
    int32_t min_light_s = INT_MAX, max_light_s = INT_MIN;
    int32_t min_light_t = INT_MAX, max_light_t = INT_MIN;
    uint32_t i, j;
    CHECK(setup(64U, 64U));
    surfaces[0].texturemins[0] = -8192;
    surfaces[0].texturemins[1] = -8192;
    surfaces[0].extents[0] = 16384;
    surfaces[0].extents[1] = 16384;
    surfaces[0].flags = turbulent ? SURF_DRAWTURB : 0;
    texinfo[0].vecs[0][0] = 1.0f;
    texinfo[0].vecs[0][3] = 864.0f;
    texinfo[0].vecs[1][1] = -1.0f;
    texinfo[0].vecs[1][3] = -752.0f;
    workspace.failure_stage = UINT_MAX;
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    CHECK(workspace.failure_stage == 0U);
    for (i = 0; i < triangle_count; ++i) for (j = 0; j < 3U; ++j) {
        const r_native_bsp_textured_vertex_t *vertex = &triangles[i][j];
        if (vertex->raster.s_over_w_14_18 < min_s) min_s = vertex->raster.s_over_w_14_18;
        if (vertex->raster.s_over_w_14_18 > max_s) max_s = vertex->raster.s_over_w_14_18;
        if (vertex->raster.t_over_w_14_18 < min_t) min_t = vertex->raster.t_over_w_14_18;
        if (vertex->raster.t_over_w_14_18 > max_t) max_t = vertex->raster.t_over_w_14_18;
        if (vertex->light_s_over_w_14_18 < min_light_s) min_light_s = vertex->light_s_over_w_14_18;
        if (vertex->light_s_over_w_14_18 > max_light_s) max_light_s = vertex->light_s_over_w_14_18;
        if (vertex->light_t_over_w_14_18 < min_light_t) min_light_t = vertex->light_t_over_w_14_18;
        if (vertex->light_t_over_w_14_18 > max_light_t) max_light_t = vertex->light_t_over_w_14_18;
    }
    /* At z=4 the 64-texel Glide scale cancels perspective. Ordinary tiles
     * wrap every 64 texels; turbulent sine phases repeat every 128. */
    CHECK(min_s == (turbulent ? 95 : 31) * 262144);
    CHECK(max_s == (turbulent ? 97 : 33) * 262144);
    CHECK(min_t == 15 * 262144 && max_t == 17 * 262144);
    CHECK(min_light_s == 9055 * 4096 && max_light_s == 9057 * 4096);
    CHECK(min_light_t == 7439 * 4096 && max_light_t == 7441 * 4096);
    return 1;
}

static int visitor_clipped_fans(void)
{
    uint32_t emitted = UINT_MAX, i, at_left = 0U;
    r_native_bsp_textured_vertex_t expected[3][3];
    CHECK(setup(64U, 64U));
    vertices[0].position[0] = -22.0f; vertices[0].position[1] = -1.0f;
    vertices[1].position[0] = -24.0f; vertices[1].position[1] = 0.0f;
    vertices[2].position[0] = -22.0f; vertices[2].position[1] = 1.0f;
    vertices[3].position[0] = -18.0f; vertices[3].position[1] = 0.0f;
    /* The first fan triangle is outside the left plane. The second
     * crosses that plane and still shares the first and third corners. */
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 1U && triangle_count == 1U);
    CHECK(reused_edges == 0U);
    for (i = 0; i < 3U; ++i) {
        const r_native_bsp_textured_vertex_t *vertex = &triangles[0][i];
        CHECK(vertex->raster.reciprocal_w_2_30 == 268435456U);
        if (vertex->raster.screen.x == 0) {
            ++at_left;
            CHECK(vertex->raster.s_over_w_14_18 == 32 * 262144);
            CHECK(vertex->light_s_over_w_14_18 == -608 * 4096);
        } else {
            CHECK(vertex->raster.screen.x == 32 * 16);
            CHECK(vertex->raster.s_over_w_14_18 == 96 * 262144);
            CHECK(vertex->light_s_over_w_14_18 == -544 * 4096);
        }
    }
    CHECK(at_left == 2U);

    /* One clipped source triangle expands to a quad, followed by one
     * ordinary source triangle. The two emitted parts of the quad share
     * their projected coordinates and attributes. */
    CHECK(setup(64U, 64U));
    vertices[1].position[0] = 24.0f;
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 3U && triangle_count == 3U);
    CHECK(reused_edges == 1U);
    CHECK(!memcmp(&triangles[0][0], &triangles[1][0], sizeof(triangles[0][0])));
    CHECK(!memcmp(&triangles[0][2], &triangles[1][1], sizeof(triangles[0][2])));

    memcpy(expected, triangles, sizeof(expected));
    for (i = 0U; i < 3U; ++i) {
        unsigned corner;
        for (corner = 0U; corner < 3U; ++corner)
            expected[i][corner].raster.depth_z = 0U;
    }
    triangle_count = 0U;
    reused_edges = 0U;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, 0, &camera, &workspace,
            NULL, 0, 0, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 3U && triangle_count == 3U);
    CHECK(reused_edges == 1U);
    CHECK(!memcmp(expected, triangles, sizeof(expected)));
    return 1;
}

static int cached_face_matches(r_native_bsp_transform_cache_t *transforms)
{
    r_native_bsp_textured_vertex_t expected[2][3];
    uint32_t emitted;
    triangle_count = 0U;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, 0, &camera, &workspace,
            NULL, 0, 0, render_capture, NULL, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    memcpy(expected, triangles, sizeof(expected));
    triangle_count = 0U;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, 0, &camera, &workspace,
            transforms, 0, 1, render_capture, NULL, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    CHECK(!memcmp(expected, triangles, sizeof(expected)));
    triangle_count = 0U;
    CHECK(R_NativeBSP_VisitGlideFace(&model, 0, 0, &camera, &workspace,
            transforms, 1, 1, render_capture, NULL, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    CHECK(!memcmp(expected, triangles, sizeof(expected)));
    return 1;
}

static int visitor_transform_cache(void)
{
    r_native_bsp_transform_cache_t transforms = {0};
    CHECK(setup(64U, 64U));
    /* A colliding tag represents vertex 132 in slot 0. */
    transforms.vertex_keys[0] = 133U;
    CHECK(cached_face_matches(&transforms));
    CHECK(transforms.vertex_keys[0] == 1U);

    /* A different face sharing these vertices supplies its own texture axes. */
    texinfo[0].vecs[0][3] += 4.0f;
    CHECK(cached_face_matches(&transforms));

    camera.origin[2] = 0.25;
    memset(transforms.vertex_keys, 0, sizeof(transforms.vertex_keys));
    memset(transforms.texture_members, 0, sizeof(transforms.texture_members));
    CHECK(cached_face_matches(&transforms));
    CHECK(transforms.points[0].z == 3.75);
    return 1;
}

static int visitor_texture_membership_cache(void)
{
    r_native_bsp_transform_cache_t cache = {0};
    model_t other;
    texture_t unrelated = {0};
    texture_t *other_refs[] = {&unrelated};

    CHECK(setup(64U, 64U));
    CHECK(R_NativeBSP_TextureMemberCached(&model, &texture[0], &cache));
    CHECK(R_NativeBSP_TextureMemberCached(&model, &texture[0], &cache));
    CHECK(!R_NativeBSP_TextureMemberCached(&model, &unrelated, &cache));
    CHECK(!R_NativeBSP_TextureMemberCached(&model, NULL, &cache));

    other = model;
    other.textures = other_refs;
    other.numtextures = 1;
    CHECK(!R_NativeBSP_TextureMemberCached(&other, &texture[0], &cache));
    CHECK(R_NativeBSP_TextureMemberCached(&other, &unrelated, &cache));
    CHECK(!R_NativeBSP_TextureMemberCached(&model, &unrelated, &cache));

    memset(cache.texture_members, 0, sizeof(cache.texture_members));
    texture_refs[0] = &unrelated;
    CHECK(!R_NativeBSP_TextureMemberCached(&model, &texture[0], &cache));
    CHECK(R_NativeBSP_TextureMemberCached(&model, &unrelated, &cache));
    texture_refs[0] = &texture[0];
    return 1;
}

static int visitor_missing_texture(void)
{
    uint32_t emitted = UINT_MAX;
    texture_t unrelated = {0};
    CHECK(setup(16U, 16U));
    texture_refs[0] = NULL;
    CHECK(!R_NativeBSP_TextureMember(&model, &texture[0]));
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_INVALID);
    CHECK(triangle_count == 0U);

    r_notexture_mip = &texture[0];
    CHECK(!R_NativeBSP_TextureMember(&model, NULL));
    CHECK(R_NativeBSP_TextureMember(&model, r_notexture_mip));
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);

    model.textures = NULL;
    model.numtextures = 0;
    triangle_count = 0U;
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, &unrelated, &camera,
            &workspace, render_capture, 0, &emitted) == NQ_BSP_INVALID);
    CHECK(triangle_count == 0U);
    CHECK(R_NativeBSP_VisitTexturedFace(&model, 0, 0, &camera, &workspace,
            render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2U && triangle_count == 2U);
    r_notexture_mip = NULL;
    return 1;
}

int main(void)
{
    double scale, inverse;
    double phase_s, phase_t;
    int32_t face_one_mins[2] = {288, -320};
    int32_t face_one_extents[2] = {224, 64};
    int32_t face_two_mins[2] = {512, -320};
    int32_t face_two_extents[2] = {64, 64};
    r_native_world_texture_view_t view;
    checks = 0U;
    if (!helper_shape(64U, 32U, 256.0, 128.0) ||
        !helper_shape(32U, 64U, 128.0, 256.0) ||
        !helper_shape(64U, 64U, 256.0, 256.0) ||
        !visitor_sst_submit() ||
        !visitor_shape(64U, 32U, 256U, 128U) ||
        !visitor_shape(32U, 64U, 128U, 256U) ||
        !visitor_shape(64U, 64U, 256U, 256U) ||
        !visitor_repeat_boundaries() || !visitor_glide_clip_ranges() ||
        !r_native_world_texture_view(288U, 64U, face_one_mins[0],
            face_one_mins[1], face_one_extents[0], face_one_extents[1],
            &view) || !view.cropped ||
        view.source_x != 0U || view.source_y != 0U ||
        view.width != 256U || view.height != 64U ||
        !r_native_world_texture_view(288U, 64U, face_two_mins[0],
            face_two_mins[1], face_two_extents[0], face_two_extents[1],
            &view) || !view.cropped ||
        view.source_x != 224U || view.source_y != 0U ||
        view.width != 128U || view.height != 64U ||
        !visitor_crop_shape(288, -320, 224, 64, 256U, 64U) ||
        !visitor_crop_shape(512, -320, 64, 64, 128U, 64U) ||
        !visitor_crop_shape(-16, -8, 32, 16, 64U, 32U) ||
        !visitor_large_tile_origin(0) ||
        !visitor_large_tile_origin(1) ||
        !visitor_clipped_fans() || !visitor_transform_cache() ||
        !visitor_texture_membership_cache() || !visitor_missing_texture() ||
        r_native_world_texture_view(288U, 64U, 0, 0, 256, 32, &view))
        return 1;
    CHECK(r_native_world_texture_view(64U, 32U, 16, -16, 32, 16, &view));
    CHECK(!view.cropped);
    CHECK(r_native_world_texture_phase(64U, 32U, 16, -16, &view,
            &phase_s, &phase_t));
    CHECK(phase_s == 64.0 && phase_t == 64.0);
    CHECK(r_native_world_texture_phase(64U, 32U, -16, -16, &view,
            &phase_s, &phase_t));
    CHECK(phase_s == 192.0 && phase_t == 64.0);
    CHECK(r_native_world_texture_view(288U, 64U, 512, -320, 64, 64,
            &view));
    CHECK(view.cropped);
    CHECK(r_native_world_texture_phase(288U, 64U, 512, -320, &view,
            &phase_s, &phase_t));
    CHECK(phase_s == 0.0 && phase_t == 0.0);
    CHECK(r_native_world_texture_view(128U, 192U, 64, 0, 96, 192, &view));
    CHECK(view.cropped && view.width == 128U && view.height == 256U);
    CHECK(view.source_x == 0U && view.source_y == 0U);
    CHECK(r_native_world_texture_phase(128U, 192U, 64, 0, &view, &phase_s, &phase_t));
    CHECK(phase_s == 64.0 && phase_t == 0.0);
    CHECK(r_native_world_texture_view(128U, 192U, -32, 0, 96, 192, &view));
    CHECK(view.width == 128U && view.height == 256U && view.source_x == 0U && view.source_y == 0U);
    CHECK(r_native_world_texture_phase(128U, 192U, -32, 0, &view, &phase_s, &phase_t));
    CHECK(phase_s == 96.0 && phase_t == 0.0);
    CHECK(r_native_world_texture_view(192U, 128U, 48, -32, 176, 96, &view));
    CHECK(view.cropped && view.width == 256U && view.height == 128U);
    CHECK(view.source_x == 48U && view.source_y == 0U);
    CHECK(r_native_world_texture_phase(192U, 128U, 48, -32, &view, &phase_s, &phase_t));
    CHECK(phase_s == 0.0 && phase_t == 96.0);
    scale = 19.0;
    inverse = 23.0;
    CHECK(!r_native_world_uv_scale(0U, 32U, &scale, &inverse));
    CHECK(scale == 19.0 && inverse == 23.0);
    printf("BSP_UV_ASPECT_PASS CHECKS=%u\n", checks);
    return 0;
}
