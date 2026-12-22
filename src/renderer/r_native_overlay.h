/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned frontend overlay: glyph/picture/fade textures, tile clears, and
 * the public 2D draw entry points (declared in r_native_frame.h).
 * Moved from r_native_frame.c (NB-16 third seam); the shared raster
 * submit, UV-scale, texture-allocate and idle helpers remain in the
 * frame TU and are declared below.
 */
#ifndef R_NATIVE_OVERLAY_H
#define R_NATIVE_OVERLAY_H

/* Precondition: quakedef.h is included first (it has no include guard and
 * pulls in the unguarded bspfile.h/d_iface.h exactly once, in frame.c
 * order). Gr* types and grTex* macros come from the backend binding. */
#include <stdint.h>
#include "renderer/r_native_backend.h"

#define R_NATIVE_OVERLAY_TEXTURE_SIDE 256U
#define R_NATIVE_OVERLAY_TEXTURE_PIXELS \
    (R_NATIVE_OVERLAY_TEXTURE_SIDE * R_NATIVE_OVERLAY_TEXTURE_SIDE)
/* Upload tiling bound for 2D pictures: at most 256 texels along the long axis
 * and 32 along the short axis. Each tile is allocated as the smallest SST-1
 * texture covering it (aspect up to 8:1), so wide images need far fewer draws
 * and scratch-texture reuses than a square grid of the same texel area. */
#define R_NATIVE_OVERLAY_TILE_WIDTH 256U
#define R_NATIVE_OVERLAY_TILE_HEIGHT 32U
#define R_NATIVE_OVERLAY_SCRATCH_COUNT 9U
#define R_NATIVE_OVERLAY_SCRATCH_ASPECTS 4U
#define R_NATIVE_OVERLAY_SCRATCH_SLOTS \
    (R_NATIVE_OVERLAY_SCRATCH_COUNT * R_NATIVE_OVERLAY_SCRATCH_ASPECTS)
#define R_NATIVE_OVERLAY_SCRATCH_FORMAT_COUNT 2U
#define R_NATIVE_OVERLAY_SCRATCH_ENTRIES \
    (R_NATIVE_OVERLAY_SCRATCH_SLOTS * R_NATIVE_OVERLAY_SCRATCH_FORMAT_COUNT)
#define R_NATIVE_OVERLAY_FONT_SIDE 128U
#define R_NATIVE_OVERLAY_FONT_BYTES \
    (R_NATIVE_OVERLAY_FONT_SIDE * R_NATIVE_OVERLAY_FONT_SIDE * sizeof(uint16_t))

#define R_NATIVE_PENDING_TILECLEAR_COUNT 8U

typedef struct {
    int x, y, width, height;
    const uint8_t *pixels;
    int tile_width, tile_height, source_rowbytes;
    const uint8_t *palette_rgb;
} r_native_pending_tileclear_t;

/* Resolved allocation for one upload tile. long_side is the power-of-two long
 * axis: it selects the LOD and the 0..256 UV scale. width/height are the
 * allocated texture dimensions (height = long_side / aspect). slot keys the
 * scratch pool by (LOD index, aspect index). */
typedef struct {
    uint32_t long_side;
    uint32_t width, height;
    uint32_t slot;
    GrLOD_t lod;
    GrAspectRatio_t aspect;
} r_native_overlay_texture_plan_t;

typedef enum {
    R_NATIVE_TEXTURE_CLASS_WORLD_BASE = 0,
    R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT,
    R_NATIVE_TEXTURE_CLASS_LIGHTMAP,
    R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN,
    R_NATIVE_TEXTURE_CLASS_OVERLAY,
    R_NATIVE_TEXTURE_CLASS_SKY,
    R_NATIVE_TEXTURE_CLASS_COUNT
} r_native_texture_class_t;

/* Frame-TU helpers the overlay TU calls (defined in r_native_frame.c). */
int frame_wait_idle(const char *cause);
int frame_glide_busy_query(void *context);
double frame_glide_clock_query(void *context);
GrMipMapId_t frame_texture_allocate(r_native_texture_class_t class_id,
        int tmu, int lod_mask, int width, int height, int format,
        int mipmap_mode, int lod0, int lod1, int aspect, int clamp_s,
        int clamp_t, int min_filter, int mag_filter, float lod_bias,
        int lod_blend);
int frame_texture_cache_reset(int drain, const char *cause);
void frame_submit_triangle(const GrVertex *a, const GrVertex *b,
        const GrVertex *c);
float frame_glide_uv_scale(uint32_t side);
void frame_gu_texture_source(GrMipMapId_t handle);

/* Overlay helpers the frame TU calls (defined in r_native_overlay.c). */
int frame_overlay_draw_tile_clear(int x, int y, int width, int height,
        const uint8_t *pixels, int tile_width, int tile_height,
        int source_rowbytes, const uint8_t *palette_rgb);
void frame_overlay_note_drop(int kind);
void frame_overlay_report_drops(void);
void frame_overlay_cache_clear(void);
#ifdef NQ_DOS_SST1
int frame_overlay_evict_scratch(int *drained);
#endif
int frame_overlay_lod(uint32_t size, GrLOD_t *lod);
int frame_overlay_texture_plan(uint32_t width, uint32_t height,
        r_native_overlay_texture_plan_t *plan);
int frame_overlay_scratch_texture(const r_native_overlay_texture_plan_t *plan,
        GrTextureFormat_t format, GrMipMapId_t *mipmap);
int frame_overlay_reserve_slots(uint64_t slots, GrTextureFormat_t format);
int frame_overlay_reset_arena(void);
GrMipMapId_t frame_overlay_allocate_texture_format(uint32_t width,
        uint32_t height, GrAspectRatio_t aspect, GrLOD_t lod,
        GrTextureFormat_t format);
GrMipMapId_t frame_overlay_allocate_texture(uint32_t side, GrLOD_t lod);
int frame_overlay_fade_texture(GrMipMapId_t *mipmap);
void frame_overlay_build_tile(const byte *pixels, int source_rowbytes,
        uint32_t source_x, uint32_t source_y, uint32_t width,
        uint32_t height, uint32_t storage_stride, const byte *palette,
        int transparent_index, const byte *translation,
        GrTextureFormat_t format);
int frame_overlay_picture_texture(const byte *pixels,
        int source_rowbytes, uint32_t source_x, uint32_t source_y,
        uint32_t width, uint32_t height, const byte *palette,
        int transparent_index, const byte *translation,
        const mspriteframe_t *sprite, GrMipMapId_t *mipmap);
uint16_t frame_overlay_palette_pixel(const byte *palette, unsigned index);
uint16_t frame_overlay_palette_pixel_rgb565(const byte *palette,
        unsigned index);
GrTextureFormat_t frame_overlay_picture_format(int transparent_index);
uint32_t frame_overlay_palette_hash(const byte *palette);
int frame_overlay_font_texture(const byte *font_atlas, int font_rowbytes,
        const byte *palette, GrMipMapId_t *mipmap);
void frame_overlay_use_texture(void);
void frame_overlay_use_tiled_texture(void);
void frame_overlay_use_solid(int blend);
void frame_overlay_vertex(GrVertex *vertex, float x, float y,
        float r, float g, float b, float a, float s, float t);
void frame_overlay_quad(float x0, float y0, float x1, float y1,
        float r, float g, float b, float a,
        float s0, float t0, float s1, float t1);
int frame_overlay_clip_rect(int x, int y, int width, int height,
        int *left, int *top, int *right, int *bottom);
int frame_overlay_scale_x(int x);
int frame_overlay_scale_y(int y);
int frame_overlay_flush_pending_tileclears(void);

/* Frame-TU state the overlay TU reads/writes (defined in
 * r_native_frame.c). */
extern uint32_t r_native_frame_tmu_count;
extern uint32_t r_native_frame_arena_generation;
extern uint32_t r_native_frame_sprite_uploads;
extern uint32_t r_native_frame_sprite_frame_uploads;
extern int r_native_frame_idle_failed;
extern int r_native_frame_alias_failure_pending;
extern uint8_t r_native_frame_texture_pipeline;
extern int r_native_frame_world_pending_present;
extern GrMipMapId_t r_native_frame_bound_texture;

/* Overlay state owned by r_native_overlay.c, referenced by frame paths. */
extern uint16_t
    r_native_frame_overlay_pixels[R_NATIVE_OVERLAY_TEXTURE_PIXELS];
extern uint32_t r_native_frame_overlay_scale_x_fixed;
extern uint32_t r_native_frame_overlay_scale_y_fixed;
extern int r_native_frame_overlay_phase;
extern int r_native_frame_overlay_life_open;
extern uint8_t r_native_frame_overlay_pipeline;
extern uint32_t r_native_frame_overlay_drop_glyphs;
extern uint32_t r_native_frame_overlay_drop_pictures;
extern uint32_t r_native_frame_overlay_drop_fades;
extern int r_native_frame_overlay_drop_reported;
extern r_native_pending_tileclear_t
    r_native_frame_pending_tileclears[R_NATIVE_PENDING_TILECLEAR_COUNT];
extern uint32_t r_native_frame_pending_tileclear_count;

#endif
