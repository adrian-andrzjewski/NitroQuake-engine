/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned world texture cache interface. Moved from r_native_frame.c (NB-16
 * texture-cache seam); frame-owned state the cache TU reads stays declared
 * here, and cache-owned state is defined by r_native_texture_cache.c.
 */
#ifndef R_NATIVE_TEXTURE_CACHE_H
#define R_NATIVE_TEXTURE_CACHE_H

/* Precondition: quakedef.h is included first (it has no include guard and
 * pulls in the unguarded bspfile.h/d_iface.h exactly once, in frame.c order).
 * Gr* types and grTex* macros come from the backend binding. */
#include <stdint.h>
#include "renderer/r_native_backend.h"
#include "renderer/r_native_lightmap_layout.h"
#include "renderer/r_native_overlay.h"
#include "renderer/r_native_texture.h"
#include "renderer/r_native_world_uv.h"
#include "renderer/native/nq_texture.h"

#define R_NATIVE_TEXTURE_CACHE_ENTRIES 512U
#define R_NATIVE_TEXTURE_CACHE_MASK (R_NATIVE_TEXTURE_CACHE_ENTRIES - 1U)
#define R_NATIVE_TEXTURE_CACHE_RESET_AT 384U
#define R_NATIVE_TEXTURE_OUTPUT_CAPACITY 174080U
#define R_NATIVE_CROP_SOURCE_CAPACITY (128U * 1024U)
#define R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE 64U
#define R_NATIVE_FULLBRIGHT_P8_SIDE 256U
#define R_NATIVE_TEXTURE_RESIDENCY_TMU_COUNT 2U
#define R_NATIVE_LIGHTMAP_CACHE_ENTRIES 4096U
#define R_NATIVE_WORLD_GRADE_MAX_TEXTURES MAX_MAP_TEXTURES
#define R_NATIVE_WORLD_GRADE_MAX_TEXELS \
    R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT
#define R_NATIVE_WORLD_GRADE_SHADED_COLORS 224U
#define R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES \
    R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT

typedef struct {
    uint32_t allocation_calls;
    uint32_t allocation_failures;
    uint32_t allocator_bytes;
    uint32_t increasing_deltas;
} r_native_texture_class_residency_t;

typedef struct {
    uint32_t baseline_free_bytes;
    int baseline_valid;
    r_native_texture_class_residency_t classes[R_NATIVE_TEXTURE_CLASS_COUNT];
} r_native_texture_tmu_residency_t;

typedef enum {
    R_NATIVE_FULLBRIGHT_UNCHECKED = 0,
    R_NATIVE_FULLBRIGHT_ABSENT,
    R_NATIVE_FULLBRIGHT_READY,
    R_NATIVE_FULLBRIGHT_FALLBACK,
    R_NATIVE_FULLBRIGHT_DEFERRED
} r_native_fullbright_state_t;

typedef struct {
    const texture_t *texture;
    uint32_t source_x, source_y;
    uint32_t width, height;
    GrMipMapId_t mipmap;
    GrMipMapId_t fullbright_mipmap;
    int last_request_frame;
    uint8_t fullbright_state;
    uint8_t lod_dither;
} r_native_frame_texture_t;

typedef struct {
    const texture_t *texture;
    uint32_t source_x, source_y;
    GrMipMapId_t mipmap;
    uint32_t last_request_frame;
    uint8_t lod_dither, small_lod, format;
} r_native_frame_crop_slot_t;

typedef struct {
    r_native_frame_crop_slot_t slots[2];
    unsigned recent;
    int recent_was_hit;
} r_native_frame_crop_pair_t;

typedef struct {
    const msurface_t *surface;
    const texture_t *grade_texture;
    uint32_t address;
    uint32_t light_bits;
    int lightadj[MAXLIGHTMAPS];
    int ambient;
    int frame;
    int read_frame, brush_pass;
    uint8_t lod, aspect;
    uint8_t fullbright, dynamic;
} r_native_frame_lightmap_t;

typedef struct {
    const texture_t *texture;
    uint8_t transfer[VID_GRADES];
    uint8_t valid;
} r_native_frame_grade_material_t;

typedef struct {
    const texture_t *key;
    const texture_t *primary;
    const texture_t *alternate;
    int animated;
} r_native_frame_grade_group_t;

/* State shared across the texture-cache seam. Definitions stay in the frame TU
 * (r_native_frame.c) unless the symbol moved with the cache cluster; both TUs
 * and their drivers see them through this header. */
typedef struct {
    int glide_initialized;
    int glide_open;
} r_native_frame_owner_t;
extern r_native_frame_owner_t r_native_frame_owner;
extern const char * const r_native_texture_class_names[];
extern r_native_frame_texture_t
    r_native_frame_textures[R_NATIVE_TEXTURE_CACHE_ENTRIES];
extern r_native_frame_crop_pair_t r_native_frame_crop_stream[5][7];
extern unsigned r_native_frame_crop_slot_mask;
extern const texture_t *r_native_frame_crop_stream_source;
extern const texture_t *r_native_frame_crop_indexed_source;
extern byte r_native_frame_crop_indices[R_NATIVE_CROP_SOURCE_CAPACITY];
extern int r_native_frame_crop_stream_opaque;
extern uint32_t r_native_frame_crop_stream_uploads;
extern uint32_t r_native_frame_crop_stream_reuses;
extern uint32_t r_native_frame_view_crop_hits, r_native_frame_view_crop_uploads;
extern uint32_t r_native_frame_texture_count;
extern uint32_t r_native_frame_texture_handles_used;
extern r_native_texture_tmu_residency_t
    r_native_frame_texture_residency[R_NATIVE_TEXTURE_RESIDENCY_TMU_COUNT];
extern uint32_t r_native_frame_arena_generation;
extern uint8_t r_native_frame_texture_pixels[R_NATIVE_TEXTURE_OUTPUT_CAPACITY];
extern r_native_texture_workspace_t r_native_frame_texture_workspace;
extern nq_tex_palette_t r_native_frame_palette;
extern GuTexPalette r_native_frame_fullbright_palette;
extern int r_native_frame_p8_fullbright_supported;
extern int r_native_frame_world_fullbright_p8;
extern int r_native_frame_fullbright_palette_checked;
extern GuTexPalette r_native_frame_world_indexed_palette;
extern GuTexPalette r_native_frame_masked_palette;
extern nq_tex_translation_t r_native_frame_world_indexed_slots;
extern unsigned r_native_frame_world_indexed_palette_last;
extern int r_native_frame_world_indexed_palette_active;
extern const byte *r_native_frame_fullbright_palette_source;
extern uint32_t r_native_frame_fullbright_failed_sizes;
extern int r_native_frame_base_retry_failed;
extern byte r_native_frame_base_failed_shapes[4][GR_LOD_16 - GR_LOD_256 + 1];
extern GrMipMapId_t r_native_frame_fullbright_p8_scratch_mipmap;
extern uint32_t r_native_frame_fullbright_p8_scratch_side;
extern int r_native_frame_fullbright_p8_scratch_lod_dither;
extern int r_native_frame_fullbright_p8_scratch_in_flight;
extern const texture_t *r_native_frame_fullbright_p8_scratch_texture;
extern uint32_t r_native_frame_fullbright_p8_scratch_source_x;
extern uint32_t r_native_frame_fullbright_p8_scratch_source_y;
extern uint32_t r_native_frame_fullbright_p8_scratch_width;
extern uint32_t r_native_frame_fullbright_p8_scratch_height;
extern uint32_t r_native_frame_fullbright_p8_scratch_generation;
extern uint8_t r_native_frame_grade_intensity[VID_GRADES];
extern int r_native_frame_grade_intensity_valid;
extern uint8_t r_native_frame_world_grade_intensity[VID_GRADES];
extern int r_native_frame_world_grade_intensity_valid;
extern int r_native_frame_world_grade_prepared;
extern r_native_frame_grade_material_t
    r_native_frame_grade_materials[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
extern uint32_t r_native_frame_grade_material_count;
extern const model_t *r_native_frame_grade_world;
extern texture_t **r_native_frame_grade_textures;
extern int r_native_frame_grade_texture_count;
extern char r_native_frame_grade_world_name[MAX_QPATH];
extern int r_native_frame_world_grade_reported;
extern int r_native_frame_fullbright_texture_probe_reported;
extern const byte *r_native_frame_palette_source;
extern const byte *r_native_frame_colormap_source;

/* Frame-owned state the cache TU reads/writes. */
extern uint32_t r_native_frame_tmu_count;
extern uint32_t r_native_frame_tmu_bytes[];
extern GrMipMapId_t r_native_frame_bound_texture;
extern const r_native_frame_lightmap_t *r_native_frame_bound_lightmap;
extern r_native_frame_lightmap_t
    r_native_frame_lightmaps[R_NATIVE_LIGHTMAP_CACHE_ENTRIES];
extern uint32_t r_native_frame_lightmap_count;
extern uint32_t r_native_frame_lightmap_next;
extern uint32_t r_native_frame_lightmap_end;
extern uint32_t r_native_frame_lightmap_probe_lookups;
extern uint32_t r_native_frame_lightmap_probe_total;
extern uint32_t r_native_frame_lightmap_probe_max;
extern int r_native_frame_lightmap_update_idle_done;
extern int r_native_frame_world_light_frame;
extern int r_native_frame_idle_failed;
extern int r_native_frame_texture_oracle_selected;
extern int r_native_frame_texture_lod_probe_state;
extern int r_native_frame_texture_lod_probe_reported;
extern cvar_t r_native_texture_oracle;
extern cvar_t r_native_texture_lod_probe;
extern cvar_t r_native_texture_lod_probe_dither;
extern cvar_t r_native_bsp_lod_bias;
extern cvar_t r_native_lfb_capture;
extern cvar_t r_native_lfb_capture_frame;
extern int r_native_lfb_capture_attempted;
extern cvar_t r_native_test_fail_texture_allocation;
extern cvar_t r_native_test_fail_texture_allocation_count;
extern int r_native_frame_test_allocation_failure_limit;
extern int r_native_frame_test_failed_allocation_class;
extern int r_native_frame_test_failed_allocation_tmu;
extern int r_native_frame_test_failed_allocation_width;
extern int r_native_frame_test_failed_allocation_height;

/* Cache-owned interface used by the frame TU and the entity/overlay TUs. */
void frame_texture_pressure_report(const char *kind, const char *name,
        uint32_t bytes, uint32_t available);
int frame_texture_cache_reset(int drain, const char *cause);
void frame_texture_cache_clear_cpu(void);
GrMipMapId_t frame_texture_allocate(r_native_texture_class_t class_id,
        int tmu, int lod_mask, int width, int height, int format,
        int mipmap_mode, int lod0, int lod1, int aspect, int clamp_s,
        int clamp_t, int min_filter, int mag_filter, float lod_bias,
        int lod_blend);
int frame_texture_upload(const texture_t *texture, const msurface_t *surface,
        GrMipMapId_t *mipmap, GrMipMapId_t *fullbright_mipmap,
        int *fullbright_fallback, int lod_dither);
void frame_gu_texture_source(GrMipMapId_t handle);
void frame_world_texture_source(GrMipMapId_t handle, int bilinear);
void frame_world_texture_sampler(int bilinear);
void frame_world_texture_trace(const texture_t *texture,
        const msurface_t *surface, GrMipMapId_t handle, int lightmapped,
        int multipass, int turbulent, int sky, int unlit);
int frame_texture_shape(const texture_t *texture,
        const r_native_world_texture_view_t *view, uint32_t *storage_bytes,
        GrLOD_t *small_lod, GrLOD_t *large_lod, GrAspectRatio_t *aspect,
        GrTextureFormat_t *format);
int frame_masked_ap88(const texture_t *texture);
void frame_finish_masked_light_run(void);
int frame_texture_lod_probe_active(const texture_t *texture);
void frame_texture_lod_probe_labels(int p8, uint16_t labels[MIPLEVELS]);
r_native_fullbright_state_t frame_world_fullbright_p8_upload(
        const texture_t *texture, uint32_t storage_bytes,
        const r_native_world_texture_view_t *view, uint32_t side,
        int lod_dither);
void frame_world_palette_prepare(void);
void frame_world_indexed_palette_select(int world);
void frame_world_grade_prepare(const model_t *world);
const uint8_t *frame_world_grade_material_transfer(const texture_t *texture,
        const texture_t **grade_texture);
void frame_world_grade_invalidate(void);

#endif
