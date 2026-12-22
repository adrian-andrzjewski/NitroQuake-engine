/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned entity sinks: alias/sprite/particle draws over the skin cache,
 * plus alias pose-selection records (publics in r_native_frame.h).
 * Moved from r_native_frame.c (NB-16 entity-sink seam); shared submit,
 * allocate, idle, UV-scale and pipeline helpers remain in the frame TU
 * and are declared below or in r_native_overlay.h.
 */
#ifndef R_NATIVE_ENTITY_H
#define R_NATIVE_ENTITY_H

/* Precondition: quakedef.h is included first (it has no include guard and
 * pulls in the unguarded bspfile.h/d_iface.h exactly once, in frame.c
 * order). Gr* types and grTex* macros come from the backend binding. */
#include <stdint.h>
#include "renderer/r_native_backend.h"
#include "renderer/native/nq_texture.h"
#include "renderer/r_shared.h"

#define R_NATIVE_ALIAS_SKIN_CACHE_ENTRIES 64U
#define R_NATIVE_ALIAS_GRADE_MAP_CACHE_ENTRIES 17U
#define R_NATIVE_FRAME_MAX_ALIAS_POSE_SELECTIONS 128U
#define R_NATIVE_FRAME_MAX_SPRITE_SELECTIONS 16U
#define R_NATIVE_ALIAS_P8_UNMAPPED 256U
#define R_NATIVE_ALIAS_TEXTURE_RESERVE_BYTES (128U * 1024U)
#define R_NATIVE_SPRITE_PIPELINE 12U
#define R_NATIVE_WORLD_TAIL_SLOTS 16U

typedef struct {
    unsigned int load_id;
    uintptr_t skin_offset;
    uint32_t color_hash;
    uint32_t grade_hash;
    uint8_t grade_fit_valid;
    uint32_t generation;
    int width;
    int height;
    GrMipMapId_t mipmap;
    GrMipMapId_t fullbright_mipmap;
    uint16_t fullbright_colors[32];
    uint32_t span_address, span_bytes, live_bytes;
    int last_request_frame;
    uint8_t raw_source, lod, aspect, format;
    uint8_t fullbright_fallback;
    uint8_t fullbright_paletted;
    uint8_t grade_intensity[VID_GRADES];
} r_native_alias_skin_t;

typedef struct {
    const byte *translation;
    int frame;
    uint32_t hash;
} r_native_alias_grade_map_t;

typedef struct {
    const char *model_name;
    int entity_frame;
    int pose_index;
    int pose_count;
    double client_time;
    float syncbase;
} r_native_frame_alias_pose_selection_t;

typedef struct {
    int entity_frame;
    int width;
    int height;
    uint32_t draws;
    uint32_t pixel_hash;
} r_native_frame_sprite_selection_t;

/* Native-frontend helpers the entity TU calls (defined in the frame or
 * texture-cache TU). */
void frame_texture_pressure_report(const char *kind, const char *name,
        uint32_t bytes, uint32_t available);
int frame_span(const void *pointer, uint32_t count, uint32_t stride,
        uint32_t alignment);
void frame_use_alias_pipeline(void);
void frame_use_fullbright_pipeline(int paletted, int packed);
void frame_use_flat_pipeline(int particles);
void frame_use_textured_pipeline(int lightmapped);
void frame_world_indexed_palette_select(int world);
void frame_world_palette_prepare(void);

/* Entity helpers the frame TU calls (defined in r_native_entity.c).
 * The tail find/evict pair stays TU-internal (static). */
uint32_t frame_alias_recycle_slot(uint32_t bytes, uint32_t total,
        int last_request_frame);
r_native_alias_skin_t *frame_alias_tail_find(uint32_t bytes);
r_native_alias_skin_t *frame_alias_tail_evict(uint32_t bytes);
uint32_t frame_alias_tail_claim(r_native_alias_skin_t *owner,
        uint32_t bytes);
uint32_t frame_alias_fullbright_rgb(uint16_t texel);
void frame_alias_build_palette_map(const byte *palette);
int frame_alias_dimension(uint32_t source, uint32_t *destination,
        GrLOD_t *lod);
int frame_alias_shape(uint32_t source_width, uint32_t source_height,
        uint32_t *width, uint32_t *height, GrLOD_t *width_lod,
        GrLOD_t *height_lod, GrAspectRatio_t *aspect);
int frame_alias_grade_fit(const uint8_t *translation,
        const uint8_t *palette, const uint32_t *histogram,
        uint8_t output[VID_GRADES]);
int frame_alias_grade_prepare(const uint8_t *translation,
        const uint8_t *palette, const uint8_t *skin,
        uint32_t source_width, uint32_t source_height, uint32_t width,
        uint32_t height, const uint16_t *source_columns,
        uint8_t output[VID_GRADES]);
uint32_t frame_alias_grade_map_hash(const byte *translation);
GrMipMapId_t frame_alias_skin_allocate(uint32_t width, uint32_t height,
        GrLOD_t mipmap_lod, GrAspectRatio_t aspect,
        GrTextureFormat_t format);
GrMipMapId_t frame_alias_fullbright_cache_find(unsigned int load_id,
        uintptr_t skin_offset, int width, int height,
        const uint16_t *fullbright_colors, int *paletted);
int frame_alias_can_use_paletted_mask(const uint16_t *colors);
uint32_t frame_alias_color_hash(const byte *translation,
        const byte *palette);
int frame_alias_pair_member(const r_native_alias_skin_t *entry,
        uint32_t half);
uint32_t frame_alias_viewmodel_pair(uint32_t bytes, uint32_t total,
        uint32_t *upper_slot);
void frame_alias_source(GrMipMapId_t handle);
int frame_alias_skin_texture(const affinetridesc_t *descriptor,
        int viewmodel, GrMipMapId_t *mipmap,
        GrMipMapId_t *fullbright_mipmap, int *fullbright_fallback,
        int *fullbright_paletted, uint32_t *texture_width,
        uint32_t *texture_height, const uint8_t **grade_intensity);
int frame_alias_vertex(GrVertex *out, const finalvert_t *in,
        int seam_corrected, int facesfront, int seamfixup, int viewmodel,
        uint32_t source_width, uint32_t source_height,
        uint32_t texture_width, uint32_t texture_height,
        const uint8_t *grade_intensity);
void frame_use_sprite_pipeline(void);
uint32_t frame_sprite_pixel_hash(const mspriteframe_t *frame);
void frame_record_sprite_selection(const mspriteframe_t *frame,
        int entity_frame);
int frame_sprite_uv_scale(uint32_t width, uint32_t height,
        float *uv_scale);
void frame_project_sprite_point(emitpoint_t *out, const float point[5]);
int frame_clip_sprite_near(const vec5_t *winding, uint32_t count,
        emitpoint_t output[MAXWORKINGVERTS + 1]);
int frame_sprite_vertex(GrVertex *out, const emitpoint_t *in,
        float uv_scale);

/* Alias test-failure injection state (defined in r_native_entity.c,
 * registered by the frame start path). */
extern cvar_t r_native_test_fail_alias;
extern int r_native_test_fail_alias_registered;
extern int r_native_frame_test_alias_failure_consumed;

/* Skin-cache state owned by r_native_entity.c, referenced by frame
 * reset/start paths. */
extern r_native_alias_skin_t
    r_native_frame_alias_skins[R_NATIVE_ALIAS_SKIN_CACHE_ENTRIES];
extern r_native_alias_grade_map_t
    r_native_frame_alias_grade_maps[R_NATIVE_ALIAS_GRADE_MAP_CACHE_ENTRIES];
extern uint32_t r_native_frame_alias_skin_count;
extern uint32_t r_native_frame_alias_draw_calls;
extern uint32_t r_native_frame_alias_triangles;
extern uint32_t r_native_frame_alias_skin_uploads;
extern uint32_t r_native_frame_alias_fullbright_reuses;
extern uint32_t r_native_frame_alias_fullbright_passes;
extern uint32_t r_native_frame_alias_fullbright_fallbacks;
extern uint32_t r_native_frame_alias_skipped_triangles;
extern uint32_t r_native_frame_viewmodel_draw_calls;
extern uint32_t r_native_frame_viewmodel_triangles;
extern int r_native_frame_alias_reported;
extern unsigned int r_native_frame_alias_last_load_id;
extern uintptr_t r_native_frame_alias_last_skin_offset;
extern const void *r_native_frame_alias_last_colormap;
extern const byte *r_native_frame_alias_last_palette;
extern uint32_t r_native_frame_alias_last_slot;
extern uint32_t r_native_frame_alias_last_generation;
extern int r_native_frame_alias_last_frame;
extern int r_native_frame_alias_last_width;
extern int r_native_frame_alias_last_height;
extern uint32_t r_native_frame_alias_last_texture_width;
extern uint32_t r_native_frame_alias_last_texture_height;
extern int r_native_frame_alias_last_failed;
extern int r_native_frame_alias_last_fullbright_fallback;
extern int r_native_frame_alias_last_fullbright_paletted;
extern GrMipMapId_t r_native_frame_alias_last_mipmap;
extern int r_native_frame_alias_retry_failed;
extern nq_tex_palette_t r_native_frame_alias_palette;
extern uint16_t r_native_frame_alias_palette_slots[256];
extern nq_tex_translation_t r_native_frame_alias_translation;
extern nq_tex_table_t r_native_frame_alias_fullbright_table;
extern r_native_frame_alias_pose_selection_t
    r_native_frame_alias_pose_selections[R_NATIVE_FRAME_MAX_ALIAS_POSE_SELECTIONS];
extern uint32_t r_native_frame_alias_pose_selection_count;
extern uint32_t r_native_frame_alias_pose_selection_overflow;
extern r_native_frame_sprite_selection_t
    r_native_frame_sprite_selections[R_NATIVE_FRAME_MAX_SPRITE_SELECTIONS];
extern uint32_t r_native_frame_sprite_selection_count;
extern uint32_t r_native_frame_sprite_selection_overflow;
extern uint32_t r_native_frame_sprite_draw_calls;
extern uint32_t r_native_frame_sprite_triangles;
extern uint32_t r_native_frame_sprite_skipped_triangles;
extern uint32_t r_native_frame_sprite_frame_draw_calls;
extern uint32_t r_native_frame_sprite_frame_triangles;
extern uint32_t r_native_frame_sprite_frame_skipped_triangles;
extern uint32_t r_native_frame_particle_count;
extern uint32_t r_native_frame_particle_quads;
extern uint32_t r_native_frame_particle_skipped;
extern int r_native_frame_particle_trace_frame;
extern uint32_t r_native_frame_particle_trace_sequence;
extern model_t *r_native_frame_viewmodel_model;
extern int r_native_frame_viewmodel_frame;
extern uint32_t r_native_frame_viewmodel_skipped_triangles;
extern uint32_t r_native_frame_viewmodel_texture_width;
extern uint32_t r_native_frame_viewmodel_texture_height;
extern uint8_t r_native_frame_grade_intensity[VID_GRADES];
extern int r_native_frame_grade_intensity_valid;
extern GrMipMapId_t r_native_frame_alias_last_fullbright_mipmap;

/* Frame-TU state the entity TU reads (defined in r_native_frame.c). */
extern uint32_t r_native_frame_tmu_bytes[];
extern int r_native_frame_world_fullbright_p8;
extern cvar_t r_native_lfb_capture;
extern cvar_t r_native_lfb_capture_frame;
extern int r_native_lfb_capture_attempted;

#endif
