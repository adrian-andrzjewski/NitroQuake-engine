/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual engine types and independent ring oracle. No assets or GPU access.
 * Shared verbatim by the host fixture and the later DOS diagnostic observer.
 */
#include "renderer/r_native_bsp.h"
#include "renderer/r_native_texture.h"
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "engine-texture.c"
#define NQ_FULLBRIGHT_OBSERVER
#include "engine-fullbright.c"
#undef NQ_FULLBRIGHT_OBSERVER

static model_t brush_model, brush_old_model;
static msurface_t brush_surfaces[8], brush_old_surfaces[8];
static mvertex_t brush_vertices[65536], brush_old_vertices[65536];
static medge_t brush_edges[32770], brush_old_edges[32770];
static int brush_refs[32774], brush_old_refs[32774];
static nq_bsp_triangle_t brush_triangles[20];
static nq_bsp_workspace_t brush_workspace;
static uint32_t brush_checks;
static mtexinfo_t brush_texinfo[1];
static texture_t brush_textures[2];
static texture_t *brush_texture_refs[2];
texture_t *r_notexture_mip;
static r_native_bsp_workspace_t render_workspace;
static r_native_bsp_camera_t render_camera;
static r_native_bsp_textured_vertex_t render_triangles[16][3];
static uint32_t render_count, render_stop_after;
#define CHECK(c) do { if (!(c)) { printf("BSP_ENGINE_FAIL=LINE%u\n", (unsigned)__LINE__); return 0; } } while (0)

static void brush_fixture(uint32_t count, uint32_t rotation, uint32_t reverse)
{
    uint32_t i;
    memset(&brush_model, 0, sizeof(brush_model));
    memset(brush_surfaces, 0x37, sizeof(brush_surfaces));
    memset(brush_edges, 0x6d, sizeof(brush_edges));
    memset(brush_refs, 0x59, sizeof(brush_refs));
    memset(brush_vertices, 0x53, sizeof(brush_vertices));
    brush_model.type = mod_brush;
    brush_model.surfaces = brush_surfaces; brush_model.numsurfaces = 8;
    brush_model.firstmodelsurface = 2; brush_model.nummodelsurfaces = 2;
    brush_model.vertexes = brush_vertices; brush_model.numvertexes = 65536;
    brush_model.edges = brush_edges; brush_model.numedges = (int)count + 1;
    brush_model.surfedges = brush_refs; brush_model.numsurfedges = (int)count + 3;
    brush_surfaces[2].firstedge = -1; /* A different global surface, never selected. */
    brush_surfaces[3].firstedge = 3; brush_surfaces[3].numedges = (int)count;
    for (i = 0; i < count; ++i) {
        uint32_t a = reverse ? (rotation + count - i) % count : (rotation + i) % count;
        uint32_t b = reverse ? (rotation + count - i - 1U) % count : (rotation + i + 1U) % count;
        uint32_t side = (i + rotation) & 1U;
        brush_edges[i+1U].v[side] = (uint16_t)(65535U - 40503U * a);
        brush_edges[i+1U].v[1U-side] = (uint16_t)(65535U - 40503U * b);
        brush_refs[3U+i] = side ? -(int)(i+1U) : (int)(i+1U);
    }
}

static void brush_snapshot(void)
{
    memcpy(&brush_old_model, &brush_model, sizeof(brush_model));
    memcpy(brush_old_surfaces, brush_surfaces, sizeof(brush_surfaces));
    memcpy(brush_old_edges, brush_edges, sizeof(brush_edges));
    memcpy(brush_old_refs, brush_refs, sizeof(brush_refs));
    memcpy(brush_old_vertices, brush_vertices, sizeof(brush_vertices));
}

static int brush_unchanged(void)
{
    return !memcmp(&brush_old_model, &brush_model, sizeof(brush_model)) &&
        !memcmp(brush_old_surfaces, brush_surfaces, sizeof(brush_surfaces)) &&
        !memcmp(brush_old_edges, brush_edges, sizeof(brush_edges)) &&
        !memcmp(brush_old_refs, brush_refs, sizeof(brush_refs)) &&
        !memcmp(brush_old_vertices, brush_vertices, sizeof(brush_vertices));
}

static int brush_accept(uint32_t n, uint32_t rotation, uint32_t reverse)
{
    r_native_bsp_face_t view;
    uint32_t i, j, written = 0xabcdef12U;
    brush_fixture(n, rotation, reverse); brush_snapshot();
    memset(&view, 0xa7, sizeof(view)); memset(brush_triangles, 0xa7, sizeof(brush_triangles));
    CHECK(R_NativeBSP_FaceView(&brush_model, 3, &view) == NQ_BSP_OK);
    CHECK(view.topology.edges == brush_edges && view.topology.surfedges == brush_refs &&
        view.topology.edge_stride == sizeof(medge_t) && view.topology.edge_count == n+1U &&
        view.topology.surfedge_count == n+3U && view.topology.vertex_count == 65536U &&
        view.first == 3 && view.count == n);
    CHECK(NQ_BSP_FaceTriangles(&view.topology, view.first, view.count, &brush_workspace,
        brush_triangles, 20, &written) == NQ_BSP_OK && written == n-2U);
    for (i = 0; i < written; ++i) for (j = 0; j < 3; ++j) {
        uint32_t offset = j ? i+j : 0;
        uint32_t index = reverse ? (rotation+n-offset)%n : (rotation+offset)%n;
        CHECK(brush_triangles[i].vertex[j] == (uint16_t)(65535U-40503U*index));
    }
    for (i = written; i < 20; ++i) for (j = 0; j < 3; ++j)
        CHECK(brush_triangles[i].vertex[j] == 0xa7a7U);
    CHECK(brush_unchanged()); ++brush_checks;
    return 1;
}

static int brush_reject(const model_t *model, uint32_t index, r_native_bsp_face_t *out,
                        nq_bsp_result_t expected)
{
    r_native_bsp_face_t saved;
    memcpy(&saved, out, sizeof(saved)); brush_snapshot();
    CHECK(R_NativeBSP_FaceView(model, index, out) == expected);
    CHECK(!memcmp(&saved, out, sizeof(saved)) && brush_unchanged());
    ++brush_checks; return 1;
}

static int render_capture(void *context, uint32_t index, const msurface_t *surface,
    const mtexinfo_t *texinfo, const texture_t *texture,
    const r_native_bsp_textured_vertex_t triangle[3])
{
    (void)context;
    if (render_count == render_stop_after) return 0;
    if (index != 3U || surface != &brush_surfaces[3] ||
        texinfo != &brush_texinfo[0] ||
        (texture != &brush_textures[0] && texture != &brush_textures[1]) ||
        render_count >= 16U) return 0;
    memcpy(render_triangles[render_count], triangle, sizeof(render_triangles[0]));
    ++render_count;
    return 1;
}

static int render_fixture(void)
{
    static const float positions[4][3] = {
        {-1.0f,-1.0f,4.0f}, {1.0f,-1.0f,4.0f},
        {1.0f,1.0f,4.0f}, {-1.0f,1.0f,4.0f}
    };
    uint32_t i;
    brush_fixture(4, 0, 0);
    memset(brush_texinfo, 0, sizeof(brush_texinfo));
    memset(brush_textures, 0, sizeof(brush_textures));
    brush_textures[0].width = 64; brush_textures[0].height = 64;
    brush_textures[1].width = 32; brush_textures[1].height = 32;
    brush_texture_refs[0] = &brush_textures[0];
    brush_texture_refs[1] = &brush_textures[1];
    brush_texinfo[0].texture = &brush_textures[0];
    brush_texinfo[0].vecs[0][0] = 32.0f;
    brush_texinfo[0].vecs[0][1] = 16.0f;
    brush_texinfo[0].vecs[0][3] = 8.0f;
    brush_texinfo[0].vecs[1][0] = 8.0f;
    brush_texinfo[0].vecs[1][1] = 32.0f;
    brush_texinfo[0].vecs[1][3] = 16.0f;
    brush_model.texinfo = brush_texinfo; brush_model.numtexinfo = 1;
    brush_model.textures = brush_texture_refs; brush_model.numtextures = 2;
    brush_model.firstmodelsurface = 3; brush_model.nummodelsurfaces = 1;
    brush_model.numvertexes = 4; brush_model.numedges = 4;
    brush_model.numsurfedges = 4;
    brush_surfaces[3].firstedge = 0; brush_surfaces[3].numedges = 4;
    brush_surfaces[3].texturemins[0] = 0; brush_surfaces[3].texturemins[1] = 0;
    brush_surfaces[3].texinfo = &brush_texinfo[0];
    brush_surfaces[3].flags = 0;
    memset(brush_refs, 0, sizeof(brush_refs));
    for (i = 0; i < 4; ++i) {
        brush_edges[i].v[0] = (uint16_t)i;
        brush_edges[i].v[1] = (uint16_t)((i + 1U) % 4U);
        brush_edges[i].cachededgeoffset = 0xdead0000U + i;
        brush_refs[i] = (int)i;
        memcpy(brush_vertices[i].position, positions[i], sizeof(positions[i]));
    }
    memset(&render_camera, 0, sizeof(render_camera));
    render_camera.right[0] = 1.0;
    render_camera.up[1] = 1.0;
    render_camera.forward[2] = 1.0;
    render_camera.projection.near_z = 1.0;
    render_camera.projection.far_z = 100.0;
    render_camera.projection.center_x = 320.0;
    render_camera.projection.center_y = 240.0;
    render_camera.projection.scale_x = 64.0;
    render_camera.projection.scale_y = 64.0;
    render_camera.projection.left = 0; render_camera.projection.top = 0;
    render_camera.projection.right = 640; render_camera.projection.bottom = 480;
    CHECK(NQ_BSP_WorkspaceInit(&render_workspace.topology) == NQ_BSP_OK);
    return 1;
}

static int render_face_contract(void)
{
    static const int32_t expected[4][2] = {
        {-10485760,-6291456}, {6291456,-2097152},
        {14680064,14680064}, {-2097152,10485760}
    };
    static const int32_t screen[4][2] = {{4864,4096},{5376,4096},{5376,3584},{4864,3584}};
    uint32_t emitted = 0xabcdef12U;
    uint32_t i, j;
    nq_bsp_result_t face_status;
    CHECK(render_fixture()); render_count = 0; render_stop_after = UINT32_MAX;
    face_status = R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted);
    if (face_status != NQ_BSP_OK) printf("BSP_RENDER_RESULT=%u\n", (unsigned)face_status);
    CHECK(face_status == NQ_BSP_OK);
    CHECK(emitted == 2 && render_count == 2);
    for (i = 0; i < 2; ++i) for (j = 0; j < 3; ++j) {
        uint32_t vertex = j ? i + j : 0U;
        const nq_sst_textured_vertex_t *out = &render_triangles[i][j].raster;
        CHECK(out->screen.x == screen[vertex][0] && out->screen.y == screen[vertex][1]);
        CHECK(out->s_over_w_14_18 == expected[vertex][0] &&
              out->t_over_w_14_18 == expected[vertex][1]);
        CHECK(out->reciprocal_w_2_30 == 268435456U && out->depth_z == 15887U);
    }
    ++brush_checks;

    /* Glide Z is affine in reciprocal camera depth: farther geometry receives
     * a smaller value, paired with a greater-depth test and zero clear.
     */
    for (i = 0; i < 4U; ++i) brush_vertices[i].position[2] = 8.0f;
    render_count = 0; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2 && render_count == 2 &&
        render_triangles[0][0].raster.depth_z == 7613U &&
        render_triangles[0][0].raster.depth_z < 15887U);
    for (i = 0; i < 4U; ++i) brush_vertices[i].position[2] = 1.0f;
    render_count = 0; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2 && render_count == 2 &&
        render_triangles[0][0].raster.depth_z == 65535U);
    for (i = 0; i < 4U; ++i) brush_vertices[i].position[2] = 100.0f;
    render_count = 0; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2 && render_count == 2 &&
        render_triangles[0][0].raster.depth_z == 0U);
    ++brush_checks;
    for (i = 0; i < 4U; ++i) brush_vertices[i].position[2] = 4.0f;

    /* An explicitly resolved 32x32 animation frame doubles the unwrapped
     * texture coordinates. The visitor may translate them by one whole repeat
     * period to keep the signed Glide interpolant bounded. Lightmap samples
     * remain in face-local coordinates and do not inherit that translation. */
    render_count = 0; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, &brush_textures[1],
        &render_camera, &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 2 && render_count == 2 &&
        render_triangles[0][0].raster.s_over_w_14_18 ==
            expected[0][0] * 2 + 64 * 262144 &&
        render_triangles[0][0].raster.t_over_w_14_18 == expected[0][1] * 2 &&
        render_triangles[0][0].light_s_over_w_14_18 == -163840 &&
        render_triangles[0][0].light_t_over_w_14_18 == -98304);
    ++brush_checks;

    /* Clip against the near plane; every emitted vertex remains within the
     * explicit viewport and has bounded depth. */
    brush_vertices[0].position[2] = 0.5f;
    render_count = 0; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == render_count && emitted >= 2 && emitted <= 8);
    for (i = 0; i < render_count; ++i) for (j = 0; j < 3; ++j) {
        CHECK(render_triangles[i][j].raster.screen.x >= 0 && render_triangles[i][j].raster.screen.x <= 640*16);
        CHECK(render_triangles[i][j].raster.screen.y >= 0 && render_triangles[i][j].raster.screen.y <= 480*16);
        CHECK(render_triangles[i][j].raster.depth_z <= 65535U);
    }
    ++brush_checks;

    /* Fully clipped source geometry is a successful no-op. */
    for (i = 0; i < 4; ++i) brush_vertices[i].position[2] = 0.5f;
    render_count = 0; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == 0 && render_count == 0);
    ++brush_checks;

    CHECK(render_fixture()); render_count = 0; render_stop_after = 1; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_STOPPED);
    CHECK(emitted == 1 && render_count == 1);
    ++brush_checks;

    /* The visitor supplies sky face geometry; its native sink replaces these
     * ordinary BSP UVs with Quake's screen-ray sky coordinates. */
    CHECK(render_fixture()); render_count = 0; render_stop_after = UINT32_MAX;
    brush_surfaces[3].flags = SURF_DRAWSKY; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_OK);
    CHECK(emitted == render_count && emitted > 0);
    ++brush_checks;

    CHECK(render_fixture()); render_count = 0; render_stop_after = UINT32_MAX;
    brush_refs[0] = INT_MIN; emitted = 0xabcdef12U;
    CHECK(R_NativeBSP_VisitTexturedFace(&brush_model, 3, 0, &render_camera,
        &render_workspace, render_capture, 0, &emitted) == NQ_BSP_INVALID);
    CHECK(!render_count && emitted == 0xabcdef12U);
    ++brush_checks;
    return 1;
}

static int brush_contract_body(void)
{
    static const uint32_t sizes[] = {3, 4, 17};
    r_native_bsp_face_t view;
    uint32_t i, rotation, reverse;
    brush_checks = 0;
    CHECK(NQ_BSP_WorkspaceInit(&brush_workspace) == NQ_BSP_OK);
    for (i = 0; i < 3; ++i) for (rotation = 0; rotation < 2; ++rotation)
        for (reverse = 0; reverse < 2; ++reverse)
            CHECK(brush_accept(sizes[i], rotation ? sizes[i]/2U : 0U, reverse));
    brush_fixture(32767, 0, 0); brush_snapshot();
    CHECK(R_NativeBSP_FaceView(&brush_model, 3, &view) == NQ_BSP_OK &&
        view.first == 3 && view.count == 32767 && brush_unchanged()); ++brush_checks;
    brush_fixture(4, 0, 0);
    brush_model.firstmodelsurface = 0; brush_model.nummodelsurfaces = 8;
    brush_snapshot();
    CHECK(R_NativeBSP_FaceView(&brush_model, 3, &view) == NQ_BSP_OK && brush_unchanged()); ++brush_checks;
    /* View validation deliberately does not replace the topology preflight. */
    brush_fixture(4, 0, 0); brush_refs[3] = INT_MIN; brush_snapshot();
    CHECK(R_NativeBSP_FaceView(&brush_model, 3, &view) == NQ_BSP_OK);
    memset(brush_triangles, 0xa7, sizeof(brush_triangles)); i = 0xabcdef12U;
    CHECK(NQ_BSP_FaceTriangles(&view.topology, view.first, view.count, &brush_workspace,
        brush_triangles, 20, &i) == NQ_BSP_INVALID && i == 0xabcdef12U && brush_unchanged());
    CHECK(brush_triangles[0].vertex[0] == 0xa7a7U); ++brush_checks;

#define BAD(change, model, index, out, result) do { \
    brush_fixture(4,0,0); memset(&view,0xa7,sizeof(view)); change; \
    CHECK(brush_reject(model,index,out,result)); } while (0)
    BAD((void)0, 0, 3, &view, NQ_BSP_INVALID);
    BAD((void)0, (const model_t *)(UINTPTR_MAX & ~(uintptr_t)7U), 3, &view, NQ_BSP_INVALID);
    BAD(brush_model.type=mod_alias, &brush_model, 3, &view, NQ_BSP_INVALID);
    BAD(brush_model.type=mod_sprite, &brush_model, 3, &view, NQ_BSP_INVALID);
#define BAD_FIELD(field, value) BAD(brush_model.field=value, &brush_model, 3, &view, NQ_BSP_INVALID)
    BAD_FIELD(numsurfaces,-1); BAD_FIELD(numsurfaces,0); BAD_FIELD(numsurfaces,INT_MAX);
    BAD_FIELD(numedges,-1); BAD_FIELD(numedges,0); BAD_FIELD(numedges,INT_MAX);
    BAD_FIELD(numsurfedges,-1); BAD_FIELD(numsurfedges,0); BAD_FIELD(numsurfedges,INT_MAX);
    BAD_FIELD(numvertexes,-1); BAD_FIELD(numvertexes,2); BAD_FIELD(numvertexes,65537);
    BAD_FIELD(firstmodelsurface,-1); BAD_FIELD(firstmodelsurface,8); BAD_FIELD(firstmodelsurface,INT_MAX);
    BAD_FIELD(nummodelsurfaces,-1); BAD_FIELD(nummodelsurfaces,0); BAD_FIELD(nummodelsurfaces,7);
    BAD_FIELD(nummodelsurfaces,INT_MAX);
    BAD_FIELD(surfaces,0); BAD_FIELD(vertexes,0); BAD_FIELD(edges,0); BAD_FIELD(surfedges,0);
    BAD_FIELD(surfaces,(msurface_t *)(UINTPTR_MAX & ~(uintptr_t)7U));
    BAD_FIELD(vertexes,(mvertex_t *)(UINTPTR_MAX & ~(uintptr_t)7U));
    BAD_FIELD(edges,(medge_t *)(UINTPTR_MAX & ~(uintptr_t)7U));
    BAD_FIELD(surfedges,(int *)(UINTPTR_MAX & ~(uintptr_t)7U));
    BAD_FIELD(surfaces,(msurface_t *)((unsigned char *)brush_surfaces+1));
    BAD_FIELD(vertexes,(mvertex_t *)((unsigned char *)brush_vertices+1));
    BAD_FIELD(edges,(medge_t *)((unsigned char *)brush_edges+1));
    BAD_FIELD(surfedges,(int *)((unsigned char *)brush_refs+1));
    BAD((void)0, &brush_model, 1, &view, NQ_BSP_INVALID);
    BAD((void)0, &brush_model, 4, &view, NQ_BSP_INVALID);
    BAD((void)0, &brush_model, UINT32_MAX, &view, NQ_BSP_INVALID);
#define BAD_SURFACE(field, value) BAD(brush_surfaces[3].field=value, &brush_model, 3, &view, NQ_BSP_INVALID)
    BAD_SURFACE(firstedge,-1); BAD_SURFACE(firstedge,8); BAD_SURFACE(firstedge,INT_MAX);
    BAD_SURFACE(numedges,-1); BAD_SURFACE(numedges,0); BAD_SURFACE(numedges,2);
    BAD_SURFACE(numedges,32768); BAD_SURFACE(numedges,INT_MAX);
    BAD(brush_surfaces[3].firstedge=4, &brush_model, 3, &view, NQ_BSP_INVALID);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)&brush_model, NQ_BSP_OVERLAP);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)brush_surfaces, NQ_BSP_OVERLAP);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)brush_vertices, NQ_BSP_OVERLAP);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)brush_edges, NQ_BSP_OVERLAP);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)brush_refs, NQ_BSP_OVERLAP);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)&brush_edges[4], NQ_BSP_OVERLAP);
    BAD((void)0, &brush_model, 3, (r_native_bsp_face_t *)&brush_refs[6], NQ_BSP_OVERLAP);
#undef BAD_SURFACE
#undef BAD_FIELD
#undef BAD
    CHECK(render_face_contract());
    brush_fixture(4,0,0); brush_snapshot();
    CHECK(R_NativeBSP_FaceView(&brush_model,3,0) == NQ_BSP_INVALID && brush_unchanged()); ++brush_checks;
    CHECK(R_NativeBSP_FaceView(&brush_model,3,(r_native_bsp_face_t *)(UINTPTR_MAX & ~(uintptr_t)7U)) ==
        NQ_BSP_INVALID && brush_unchanged()); ++brush_checks;
    return 1;
}
#undef CHECK

/* The diagnostic observer runs this actual-engine fixture at a documented
 * x87 mode, then restores the caller's environment before returning. */
int NQ_NativeBrushContract(void)
{
    uint32_t texture_checks = 0U;
    uint32_t fullbright_checks = 0U;
    uint16_t original, active, restored;
    int ok;
    __asm__ volatile("fnstcw %0":"=m"(original)::"memory");
    active = (uint16_t)((original & ~0x0f00U) | 0x0300U);
    __asm__ volatile("fldcw %0"::"m"(active):"memory");
    ok = brush_contract_body();
    if (ok) ok = NQ_NativeTextureFixture(&texture_checks) && texture_checks == 23U;
    if (ok) ok = NQ_NativeFullbrightFixture(&fullbright_checks);
    __asm__ volatile("fldcw %0"::"m"(original):"memory");
    __asm__ volatile("fnstcw %0":"=m"(restored)::"memory");
    if (restored != original) {
        puts("BSP_ENGINE_FAIL=X87_RESTORE");
        return 0;
    }
    if (!ok) return 0;
    printf("BSP_ENGINE=PASS CHECKS=%u\n", (unsigned)brush_checks);
    printf("BSP_TEXTURE_ENGINE=PASS CHECKS=%u\n", (unsigned)texture_checks);
    printf("BSP_FULLBRIGHT_ENGINE=PASS CHECKS=%u\n", (unsigned)fullbright_checks);
    return 1;
}
#ifndef NQ_BRUSH_OBSERVER
int NQ_NativeTextureStageContract(void);
int main(void)
{
    if (!NQ_NativeBrushContract()) return 1;
    return NQ_NativeTextureStageContract() ? 0 : 1;
}
#endif
