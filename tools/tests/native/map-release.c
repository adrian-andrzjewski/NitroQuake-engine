/* Host fixture for the production Glide map-release callbacks.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define GR_NULL_MIPMAP_HANDLE 0U
#define R_NATIVE_OVERLAY_SCRATCH_COUNT 9U
#define R_NATIVE_OVERLAY_SCRATCH_ASPECTS 4U
#define R_NATIVE_OVERLAY_SCRATCH_SLOTS \
    (R_NATIVE_OVERLAY_SCRATCH_COUNT * R_NATIVE_OVERLAY_SCRATCH_ASPECTS)
#define R_NATIVE_OVERLAY_SCRATCH_FORMAT_COUNT 2U
#define R_NATIVE_OVERLAY_SCRATCH_ENTRIES \
    (R_NATIVE_OVERLAY_SCRATCH_SLOTS * R_NATIVE_OVERLAY_SCRATCH_FORMAT_COUNT)
#define R_NATIVE_TEXTURE_CACHE_ENTRIES 8U
#define R_NATIVE_ALIAS_SKIN_CACHE_ENTRIES 4U
#define R_NATIVE_ALIAS_GRADE_MAP_CACHE_ENTRIES 17U
#define R_NATIVE_LIGHTMAP_CACHE_ENTRIES 8U
#define R_NATIVE_FACE_BATCH_CAPACITY 8U
#define R_NATIVE_PENDING_TILECLEAR_COUNT 4U
#define MAX_QPATH 32U

typedef uint32_t GrMipMapId_t;
typedef struct model_s model_t;
typedef struct msurface_s msurface_t;
typedef struct texture_s texture_t;
typedef struct mtexinfo_s mtexinfo_t;
typedef struct mvertex_s mvertex_t;
typedef struct medge_s medge_t;
typedef struct mspriteframe_s mspriteframe_t;

typedef struct { uintptr_t key; GrMipMapId_t mipmap; } texture_entry_t;
typedef struct { const void *skin; GrMipMapId_t mipmap; } alias_entry_t;
typedef struct {
    const uint8_t *translation;
    int frame;
    uint32_t hash;
} alias_grade_map_entry_t;
typedef struct { const msurface_t *surface; uint32_t address; } lightmap_entry_t;
typedef struct { uint32_t surface_index; texture_t *texture; } face_entry_t;
typedef struct {
    int x, y, width, height;
    const uint8_t *pixels;
    int tile_width, tile_height, source_rowbytes;
    const uint8_t *palette_rgb;
} pending_tileclear_t;

static texture_entry_t r_native_frame_textures[R_NATIVE_TEXTURE_CACHE_ENTRIES];
static texture_entry_t r_native_frame_crop_stream[4];
static const texture_t *r_native_frame_crop_stream_source;
static const texture_t *r_native_frame_crop_indexed_source;
static uint32_t r_native_frame_crop_stream_uploads, r_native_frame_crop_stream_reuses;
static uint32_t r_native_frame_world_tail_count;
static int r_native_frame_pvs_valid;
static alias_entry_t r_native_frame_alias_skins[R_NATIVE_ALIAS_SKIN_CACHE_ENTRIES];
static alias_grade_map_entry_t
        r_native_frame_alias_grade_maps[R_NATIVE_ALIAS_GRADE_MAP_CACHE_ENTRIES];
static lightmap_entry_t r_native_frame_lightmaps[R_NATIVE_LIGHTMAP_CACHE_ENTRIES];
static face_entry_t r_native_frame_faces[R_NATIVE_FACE_BATCH_CAPACITY];
static GrMipMapId_t r_native_frame_overlay_scratch[R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
static uint32_t r_native_frame_overlay_scratch_generation[R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
static uint8_t r_native_frame_overlay_scratch_used[R_NATIVE_OVERLAY_SCRATCH_ENTRIES];
static const mspriteframe_t *r_native_frame_scratch_sprite[R_NATIVE_OVERLAY_SCRATCH_SLOTS];
static GrMipMapId_t r_native_frame_overlay_font;
static int r_native_frame_overlay_font_used;
static const uint8_t *r_native_frame_overlay_font_source;
static uint32_t r_native_frame_overlay_font_palette_hash;
static uint32_t r_native_frame_overlay_font_generation;
static int r_native_frame_overlay_font_rowbytes;
static GrMipMapId_t r_native_frame_overlay_fade;
static uint32_t r_native_frame_overlay_fade_generation;
static const uint8_t *r_native_frame_overlay_palette_source;
static uint32_t r_native_frame_overlay_palette_hash;
static int r_native_frame_overlay_palette_hash_valid;
static uint32_t r_native_frame_texture_count;
static uint32_t r_native_frame_alias_skin_count;
static uint32_t r_native_frame_lightmap_count;
static int r_native_frame_world_light_frame;
static uint8_t r_native_frame_brush_light_history[64];
static uint32_t r_native_frame_lightmap_next;
static uint32_t r_native_frame_lightmap_end;
static GrMipMapId_t r_native_frame_bound_texture;
static const lightmap_entry_t *r_native_frame_bound_lightmap;
static unsigned int r_native_frame_alias_last_load_id;
static uintptr_t r_native_frame_alias_last_skin_offset;
static const void *r_native_frame_alias_last_colormap;
static const uint8_t *r_native_frame_alias_last_palette;
static uint32_t r_native_frame_alias_last_generation;
static int r_native_frame_alias_last_frame;
static int r_native_frame_alias_last_width;
static int r_native_frame_alias_last_height;
static int r_native_frame_alias_last_failed;
static int r_native_frame_alias_last_fullbright_fallback;
static int r_native_frame_alias_last_fullbright_paletted;
static GrMipMapId_t r_native_frame_alias_last_mipmap;
static GrMipMapId_t r_native_frame_alias_last_fullbright_mipmap;
static GrMipMapId_t r_native_frame_fullbright_p8_scratch_mipmap;
static uint32_t r_native_frame_fullbright_p8_scratch_side;
static int r_native_frame_fullbright_p8_scratch_lod_dither;
static int r_native_frame_fullbright_p8_scratch_in_flight;
static const texture_t *r_native_frame_fullbright_p8_scratch_texture;
static uint32_t r_native_frame_fullbright_p8_scratch_source_x;
static uint32_t r_native_frame_fullbright_p8_scratch_source_y;
static uint32_t r_native_frame_fullbright_p8_scratch_width;
static uint32_t r_native_frame_fullbright_p8_scratch_height;
static uint32_t r_native_frame_fullbright_p8_scratch_generation;
static int r_native_frame_texture_oracle_selected;
static const msurface_t *r_native_frame_texture_oracle_surface;
static const texture_t *r_native_frame_texture_oracle_texture;
static const model_t *r_native_frame_cached_world;
static const msurface_t *r_native_frame_cached_surfaces;
static uint8_t *r_native_frame_cached_lightdata;
static texture_t **r_native_frame_cached_textures;
static mtexinfo_t *r_native_frame_cached_texinfo;
static mvertex_t *r_native_frame_cached_vertexes;
static const medge_t *r_native_frame_cached_edges;
static const int *r_native_frame_cached_surfedges;
static char r_native_frame_cached_world_name[MAX_QPATH];
static int r_native_frame_world_grade_prepared;
static int r_native_frame_world_grade_intensity_valid;
static int r_native_frame_world_grade_reported;
static const model_t *r_native_frame_grade_world;
static texture_t **r_native_frame_grade_textures;
static int r_native_frame_grade_texture_count;
static uint32_t r_native_frame_grade_material_count;
static char r_native_frame_grade_world_name[MAX_QPATH];
static model_t *r_native_frame_viewmodel_model;
static model_t *r_native_frame_viewmodel_reported_model;
static int r_native_frame_world_scene_ready;
static GrMipMapId_t r_native_frame_sky_mipmap;
static uint32_t r_native_frame_sky_generation;
static uint32_t r_native_frame_sky_palette_hash;
static int r_native_frame_sky_phase;
static const uint8_t *r_native_frame_sky_source;
static int r_native_frame_sky_hash_frame;
static uint32_t r_native_frame_sky_hash_value;
static const uint8_t *r_native_frame_sky_hash_palette;
static int r_native_frame_sky_used;
static pending_tileclear_t r_native_frame_pending_tileclears[R_NATIVE_PENDING_TILECLEAR_COUNT];
static uint32_t r_native_frame_pending_tileclear_count;
static unsigned glide_idle_calls;
static unsigned glide_texture_reset_calls;

void grSstIdle(void) { ++glide_idle_calls; }
void guTexMemReset(void) { ++glide_texture_reset_calls; }

static unsigned checks;
#define CHECK(expression) do { assert(expression); ++checks; } while (0)

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

static void seed_state(void)
{
    static int marker;
    memset(r_native_frame_textures, 0xA5, sizeof(r_native_frame_textures));
    memset(r_native_frame_crop_stream, 0xA5, sizeof(r_native_frame_crop_stream));
    r_native_frame_crop_stream_source = (const texture_t *)&marker;
    r_native_frame_crop_indexed_source = (const texture_t *)&marker;
    r_native_frame_crop_stream_uploads = 3U;
    r_native_frame_crop_stream_reuses = 4U;
    r_native_frame_world_tail_count = 2U;
    r_native_frame_pvs_valid = 1;
    memset(r_native_frame_alias_skins, 0xA5, sizeof(r_native_frame_alias_skins));
    memset(r_native_frame_alias_grade_maps, 0xA5,
            sizeof(r_native_frame_alias_grade_maps));
    memset(r_native_frame_lightmaps, 0xA5, sizeof(r_native_frame_lightmaps));
    memset(r_native_frame_faces, 0xA5, sizeof(r_native_frame_faces));
    memset(r_native_frame_pending_tileclears, 0xA5,
            sizeof(r_native_frame_pending_tileclears));
    r_native_frame_cached_world = (const model_t *)&marker;
    r_native_frame_cached_surfaces = (const msurface_t *)&marker;
    r_native_frame_cached_lightdata = (uint8_t *)&marker;
    r_native_frame_cached_textures = (texture_t **)&marker;
    r_native_frame_cached_texinfo = (mtexinfo_t *)&marker;
    r_native_frame_cached_vertexes = (mvertex_t *)&marker;
    r_native_frame_cached_edges = (medge_t *)&marker;
    r_native_frame_cached_surfedges = (const int *)&marker;
    memset(r_native_frame_cached_world_name, 'M', sizeof(r_native_frame_cached_world_name));
    r_native_frame_world_grade_prepared = 1;
    r_native_frame_world_grade_intensity_valid = 1;
    r_native_frame_world_grade_reported = 1;
    r_native_frame_grade_world = r_native_frame_cached_world;
    r_native_frame_grade_textures = r_native_frame_cached_textures;
    r_native_frame_grade_texture_count = 2;
    r_native_frame_grade_material_count = 2U;
    memset(r_native_frame_grade_world_name, 'G', sizeof(r_native_frame_grade_world_name));
    r_native_frame_viewmodel_model = (model_t *)&marker;
    r_native_frame_viewmodel_reported_model = (model_t *)&marker;
    r_native_frame_world_scene_ready = 1;
    r_native_frame_sky_mipmap = 17U;
    r_native_frame_sky_generation = 18U;
    r_native_frame_sky_palette_hash = 19U;
    r_native_frame_sky_phase = 20;
    r_native_frame_sky_source = (const uint8_t *)&marker;
    r_native_frame_sky_hash_frame = 21;
    r_native_frame_sky_hash_value = 22U;
    r_native_frame_sky_hash_palette = (const uint8_t *)&marker;
    r_native_frame_sky_used = 1;
    r_native_frame_pending_tileclear_count = 2U;
    r_native_frame_texture_count = 3U;
    r_native_frame_alias_skin_count = 4U;
    r_native_frame_lightmap_count = 5U;
    r_native_frame_world_light_frame = 24;
    memset(r_native_frame_brush_light_history, 0xA5, sizeof(r_native_frame_brush_light_history));
    r_native_frame_bound_texture = 6U;
    r_native_frame_bound_lightmap = &r_native_frame_lightmaps[1];
    r_native_frame_lightmap_next = 0x2158U;
    r_native_frame_lightmap_end = 0x4000U;
    r_native_frame_alias_last_load_id = 7U;
    r_native_frame_alias_last_skin_offset = 36U;
    r_native_frame_alias_last_colormap = (const void *)&marker;
    r_native_frame_alias_last_palette = (const uint8_t *)&marker;
    r_native_frame_alias_last_generation = 8U;
    r_native_frame_alias_last_frame = 9;
    r_native_frame_alias_last_width = 10;
    r_native_frame_alias_last_height = 11;
    r_native_frame_alias_last_failed = 1;
    r_native_frame_alias_last_fullbright_fallback = 1;
    r_native_frame_alias_last_fullbright_paletted = 1;
    r_native_frame_alias_last_mipmap = 12U;
    r_native_frame_alias_last_fullbright_mipmap = 13U;
    r_native_frame_fullbright_p8_scratch_mipmap = 14U;
    r_native_frame_fullbright_p8_scratch_side = 64U;
    r_native_frame_fullbright_p8_scratch_lod_dither = 1;
    r_native_frame_fullbright_p8_scratch_in_flight = 1;
    r_native_frame_fullbright_p8_scratch_texture = (const texture_t *)&marker;
    r_native_frame_fullbright_p8_scratch_source_x = 15U;
    r_native_frame_fullbright_p8_scratch_source_y = 16U;
    r_native_frame_fullbright_p8_scratch_width = 17U;
    r_native_frame_fullbright_p8_scratch_height = 18U;
    r_native_frame_fullbright_p8_scratch_generation = 19U;
    r_native_frame_texture_oracle_selected = 1;
    r_native_frame_texture_oracle_surface = (const msurface_t *)&marker;
    r_native_frame_texture_oracle_texture = (const texture_t *)&marker;
    r_native_frame_overlay_font = 13U;
    r_native_frame_overlay_font_used = 1;
    r_native_frame_overlay_font_source = (const uint8_t *)&marker;
    r_native_frame_overlay_font_palette_hash = 14U;
    r_native_frame_overlay_font_generation = 15U;
    r_native_frame_overlay_font_rowbytes = 16;
    r_native_frame_overlay_fade = 17U;
    r_native_frame_overlay_fade_generation = 18U;
    r_native_frame_overlay_palette_source = (const uint8_t *)&marker;
    r_native_frame_overlay_palette_hash = 19U;
    r_native_frame_overlay_palette_hash_valid = 1;
    memset(r_native_frame_overlay_scratch, 0xA5,
            sizeof(r_native_frame_overlay_scratch));
    memset(r_native_frame_overlay_scratch_generation, 0xA5,
            sizeof(r_native_frame_overlay_scratch_generation));
    memset(r_native_frame_overlay_scratch_used, 0xA5,
            sizeof(r_native_frame_overlay_scratch_used));
    r_native_frame_scratch_sprite[0] = (const mspriteframe_t *)&marker;
}

static void check_all_zero(const void *memory, size_t length)
{
    const uint8_t *bytes = (const uint8_t *)memory;
    size_t i;
    for (i = 0; i < length; ++i) CHECK(bytes[i] == 0);
}

int main(void)
{
    seed_state();
    frame_release_borrows(NULL);
    CHECK(r_native_frame_viewmodel_model == NULL);
    CHECK(r_native_frame_pending_tileclear_count == 0U);
    check_all_zero(r_native_frame_pending_tileclears,
            sizeof(r_native_frame_pending_tileclears));
    CHECK(r_native_frame_cached_world != NULL);

    frame_release_map_references(NULL);
    CHECK(r_native_frame_cached_world == NULL);
    CHECK(r_native_frame_cached_surfaces == NULL);
    CHECK(r_native_frame_cached_lightdata == NULL);
    CHECK(r_native_frame_cached_textures == NULL);
    CHECK(r_native_frame_cached_texinfo == NULL);
    CHECK(r_native_frame_cached_vertexes == NULL);
    CHECK(r_native_frame_cached_edges == NULL);
    CHECK(r_native_frame_cached_surfedges == NULL);
    CHECK(r_native_frame_world_grade_prepared == 0);
    CHECK(r_native_frame_world_grade_intensity_valid == 0);
    CHECK(r_native_frame_world_grade_reported == 0);
    CHECK(r_native_frame_grade_world == NULL);
    CHECK(r_native_frame_grade_textures == NULL);
    CHECK(r_native_frame_grade_texture_count == 0);
    CHECK(r_native_frame_grade_material_count == 0U);
    check_all_zero(r_native_frame_grade_world_name,
            sizeof(r_native_frame_grade_world_name));
    CHECK(r_native_frame_viewmodel_model == NULL);
    CHECK(r_native_frame_viewmodel_reported_model == NULL);
    CHECK(r_native_frame_world_scene_ready == 0);
    CHECK(r_native_frame_sky_mipmap == GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_sky_source == NULL);
    CHECK(r_native_frame_sky_hash_palette == NULL);
    CHECK(r_native_frame_sky_used == 0);
    CHECK(r_native_frame_pending_tileclear_count == 0U);
    CHECK(r_native_frame_texture_count == 0U);
    CHECK(r_native_frame_world_tail_count == 0U);
    CHECK(r_native_frame_crop_stream_source == NULL);
    CHECK(r_native_frame_crop_indexed_source == NULL);
    CHECK(r_native_frame_crop_stream_uploads == 0U && r_native_frame_crop_stream_reuses == 0U);
    CHECK(!r_native_frame_pvs_valid);
    check_all_zero(r_native_frame_crop_stream, sizeof(r_native_frame_crop_stream));
    CHECK(r_native_frame_alias_skin_count == 0U);
    CHECK(r_native_frame_lightmap_count == 0U);
    CHECK(r_native_frame_world_light_frame == -1);
    check_all_zero(r_native_frame_brush_light_history, sizeof(r_native_frame_brush_light_history));
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_bound_lightmap == NULL);
    CHECK(r_native_frame_lightmap_next == 0U && r_native_frame_lightmap_end == 0U);
    CHECK(r_native_frame_alias_last_load_id == 0U);
    CHECK(r_native_frame_alias_last_skin_offset == 0U);
    CHECK(r_native_frame_alias_last_colormap == NULL);
    CHECK(r_native_frame_alias_last_palette == NULL);
    CHECK(r_native_frame_alias_last_mipmap == GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_alias_last_fullbright_fallback == 0);
    CHECK(r_native_frame_alias_last_fullbright_paletted == 0);
    CHECK(r_native_frame_alias_last_fullbright_mipmap ==
            GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_fullbright_p8_scratch_mipmap ==
            GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_fullbright_p8_scratch_side == 0U);
    CHECK(r_native_frame_fullbright_p8_scratch_lod_dither == 0);
    CHECK(r_native_frame_fullbright_p8_scratch_in_flight == 0);
    CHECK(r_native_frame_fullbright_p8_scratch_texture == NULL);
    CHECK(r_native_frame_fullbright_p8_scratch_source_x == 0U);
    CHECK(r_native_frame_fullbright_p8_scratch_source_y == 0U);
    CHECK(r_native_frame_fullbright_p8_scratch_width == 0U);
    CHECK(r_native_frame_fullbright_p8_scratch_height == 0U);
    CHECK(r_native_frame_fullbright_p8_scratch_generation == 0U);
    CHECK(r_native_frame_texture_oracle_selected == 0);
    CHECK(r_native_frame_texture_oracle_surface == NULL);
    CHECK(r_native_frame_texture_oracle_texture == NULL);
    CHECK(r_native_frame_overlay_font_source == NULL);
    CHECK(r_native_frame_scratch_sprite[0] == NULL);
    CHECK(r_native_frame_overlay_palette_source == NULL);
    CHECK(r_native_frame_overlay_font == GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_overlay_fade == GR_NULL_MIPMAP_HANDLE);
    check_all_zero(r_native_frame_cached_world_name,
            sizeof(r_native_frame_cached_world_name));
    check_all_zero(r_native_frame_textures, sizeof(r_native_frame_textures));
    check_all_zero(r_native_frame_alias_skins, sizeof(r_native_frame_alias_skins));
    check_all_zero(r_native_frame_alias_grade_maps,
            sizeof(r_native_frame_alias_grade_maps));
    check_all_zero(r_native_frame_lightmaps, sizeof(r_native_frame_lightmaps));
    check_all_zero(r_native_frame_faces, sizeof(r_native_frame_faces));
    check_all_zero(r_native_frame_pending_tileclears,
            sizeof(r_native_frame_pending_tileclears));
    CHECK(glide_idle_calls == 0U);
    CHECK(glide_texture_reset_calls == 0U);
    printf("NATIVE_MAP_RELEASE_PASS CHECKS=%u\n", checks);
    return 0;
}
