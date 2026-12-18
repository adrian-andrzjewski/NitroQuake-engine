/* SPDX-License-Identifier: GPL-2.0-or-later
 * Opt-in DOS Glide frame path. Glide owns SST-1 setup and triangle submission;
 * this adapter only borrows Quake BSP data for the current frame.
 */
#include "quakedef.h"
#include <stdint.h>
#include <stddef.h>
#include <float.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "renderer/r_native_bsp.h"
#include "renderer/r_native_fade_mask.h"
#include "renderer/r_native_frame.h"
#include "renderer/r_native_raster_trace.h"
#include "renderer/r_native_tmu0_sampler.h"
#include "renderer/r_native_overlay.h"
#include "renderer/r_native_entity.h"
#include "renderer/r_native_lightmap_layout.h"
#include "renderer/r_native_texture.h"
#include "renderer/r_native_texture_phase.h"
#include "renderer/r_native_warp.h"
#include "renderer/r_native_world_uv.h"
#include "renderer/r_local.h"
#include "host.h"
#include "sys.h"
#include "renderer/native/nq_bsp.h"
#include "host_assets.h"
#include "view.h"
#include "renderer/r_native_backend.h"
#include "tests/bench486/bench486_profile.h"
#ifdef NQ_DOS_SST1
#include "renderer/r_native_sst_raster.h"
#include "renderer/r_native_sst_resources.h"
#endif

extern void R_MarkLeaves(void);
extern float skytime, skyspeed;
extern cvar_t r_drawviewmodel;

#define R_NATIVE_LIGHTMAP_LOD_LEVEL_COUNT 6U

typedef struct {
    int glide_initialized;
    int glide_open;
} r_native_frame_owner_t;

typedef struct {
    dlight_t lights[MAX_DLIGHTS];
    uint32_t active, changed;
    int pass;
    int prepared;
    int reuse_drained;
} r_native_brush_lights_t;

typedef struct {
    const entity_t *entity;
    const model_t *model;
    vec3_t origin, angles;
    int frame;
} r_native_brush_light_history_t;

typedef struct {
    uint32_t faces;
    uint32_t triangles;
    uint32_t turbulent_faces;
    uint32_t turbulent_triangles;
    uint32_t sky_faces;
    uint32_t sky_triangles;
    uint32_t sky_uploads;
    uint32_t texture_binds;
    uint32_t lightmap_binds;
    uint32_t lightmap_uploads;
    uint32_t lightmap_passes;
    uint32_t fullbright_passes;
    uint32_t fullbright_fallbacks;
    uint32_t texture_fallbacks;
    uint32_t lightmap_fallbacks;
    uint32_t lightmapped_faces;
    uint32_t lightmap_lod_face_counts[R_NATIVE_LIGHTMAP_LOD_LEVEL_COUNT];
    uint32_t lightmap_lod_unknown_faces;
    uint32_t unsupported_faces;
    uint32_t brush_entities;
    uint32_t brush_faces;
    uint32_t brush_triangles;
    int unlit_world;
    int brush_model;
    r_native_brush_lights_t *brush_lights;
} r_native_frame_sink_t;

typedef struct {
    const model_t *world;
    int frame;
    int result;
    uint32_t faces;
    uint32_t triangles;
    uint32_t turbulent_faces;
    uint32_t turbulent_triangles;
    uint32_t sky_faces;
    uint32_t sky_triangles;
    uint32_t sky_uploads;
    uint32_t texture_binds;
    uint32_t lightmap_binds;
    uint32_t lightmap_uploads;
    uint32_t lightmap_passes;
    uint32_t lightmap_fallbacks;
    uint32_t lightmapped_faces;
    uint32_t lightmap_lod_face_counts[R_NATIVE_LIGHTMAP_LOD_LEVEL_COUNT];
    uint32_t lightmap_lod_unknown_faces;
    uint32_t texture_fallbacks;
    uint32_t unsupported_faces;
} r_native_lfb_bsp_stats_t;

#define R_NATIVE_TEXTURE_CACHE_ENTRIES 512U
#define R_NATIVE_TEXTURE_CACHE_MASK (R_NATIVE_TEXTURE_CACHE_ENTRIES - 1U)
#define R_NATIVE_TEXTURE_CACHE_RESET_AT 384U
#define R_NATIVE_TEXTURE_OUTPUT_CAPACITY 174080U
#define R_NATIVE_CROP_SOURCE_CAPACITY (128U * 1024U)
#define R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE 64U
#define R_NATIVE_FULLBRIGHT_P8_SIDE 256U
#define R_NATIVE_FACE_BATCH_CAPACITY 512U
#define R_NATIVE_FACE_BOUNDS_SLOTS 2048U
#define R_NATIVE_FACE_CLIP_PLANES 6U
#define R_NATIVE_SKY_GRID_MAX_DIVISIONS 32
#define R_NATIVE_LIGHTMAP_CACHE_ENTRIES 4096U
#define R_NATIVE_LIGHTMAP_CACHE_MASK (R_NATIVE_LIGHTMAP_CACHE_ENTRIES - 1U)
#define R_NATIVE_LIGHTMAP_CACHE_LIMIT 3072U
#define R_NATIVE_LIGHTMAP_BLOCK_SIDE 128U
#define R_NATIVE_LIGHTMAP_BLOCK_BYTES \
    (R_NATIVE_LIGHTMAP_BLOCK_SIDE * R_NATIVE_LIGHTMAP_BLOCK_SIDE)
#define R_NATIVE_LIGHTMAP_SIDE 32U
#define R_NATIVE_LIGHTMAP_PIXELS (R_NATIVE_LIGHTMAP_SIDE * R_NATIVE_LIGHTMAP_SIDE)
#define R_NATIVE_WORLD_GRADE_MAX_TEXTURES MAX_MAP_TEXTURES
#define R_NATIVE_WORLD_GRADE_MAX_TEXELS \
    R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT
#define R_NATIVE_WORLD_GRADE_SHADED_COLORS 224U
#define R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES \
    R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT
#define R_NATIVE_TEXTURE_RESIDENCY_TMU_COUNT 2U
#define R_NATIVE_WHITE_BASE_PIPELINE 10U
#define R_NATIVE_PARTICLE_PIPELINE 11U
#define R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE 13U
#define R_NATIVE_MASKED_LIGHT_PIPELINE 14U
#define R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE 15U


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
    uint8_t lod_dither;
} r_native_frame_crop_slot_t;

typedef struct {
    r_native_frame_crop_slot_t slots[2];
    unsigned recent;
} r_native_frame_crop_pair_t;

typedef struct {
    uint32_t surface_index;
    texture_t *texture;
} r_native_frame_face_t;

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


static r_native_frame_owner_t r_native_frame_owner;
static r_native_bsp_workspace_t r_native_frame_workspace;
static r_native_bsp_transform_cache_t r_native_frame_world_transforms;
#define R_NATIVE_WORLD_PLANE_SLOTS 256U
typedef struct {
    const mplane_t *plane;
    int side;
} r_native_frame_plane_side_t;

static r_native_frame_plane_side_t r_native_frame_world_plane_sides[R_NATIVE_WORLD_PLANE_SLOTS];

typedef struct {
    int16_t corner[6];
    uint16_t key;
    uint8_t valid, first_plane;
} r_native_frame_face_bounds_t;

typedef struct {
    double normal[3], offset;
    unsigned corner[3];
} r_native_frame_face_plane_t;

static r_native_frame_face_bounds_t r_native_frame_face_bounds[R_NATIVE_FACE_BOUNDS_SLOTS];
static uint8_t r_native_frame_seen[(MAX_MAP_FACES + 7) / 8];
#if MAX_MAP_FACES > 65536U
#error World PVS face indices must fit in uint16_t
#endif
typedef struct {
    uint32_t samples;
    uint32_t actual_busy_samples;
    uint32_t returned_busy_samples;
} frame_glide_busy_trace_t;
static uint16_t r_native_frame_pvs_faces[MAX_MAP_FACES];
static uint32_t r_native_frame_pvs_face_count;
static int r_native_frame_pvs_visframe;
static int r_native_frame_pvs_valid;
static int r_native_frame_started;
static int r_native_frame_reported;
static uint32_t r_native_frame_trace_sequence;
static uint32_t r_native_glide_wait_trace_sequence;
static int r_native_frame_waiting_view_reported;
static int r_native_frame_invalid_model_reported;
static int r_native_frame_texture_fallback_reported;
static int r_native_frame_brush_reported;
static model_t *r_native_frame_viewmodel_reported_model;
static int r_native_frame_world_scene_ready;
static r_native_frame_texture_t r_native_frame_textures[R_NATIVE_TEXTURE_CACHE_ENTRIES];
static r_native_frame_crop_pair_t r_native_frame_crop_stream[5][7];
static unsigned r_native_frame_crop_slot_mask;
static const texture_t *r_native_frame_crop_stream_source;
static const texture_t *r_native_frame_crop_indexed_source;
static byte r_native_frame_crop_indices[R_NATIVE_CROP_SOURCE_CAPACITY];
static int r_native_frame_crop_stream_opaque;
static uint32_t r_native_frame_crop_stream_uploads, r_native_frame_crop_stream_reuses;
static r_native_frame_lightmap_t r_native_frame_lightmaps[R_NATIVE_LIGHTMAP_CACHE_ENTRIES];
static r_native_frame_face_t r_native_frame_faces[R_NATIVE_FACE_BATCH_CAPACITY];
static uint32_t r_native_frame_texture_count;
static uint32_t r_native_frame_texture_handles_used;
static uint32_t r_native_frame_lightmap_count;
/* Developer-only slot-probe totals, cleared with each texture-cache reset. */
static uint32_t r_native_frame_lightmap_probe_lookups;
static uint32_t r_native_frame_lightmap_probe_total;
static uint32_t r_native_frame_lightmap_probe_max;
uint32_t r_native_frame_tmu_count;
uint32_t r_native_frame_tmu_bytes[GLIDE_NUM_TMU];
static r_native_texture_tmu_residency_t
    r_native_frame_texture_residency[R_NATIVE_TEXTURE_RESIDENCY_TMU_COUNT];
static int r_native_frame_p8_fullbright_supported;
int r_native_frame_world_fullbright_p8;
static int r_native_frame_fullbright_palette_checked;
static GuTexPalette r_native_frame_world_indexed_palette;
static GuTexPalette r_native_frame_masked_palette;
static nq_tex_translation_t r_native_frame_world_indexed_slots;
static unsigned r_native_frame_world_indexed_palette_last;
static int r_native_frame_world_indexed_palette_active;
static const byte *r_native_frame_fullbright_palette_source;
uint32_t r_native_frame_arena_generation;
uint32_t r_native_frame_sprite_uploads;
uint32_t r_native_frame_sprite_frame_uploads;
#define R_NATIVE_FRAME_ALIAS_MODEL_JSON_CAPACITY (MAX_QPATH * 6U + 1U)
static char r_native_frame_alias_pose_model_json[
        R_NATIVE_FRAME_ALIAS_MODEL_JSON_CAPACITY];
static int r_native_frame_sprite_reported;
static int r_native_frame_particle_reported;
static int r_native_frame_lightmap_update_idle_done;
int r_native_frame_idle_failed;
static int r_native_frame_world_light_frame = -1;
static r_native_brush_light_history_t r_native_frame_brush_light_history[MAX_VISEDICTS];
static int r_native_frame_lightmap_allocation_blocked;
static int r_native_frame_base_retry_failed;
/* TMU0 base chains always have four levels. Shape and bytes per texel
 * determine the reservation. Each byte tracks the seven Glide aspects. */
/* Keep single-level and mip-chain failures independent for each format. */
static byte r_native_frame_base_failed_shapes[4][GR_LOD_16 - GR_LOD_256 + 1];
static int r_native_frame_sky_allocation_blocked;
static uint32_t r_native_frame_fullbright_failed_sizes;
GrMipMapId_t r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
static const r_native_frame_lightmap_t *r_native_frame_bound_lightmap;
static uint32_t r_native_frame_lightmap_next;
static uint32_t r_native_frame_lightmap_end;
static const model_t *r_native_frame_cached_world;
static const msurface_t *r_native_frame_cached_surfaces;
static byte *r_native_frame_cached_lightdata;
static texture_t **r_native_frame_cached_textures;
static mtexinfo_t *r_native_frame_cached_texinfo;
static mvertex_t *r_native_frame_cached_vertexes;
static const medge_t *r_native_frame_cached_edges;
static const int *r_native_frame_cached_surfedges;
static char r_native_frame_cached_world_name[MAX_QPATH];
static r_native_texture_workspace_t r_native_frame_texture_workspace;
static nq_tex_palette_t r_native_frame_palette;
static GuTexPalette r_native_frame_fullbright_palette;
static GrMipMapId_t r_native_frame_fullbright_p8_scratch_mipmap =
        GR_NULL_MIPMAP_HANDLE;
static uint32_t r_native_frame_fullbright_p8_scratch_side;
static int r_native_frame_fullbright_p8_scratch_lod_dither;
static int r_native_frame_fullbright_p8_scratch_in_flight;
static const texture_t *r_native_frame_fullbright_p8_scratch_texture;
static uint32_t r_native_frame_fullbright_p8_scratch_source_x;
static uint32_t r_native_frame_fullbright_p8_scratch_source_y;
static uint32_t r_native_frame_fullbright_p8_scratch_width;
static uint32_t r_native_frame_fullbright_p8_scratch_height;
static uint32_t r_native_frame_fullbright_p8_scratch_generation;
static const byte *r_native_frame_palette_source;
static const byte *r_native_frame_colormap_source;
static uint8_t r_native_frame_world_grade_intensity[VID_GRADES];
static int r_native_frame_world_grade_intensity_valid;
static int r_native_frame_world_grade_prepared;
static r_native_frame_grade_material_t
    r_native_frame_grade_materials[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
static uint32_t r_native_frame_grade_material_count;
static const model_t *r_native_frame_grade_world;
static texture_t **r_native_frame_grade_textures;
static int r_native_frame_grade_texture_count;
static char r_native_frame_grade_world_name[MAX_QPATH];
static int r_native_frame_world_grade_reported;
static int r_native_frame_fullbright_texture_probe_reported;
cvar_t r_native_lfb_capture = {"r_native_lfb_capture", "0"};
static int r_native_lfb_capture_registered;
cvar_t r_native_lfb_capture_frame = {"r_native_lfb_capture_frame", "0"};

static int r_native_lfb_capture_frame_registered;
int r_native_lfb_capture_attempted;
static r_native_lfb_bsp_stats_t r_native_lfb_bsp_stats;
/* Opt-in per-BSP-view telemetry for deterministic renderer stress commands. */
static cvar_t r_native_frame_trace = {"r_native_frame_trace", "0"};
static int r_native_frame_trace_registered;

static cvar_t r_native_texture_oracle = {"r_native_texture_oracle", "0"};
static int r_native_texture_oracle_registered;
static int r_native_texture_oracle_done;
static cvar_t r_native_texture_oracle_face = {
    "r_native_texture_oracle_face", "0"
};
static int r_native_texture_oracle_face_registered;
static cvar_t r_native_texture_lod_probe = {
    "r_native_texture_lod_probe", "0"
};
static int r_native_texture_lod_probe_registered;
/* Test-only override so labeled mip uploads can reproduce production LOD
 * dithering while retaining diagnostic per-level colors. */
static cvar_t r_native_texture_lod_probe_dither = {
    "r_native_texture_lod_probe_dither", "0"
};
static int r_native_texture_lod_probe_dither_registered;
/* Optional per-BSP-texture LOD adjustment; zero keeps the Glide default. */
cvar_t r_native_bsp_lod_bias = {"r_native_bsp_lod_bias", "0"};
static int r_native_bsp_lod_bias_registered;
static int r_native_frame_texture_lod_probe_state;
static int r_native_frame_texture_lod_probe_reported;
static int frame_texture_lod_probe_active(const texture_t *texture);
static void frame_texture_lod_probe_labels(int p8,
        uint16_t labels[MIPLEVELS]);
/* One-shot scene failure injection for renderer-recovery validation. */
static cvar_t r_native_test_fail_scene = {"r_native_test_fail_scene", "0"};
/* One-shot Quake nonlocal error after real BSP triangle submission. */
static cvar_t r_native_test_host_error = {"r_native_test_host_error", "0"};
/* One-shot alias-submit failure injection for frame-ownership validation. */
/* One-shot busy-status injection for frame-idle timeout validation. */
static cvar_t r_native_test_fail_idle = {"r_native_test_fail_idle", "0"};
/* One-shot post-present lifecycle status injection for recovery validation. */
static cvar_t r_native_test_fail_post_swap =
        {"r_native_test_fail_post_swap", "0"};
/* Bounded allocator-result injection for resource recovery validation. */
static cvar_t r_native_test_fail_texture_allocation =
        {"r_native_test_fail_texture_allocation", "0"};
static cvar_t r_native_test_fail_texture_allocation_count =
        {"r_native_test_fail_texture_allocation_count", "1"};
#ifdef NQ_DOS_SST1
/* One-shot failure after a real TMU upload span, for integrated recovery tests. */
static int r_native_test_fail_tmu_upload_command_registered;
static int r_native_frame_test_tmu_upload_failure_armed;
static int r_native_frame_test_tmu_upload_failure_reported;
#endif

static int r_native_test_fail_scene_registered;
static int r_native_test_host_error_registered;
static int r_native_test_fail_idle_registered;
static int r_native_test_fail_post_swap_registered;
static int r_native_test_fail_texture_allocation_registered;
static int r_native_test_fail_texture_allocation_count_registered;
static int r_native_test_clean_abort_command_registered;
static int r_native_frame_test_idle_failure_active;
static int r_native_frame_test_idle_failure_consumed;
int r_native_frame_alias_failure_pending;
static int r_native_frame_test_post_swap_failure_consumed;
static int r_native_frame_test_failed_allocation_class = -1;
static int r_native_frame_test_failed_allocation_tmu = -1;
static int r_native_frame_test_failed_allocation_width;
static int r_native_frame_test_failed_allocation_height;
static int r_native_frame_test_allocation_failure_limit;
static int r_native_frame_texture_oracle_selected;
static const msurface_t *r_native_frame_texture_oracle_surface;
static const texture_t *r_native_frame_texture_oracle_texture;
static uint8_t r_native_frame_texture_pixels[R_NATIVE_TEXTURE_OUTPUT_CAPACITY];
static uint8_t r_native_frame_lightmap_pixels[R_NATIVE_LIGHTMAP_PIXELS];
uint8_t r_native_frame_texture_pipeline;
/* Keep the snapshot at Quake's maximum reduced warp view; native output rows
 * are expanded directly into the 640x480 LFB after the complete source has
 * been captured, so overlapping writes cannot corrupt later samples. */
static uint16_t r_native_frame_warp_scratch[WARP_WIDTH * WARP_HEIGHT];
static uint16_t r_native_frame_warp_output_row[640U];
static int r_native_frame_warp_failure_reported;
static int r_native_frame_warp_success_reported;
static uint32_t r_native_frame_warp_rows[MAXHEIGHT + AMP2 * 2];
static int r_native_frame_warp_columns[MAXWIDTH + AMP2 * 2];
static uint16_t r_native_frame_sky_pixels[128U * 128U];
static GrMipMapId_t r_native_frame_sky_mipmap = GR_NULL_MIPMAP_HANDLE;
static uint32_t r_native_frame_sky_generation;
static uint32_t r_native_frame_sky_palette_hash;
static unsigned r_native_frame_sky_phase;
static const texture_t *r_native_frame_sky_source;
static int r_native_frame_sky_hash_frame = -1;
static uint32_t r_native_frame_sky_hash_value;
static const byte *r_native_frame_sky_hash_palette;
static int r_native_frame_sky_used;
static float r_native_frame_gamma_value;
static int r_native_frame_gamma_valid;
static int r_native_frame_gamma_reported;
int r_native_frame_world_pending_present;
static int r_native_frame_palette_shift_reported;
static const char * const r_native_texture_class_names[] = {
    "world-base", "world-fullbright", "lightmap", "alias-skin",
    "overlay", "sky"
};


int frame_span(const void *pointer, uint32_t count, uint32_t stride,
        uint32_t alignment)
{
    uintptr_t address = (uintptr_t)pointer;
    uint32_t bytes;
    if (!pointer || !count || !stride || !alignment || address % alignment ||
        count > UINT32_MAX / stride)
        return 0;
    bytes = count * stride;
    return (uintptr_t)bytes <= UINTPTR_MAX - address;
}

int frame_finite(double value)
{
    return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

void R_NativeFrameLightProbe_f(void)
{
    dlight_t *light;
    double args[5];
    int i, probe = 0;
    if (!developer.value || cmd_source != src_command || !sv.active ||
        cls.signon != SIGNONS || cl.maxclients != 1 || cls.demoplayback) {
        Con_Printf("r_lightprobe requires developer mode in a signed-on local game\n");
        return;
    }
    if (Cmd_Argc() != 6 && Cmd_Argc() != 7) goto invalid;
    for (i = 0; i < 5; ++i) {
        const char *arg = Cmd_Argv(i + 1);
        char *end;
        args[i] = strtod(arg, &end);
        if (end == arg || *end || !frame_finite(args[i])) goto invalid;
    }
    if (args[0] < -65536.0 || args[0] > 65536.0 ||
        args[1] < -65536.0 || args[1] > 65536.0 ||
        args[2] < -65536.0 || args[2] > 65536.0 ||
        args[3] <= 0.0 || args[3] > 4096.0 ||
        args[4] <= 0.0 || args[4] > 60.0)
        goto invalid;

    if (Cmd_Argc() == 7) {
        const char *arg = Cmd_Argv(6);
        char *end;
        long id = strtol(arg, &end, 10);
        if (end == arg || *end || id < 0 || id >= MAX_DLIGHTS) goto invalid;
        probe = (int)id;
    }
    /* Negative keys keep the developer probes separate from entity lights. */
    light = CL_AllocDlight(-2 - probe);
    for (i = 0; i < 3; ++i) light->origin[i] = (float)args[i];
    light->radius = (float)args[3];
    light->die = cl.time + args[4];
    Con_Printf("NQLIGHT_JSON:{\"frame\":%d,\"origin\":[%g,%g,%g],\"radius\":%g,\"time\":%.9g,\"die\":%.9g,\"probe\":%d,\"slot\":%d}\n",
            r_framecount, args[0], args[1], args[2], args[3],
            (double)cl.time, (double)light->die, probe, (int)(light - cl_dlights));
    return;

invalid:
    Con_Printf("usage: r_lightprobe <x> <y> <z> <radius> <seconds> [probe_id]\n");
}

static double frame_sky_sqrt(double value)
{
    double result;
    /* Keep the sky mapper self-contained on 486: FSQRT is a 387 instruction,
     * while a libm sqrt call adds an otherwise unproved DJGPP runtime member. */
    __asm__ __volatile__("fldl %1\n\tfsqrt\n\tfstpl %0"
            : "=m" (result) : "m" (value) : "st");
    return result;
}

static int frame_member_index(const void *base, uint32_t count, uint32_t stride,
        const void *candidate, uint32_t *index)
{
    uintptr_t first = (uintptr_t)base;
    uintptr_t value = (uintptr_t)candidate;
    uint32_t bytes;
    uintptr_t delta;
    if (!index || !frame_span(base, count, stride, 1) || !candidate ||
        count > UINT32_MAX / stride)
        return 0;
    bytes = count * stride;
    if (value < first || value - first >= bytes) return 0;
    delta = value - first;
    if (delta % stride) return 0;
    *index = (uint32_t)(delta / stride);
    return 1;
}

static int frame_model_tables_valid(const model_t *world)
{
    if (!world || world->type != mod_brush || world->numnodes <= 0 ||
        world->numnodes > MAX_MAP_NODES || world->numleafs <= 0 ||
        world->numleafs > MAX_MAP_LEAFS || world->numsurfaces <= 0 ||
        world->numsurfaces > MAX_MAP_FACES || world->numplanes <= 0 ||
        world->numplanes > MAX_MAP_PLANES || world->nummarksurfaces < 0 ||
        world->numtexinfo <= 0)
        return 0;
    if (!frame_span(world->nodes, (uint32_t)world->numnodes,
                sizeof(*world->nodes), offsetof(struct { char c; mnode_t value; }, value)) ||
        !frame_span(world->leafs, (uint32_t)world->numleafs + 1U,
                sizeof(*world->leafs), offsetof(struct { char c; mleaf_t value; }, value)) ||
        !frame_span(world->surfaces, (uint32_t)world->numsurfaces,
                sizeof(*world->surfaces), offsetof(struct { char c; msurface_t value; }, value)) ||
        !frame_span(world->planes, (uint32_t)world->numplanes,
                sizeof(*world->planes), offsetof(struct { char c; mplane_t value; }, value)) ||
        !frame_span(world->texinfo, (uint32_t)world->numtexinfo,
                sizeof(*world->texinfo), offsetof(struct { char c; mtexinfo_t value; }, value)) ||
        (world->textures && (world->numtextures <= 0 ||
            !frame_span(world->textures, (uint32_t)world->numtextures,
                sizeof(*world->textures), offsetof(struct { char c; texture_t *value; }, value)))))
        return 0;
    if (world->nummarksurfaces > 0 &&
        !frame_span(world->marksurfaces, (uint32_t)world->nummarksurfaces,
                sizeof(*world->marksurfaces), offsetof(struct { char c; msurface_t *value; }, value)))
        return 0;
    return 1;
}

static struct {
    int active;
    float xscale, yscale;
    float aliasxscale, aliasyscale;
    float xscaleshrink, yscaleshrink;
    mplane_t screen_planes[4];
    clipplane_t world_planes[4];
} frame_liquid_projection;

static void frame_begin_liquid_projection(int contents)
{
    double phase, wave;
    float horizontal, vertical;
    int step;
    unsigned i, sample;

    if (!r_waterwarp.value || (contents != CONTENTS_WATER &&
            contents != CONTENTS_SLIME && contents != CONTENTS_LAVA))
        return;
    phase = cl.time * (CYCLE * (1.5 / 6.283185307179586));
    if (!(phase >= 0.0 && phase < (double)INT32_MAX)) return;
    step = (int)phase;
    sample = (unsigned)step & (CYCLE - 1U);
    /* Vary the two view apertures in opposition, as FitzQuake does.
     * Interpolate Quake's existing fixed-point sine samples. */
    wave = (sintable[sample] - (AMP) +
            (sintable[(sample + 1U) & (CYCLE - 1U)] - sintable[sample]) *
            (phase - step)) * (0.03 / (AMP));
    horizontal = (float)(1.0 / (0.97 + wave));
    vertical = (float)(1.0 / (1.03 - wave));

    frame_liquid_projection.active = 1;
    frame_liquid_projection.xscale = xscale;
    frame_liquid_projection.yscale = yscale;
    frame_liquid_projection.aliasxscale = aliasxscale;
    frame_liquid_projection.aliasyscale = aliasyscale;
    frame_liquid_projection.xscaleshrink = xscaleshrink;
    frame_liquid_projection.yscaleshrink = yscaleshrink;
    memcpy(frame_liquid_projection.screen_planes, screenedge, sizeof(screenedge));
    memcpy(frame_liquid_projection.world_planes, view_clipplanes, sizeof(view_clipplanes));

    xscale *= horizontal;
    yscale *= vertical;
    aliasxscale *= horizontal;
    aliasyscale *= vertical;
    xscaleshrink *= horizontal;
    yscaleshrink *= vertical;
    for (i = 0; i < 4U; ++i) {
        unsigned axis = i < 2U ? 0U : 1U;
        screenedge[i].normal[axis] *= axis ? vertical : horizontal;
        VectorNormalize(screenedge[i].normal);
    }
    R_TransformFrustum();
    R_SetUpFrustumIndexes();
}

void R_NativeFrameRestoreProjection(void)
{
    if (!frame_liquid_projection.active) return;
    frame_liquid_projection.active = 0;
    xscale = frame_liquid_projection.xscale;
    yscale = frame_liquid_projection.yscale;
    aliasxscale = frame_liquid_projection.aliasxscale;
    aliasyscale = frame_liquid_projection.aliasyscale;
    xscaleshrink = frame_liquid_projection.xscaleshrink;
    yscaleshrink = frame_liquid_projection.yscaleshrink;
    memcpy(screenedge, frame_liquid_projection.screen_planes, sizeof(screenedge));
    memcpy(view_clipplanes, frame_liquid_projection.world_planes, sizeof(view_clipplanes));
    R_SetUpFrustumIndexes();
}

static int frame_camera(r_native_bsp_camera_t *camera)
{
    double hfov;
    uint32_t viewport_left, viewport_top, viewport_right, viewport_bottom;
    uint32_t viewport_width, viewport_height;
    unsigned axis;
    if (!camera || r_refdef.horizontalFieldOfView <= 0.0f ||
        vid.width <= 0 || vid.height <= 0 || vid.width > 640 ||
        vid.height > 480 || r_refdef.vrect.x < 0 ||
        r_refdef.vrect.y < 0 || r_refdef.vrect.width <= 0 ||
        r_refdef.vrect.height <= 0 ||
        r_refdef.vrect.x > vid.width - r_refdef.vrect.width ||
        r_refdef.vrect.y > vid.height - r_refdef.vrect.height ||
        !frame_finite((double)xscale) || !frame_finite((double)yscale) ||
        !frame_finite((double)xcenter) || !frame_finite((double)ycenter) ||
        !(xscale > 0.0f) || !(yscale > 0.0f))
        return 0;
    viewport_width = (uint32_t)vid.width;
    viewport_height = (uint32_t)vid.height;
    viewport_left = (uint32_t)r_refdef.vrect.x * 640U / viewport_width;
    viewport_top = (uint32_t)r_refdef.vrect.y * 480U / viewport_height;
    viewport_right = ((uint32_t)(r_refdef.vrect.x + r_refdef.vrect.width) *
            640U + viewport_width - 1U) / viewport_width;
    viewport_bottom = ((uint32_t)(r_refdef.vrect.y + r_refdef.vrect.height) *
            480U + viewport_height - 1U) / viewport_height;
    if (viewport_left >= viewport_right || viewport_top >= viewport_bottom ||
        viewport_right > 640U || viewport_bottom > 480U)
        return 0;

    hfov = r_refdef.horizontalFieldOfView;
    /* Quake accepts horizontal FOV through 179 degrees (hfov about 229).
     * Keep the clipper scale in range without rejecting those valid views. */
    if (!(hfov >= 640.0 / 4096.0) || hfov > 256.0) return 0;
    for (axis = 0; axis < 3; ++axis) {
        camera->origin[axis] = r_origin[axis];
        camera->right[axis] = vright[axis];
        camera->up[axis] = vup[axis];
        camera->forward[axis] = vpn[axis];
        if (!frame_finite(camera->origin[axis]) ||
            !frame_finite(camera->right[axis]) || !frame_finite(camera->up[axis]) ||
            !frame_finite(camera->forward[axis]))
            return 0;
    }
    /* Glide documents ooz as 65535/Z. Keep Z >= 1 so the value fits its
     * normalized 16-bit depth range instead of relying on wrap or clamping. */
    camera->projection.near_z = R_NATIVE_GLIDE_NEAR_Z;
    camera->projection.far_z = 65536.0;
    /* Map the engine's already configured software projection into the
     * physical Glide target. Reconstructing a full-screen 4:3 camera here
     * discarded viewsize, viewport offsets, and VGA pixel-aspect correction. */
    camera->projection.center_x = ((double)xcenter + 0.5) * 640.0 /
            (double)viewport_width;
    camera->projection.center_y = ((double)ycenter + 0.5) * 480.0 /
            (double)viewport_height;
    camera->projection.scale_x = (double)xscale * 640.0 /
            (double)viewport_width;
    camera->projection.scale_y = (double)yscale * 480.0 /
            (double)viewport_height;
    camera->projection.left = viewport_left;
    camera->projection.top = viewport_top;
    camera->projection.right = viewport_right;
    camera->projection.bottom = viewport_bottom;
    if (!frame_finite(camera->projection.center_x) ||
        !frame_finite(camera->projection.center_y) ||
        !frame_finite(camera->projection.scale_x) ||
        !frame_finite(camera->projection.scale_y) ||
        camera->projection.center_x < (double)viewport_left ||
        camera->projection.center_x > (double)viewport_right ||
        camera->projection.center_y < (double)viewport_top ||
        camera->projection.center_y > (double)viewport_bottom)
        return 0;
    return 1;
}

static uint32_t frame_surface_color(uint32_t surface_index)
{
    /* Deterministic fallback for a texture shape the SST-1 path cannot use. */
    uint32_t value = surface_index * 0x45d9f3bU + 0x00606060U;
    value ^= value >> 16;
    return 0x00404040U | (value & 0x00bfbf3fU);
}

static uint32_t frame_texture_hash(const texture_t *texture,
        const r_native_world_texture_view_t *view, int lod_dither)
{
    uintptr_t value = (uintptr_t)texture;
    value >>= 4;
    value ^= value >> 11;
    value ^= value >> 19;
    value ^= view->source_x * 0x9e3779b9U;
    value ^= view->source_y * 0x85ebca6bU;
    value ^= view->width * 0xc2b2ae35U;
    value ^= view->height * 0x27d4eb2fU;
    if (lod_dither) value ^= 0x165667b1U;
    return (uint32_t)value & R_NATIVE_TEXTURE_CACHE_MASK;
}

static int frame_texture_shape(const texture_t *texture,
        const r_native_world_texture_view_t *view, uint32_t *storage_bytes,
        GrLOD_t *small_lod, GrLOD_t *large_lod, GrAspectRatio_t *aspect,
        GrTextureFormat_t *format)
{
    uint32_t source_width, source_height, width, height, level, bytes;
    uint32_t level_width, level_height;
    int larger_lod, smaller_lod, ratio;
    if (!texture || !view || !storage_bytes || !small_lod || !large_lod ||
        !aspect || !format)
        return 0;
    source_width = texture->width;
    source_height = texture->height;
    width = view->width;
    height = view->height;
    if (source_width < 16U || source_height < 16U ||
        source_width > 4096U || source_height > 4096U ||
        source_width % 8U || source_height % 8U ||
        !width || !height || width > 256U || height > 256U ||
        (width & (width - 1U)) || (height & (height - 1U)) ||
        width > height * 8U || height > width * 8U ||
        view->source_x >= source_width || view->source_y >= source_height ||
        (!view->cropped && (view->source_x || view->source_y ||
         width != source_width || height != source_height)))
        return 0;

    switch (width > height ? width : height) {
    case 256U: larger_lod = GR_LOD_256; break;
    case 128U: larger_lod = GR_LOD_128; break;
    case 64U: larger_lod = GR_LOD_64; break;
    case 32U: larger_lod = GR_LOD_32; break;
    case 16U: larger_lod = GR_LOD_16; break;
    default: return 0;
    }
    level_width = width;
    level_height = height;
    for (level = 0; level < MIPLEVELS - 1U; ++level) {
        if (level_width > 1U) level_width >>= 1;
        if (level_height > 1U) level_height >>= 1;
    }
    switch (level_width > level_height ? level_width : level_height) {
    case 32U: smaller_lod = GR_LOD_32; break;
    case 16U: smaller_lod = GR_LOD_16; break;
    case 8U: smaller_lod = GR_LOD_8; break;
    case 4U: smaller_lod = GR_LOD_4; break;
    case 2U: smaller_lod = GR_LOD_2; break;
    default: return 0;
    }
    if (width == height) *aspect = GR_ASPECT_1x1;
    else if (width > height) {
        ratio = (int)(width / height);
        if (ratio == 2) *aspect = GR_ASPECT_2x1;
        else if (ratio == 4) *aspect = GR_ASPECT_4x1;
        else if (ratio == 8) *aspect = GR_ASPECT_8x1;
        else return 0;
    } else {
        ratio = (int)(height / width);
        if (ratio == 2) *aspect = GR_ASPECT_1x2;
        else if (ratio == 4) *aspect = GR_ASPECT_1x4;
        else if (ratio == 8) *aspect = GR_ASPECT_1x8;
        else return 0;
    }
    *large_lod = (GrLOD_t)larger_lod;
    /* Quake's turbulent surface mapper always samples its 64x64 base. */
    *small_lod = texture->name[0] == '*' ? *large_lod : (GrLOD_t)smaller_lod;
    *format = texture->name[0] == '{' ? GR_TEXFMT_ARGB_1555 : GR_TEXFMT_RGB_565;

    bytes = (uint32_t)sizeof(*texture);
    level_width = source_width;
    level_height = source_height;
    for (level = 0; level < MIPLEVELS; ++level) {
        uint32_t level_bytes;
        if (texture->offsets[level] != bytes || level_width > UINT32_MAX / level_height)
            return 0;
        level_bytes = level_width * level_height;
        if (bytes > UINT32_MAX - level_bytes) return 0;
        bytes += level_bytes;
        if (level_width > 1U) level_width >>= 1;
        if (level_height > 1U) level_height >>= 1;
    }
    *storage_bytes = bytes;
    return 1;
}

static int frame_texture_crop_prepare(const texture_t *texture,
        const r_native_world_texture_view_t *view, GrTextureFormat_t format,
        const byte *mapped_source)
{
    nq_tex_format_t cpu_format;
    nq_tex_result_t result;
    uint32_t level, bytes_per_texel;
    int ap88 = format == GR_TEXFMT_AP_88;
    if (!texture || !view || (!view->cropped && !ap88)) return 0;
    cpu_format = (format == GR_TEXFMT_ARGB_1555 || ap88) ? NQ_TEX_ARGB1555 :
            (format == GR_TEXFMT_P_8 ? NQ_TEX_INDEX8 : NQ_TEX_RGB565);
    bytes_per_texel = cpu_format == NQ_TEX_INDEX8 ? 1U : 2U;
    result = NQ_TexturePlan(view->width, view->height, MIPLEVELS,
            cpu_format, &r_native_frame_texture_workspace.plan);
    if (result != NQ_TEX_OK ||
        r_native_frame_texture_workspace.plan.bytes >
                sizeof(r_native_frame_texture_pixels))
        return 0;
    if (ap88) {
        unsigned index;
        for (index = 0; index < 256U; ++index) {
            unsigned alpha = index == 255U ? 0U : index >= 224U ? 255U : 127U;
            r_native_frame_texture_workspace.table.texel[index] = (uint16_t)((alpha << 8) | index);
        }
    } else if (!mapped_source) {
        result = NQ_TextureBuildTable(cpu_format, &r_native_frame_palette,
                cpu_format == NQ_TEX_INDEX8 ? &r_native_frame_world_indexed_slots : NULL,
                cpu_format == NQ_TEX_ARGB1555 ? 255 : -1,
                &r_native_frame_texture_workspace.table);
        if (result != NQ_TEX_OK) return 0;
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TEXTURE_CONVERT);
    for (level = 0; level < MIPLEVELS; ++level) {
        const nq_tex_level_t *output_level =
                &r_native_frame_texture_workspace.plan.levels[level];
        const byte *source = mapped_source
                ? mapped_source + (texture->offsets[level] - sizeof(*texture))
                : (const byte *)texture + texture->offsets[level];
        uint32_t source_width = (uint32_t)texture->width >> level;
        uint32_t source_height = (uint32_t)texture->height >> level;
        uint32_t source_x = view->source_x >> level;
        uint32_t source_y = view->source_y >> level;
        uint32_t y, x;
        for (y = 0; y < output_level->height; ++y) {
            uint32_t sy = source_y + y;
            uint32_t sx = source_x;
            uint32_t row_offset;
            while (sy >= source_height) sy -= source_height;
            row_offset = output_level->offset +
                    y * output_level->width * bytes_per_texel;
            if (mapped_source) {
                const byte *row = source + sy * source_width;
                byte *target = r_native_frame_texture_pixels + row_offset;
                uint32_t left = output_level->width;
                /* Split only at the original source period. The indexed
                 * bytes already use the current world palette slots. */
                while (left) {
                    uint32_t span = source_width - sx;
                    if (span > left) span = left;
                    memcpy(target, row + sx, span);
                    target += span;
                    left -= span;
                    sx = 0U;
                }
                continue;
            }
            if (bytes_per_texel == 2U) {
                /* NB-10: hoist the row base and store one word per texel
                 * (memcpy keeps it correct at any buffer alignment). */
                uint16_t *target_row = (uint16_t *)(void *)
                        (r_native_frame_texture_pixels + row_offset);
                const byte *source_row = source + sy * source_width;
                for (x = 0; x < output_level->width; ++x) {
                    uint16_t packed = r_native_frame_texture_workspace.table.texel[
                            source_row[sx]];
                    memcpy(target_row + x, &packed, sizeof(packed));
                    if (++sx == source_width) sx = 0U;
                }
                continue;
            }
            for (x = 0; x < output_level->width; ++x) {
                uint16_t packed = r_native_frame_texture_workspace.table.texel[
                        source[sy * source_width + sx]];
                uint32_t output_offset = row_offset + x * bytes_per_texel;
                r_native_frame_texture_pixels[output_offset] = (byte)packed;
                if (++sx == source_width) sx = 0U;
            }
        }
    }
    BENCH486_PROFILE_LEAVE ();
    return 1;
}


typedef struct {
    GrTexInfo info;
    uint32_t address;
    uint8_t lod_dither;
} r_native_world_tail_texture_t;

static r_native_world_tail_texture_t r_native_frame_world_tail[R_NATIVE_WORLD_TAIL_SLOTS];
static uint32_t r_native_frame_world_tail_count;

/* Capture the Gu cursor and individual alias reservations before a reset
 * removes them. Gu free space and raw alias tails have different owners. */
void frame_texture_pressure_report(const char *kind, const char *name,
        uint32_t bytes, uint32_t available)
{
    uint32_t total = r_native_frame_tmu_bytes[GR_TMU0];
    uint32_t slot;
    if (developer.value == 0.0f)
        return;
    Con_DPrintf("Glide: TMU0 pressure frame=%d generation=%lu kind=%s asset=%.16s bytes=%lu capacity=%lu gu_free=%lu world_tails=%lu/%u\n",
            r_framecount, (unsigned long)r_native_frame_arena_generation,
            kind, name, (unsigned long)bytes, (unsigned long)total,
            (unsigned long)available, (unsigned long)r_native_frame_world_tail_count,
            R_NATIVE_WORLD_TAIL_SLOTS);
    for (slot = 0; slot < r_native_frame_alias_skin_count; ++slot) {
        const r_native_alias_skin_t *entry = &r_native_frame_alias_skins[slot];
        if (entry->generation != r_native_frame_arena_generation || !entry->span_bytes)
            continue;
        Con_DPrintf("Glide: TMU0 pressure alias slot=%lu offset=%lu bytes=%lu live=%lu last_use=%d raw=%u separate_mask=%u\n",
                (unsigned long)slot, (unsigned long)entry->span_address,
                (unsigned long)entry->span_bytes, (unsigned long)entry->live_bytes,
                entry->last_request_frame, (unsigned)entry->raw_source,
                (unsigned)(entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE &&
                           entry->fullbright_mipmap != entry->mipmap));
    }
}

static GrMipMapId_t frame_world_tail_upload(GrLOD_t small_lod, GrLOD_t large_lod,
        GrAspectRatio_t aspect, GrTextureFormat_t format, byte *pixels,
        int lod_dither)
{
    r_native_alias_skin_t *selected;
    r_native_world_tail_texture_t *entry;
    GrTexInfo info;
    uint32_t bytes;

    if (format != GR_TEXFMT_P_8 ||
        r_native_frame_world_tail_count >= R_NATIVE_WORLD_TAIL_SLOTS)
        return GR_NULL_MIPMAP_HANDLE;
    info.smallLod = small_lod;
    info.largeLod = large_lod;
    info.aspectRatio = aspect;
    info.format = format;
    info.data = pixels;
    bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    if (!bytes || (bytes & 7U))
        return GR_NULL_MIPMAP_HANDLE;
    selected = frame_alias_tail_find(bytes);
    if (!selected)
        selected = frame_alias_tail_evict(bytes);
    if (!selected)
        return GR_NULL_MIPMAP_HANDLE;
    entry = &r_native_frame_world_tail[r_native_frame_world_tail_count];
    entry->address = frame_alias_tail_claim(selected, bytes);
    grTexDownloadMipMap(GR_TMU0, entry->address, GR_MIPMAPLEVELMASK_BOTH, &info);
    info.data = NULL;
    entry->info = info;
    entry->lod_dither = (uint8_t)(lod_dither != 0);
    return MAX_MIPMAPS_PER_SST + r_native_frame_world_tail_count++;
}

static int frame_lightmap_tail_block(GrChipID_t tmu)
{
    r_native_alias_skin_t *selected;
    if (tmu != GR_TMU0)
        return 0;
    selected = frame_alias_tail_find(R_NATIVE_LIGHTMAP_BLOCK_BYTES);
    /* A 1 MiB TMU can run out of Gu-managed lightmap blocks while an old
     * alias skin still owns a reusable span. Retire only a skin that has been
     * idle for the existing eight-frame window; eviction drains queued reads
     * before the raw lightmap block borrows its tail. The helper declines this
     * path on larger TMUs, where the normal Gu allocation should be retained. */
    if (!selected)
        selected = frame_alias_tail_evict(R_NATIVE_LIGHTMAP_BLOCK_BYTES);
    if (!selected)
        return 0;
    Con_DPrintf("Glide: lightmap block borrows alias tail frame=%d offset=%lu bytes=%lu\n",
            r_framecount, (unsigned long)selected->span_address,
            (unsigned long)R_NATIVE_LIGHTMAP_BLOCK_BYTES);
    r_native_frame_lightmap_next = frame_alias_tail_claim(selected,
            R_NATIVE_LIGHTMAP_BLOCK_BYTES);
    r_native_frame_lightmap_end =
            r_native_frame_lightmap_next + R_NATIVE_LIGHTMAP_BLOCK_BYTES;
    return 1;
}

void frame_gu_texture_source(GrMipMapId_t handle)
{
    guTexSource(handle);
    /* Managed binds install the allocation's LOD state as well as its source. */
    frame_tmu0_lod_bias_invalidate();
}

static void frame_world_texture_sampler(int bilinear)
{
    GrTextureFilterMode_t filter = bilinear ? GR_TEXTUREFILTER_BILINEAR :
            GR_TEXTUREFILTER_POINT_SAMPLED;
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
    frame_tmu0_filter_mode(filter, filter);
    frame_world_texture_lod_bias();
}

static void frame_world_texture_source(GrMipMapId_t handle, int bilinear)
{
    uint32_t index = (uint32_t)handle - MAX_MIPMAPS_PER_SST;
    /* Only this binder consumes the engine IDs reserved for tail textures. */
    if (index < r_native_frame_world_tail_count) {
        r_native_world_tail_texture_t *entry = &r_native_frame_world_tail[index];
        grTexMipMapMode(GR_TMU0, entry->info.smallLod == entry->info.largeLod
                ? GR_MIPMAP_DISABLE : entry->lod_dither
                    ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST,
                FXFALSE);
        frame_world_texture_sampler(bilinear);
        /* grTexSource preserves the bias established by the shared sampler. */
        grTexSource(GR_TMU0, entry->address, GR_MIPMAPLEVELMASK_BOTH, &entry->info);
    } else if (handle < MAX_MIPMAPS_PER_SST) {
        frame_gu_texture_source(handle);
        /* guTexSource restores the texture's LOD/format but merges the
         * current TMU clamp and filter bits. Reassert the requested wrap
         * sampler after binding; BSP diffuse faces use bilinear filtering,
         * while point-sampled probes request it explicitly. */
        frame_world_texture_sampler(bilinear);
    }
    frame_world_texture_lod_bias();
}

/* Keep one machine-readable record of each BSP base-texture bind in the
 * captured frame. The project-owned backend exposes its software binding
 * state; this is not a physical-register readback. */
static void frame_world_texture_trace(const texture_t *texture,
        const msurface_t *surface, GrMipMapId_t handle, int lightmapped,
        int multipass, int turbulent, int sky, int unlit)
{
    static const byte source_indices[MIPLEVELS] = {224U, 232U, 244U, 252U};
    const GrMipMapInfo *glide_info = NULL;
    const GrTexInfo *tail_info = NULL;
    rnb_texture_binding_t sampler_binding;
    uint32_t index;
    uint32_t t_lod = 0U;
    uint16_t labels[MIPLEVELS];
    int lod_probe, binding_ok, bias_quarters = 0;
    int format = -1, tmu = -1, lod_min = -1, lod_max = -1, aspect = -1;

    if (developer.value == 0.0f || r_native_lfb_capture.value == 0.0f ||
            r_native_lfb_capture_attempted || !texture || !surface)
        return;
    /* A targeted capture needs the texture map for just its selected frame.
     * Avoid writing every bind from the preceding timedemo frames to the DOS
     * console log; those records add I/O cost without helping inspect the
     * captured image. */
    if (r_native_lfb_capture_frame.value > 0.0f &&
            r_native_lfb_capture_frame.value != (float)r_framecount)
        return;

    index = (uint32_t)handle - MAX_MIPMAPS_PER_SST;
    if (index < r_native_frame_world_tail_count) {
        tail_info = &r_native_frame_world_tail[index].info;
        format = (int)tail_info->format;
        tmu = (int)GR_TMU0;
        lod_min = (int)tail_info->smallLod;
        lod_max = (int)tail_info->largeLod;
        aspect = (int)tail_info->aspectRatio;
    } else if ((uint32_t)handle < MAX_MIPMAPS_PER_SST) {
        glide_info = guTexGetMipMapInfo(handle);
        if (glide_info && glide_info->valid) {
            format = (int)glide_info->format;
            tmu = (int)glide_info->tmu;
            lod_min = (int)glide_info->lod_min;
            lod_max = (int)glide_info->lod_max;
            aspect = (int)glide_info->aspect_ratio;
        }
    }

    lod_probe = frame_texture_lod_probe_active(texture);
    binding_ok = RNB_TextureBinding(&sampler_binding);
    if (binding_ok) {
        t_lod = sampler_binding.t_lod;
        bias_quarters = (int)((t_lod >> 12) & 63U);
        if (bias_quarters & 32) bias_quarters -= 64;
    }
    if (lod_probe && !r_native_frame_texture_lod_probe_reported) {
        unsigned level;
        int p8 = format == (int)GR_TEXFMT_P_8 &&
                r_native_frame_world_indexed_palette_last != 0U;
        frame_texture_lod_probe_labels(p8, labels);
        if (p8) {
            Con_DPrintf("NQLOD_LABELS_JSON:{\"schemaVersion\":1,\"encoding\":\"p8\",\"mips\":[");
            for (level = 0U; level < MIPLEVELS; ++level) {
                uint32_t rgb = r_native_frame_world_indexed_palette.data[
                        labels[level]];
                Con_DPrintf("%s{\"level\":%u,\"sourceIndex\":%u,\"slot\":%u,\"rgb\":%lu}",
                        level ? "," : "", level,
                        (unsigned)source_indices[level],
                        (unsigned)labels[level], (unsigned long)(rgb & 0x00ffffffU));
            }
            Con_DPrintf("]}\n");
        } else {
            Con_DPrintf("NQLOD_LABELS_JSON:{\"schemaVersion\":1,\"encoding\":\"rgb565\",\"mips\":[");
            for (level = 0U; level < MIPLEVELS; ++level)
                Con_DPrintf("%s{\"level\":%u,\"sourceIndex\":%u,\"rgb565\":%u}",
                        level ? "," : "", level,
                        (unsigned)source_indices[level],
                        (unsigned)labels[level]);
            Con_DPrintf("]}\n");
        }
        r_native_frame_texture_lod_probe_reported = 1;
    }

    Con_DPrintf("Glide: NQTX_BIND frame=%d handle=%u name=%.16s fmt=%d tmu=%d lod=%d..%d aspect=%d size=%dx%d surface=%d,%d,%d,%d lm=%d mp=%d turb=%d sky=%d unlit=%d lodProbe=%d pipeline=%u requestedBias=%.2f biasQuarters=%d tLod=0x%08lX binding=%d\n",
            r_framecount, (unsigned)handle, texture->name, format, tmu,
            lod_min, lod_max, aspect, texture->width, texture->height,
            surface->texturemins[0], surface->texturemins[1],
            surface->extents[0], surface->extents[1], lightmapped, multipass,
            turbulent, sky, unlit, lod_probe,
            (unsigned)r_native_frame_texture_pipeline,
            r_native_bsp_lod_bias.value, bias_quarters,
            (unsigned long)t_lod, binding_ok);
}

static void frame_texture_cache_clear_cpu(void)
{
    r_native_frame_world_light_frame = -1;
    frame_overlay_cache_clear();
    r_native_frame_world_tail_count = 0U;
    memset(r_native_frame_textures, 0, sizeof(r_native_frame_textures));
    memset(r_native_frame_crop_stream, 0, sizeof(r_native_frame_crop_stream));
    r_native_frame_crop_stream_source = NULL;
    r_native_frame_crop_indexed_source = NULL;
    r_native_frame_crop_stream_uploads = r_native_frame_crop_stream_reuses = 0U;
    memset(r_native_frame_alias_skins, 0, sizeof(r_native_frame_alias_skins));
    memset(r_native_frame_alias_grade_maps, 0,
            sizeof(r_native_frame_alias_grade_maps));
    memset(r_native_frame_lightmaps, 0, sizeof(r_native_frame_lightmaps));
    r_native_frame_texture_count = 0;
    r_native_frame_alias_skin_count = 0;
    r_native_frame_lightmap_count = 0;
    r_native_frame_lightmap_next = 0U;
    r_native_frame_lightmap_end = 0U;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_bound_lightmap = NULL;
    r_native_frame_alias_last_load_id = 0;
    r_native_frame_alias_last_skin_offset = 0;
    r_native_frame_alias_last_colormap = NULL;
    r_native_frame_alias_last_palette = NULL;
    r_native_frame_alias_last_generation = 0;
    r_native_frame_alias_last_frame = -1;
    r_native_frame_alias_last_width = 0;
    r_native_frame_alias_last_height = 0;
    r_native_frame_alias_last_failed = 0;
    r_native_frame_alias_last_fullbright_fallback = 0;
    r_native_frame_alias_last_fullbright_paletted = 0;
    r_native_frame_alias_last_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_alias_last_fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_fullbright_p8_scratch_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_fullbright_p8_scratch_side = 0U;
    r_native_frame_fullbright_p8_scratch_lod_dither = 0;
    r_native_frame_fullbright_p8_scratch_in_flight = 0;
    r_native_frame_fullbright_p8_scratch_texture = NULL;
    r_native_frame_fullbright_p8_scratch_source_x = 0U;
    r_native_frame_fullbright_p8_scratch_source_y = 0U;
    r_native_frame_fullbright_p8_scratch_width = 0U;
    r_native_frame_fullbright_p8_scratch_height = 0U;
    r_native_frame_fullbright_p8_scratch_generation = 0U;
}

/* Measure allocator use only in developer runs. The normal render path pays
 * one disabled branch per texture allocation and performs no extra Glide
 * memory queries. guTexMemQueryAvail deltas include Glide's allocator padding
 * for each successful handle, unlike width*height payload estimates. */
GrMipMapId_t frame_texture_allocate(r_native_texture_class_t class_id,
        int tmu, int lod_mask, int width, int height, int format,
        int mipmap_mode, int lod0, int lod1, int aspect, int clamp_s,
        int clamp_t, int min_filter, int mag_filter, float lod_bias,
        int lod_blend)
{
    GrMipMapId_t handle;
    r_native_texture_tmu_residency_t *tmu_residency;
    r_native_texture_class_residency_t *class_residency;
    uint32_t available_before, available_after;
    int unit, measure, injected_failure, failures_remaining;

    if (r_native_frame_idle_failed) return GR_NULL_MIPMAP_HANDLE;

    unit = tmu == GR_TMU0 ? 0 : (tmu == GR_TMU1 ? 1 : -1);
    measure = developer.value != 0.0f && r_native_frame_owner.glide_open &&
        unit >= 0 && (unsigned)class_id < R_NATIVE_TEXTURE_CLASS_COUNT;
    available_before = available_after = 0U;
    tmu_residency = NULL;
    class_residency = NULL;
    if (measure) {
        tmu_residency = &r_native_frame_texture_residency[unit];
        class_residency = &tmu_residency->classes[class_id];
        available_before = (uint32_t)guTexMemQueryAvail(tmu);
        if (!tmu_residency->baseline_valid) {
            tmu_residency->baseline_free_bytes = available_before;
            tmu_residency->baseline_valid = 1;
        }
    }

    failures_remaining = (int)r_native_test_fail_texture_allocation_count.value;
    if (failures_remaining > 2) failures_remaining = 2;
    injected_failure = failures_remaining > 0 &&
            (unsigned)class_id < R_NATIVE_TEXTURE_CLASS_COUNT &&
            r_native_test_fail_texture_allocation.value ==
                (float)((unsigned)class_id + 1U);
    if (injected_failure) {
        if (!r_native_frame_test_allocation_failure_limit)
            r_native_frame_test_allocation_failure_limit = failures_remaining;
        r_native_frame_test_failed_allocation_class = (int)class_id;
        r_native_frame_test_failed_allocation_tmu = tmu;
        r_native_frame_test_failed_allocation_width = width;
        r_native_frame_test_failed_allocation_height = height;
        --failures_remaining;
        Cvar_SetValue("r_native_test_fail_texture_allocation_count",
                (float)failures_remaining);
        Con_Printf("NQFAIL_ALLOC class=%s tmu=%u width=%d height=%d\n",
                r_native_texture_class_names[class_id], (unsigned)tmu,
                width, height);
        if (!failures_remaining) {
            Cvar_SetValue("r_native_test_fail_texture_allocation", 0.0f);
            if (r_native_frame_test_allocation_failure_limit > 1) {
                Con_Printf("NQTEST_ALLOC_EXHAUSTED class=%s tmu=%u width=%d height=%d failures=%d\n",
                        r_native_texture_class_names[class_id], (unsigned)tmu,
                        width, height,
                        r_native_frame_test_allocation_failure_limit);
                r_native_frame_test_failed_allocation_class = -1;
                r_native_frame_test_failed_allocation_tmu = -1;
            }
            r_native_frame_test_allocation_failure_limit = 0;
        }
        handle = GR_NULL_MIPMAP_HANDLE;
    } else {
        handle = guTexAllocateMemory(tmu, lod_mask, width, height, format,
                mipmap_mode, (GrLOD_t)lod0, (GrLOD_t)lod1, aspect, clamp_s,
                clamp_t, min_filter, mag_filter, lod_bias, lod_blend);
    }
    /* Owned IDs include a generation; count allocations separately. Glide
     * allocates IDs monotonically across both TMUs until Gu reset. */
    if (handle != GR_NULL_MIPMAP_HANDLE)
#ifdef NQ_DOS_SST1
        ++r_native_frame_texture_handles_used;
#else
        r_native_frame_texture_handles_used = (uint32_t)handle + 1U;
#endif
    if (handle != GR_NULL_MIPMAP_HANDLE &&
        r_native_frame_test_failed_allocation_class == (int)class_id &&
        r_native_frame_test_failed_allocation_tmu == tmu &&
        r_native_frame_test_failed_allocation_width == width &&
        r_native_frame_test_failed_allocation_height == height) {
        Con_Printf("NQTEST_ALLOC_RECOVERY class=%s tmu=%u width=%d height=%d handle=%lu\n",
                r_native_texture_class_names[class_id], (unsigned)tmu,
                width, height, (unsigned long)handle);
        r_native_frame_test_failed_allocation_class = -1;
        r_native_frame_test_failed_allocation_tmu = -1;
    }
    if (measure) {
        available_after = (uint32_t)guTexMemQueryAvail(tmu);
        ++class_residency->allocation_calls;
        if (handle == GR_NULL_MIPMAP_HANDLE) {
            ++class_residency->allocation_failures;
        } else if (available_before >= available_after) {
            class_residency->allocator_bytes +=
                    available_before - available_after;
        } else {
            ++class_residency->increasing_deltas;
        }
    }
    return handle;
}

static void frame_texture_residency_report(int unit, const char *cause,
        uint32_t generation, uint32_t free_bytes)
{
    const r_native_texture_tmu_residency_t *tmu_residency;
    const r_native_texture_class_residency_t *class_residency;
    uint32_t i, tracked_bytes, observed_bytes, unattributed_bytes;

    if (unit < 0 || (unsigned)unit >= R_NATIVE_TEXTURE_RESIDENCY_TMU_COUNT)
        return;
    tmu_residency = &r_native_frame_texture_residency[unit];
    tracked_bytes = 0U;
    for (i = 0; i < R_NATIVE_TEXTURE_CLASS_COUNT; ++i) {
        class_residency = &tmu_residency->classes[i];
        tracked_bytes += class_residency->allocator_bytes;
        if (!class_residency->allocation_calls &&
            !class_residency->allocation_failures &&
            !class_residency->increasing_deltas)
            continue;
        Con_DPrintf("Glide: texture residency generation=%lu cause=%s tmu=%u class=%s allocations=%lu failures=%lu allocator_bytes=%lu increasing_deltas=%lu\n",
                (unsigned long)generation, cause ? cause : "unspecified",
                (unsigned)unit, r_native_texture_class_names[i],
                (unsigned long)class_residency->allocation_calls,
                (unsigned long)class_residency->allocation_failures,
                (unsigned long)class_residency->allocator_bytes,
                (unsigned long)class_residency->increasing_deltas);
    }
    if (!tmu_residency->baseline_valid) return;
    observed_bytes = tmu_residency->baseline_free_bytes > free_bytes ?
            tmu_residency->baseline_free_bytes - free_bytes : 0U;
    unattributed_bytes = observed_bytes > tracked_bytes ?
            observed_bytes - tracked_bytes : 0U;
    Con_DPrintf("Glide: texture residency total generation=%lu cause=%s tmu=%u baseline_free=%lu current_free=%lu observed_used=%lu tracked_allocations=%lu untracked_delta=%lu\n",
            (unsigned long)generation, cause ? cause : "unspecified",
            (unsigned)unit,
            (unsigned long)tmu_residency->baseline_free_bytes,
            (unsigned long)free_bytes, (unsigned long)observed_bytes,
            (unsigned long)tracked_bytes,
            (unsigned long)unattributed_bytes);
}

static uint32_t frame_p8_fullbright_side_for_view(
        const r_native_world_texture_view_t *view)
{
    if (r_native_frame_fullbright_p8_scratch_side == R_NATIVE_FULLBRIGHT_P8_SIDE ||
        view->width > R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE ||
        view->height > R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE)
        return R_NATIVE_FULLBRIGHT_P8_SIDE;
    return R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE;
}

static int frame_p8_fullbright_scratch_allocate(uint32_t side, int lod_dither)
{
    GrMipMapId_t handle;
    int compact;
    lod_dither = lod_dither != 0;
    if (r_native_frame_fullbright_p8_scratch_side >= side &&
            r_native_frame_fullbright_p8_scratch_lod_dither == lod_dither)
        return 1;
    if (r_native_frame_fullbright_p8_scratch_side > side)
        side = r_native_frame_fullbright_p8_scratch_side;
    compact = side == R_NATIVE_FULLBRIGHT_P8_COMPACT_SIDE;
    if (!r_native_frame_owner.glide_open) return 0;
    /* Move both the LOD interval and the bias by two octaves for the
     * compact chain, keeping normalized S/T and source mip selection. */
    handle = frame_texture_allocate(
            R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT, GR_TMU0,
            GR_MIPMAPLEVELMASK_BOTH, (int)side, (int)side, GR_TEXFMT_P_8,
            lod_dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST,
            compact ? GR_LOD_8 : GR_LOD_32,
            compact ? GR_LOD_64 : GR_LOD_256, GR_ASPECT_1x1,
            GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
            GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED, compact ? 2.0f : 0.0f, FXFALSE);
    if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
    r_native_frame_fullbright_p8_scratch_mipmap = handle;
    r_native_frame_fullbright_p8_scratch_side = side;
    r_native_frame_fullbright_p8_scratch_lod_dither = lod_dither;
    /* The old allocation stays resident until reset. Queued draws may
     * finish reading it while first use writes the new address. */
    r_native_frame_fullbright_p8_scratch_in_flight = 0;
    Con_DPrintf("Glide: world fullbright scratch side=%lu generation=%lu\n",
            (unsigned long)side, (unsigned long)r_native_frame_arena_generation);
    return 1;
}

static int frame_world_fullbright_p8_download(void)
{
    /* Glide texture downloads write TMU memory but do not wait for the
     * rasterizer. The shared P8 scratch allocation must not be overwritten
     * while queued fullbright triangles can still sample its old contents. */
    if (r_native_frame_fullbright_p8_scratch_in_flight) {
        if (!frame_wait_idle("world-fullbright-scratch-reuse")) return 0;
        r_native_frame_fullbright_p8_scratch_in_flight = 0;
    }
    guTexDownloadMipMap(r_native_frame_fullbright_p8_scratch_mipmap,
            r_native_frame_texture_pixels, NULL);
    return 1;
}

int frame_texture_cache_reset(int drain, const char *cause)
{
    uint32_t old_generation, texture_entries, lightmap_entries;
    uint32_t free_before, free_after, free_before_tmu1, free_after_tmu1;
    uint32_t drain_microseconds, arena_microseconds;
    double drain_started, arena_started, elapsed;
    int trace_reset, time_drain;
    old_generation = r_native_frame_arena_generation;
    texture_entries = r_native_frame_texture_count;
    lightmap_entries = r_native_frame_lightmap_count;
    free_before = free_after = 0U;
    free_before_tmu1 = free_after_tmu1 = 0U;
    drain_microseconds = arena_microseconds = 0U;
    drain_started = arena_started = 0.0;
    elapsed = 0.0;
    trace_reset = developer.value != 0.0f &&
            r_native_frame_owner.glide_open;
    time_drain = trace_reset && drain;
    if (r_native_frame_owner.glide_open) {
        if (trace_reset) {
            free_before = (uint32_t)guTexMemQueryAvail(GR_TMU0);
            if (r_native_frame_tmu_count >= 2U)
                free_before_tmu1 = (uint32_t)guTexMemQueryAvail(GR_TMU1);
            frame_texture_residency_report(0, cause, old_generation,
                    free_before);
            if (r_native_frame_tmu_count >= 2U)
                frame_texture_residency_report(1, cause, old_generation,
                        free_before_tmu1);
            Con_DPrintf("Glide: texture handles generation=%lu used=%lu capacity=%lu\n",
                    (unsigned long)old_generation,
                    (unsigned long)r_native_frame_texture_handles_used,
#ifdef NQ_DOS_SST1
                    (unsigned long)RNB_MAX_TEXTURES);
#else
                    (unsigned long)MAX_MIPMAPS_PER_SST);
#endif
            if (r_native_frame_crop_stream_uploads)
                Con_DPrintf("Glide: streamed crops generation=%lu uploads=%lu overwrites=%lu\n",
                        (unsigned long)old_generation,
                        (unsigned long)r_native_frame_crop_stream_uploads,
                        (unsigned long)r_native_frame_crop_stream_reuses);
        }
        if (time_drain) arena_started = Sys_FloatTime();
        if (drain) {
            if (time_drain) drain_started = Sys_FloatTime();
            if (!frame_wait_idle(cause)) return 0;
            if (time_drain) {
                elapsed = Sys_FloatTime() - drain_started;
                if (elapsed > 0.0)
                    drain_microseconds = (uint32_t)(elapsed * 1000000.0 + 0.5);
            }
            r_native_frame_lightmap_update_idle_done = 1;
        }
        memset(r_native_frame_texture_residency, 0,
                sizeof(r_native_frame_texture_residency));
#ifdef NQ_DOS_SST1
        if (!RNB_TextureResetChecked()) return 0;
#else
        guTexMemReset();
#endif
        free_after = (uint32_t)guTexMemQueryAvail(GR_TMU0);
        r_native_frame_crop_slot_mask = free_after >= 2U * 1024U * 1024U;
        r_native_frame_texture_handles_used = 0;
    }
    frame_texture_cache_clear_cpu();
    if (r_native_frame_base_retry_failed)
        memset(r_native_frame_base_failed_shapes, 0,
                sizeof(r_native_frame_base_failed_shapes));
    ++r_native_frame_arena_generation;
    if (!r_native_frame_arena_generation) ++r_native_frame_arena_generation;
    if (time_drain) {
        elapsed = Sys_FloatTime() - arena_started;
        if (elapsed > 0.0)
            arena_microseconds = (uint32_t)(elapsed * 1000000.0 + 0.5);
    }
    if (trace_reset) {
        if (r_native_frame_tmu_count >= 2U)
            free_after_tmu1 = (uint32_t)guTexMemQueryAvail(GR_TMU1);
        if (r_native_frame_lightmap_probe_lookups) {
            uint32_t average_x100;
            average_x100 =
                    (r_native_frame_lightmap_probe_total /
                     r_native_frame_lightmap_probe_lookups) * 100U +
                    ((r_native_frame_lightmap_probe_total %
                      r_native_frame_lightmap_probe_lookups) * 100U) /
                     r_native_frame_lightmap_probe_lookups;
            Con_DPrintf("Glide: lightmap cache probes generation=%lu lookups=%lu total=%lu max=%lu average_x100=%lu\n",
                    (unsigned long)old_generation,
                    (unsigned long)r_native_frame_lightmap_probe_lookups,
                    (unsigned long)r_native_frame_lightmap_probe_total,
                    (unsigned long)r_native_frame_lightmap_probe_max,
                    (unsigned long)average_x100);
        }
        Con_DPrintf("Glide: texture arena reset cause=%s generation=%lu->%lu texture_entries=%lu lightmap_entries=%lu free_bytes=%lu->%lu drain=%d\n",
                cause ? cause : "unspecified",
                (unsigned long)old_generation,
                (unsigned long)r_native_frame_arena_generation,
                (unsigned long)texture_entries,
                (unsigned long)lightmap_entries,
                (unsigned long)free_before, (unsigned long)free_after,
                drain != 0);
        if (time_drain)
            Con_DPrintf("Glide: texture arena timing cause=%s generation=%lu->%lu frame=%d drain_us=%lu arena_us=%lu\n",
                    cause ? cause : "unspecified",
                    (unsigned long)old_generation,
                    (unsigned long)r_native_frame_arena_generation,
                    r_framecount,
                    (unsigned long)drain_microseconds,
                    (unsigned long)arena_microseconds);
        if (r_native_frame_tmu_count >= 2U)
            Con_DPrintf("Glide: texture arena reset TMU1 free_bytes=%lu->%lu\n",
                    (unsigned long)free_before_tmu1,
                    (unsigned long)free_after_tmu1);
    }
    r_native_frame_lightmap_probe_lookups = 0U;
    r_native_frame_lightmap_probe_total = 0U;
    r_native_frame_lightmap_probe_max = 0U;
    return 1;
}

static int frame_p8_fullbright_size_blocked(uint32_t side)
{
    return r_native_frame_fullbright_p8_scratch_side < side &&
            (r_native_frame_fullbright_failed_sizes & side) != 0U;
}

static int frame_p8_fullbright_recover(uint32_t side, int lod_dither)
{
    if (!frame_texture_cache_reset(1,
                "world-fullbright-allocation-failed")) return 0;
    /* The supported sizes are distinct powers of two. A failed 256x256
     * reservation leaves the compact chain eligible for allocation. */
    if (!frame_p8_fullbright_scratch_allocate(side, lod_dither))
        r_native_frame_fullbright_failed_sizes |= side;
    return 1;
}

static GrMipMapId_t frame_texture_oracle_reserve(GrChipID_t tmu, int side, GrLOD_t lod)
{
    return frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE, tmu,
            GR_MIPMAPLEVELMASK_BOTH, side, side, GR_TEXFMT_RGB_565,
            GR_MIPMAP_DISABLE, lod, lod, GR_ASPECT_1x1,
            GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP,
            GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
            0.0f, FXFALSE);
}

static void frame_lightmap_bank_oracle_seed(void)
{
    static const struct {
        int side, bank_count, end_count;
        GrLOD_t lod;
    } reservations[] = {
        {256, 15, 31, GR_LOD_256}, {128, 3, 3, GR_LOD_128},
        {64, 3, 2, GR_LOD_64}, {2, 0, 1, GR_LOD_2}
    };
    const int aperture_end = r_native_texture_oracle.value == 4.0f;
    const uint32_t capacity = 4U << 20;
    const uint32_t target = aperture_end ? 0x3fc008U : 0x1fe000U;
    unsigned i;
    int repeat;

    r_native_texture_oracle_done = 1;
    if (r_native_frame_tmu_count != 2U || r_native_frame_tmu_bytes[GR_TMU1] != capacity) {
        Con_DPrintf("Glide: LIGHTMAP_BANK_ORACLE rejected need=4MiB-TMU1\n");
        return;
    }
    /* Leave either 8 KiB in bank 0 or just under 16 KiB in the aperture.
     * Real lightmaps exercise the ordinary allocation, upload and bind path. */
    for (i = 0; i < sizeof(reservations) / sizeof(reservations[0]); ++i) {
        int count = aperture_end ? reservations[i].end_count : reservations[i].bank_count;
        for (repeat = 0; repeat < count; ++repeat) {
            if (frame_texture_oracle_reserve(GR_TMU1, reservations[i].side,
                        reservations[i].lod) == GR_NULL_MIPMAP_HANDLE)
                goto fail;
        }
    }
    if (guTexMemQueryAvail(GR_TMU1) == capacity - target) {
        Con_DPrintf("Glide: LIGHTMAP_BANK_ORACLE seed tmu=1 next=0x%lx generation=%lu\n",
                (unsigned long)target, (unsigned long)r_native_frame_arena_generation);
        return;
    }

fail:
    Con_Printf("Glide: LIGHTMAP_BANK_ORACLE failed to seed TMU1\n");
    frame_texture_cache_reset(1, "lightmap-bank-oracle-failure");
}

static int frame_texture_cache_world(const model_t *world)
{
    const msurface_t *surfaces = world ? world->surfaces : NULL;
    byte *lightdata = world ? world->lightdata : NULL;
    texture_t **textures = world ? world->textures : NULL;
    mtexinfo_t *texinfo = world ? world->texinfo : NULL;
    mvertex_t *vertexes = world ? world->vertexes : NULL;
    const medge_t *edges = world ? world->edges : NULL;
    const int *surfedges = world ? world->surfedges : NULL;
    if (r_native_frame_cached_world == world &&
        r_native_frame_cached_surfaces == surfaces &&
        r_native_frame_cached_lightdata == lightdata &&
        r_native_frame_cached_textures == textures &&
        r_native_frame_cached_texinfo == texinfo &&
        r_native_frame_cached_vertexes == vertexes &&
        r_native_frame_cached_edges == edges &&
        r_native_frame_cached_surfedges == surfedges &&
        (!world || memcmp(r_native_frame_cached_world_name, world->name,
                sizeof(r_native_frame_cached_world_name)) == 0))
        return 1;

    /* The first-frame summary belongs to one world generation. Emit a fresh
     * BSP result after map replacement instead of retaining the prior map's
     * one-time diagnostic state. */
    r_native_frame_reported = 0;
    r_native_frame_waiting_view_reported = 0;
    r_native_frame_world_grade_prepared = 0;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_world_grade_reported = 0;
    r_native_frame_grade_material_count = 0U;
    r_native_frame_grade_world = NULL;
    r_native_frame_grade_textures = NULL;
    r_native_frame_grade_texture_count = 0;
    memset(r_native_frame_grade_world_name, 0,
            sizeof(r_native_frame_grade_world_name));
    if (!frame_texture_cache_reset(1, "world-change")) return 0;
    if (world && !r_native_texture_oracle_done &&
        (r_native_texture_oracle.value == 3.0f || r_native_texture_oracle.value == 4.0f))
        frame_lightmap_bank_oracle_seed();
    r_native_frame_pvs_valid = 0;
    memset(r_native_frame_face_bounds, 0, sizeof(r_native_frame_face_bounds));
    r_native_frame_cached_world = world;
    r_native_frame_cached_surfaces = surfaces;
    r_native_frame_cached_lightdata = lightdata;
    r_native_frame_cached_textures = textures;
    r_native_frame_cached_texinfo = texinfo;
    r_native_frame_cached_vertexes = vertexes;
    r_native_frame_cached_edges = edges;
    r_native_frame_cached_surfedges = surfedges;
    if (world)
        memcpy(r_native_frame_cached_world_name, world->name,
                sizeof(r_native_frame_cached_world_name));
    else
        memset(r_native_frame_cached_world_name, 0,
                sizeof(r_native_frame_cached_world_name));
    return 1;
}

/* Keep index 0 for chromakey and 224..255 for raw world fullbrights.
 * Reuse exact colors before allocating a slot in the remaining range. */
static void frame_world_fullbright_palette_prepare(void)
{
    unsigned index;
    if (!r_native_frame_p8_fullbright_supported || !host_basepal) {
        r_native_frame_world_fullbright_p8 = 0;
        return;
    }
    if (r_native_frame_fullbright_palette_checked &&
        r_native_frame_fullbright_palette_source == host_basepal)
        return;

    r_native_frame_fullbright_palette_source = host_basepal;
    r_native_frame_fullbright_palette_checked = 1;
    r_native_frame_world_fullbright_p8 = 0;
    memset(&r_native_frame_fullbright_palette, 0,
            sizeof(r_native_frame_fullbright_palette));
    for (index = 224U; index < 256U; ++index) {
        unsigned red = host_basepal[index * 3U];
        unsigned green = host_basepal[index * 3U + 1U];
        unsigned blue = host_basepal[index * 3U + 2U];
        if (!(red | green | blue)) return;
        r_native_frame_fullbright_palette.data[index] =
                (red << 16) | (green << 8) | blue;
    }
    frame_alias_build_palette_map(host_basepal);
    grTexDownloadTable(GR_TMU0, GR_TEXTABLE_PALETTE,
            &r_native_frame_fullbright_palette);
    grChromakeyValue(0U);
    grChromakeyMode(GR_CHROMAKEY_DISABLE);
    r_native_frame_world_fullbright_p8 = 1;
}

void frame_world_indexed_palette_select(int world)
{
    if (!r_native_frame_world_indexed_palette_last ||
        r_native_frame_world_indexed_palette_active == world)
        return;
    grTexDownloadTablePartial(GR_TMU0, GR_TEXTABLE_PALETTE,
            world ? &r_native_frame_world_indexed_palette :
                    &r_native_frame_fullbright_palette,
            1, (int)r_native_frame_world_indexed_palette_last);
    r_native_frame_world_indexed_palette_active = world;
}

static void frame_finish_masked_light_run(void)
{
    if (r_native_frame_texture_pipeline != R_NATIVE_MASKED_LIGHT_PIPELINE) return;
    grAlphaControlsITRGBLighting(FXFALSE);
    grTexDownloadTable(GR_TMU0, GR_TEXTABLE_PALETTE,
            r_native_frame_world_indexed_palette_active ? &r_native_frame_world_indexed_palette :
            &r_native_frame_fullbright_palette);
    r_native_frame_texture_pipeline = 1U;
}

static void frame_world_indexed_palette_prepare(void)
{
    unsigned index, next = 1U;
    GuTexPalette *palette = &r_native_frame_world_indexed_palette;
    r_native_frame_world_indexed_palette_last = 0;
    if (!r_native_frame_world_fullbright_p8) return;

    /* Keep the raw world-fullbright indices and the black chromakey
     * identical in both palettes. The world base uses an opaque pass. */
    *palette = r_native_frame_fullbright_palette;
    for (index = 0; index < 256U; ++index) {
        unsigned slot;
        unsigned red = r_native_frame_palette.rgb[index][0] >> 3;
        unsigned green = r_native_frame_palette.rgb[index][1] >> 2;
        unsigned blue = r_native_frame_palette.rgb[index][2] >> 3;
        uint32_t rgb = (((red << 3) | (red >> 2)) << 16) |
                (((green << 2) | (green >> 4)) << 8) |
                ((blue << 3) | (blue >> 2));
        for (slot = 0; slot < next; ++slot) {
            if (palette->data[slot] == rgb) break;
        }
        if (slot == next) {
            for (slot = 224U; slot < 256U; ++slot) {
                if (palette->data[slot] == rgb) break;
            }
            if (slot == 256U) {
                if (next == 224U) return;
                slot = next++;
                palette->data[slot] = rgb;
            }
        }
        r_native_frame_world_indexed_slots.index[index] = (byte)slot;
    }
    r_native_frame_world_indexed_palette_last = next - 1U;
    Con_DPrintf("Glide: indexed world palette entries=%u\n", next - 1U);
}

static int frame_texture_lod_probe_active(const texture_t *texture)
{
    return r_native_texture_lod_probe.value != 0.0f && texture &&
            texture->name[0] != '{' && texture->name[0] != '*' &&
            strncmp(texture->name, "sky", 3) != 0;
}

static void frame_texture_lod_probe_labels(int p8,
        uint16_t labels[MIPLEVELS])
{
    static const byte source_indices[MIPLEVELS] = {224U, 232U, 244U, 252U};
    unsigned level;
    for (level = 0U; level < MIPLEVELS; ++level) {
        unsigned index = source_indices[level];
        if (p8) {
            labels[level] = r_native_frame_world_indexed_slots.index[index];
        } else {
            const byte *rgb = host_basepal + index * 3U;
            labels[level] = (uint16_t)(((unsigned)(rgb[0] >> 3) << 11) |
                    ((unsigned)(rgb[1] >> 2) << 5) | (rgb[2] >> 3));
        }
    }
}

static r_native_fullbright_state_t frame_world_fullbright_p8_upload(
        const texture_t *texture, uint32_t storage_bytes,
        const r_native_world_texture_view_t *view, uint32_t side,
        int lod_dither)
{
    nq_tex_result_t prepared;
    int has_fullbright, transparent_index;
    if (!texture || !view || !host_basepal)
        return R_NATIVE_FULLBRIGHT_FALLBACK;
    if (r_native_frame_fullbright_p8_scratch_texture == texture &&
        r_native_frame_fullbright_p8_scratch_source_x == view->source_x &&
        r_native_frame_fullbright_p8_scratch_source_y == view->source_y &&
        r_native_frame_fullbright_p8_scratch_width == view->width &&
        r_native_frame_fullbright_p8_scratch_height == view->height &&
        r_native_frame_fullbright_p8_scratch_generation ==
            r_native_frame_arena_generation &&
        r_native_frame_fullbright_p8_scratch_lod_dither == (lod_dither != 0))
        return R_NATIVE_FULLBRIGHT_READY;
    transparent_index = texture->name[0] == '{' ? 255 : -1;
    prepared = R_NativeTexturePrepareFullbright(texture, storage_bytes,
            &r_native_frame_palette, NULL, NQ_TEX_INDEX8,
            transparent_index, view->source_x, view->source_y,
            view->width, view->height, side, side,
            &r_native_frame_texture_workspace, r_native_frame_texture_pixels,
            sizeof(r_native_frame_texture_pixels), &has_fullbright);
    if (prepared != NQ_TEX_OK) return R_NATIVE_FULLBRIGHT_FALLBACK;
    if (!has_fullbright) return R_NATIVE_FULLBRIGHT_ABSENT;
    if (frame_p8_fullbright_size_blocked(side) ||
        !frame_p8_fullbright_scratch_allocate(side, lod_dither))
        return R_NATIVE_FULLBRIGHT_DEFERRED;

    if (!frame_world_fullbright_p8_download())
        return R_NATIVE_FULLBRIGHT_DEFERRED;
    r_native_frame_fullbright_p8_scratch_texture = texture;
    r_native_frame_fullbright_p8_scratch_source_x = view->source_x;
    r_native_frame_fullbright_p8_scratch_source_y = view->source_y;
    r_native_frame_fullbright_p8_scratch_width = view->width;
    r_native_frame_fullbright_p8_scratch_height = view->height;
    r_native_frame_fullbright_p8_scratch_generation =
            r_native_frame_arena_generation;
    return R_NATIVE_FULLBRIGHT_READY;
}

/* Quake shades indexed texels through colormap.lmp, whose 64 rows are not a
 * linear grayscale ramp. Build a bright-row texture palette and the closest
 * scalar intensity for each software light grade so the fixed-function TMU
 * modulation follows Quake's palette transfer on both one- and two-TMU cards.
 */
void frame_world_palette_prepare(void)
{
    const byte *colormap;
    unsigned index, grade, channel;
    if (!host_basepal) return;
    colormap = Host_GetColormap();
    if (r_native_frame_palette_source == host_basepal &&
        r_native_frame_colormap_source == colormap &&
        r_native_frame_grade_intensity_valid) {
        frame_world_fullbright_palette_prepare();
        return;
    }

    frame_finish_masked_light_run();
    frame_world_indexed_palette_select(0);
    /* The map-weighted fit depends on the palette and colormap inputs too. */
    r_native_frame_world_grade_prepared = 0;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_world_grade_reported = 0;
    r_native_frame_grade_material_count = 0U;

    if (r_native_frame_palette_source || r_native_frame_colormap_source) {
        if (r_native_frame_palette_source != host_basepal) {
            r_native_frame_world_fullbright_p8 = 0;
            r_native_frame_fullbright_palette_checked = 0;
            r_native_frame_fullbright_palette_source = NULL;
        }
        if (!frame_texture_cache_reset(1, "palette-change")) return;
    }

    if (colormap) {
        for (index = 0; index < 256U; ++index) {
            unsigned mapped = colormap[index];
            for (channel = 0; channel < 3U; ++channel)
                r_native_frame_palette.rgb[index][channel] =
                    host_basepal[mapped * 3U + channel];
        }

        if (!R_NativeLightmapBuildIntensityTransfer(host_basepal, colormap,
                    NULL, 256U, VID_GRADES,
                    r_native_frame_grade_intensity)) {
            for (grade = 0; grade < VID_GRADES; ++grade)
                r_native_frame_grade_intensity[grade] = (uint8_t)(
                        ((VID_GRADES - 1U - grade) * 255U +
                         (VID_GRADES - 1U) / 2U) / (VID_GRADES - 1U));
        }
    } else {
        memcpy(&r_native_frame_palette, host_basepal,
                sizeof(r_native_frame_palette));
        for (grade = 0; grade < VID_GRADES; ++grade)
            r_native_frame_grade_intensity[grade] = (uint8_t)(
                    ((VID_GRADES - 1U - grade) * 255U +
                     (VID_GRADES - 1U) / 2U) / (VID_GRADES - 1U));
    }

    for (index = 0; index < 256U; ++index) {
        const byte *rgb = index >= 224U ? host_basepal + index * 3U :
                r_native_frame_palette.rgb[index];
        r_native_frame_masked_palette.data[index] =
                ((uint32_t)rgb[0] << 16) | ((uint32_t)rgb[1] << 8) | rgb[2];
    }
    r_native_frame_palette_source = host_basepal;
    r_native_frame_colormap_source = colormap;
    r_native_frame_grade_intensity_valid = 1;

    /* P8 cuts the world companion residency in half. Black maps to the
     * framebuffer chromakey, so retain 1555 for Rev-0 and unsafe palettes. */
    frame_world_fullbright_palette_prepare();
    frame_world_indexed_palette_prepare();
}

/* Add the shaded base-color texels to the world lightmap-fit histogram.
 * Quake fullbright indices are restored by a separate pass, and index 255 is
 * transparent in masked textures, so none of these indices should influence
 * the scalar fit used by the ordinary lightmapped base pass. */
static uint32_t frame_world_grade_histogram_add(const uint8_t *pixels,
        uint32_t texels, uint32_t histogram[256])
{
    uint32_t index, shaded_texels = 0U;

    if (!pixels || !histogram) return 0U;
    for (index = 0U; index < texels; ++index) {
        unsigned source = pixels[index];
        if (source >= R_NATIVE_WORLD_GRADE_SHADED_COLORS) continue;
        ++histogram[source];
        ++shaded_texels;
    }
    return shaded_texels;
}

static int frame_world_grade_weights_normalize(uint32_t histogram[256],
        uint32_t shaded_texels)
{
    uint32_t source, weighted_sources = 0U, weight_budget, scale;
    for (source = 0U; source < R_NATIVE_WORLD_GRADE_SHADED_COLORS; ++source)
        if (histogram[source]) ++weighted_sources;
    if (!weighted_sources ||
        weighted_sources >= R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT)
        return 0;
    weight_budget = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT - weighted_sources;
    scale = shaded_texels / weight_budget +
            (shaded_texels % weight_budget != 0U);
    for (source = 0U; source < R_NATIVE_WORLD_GRADE_SHADED_COLORS; ++source) {
        uint32_t weight = histogram[source] ? histogram[source] / scale : 0U;
        if (histogram[source] && !weight) weight = 1U;
        histogram[source] = weight;
    }
    return 1;
}

static int frame_world_grade_texture_mip0(const texture_t *texture,
        const uint8_t **pixels, uint32_t *texels)
{
    uint32_t width, height, count, mip_bytes, allocation_bytes;
    if (!texture || !pixels || !texels ||
        !frame_span(texture, 1U, sizeof(*texture),
            offsetof(struct { char c; texture_t value; }, value)))
        return 0;
    width = texture->width;
    height = texture->height;
    if (!width || !height || width > 4096U || height > 4096U ||
        width > UINT32_MAX / height)
        return 0;
    count = width * height;
    if (count > R_NATIVE_WORLD_GRADE_MAX_TEXELS) return 0;
    mip_bytes = (count / 64U) * 85U;
    allocation_bytes = (uint32_t)sizeof(*texture) + mip_bytes;
    if (texture->offsets[0] < sizeof(*texture) ||
        texture->offsets[0] > allocation_bytes ||
        count > allocation_bytes - texture->offsets[0])
        return 0;
    *pixels = (const uint8_t *)texture + texture->offsets[0];
    if (!frame_span(*pixels, count, 1U, 1U)) return 0;
    *texels = count;
    return 1;
}

static int frame_world_grade_texture_slot(const texture_t *texture,
        uint32_t *slot)
{
    uint32_t index;
    if (!texture || !r_native_frame_grade_textures ||
        r_native_frame_grade_texture_count <= 0 ||
        (uint32_t)r_native_frame_grade_texture_count >
            R_NATIVE_WORLD_GRADE_MAX_TEXTURES)
        return 0;
    for (index = 0U; index <
            (uint32_t)r_native_frame_grade_texture_count; ++index) {
        if (r_native_frame_grade_textures[index] != texture) continue;
        if (slot) *slot = index;
        return 1;
    }
    return 0;
}

static int frame_world_grade_animation_root(const texture_t *texture,
        const texture_t **root)
{
    const texture_t *node = texture;
    uint32_t step;
    int total;
    if (!texture || !root ||
        !frame_span(texture, 1U, sizeof(*texture),
            offsetof(struct { char c; texture_t value; }, value)))
        return 0;
    total = texture->anim_total;
    if (total <= 0) return 0;
    for (step = 0U; step < R_NATIVE_WORLD_GRADE_MAX_TEXTURES; ++step) {
        if (!node ||
            !frame_span(node, 1U, sizeof(*node),
                offsetof(struct { char c; texture_t value; }, value)) ||
            node->anim_total != total || node->anim_min < 0 ||
            node->anim_max <= node->anim_min || node->anim_max > total)
            return 0;
        if (!node->anim_min) {
            *root = node;
            return 1;
        }
        if (!node->anim_next) return 0;
        node = node->anim_next;
    }
    return 0;
}

static int frame_world_grade_material_group(const texture_t *texture,
        r_native_frame_grade_group_t *group)
{
    const texture_t *root, *alternate_root = NULL;
    if (!texture || !group || !frame_world_grade_texture_slot(texture, NULL) ||
        !frame_span(texture, 1U, sizeof(*texture),
            offsetof(struct { char c; texture_t value; }, value)))
        return 0;

    group->primary = texture;
    group->alternate = NULL;
    group->animated = 0;
    if (!texture->anim_total && !texture->anim_next &&
        !texture->alternate_anims) {
        group->key = texture;
        return 1;
    }
    if (texture->anim_total <= 0 || !texture->anim_next ||
        !frame_world_grade_animation_root(texture, &root) ||
        texture->alternate_anims != root->alternate_anims)
        return 0;
    if (root->alternate_anims) {
        if (!frame_world_grade_animation_root(root->alternate_anims,
                    &alternate_root) ||
            alternate_root != root->alternate_anims ||
            alternate_root->alternate_anims != root)
            return 0;
        group->key = (uintptr_t)root < (uintptr_t)alternate_root ?
                root : alternate_root;
    } else {
        group->key = root;
    }
    group->primary = root;
    group->alternate = alternate_root;
    group->animated = 1;
    return 1;
}

static int frame_world_grade_animation_collect(const texture_t *root,
        const texture_t *alternate_root, const texture_t **frames,
        const uint8_t **pixels, uint32_t *texel_counts,
        uint32_t *frame_count)
{
    const texture_t *node = root;
    uint32_t visited, world_limit;
    int expected_min = 0, total;
    if (!root || !frames || !pixels || !texel_counts || !frame_count ||
        !frame_span(root, 1U, sizeof(*root),
            offsetof(struct { char c; texture_t value; }, value)) ||
        root->anim_total <= 0 || root->anim_min != 0 ||
        !r_native_frame_grade_textures ||
        r_native_frame_grade_texture_count <= 0)
        return 0;
    total = root->anim_total;
    world_limit = (uint32_t)r_native_frame_grade_texture_count;
    if (world_limit > R_NATIVE_WORLD_GRADE_MAX_TEXTURES) return 0;

    for (visited = 0U; visited < world_limit; ++visited) {
        const texture_t *next;
        uint32_t i, texels;
        const uint8_t *mip0;
        if (!node ||
            !frame_span(node, 1U, sizeof(*node),
                offsetof(struct { char c; texture_t value; }, value)) ||
            node->anim_total != total ||
            node->anim_min != expected_min ||
            node->anim_max <= node->anim_min || node->anim_max > total ||
            node->alternate_anims != alternate_root ||
            !frame_world_grade_texture_slot(node, NULL) ||
            !frame_world_grade_texture_mip0(node, &mip0, &texels) ||
            *frame_count >= R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES)
            return 0;
        for (i = 0U; i < *frame_count; ++i)
            if (frames[i] == node) return 0;
        frames[*frame_count] = node;
        pixels[*frame_count] = mip0;
        texel_counts[*frame_count] = texels;
        ++*frame_count;
        expected_min = node->anim_max;
        next = node->anim_next;
        if (next == root) return expected_min == total;
        if (!next || next == node) return 0;
        node = next;
    }
    return 0;
}

static int frame_world_grade_material_fit(
        const r_native_frame_grade_group_t *group,
        uint8_t transfer[VID_GRADES])
{
    const uint8_t *pixels[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    const texture_t *frames[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    uint32_t texel_counts[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    uint32_t frame_count = 0U, texels;
    const byte *colormap = Host_GetColormap();

    if (!group || !group->key || !group->primary || !transfer ||
        !host_basepal || !colormap)
        return 0;
    if (!group->animated) {
        if (!frame_world_grade_texture_mip0(group->primary,
                    &pixels[0], &texels))
            return 0;
        texel_counts[0] = texels;
        frame_count = 1U;
    } else {
        if (!frame_world_grade_animation_collect(group->primary,
                    group->alternate, frames, pixels, texel_counts,
                    &frame_count))
            return 0;
        if (group->alternate &&
            !frame_world_grade_animation_collect(group->alternate,
                    group->primary, frames, pixels, texel_counts,
                    &frame_count))
            return 0;
    }
    return R_NativeLightmapBuildTextureSetIntensityTransfer(host_basepal,
            colormap, pixels, texel_counts, frame_count,
            R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES, transfer);
}

/* Cache one transfer per static material or complete animation group. Every
 * frame in a primary/alternate pair uses one union histogram to prevent the
 * fitted light curve from changing as the base texture animates. Invalid
 * chains and cache overflow retain the map-wide fit. */
static const uint8_t *frame_world_grade_material_transfer(
        const texture_t *texture, const texture_t **grade_texture)
{
    const uint8_t *fallback = r_native_frame_world_grade_intensity_valid ?
            r_native_frame_world_grade_intensity :
            (r_native_frame_grade_intensity_valid ?
             r_native_frame_grade_intensity : NULL);
    r_native_frame_grade_group_t group;
    uint32_t i;
    r_native_frame_grade_material_t *material;

    if (grade_texture) *grade_texture = NULL;
    if (!frame_world_grade_material_group(texture, &group)) return fallback;
    for (i = 0U; i < r_native_frame_grade_material_count; ++i) {
        material = &r_native_frame_grade_materials[i];
        if (material->texture != group.key) continue;
        if (!material->valid) return fallback;
        if (grade_texture) *grade_texture = group.key;
        return material->transfer;
    }
    if (r_native_frame_grade_material_count >=
            R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES)
        return fallback;

    material = &r_native_frame_grade_materials[
            r_native_frame_grade_material_count++];
    material->texture = group.key;
    material->valid = (uint8_t)frame_world_grade_material_fit(
            &group, material->transfer);
    if (!material->valid) return fallback;
    if (grade_texture) *grade_texture = group.key;
    return material->transfer;
}

/* Fit the world lightmap transfer to shaded mip-0 indices present in this
 * BSP's loaded texture set. The bounded frequency fit is map-specific, but
 * remains an approximation rather than exact index-dependent colormap output.
 * Alias lighting keeps the global fit. */
static void frame_world_grade_prepare(const model_t *world)
{
    uint32_t histogram[256];
    uint32_t total_texels = 0U, shaded_texels = 0U, decoded_textures = 0U;
    uint32_t texture_slot;
    const byte *colormap;
    int valid = 0;
    int lod_probe_state;

    if (!world) return;
    frame_world_palette_prepare();
    lod_probe_state = r_native_texture_lod_probe.value != 0.0f;
    if (r_native_frame_texture_lod_probe_state != lod_probe_state) {
        if (!frame_texture_cache_reset(1, "texture-lod-probe-toggle"))
            return;
        r_native_frame_texture_lod_probe_state = lod_probe_state;
        r_native_frame_texture_lod_probe_reported = 0;
        r_native_frame_world_grade_prepared = 0;
    }
    if (r_native_frame_world_grade_prepared &&
        r_native_frame_grade_world == world &&
        r_native_frame_grade_textures == world->textures &&
        r_native_frame_grade_texture_count == world->numtextures &&
        memcmp(r_native_frame_grade_world_name, world->name,
                sizeof(r_native_frame_grade_world_name)) == 0)
        return;

    if (r_native_frame_grade_world != world ||
        r_native_frame_grade_textures != world->textures ||
        r_native_frame_grade_texture_count != world->numtextures ||
        memcmp(r_native_frame_grade_world_name, world->name,
                sizeof(r_native_frame_grade_world_name)) != 0)
        r_native_frame_texture_lod_probe_reported = 0;

    r_native_frame_world_grade_prepared = 1;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_grade_material_count = 0U;
    r_native_frame_grade_world = world;
    r_native_frame_grade_textures = world->textures;
    r_native_frame_grade_texture_count = world->numtextures;
    memcpy(r_native_frame_grade_world_name, world->name,
            sizeof(r_native_frame_grade_world_name));
    memset(histogram, 0, sizeof(histogram));

    colormap = Host_GetColormap();
    if (!host_basepal || !colormap || !r_native_frame_grade_intensity_valid ||
        world->numtextures <= 0 ||
        (uint32_t)world->numtextures > R_NATIVE_WORLD_GRADE_MAX_TEXTURES ||
        !frame_span(world->textures, (uint32_t)world->numtextures,
            sizeof(*world->textures),
            offsetof(struct { char c; texture_t *value; }, value)))
        goto report;

    for (texture_slot = 0U;
            texture_slot < (uint32_t)world->numtextures; ++texture_slot) {
        const texture_t *texture = world->textures[texture_slot];
        const byte *pixels;
        uint32_t width, height, texels, mip_bytes, allocation_bytes, index;
        if (!texture) continue;
        if (!frame_span(texture, 1U, sizeof(*texture),
                offsetof(struct { char c; texture_t value; }, value)))
            goto report;
        width = texture->width;
        height = texture->height;
        if (!width || !height || width > 4096U || height > 4096U ||
            width > UINT32_MAX / height)
            goto report;
        texels = width * height;
        if (texels > R_NATIVE_WORLD_GRADE_MAX_TEXELS - total_texels)
            goto report;
        mip_bytes = (texels / 64U) * 85U;
        allocation_bytes = (uint32_t)sizeof(*texture) + mip_bytes;
        if (texture->offsets[0] < sizeof(*texture) ||
            texture->offsets[0] > allocation_bytes ||
            texels > allocation_bytes - texture->offsets[0])
            goto report;
        pixels = (const byte *)texture + texture->offsets[0];
        if (!frame_span(pixels, texels, 1U, 1U)) goto report;
        shaded_texels += frame_world_grade_histogram_add(
                pixels, texels, histogram);
        total_texels += texels;
        ++decoded_textures;
    }
    if (!decoded_textures || !shaded_texels) goto report;

    /* Reserve one weight for every color present, then use the remaining
     * 32-bit-safe budget for frequency detail. The sum cannot exceed the
     * transfer helper's shared i486-safe weight bound. */
    if (!frame_world_grade_weights_normalize(histogram, shaded_texels))
        goto report;

    if (!R_NativeLightmapBuildIntensityTransfer(host_basepal, colormap,
                histogram, R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES,
                r_native_frame_world_grade_intensity))
        goto report;
    valid = 1;
    r_native_frame_world_grade_intensity_valid = 1;

report:
    if (!r_native_frame_world_grade_reported) {
        Con_DPrintf("Glide: world lightmap transfer map=%s textures=%lu texels=%lu shaded=%lu weighted=%d\n",
                world->name, (unsigned long)decoded_textures,
                (unsigned long)total_texels, (unsigned long)shaded_texels,
                valid);
        r_native_frame_world_grade_reported = 1;
    }
}

static float frame_light_energy_intensity(int energy)
{
    unsigned grade;
    if (energy < 0) energy = 0;
    if (energy > 255) energy = 255;
    grade = (255U - (unsigned)energy) >> 2;
    if (grade >= VID_GRADES) grade = VID_GRADES - 1U;
    if (r_native_frame_world_grade_intensity_valid)
        return (float)r_native_frame_world_grade_intensity[grade];
    if (r_native_frame_grade_intensity_valid)
        return (float)r_native_frame_grade_intensity[grade];
    return (float)energy;
}

/* Large texture periods can require many overlapping power-of-two windows.
 * Use one slot per shape on small TMUs to leave room for the rest of the scene.
 * The crop coordinates, mip chain and triangle setup match the ordinary path.
 * Materials with fullbright or alpha masks use the regular allocator. */
static int frame_texture_stream_crop(const texture_t *texture,
        const r_native_world_texture_view_t *view, GrMipMapId_t *mipmap,
        int lod_dither)
{
    uint32_t storage_bytes;
    const byte *mapped_source = NULL;
    GrLOD_t small_lod, large_lod;
    GrAspectRatio_t aspect;
    GrTextureFormat_t format;
    r_native_frame_crop_pair_t *pair;
    r_native_frame_crop_slot_t *slot;
    GrMipMapId_t handle;
    unsigned i;
    int lod_probe = frame_texture_lod_probe_active(texture);

    if (!view->cropped || (texture->width <= 256U && texture->height <= 256U) ||
        !frame_texture_shape(texture, view, &storage_bytes, &small_lod,
                &large_lod, &aspect, &format) || format != GR_TEXFMT_RGB_565)
        return 0;
    if (r_native_frame_crop_stream_source != texture) {
        const byte *source = (const byte *)texture;
        r_native_frame_crop_stream_source = texture;
        r_native_frame_crop_stream_opaque = 1;
        for (i = sizeof(*texture); i < storage_bytes; ++i) {
            if (source[i] >= 224U) {
                r_native_frame_crop_stream_opaque = 0;
                break;
            }
        }
    }
    if (!r_native_frame_crop_stream_opaque) return 0;
    if (r_native_frame_world_indexed_palette_last) format = GR_TEXFMT_P_8;

    pair = &r_native_frame_crop_stream[large_lod - GR_LOD_256][aspect - GR_ASPECT_8x1];
    for (i = 0; i <= r_native_frame_crop_slot_mask; ++i) {
        slot = &pair->slots[i];
        if (slot->texture == texture && slot->source_x == view->source_x &&
                slot->source_y == view->source_y &&
                slot->lod_dither == (uint8_t)(lod_dither != 0)) {
            pair->recent = i;
            *mipmap = slot->mipmap;
            return 1;
        }
    }
    i = pair->recent ^ r_native_frame_crop_slot_mask;
    slot = &pair->slots[i];
    if (format == GR_TEXFMT_P_8 &&
            storage_bytes - sizeof(*texture) <= sizeof(r_native_frame_crop_indices)) {
        if (r_native_frame_crop_indexed_source != texture) {
            const byte *source = (const byte *)texture + sizeof(*texture);
            uint32_t j;
            for (j = 0U; j < storage_bytes - sizeof(*texture); ++j)
                r_native_frame_crop_indices[j] = r_native_frame_world_indexed_slots.index[source[j]];
            r_native_frame_crop_indexed_source = texture;
        }
        mapped_source = r_native_frame_crop_indices;
    }
    if (!frame_texture_crop_prepare(texture, view, format, mapped_source)) return 0;
    if (lod_probe) {
        uint16_t labels[MIPLEVELS];
        int p8 = format == GR_TEXFMT_P_8;
        frame_texture_lod_probe_labels(p8, labels);
        if (!R_NativeTextureFillMipLabels(r_native_frame_texture_pixels,
                    sizeof(r_native_frame_texture_pixels), view->width,
                    view->height, p8 ? 1U : 2U, labels))
            return 0;
    }
    if (slot->texture && slot->lod_dither == (uint8_t)(lod_dither != 0)) {
        /* Posted draws can still reference the old contents. */
        if (!frame_wait_idle("streamed-crop-reuse")) return 0;
        handle = slot->mipmap;
        if (r_native_frame_bound_texture == handle)
            r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
        if (developer.value != 0.0f) ++r_native_frame_crop_stream_reuses;
    } else {
        /* A different mip-selection mode requires a new managed handle:
         * guTexSource restores the mode captured at allocation. */
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view->width,
                (int)view->height, format,
                small_lod == large_lod ? GR_MIPMAP_DISABLE : lod_dither
                    ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST,
                small_lod, large_lod,
                aspect, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
                0.0f, FXFALSE);
        if (handle == GR_NULL_MIPMAP_HANDLE) return 0;
    }
    guTexDownloadMipMap(handle, r_native_frame_texture_pixels, NULL);
    if (developer.value != 0.0f) ++r_native_frame_crop_stream_uploads;
    slot->texture = texture;
    slot->source_x = view->source_x;
    slot->source_y = view->source_y;
    slot->mipmap = handle;
    slot->lod_dither = (uint8_t)(lod_dither != 0);
    pair->recent = i;
    *mipmap = handle;
    return 1;
}

static int frame_masked_ap88(const texture_t *texture)
{
    return r_native_frame_tmu_count == 1U && r_native_frame_p8_fullbright_supported &&
            texture->name[0] == '{';
}

static void frame_world_texture_remove(uint32_t hole)
{
    uint32_t slot = (hole + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    while (r_native_frame_textures[slot].texture) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        r_native_world_texture_view_t view;
        uint32_t home;
        view.source_x = entry->source_x;
        view.source_y = entry->source_y;
        view.width = entry->width;
        view.height = entry->height;
        home = frame_texture_hash(entry->texture, &view, entry->lod_dither);
        /* Move only entries whose original probe path crosses the hole. */
        if (((slot - home) & R_NATIVE_TEXTURE_CACHE_MASK) >=
                ((slot - hole) & R_NATIVE_TEXTURE_CACHE_MASK)) {
            r_native_frame_textures[hole] = *entry;
            hole = slot;
        }
        slot = (slot + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    }
    r_native_frame_textures[hole].texture = NULL;
    --r_native_frame_texture_count;
}

static GrMipMapId_t frame_world_texture_recycle(const texture_t *texture,
        const r_native_world_texture_view_t *view, GrLOD_t small_lod,
        GrLOD_t large_lod, GrAspectRatio_t aspect, GrTextureFormat_t format,
        int lod_dither)
{
    uint32_t slot, oldest = R_NATIVE_TEXTURE_CACHE_ENTRIES;
    GrMipMapId_t handle;
    if (format != GR_TEXFMT_P_8 || r_native_frame_tmu_count != 1U ||
            r_native_frame_tmu_bytes[GR_TMU0] > 1024U * 1024U ||
            r_native_frame_texture_oracle_selected)
        return GR_NULL_MIPMAP_HANDLE;
    for (slot = 0; slot < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++slot) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        const GrMipMapInfo *info;
        if (!entry->texture || entry->width != view->width || entry->height != view->height ||
                entry->lod_dither != (uint8_t)(lod_dither != 0) ||
                entry->mipmap >= MAX_MIPMAPS_PER_SST)
            continue;
        Con_DPrintf("Glide: world reuse candidate frame=%d owner=%.16s last_use=%d handle=%u mask_state=%u\n",
                r_framecount, entry->texture->name, entry->last_request_frame,
                (unsigned)entry->mipmap, (unsigned)entry->fullbright_state);
        if (entry->last_request_frame > r_framecount - 8 ||
                entry->fullbright_state != R_NATIVE_FULLBRIGHT_ABSENT ||
                entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE ||
                (oldest < R_NATIVE_TEXTURE_CACHE_ENTRIES && entry->last_request_frame >=
                    r_native_frame_textures[oldest].last_request_frame))
            continue;
        info = guTexGetMipMapInfo(entry->mipmap);
        if (!info || !info->valid || info->tmu != GR_TMU0 || info->format != format ||
                info->lod_min != small_lod || info->lod_max != large_lod ||
                info->aspect_ratio != aspect)
            continue;
        oldest = slot;
    }
    if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES)
        return GR_NULL_MIPMAP_HANDLE;

    /* BSP visitors retain a handle only for the current face. Earlier faces
     * may still be queued in Glide, so finish them before changing the bytes. */
    if (!frame_wait_idle("world-texture-recycle"))
        return GR_NULL_MIPMAP_HANDLE;
    handle = r_native_frame_textures[oldest].mipmap;
    Con_DPrintf("Glide: world texture recycled frame=%d old=%.16s new=%.16s last_use=%d handle=%u\n",
            r_framecount, r_native_frame_textures[oldest].texture->name, texture->name,
            r_native_frame_textures[oldest].last_request_frame, (unsigned)handle);
    frame_world_texture_remove(oldest);
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return handle;
}

static GrMipMapId_t frame_world_tail_recycle(const texture_t *texture,
        GrLOD_t small_lod, GrLOD_t large_lod, GrAspectRatio_t aspect,
        GrTextureFormat_t format, byte *pixels, int lod_dither)
{
    GrTexInfo info;
    uint32_t slot, oldest = R_NATIVE_TEXTURE_CACHE_ENTRIES, bytes;
    GrMipMapId_t handle;
    r_native_world_tail_texture_t *tail;

    if (!texture || !pixels || format != GR_TEXFMT_P_8 ||
            r_native_frame_tmu_count != 1U ||
            r_native_frame_tmu_bytes[GR_TMU0] > 1024U * 1024U ||
            r_native_frame_texture_oracle_selected)
        return GR_NULL_MIPMAP_HANDLE;

    info.smallLod = small_lod;
    info.largeLod = large_lod;
    info.aspectRatio = aspect;
    info.format = format;
    info.data = pixels;
    bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    if (!bytes || (bytes & 7U))
        return GR_NULL_MIPMAP_HANDLE;

    for (slot = 0; slot < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++slot) {
        const r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        GrTexInfo resident_info;
        uint32_t index, capacity;

        if (!entry->texture || entry->mipmap < (GrMipMapId_t)MAX_MIPMAPS_PER_SST ||
                (uint32_t)entry->mipmap >= MAX_MIPMAPS_PER_SST +
                    r_native_frame_world_tail_count ||
                entry->lod_dither != (uint8_t)(lod_dither != 0) ||
                entry->last_request_frame > r_framecount - 8 ||
                entry->fullbright_state != R_NATIVE_FULLBRIGHT_ABSENT ||
                entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE ||
                (oldest < R_NATIVE_TEXTURE_CACHE_ENTRIES &&
                 entry->last_request_frame >=
                    r_native_frame_textures[oldest].last_request_frame))
            continue;

        index = (uint32_t)entry->mipmap - MAX_MIPMAPS_PER_SST;
        tail = &r_native_frame_world_tail[index];
        if (tail->info.format != GR_TEXFMT_P_8)
            continue;
        resident_info = tail->info;
        resident_info.data = NULL;
        capacity = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH,
                &resident_info);
        if (!capacity || capacity < bytes)
            continue;
        oldest = slot;
    }
    if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES)
        return GR_NULL_MIPMAP_HANDLE;

    handle = r_native_frame_textures[oldest].mipmap;
    tail = &r_native_frame_world_tail[(uint32_t)handle - MAX_MIPMAPS_PER_SST];
    /* A raw tail can still be sampled by queued BSP faces. Retire the least
     * recently requested compatible tail only after those draws have drained. */
    if (!frame_wait_idle("world-texture-tail-recycle"))
        return GR_NULL_MIPMAP_HANDLE;
    Con_DPrintf("Glide: world tail recycled frame=%d old=%.16s new=%.16s last_use=%d handle=%u address=%lu bytes=%lu\n",
            r_framecount, r_native_frame_textures[oldest].texture->name,
            texture->name, r_native_frame_textures[oldest].last_request_frame,
            (unsigned)handle, (unsigned long)tail->address,
            (unsigned long)bytes);
    frame_world_texture_remove(oldest);
    grTexDownloadMipMap(GR_TMU0, tail->address, GR_MIPMAPLEVELMASK_BOTH,
            &info);
    info.data = NULL;
    tail->info = info;
    tail->lod_dither = (uint8_t)(lod_dither != 0);
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    return handle;
}

#ifdef NQ_DOS_SST1
/* NB-08: free idle world-cache entries (LRU, eight-frame idle window like
 * the shape-matched recycle) through the owned backend until the requested
 * bytes are available. Returns nonzero if at least one entry was freed.
 * The caller retries allocation once before falling back to a whole-arena
 * reset, so a failed eviction changes nothing. */
static int frame_world_texture_evict(uint32_t required_bytes)
{
    int drained = 0, evicted = 0;
    if (!required_bytes) return 0;
    while (guTexMemQueryAvail(GR_TMU0) < required_bytes) {
        uint32_t slot, oldest = R_NATIVE_TEXTURE_CACHE_ENTRIES;
        GrMipMapId_t handle;
        for (slot = 0; slot < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++slot) {
            const r_native_frame_texture_t *entry =
                &r_native_frame_textures[slot];
            if (!entry->texture || entry->mipmap >= MAX_MIPMAPS_PER_SST ||
                    entry->last_request_frame > r_framecount - 8 ||
                    entry->fullbright_state != R_NATIVE_FULLBRIGHT_ABSENT ||
                    entry->fullbright_mipmap != GR_NULL_MIPMAP_HANDLE)
                continue;
            if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES ||
                    entry->last_request_frame <
                        r_native_frame_textures[oldest].last_request_frame)
                oldest = slot;
        }
        if (oldest == R_NATIVE_TEXTURE_CACHE_ENTRIES) break;
        if (!drained) {
            if (!frame_wait_idle("world-texture-evict")) return evicted;
            drained = 1;
        }
        handle = r_native_frame_textures[oldest].mipmap;
        Con_DPrintf("Glide: world texture evicted frame=%d owner=%.16s last_use=%d handle=%u\n",
                r_framecount, r_native_frame_textures[oldest].texture->name,
                r_native_frame_textures[oldest].last_request_frame,
                (unsigned)handle);
        frame_world_texture_remove(oldest);
        if (r_native_frame_bound_texture == handle)
            r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
        if (!RNB_TextureFree(handle)) return evicted;
        evicted = 1;
    }
    return evicted;
}
#endif

static int frame_texture_upload(const texture_t *texture,
        const msurface_t *surface, GrMipMapId_t *mipmap,
        GrMipMapId_t *fullbright_mipmap, int *fullbright_fallback,
        int lod_dither)
{
    uint32_t storage_bytes, slot, probe, fullbright_side, failure_class;
    uint32_t sample_offset, source_index, mapped_index, expected_packed;
    uint32_t actual_packed, red, green, blue, base_upload_capacity;
    const byte *source_pixels;
    byte *base_upload_pixels;
    r_native_world_texture_view_t view;
    GrLOD_t small_lod, large_lod;
    GrMipMapMode_t mipmap_mode;
    GrAspectRatio_t aspect;
    GrTextureFormat_t format;
    GrMipMapId_t handle;
    GrMipMapId_t fullbright_handle = GR_NULL_MIPMAP_HANDLE;
    r_native_fullbright_state_t fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    int indexed, probe_fullbright, has_fullbright = 0, retried_fullbright = 0;
    int lod_probe;
    nq_tex_result_t prepared;
    if (r_native_frame_idle_failed || !texture || !surface || !mipmap || !host_basepal ||
        !r_native_world_texture_view(texture->width, texture->height,
            surface->texturemins[0], surface->texturemins[1],
            surface->extents[0], surface->extents[1], &view))
        return 0;
    lod_probe = frame_texture_lod_probe_active(texture);
    lod_dither = lod_dither != 0 &&
            (!lod_probe || r_native_texture_lod_probe_dither.value != 0.0f) &&
            !r_native_frame_texture_oracle_selected &&
            r_native_texture_oracle.value == 0.0f;
    if (fullbright_mipmap) *fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    if (fullbright_fallback) *fullbright_fallback = 0;
    if (frame_texture_stream_crop(texture, &view, mipmap, lod_dither)) return 1;

retry_upload:
    slot = frame_texture_hash(texture, &view, lod_dither);
    for (probe = 0; probe < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++probe) {
        r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        if (entry->texture == texture && entry->source_x == view.source_x &&
            entry->source_y == view.source_y && entry->width == view.width &&
            entry->height == view.height &&
            entry->lod_dither == (uint8_t)lod_dither) {
            entry->last_request_frame = r_framecount;
            *mipmap = entry->mipmap;
            /* A repeat-sampler diagnostic may select a texture already in
             * the cache. Refresh its independent RGB565 reference before the
             * face-selection test reads the staged edge texels. */
            if (r_native_texture_oracle.value != 0.0f && !view.cropped &&
                    texture->name[0] != '{') {
                if (!frame_texture_shape(texture, &view, &storage_bytes,
                            &small_lod, &large_lod, &aspect, &format) ||
                        R_NativeTexturePrepare(texture, storage_bytes,
                            &r_native_frame_palette, &r_native_frame_texture_workspace,
                            r_native_frame_texture_pixels,
                            sizeof(r_native_frame_texture_pixels)) != NQ_TEX_OK)
                    return 0;
            }
            if (!lod_probe && r_native_frame_world_fullbright_p8 &&
                (entry->fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED ||
                 (entry->fullbright_state == R_NATIVE_FULLBRIGHT_READY &&
                 (r_native_frame_fullbright_p8_scratch_texture != texture ||
                 r_native_frame_fullbright_p8_scratch_source_x != view.source_x ||
                 r_native_frame_fullbright_p8_scratch_source_y != view.source_y ||
                 r_native_frame_fullbright_p8_scratch_width != view.width ||
                 r_native_frame_fullbright_p8_scratch_height != view.height ||
                 r_native_frame_fullbright_p8_scratch_generation !=
                    r_native_frame_arena_generation ||
                 r_native_frame_fullbright_p8_scratch_lod_dither !=
                    (lod_dither != 0))))) {
                GrLOD_t cached_small_lod, cached_large_lod;
                GrAspectRatio_t cached_aspect;
                GrTextureFormat_t cached_format;
                fullbright_side = frame_p8_fullbright_side_for_view(&view);
                if (!frame_p8_fullbright_size_blocked(fullbright_side)) {
                    if (frame_texture_shape(texture, &view, &storage_bytes,
                            &cached_small_lod, &cached_large_lod,
                            &cached_aspect, &cached_format)) {
                        entry->fullbright_state = frame_world_fullbright_p8_upload(
                                texture, storage_bytes, &view, fullbright_side,
                                lod_dither);
                        if (entry->fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED &&
                            !retried_fullbright)
                            goto retry_fullbright;
                    } else {
                        entry->fullbright_state = R_NATIVE_FULLBRIGHT_FALLBACK;
                    }
                    entry->fullbright_mipmap =
                        entry->fullbright_state == R_NATIVE_FULLBRIGHT_READY ?
                        r_native_frame_fullbright_p8_scratch_mipmap : GR_NULL_MIPMAP_HANDLE;
                }
            }
            if (fullbright_mipmap && entry->fullbright_state == R_NATIVE_FULLBRIGHT_READY)
                *fullbright_mipmap = entry->fullbright_mipmap;
            if (fullbright_fallback && (entry->fullbright_state == R_NATIVE_FULLBRIGHT_FALLBACK ||
                                        entry->fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED))
                *fullbright_fallback = 1;
            return 1;
        }
        if (!entry->texture) break;
        slot = (slot + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    }
    if (probe == R_NATIVE_TEXTURE_CACHE_ENTRIES ||
        r_native_frame_texture_count >= R_NATIVE_TEXTURE_CACHE_RESET_AT) {
        if (!frame_texture_cache_reset(1, "texture-entry-cap")) return 0;
    }

    if (!frame_texture_shape(texture, &view, &storage_bytes,
                &small_lod, &large_lod, &aspect, &format))
        return 0;

    indexed = format == GR_TEXFMT_RGB_565 &&
            r_native_frame_world_indexed_palette_last &&
            (lod_probe || view.cropped ||
             storage_bytes - (uint32_t)sizeof(*texture) <=
                sizeof(r_native_frame_overlay_pixels));
    mipmap_mode = small_lod == large_lod ? GR_MIPMAP_DISABLE :
            lod_dither ? GR_MIPMAP_NEAREST_DITHER : GR_MIPMAP_NEAREST;
    failure_class = (uint32_t)indexed | (mipmap_mode == GR_MIPMAP_DISABLE ? 2U : 0U);
    if (r_native_frame_base_retry_failed &&
        (r_native_frame_base_failed_shapes[failure_class][large_lod - GR_LOD_256] &
            (1U << (aspect - GR_ASPECT_8x1))))
        return 0;

    if (frame_masked_ap88(texture)) format = GR_TEXFMT_AP_88;
    probe_fullbright = !lod_probe && !view.cropped &&
            format != GR_TEXFMT_AP_88 && r_fullbright.value != 0.0f &&
            !r_native_frame_fullbright_texture_probe_reported;
    if (view.cropped || format == GR_TEXFMT_AP_88) {
        if (indexed) format = GR_TEXFMT_P_8;
        if (!frame_texture_crop_prepare(texture, &view, format, NULL)) return 0;
    } else if (!indexed || probe_fullbright || r_native_frame_texture_oracle_selected ||
            r_native_texture_oracle.value != 0.0f) {
        prepared = R_NativeTexturePrepare(texture, storage_bytes,
                &r_native_frame_palette, &r_native_frame_texture_workspace,
                r_native_frame_texture_pixels,
                sizeof(r_native_frame_texture_pixels));
        if (prepared != NQ_TEX_OK) return 0;
    }
    /* A single non-invasive oracle distinguishes a bad CPU palette/packing
     * result from a later TMU upload or raster-state failure in fullbright. */
    if (probe_fullbright) {
        source_pixels = (const byte *)texture + sizeof(*texture);
        sample_offset = (texture->height / 2U) * texture->width +
                texture->width / 2U;
        source_index = source_pixels[sample_offset];
        mapped_index = r_native_frame_colormap_source ?
                r_native_frame_colormap_source[source_index] : source_index;
        red = r_native_frame_palette.rgb[source_index][0];
        green = r_native_frame_palette.rgb[source_index][1];
        blue = r_native_frame_palette.rgb[source_index][2];
        if (format == GR_TEXFMT_ARGB_1555) {
            expected_packed = source_index == 255U ? 0U :
                    (0x8000U | ((red >> 3) << 10) |
                     ((green >> 3) << 5) | (blue >> 3));
        } else {
            expected_packed = ((red >> 3) << 11) |
                    ((green >> 2) << 5) | (blue >> 3);
        }
        actual_packed = (uint32_t)r_native_frame_texture_pixels[
                sample_offset * 2U] |
                ((uint32_t)r_native_frame_texture_pixels[
                 sample_offset * 2U + 1U] << 8);
        Con_DPrintf("Glide: fullbright texture probe size=%ux%u format=%d index=%lu mapped=%lu rgb=%lu,%lu,%lu expected=%04lx actual=%04lx\n",
                (unsigned)texture->width, (unsigned)texture->height,
                (int)format, (unsigned long)source_index,
                (unsigned long)mapped_index, (unsigned long)red,
                (unsigned long)green, (unsigned long)blue,
                (unsigned long)expected_packed, (unsigned long)actual_packed);
        r_native_frame_fullbright_texture_probe_reported = 1;
    }
    base_upload_pixels = r_native_frame_texture_pixels;
    base_upload_capacity = sizeof(r_native_frame_texture_pixels);
    if (!view.cropped && indexed) {
        const byte *indices = (const byte *)texture + sizeof(*texture);
        uint32_t i, count = mipmap_mode == GR_MIPMAP_DISABLE
                ? view.width * view.height : storage_bytes - (uint32_t)sizeof(*texture);
        /* frame_texture_shape validated the packed source mip levels.
         * Leave any independent RGB565 reference intact for the oracle. */
        base_upload_pixels = (byte *)r_native_frame_overlay_pixels;
        base_upload_capacity = sizeof(r_native_frame_overlay_pixels);
        for (i = 0; i < count; ++i)
            base_upload_pixels[i] =
                    r_native_frame_world_indexed_slots.index[indices[i]];
        format = GR_TEXFMT_P_8;
    }
    if (lod_probe) {
        uint16_t labels[MIPLEVELS];
        int p8 = format == GR_TEXFMT_P_8;
        frame_texture_lod_probe_labels(p8, labels);
        if (!R_NativeTextureFillMipLabels(base_upload_pixels,
                    base_upload_capacity, view.width, view.height,
                    p8 ? 1U : 2U, labels))
            return 0;
        format = p8 ? GR_TEXFMT_P_8 : GR_TEXFMT_RGB_565;
    }
    handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
            GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
            (int)view.height, format,
            mipmap_mode, small_lod, large_lod, aspect,
            GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
            GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
            0.0f, FXFALSE);
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)
        handle = frame_world_tail_upload(small_lod, large_lod, aspect,
                format, base_upload_pixels, lod_dither);
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)
        handle = frame_world_texture_recycle(texture, &view, small_lod, large_lod,
                aspect, format, lod_dither);
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed)
        handle = frame_world_tail_recycle(texture, small_lod, large_lod,
                aspect, format, base_upload_pixels, lod_dither);
#ifdef NQ_DOS_SST1
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed) {
        /* NB-08: evict idle LRU entries through the owned free path before
         * resorting to a generation-wide arena reset. */
        GrTexInfo info = { small_lod, large_lod, aspect, format, NULL };
        uint32_t required = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
        if (required && frame_world_texture_evict(required))
            handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
                    GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
                    (int)view.height, format,
                    mipmap_mode, small_lod, large_lod, aspect,
                    GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                    GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
                    0.0f, FXFALSE);
    }
#endif
    if (handle == GR_NULL_MIPMAP_HANDLE && !r_native_frame_base_retry_failed) {
        /* Glide's Gu allocator is monotonic. Reclaim its arena only after
         * queued triangles have finished, then restart with this texture. */
        if (developer.value != 0.0f) {
            GrTexInfo info = { small_lod, large_lod, aspect, format, NULL };
            frame_texture_pressure_report("world-base", texture->name,
                    grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info),
                    guTexMemQueryAvail(GR_TMU0));
        }
        if (!frame_texture_cache_reset(1, "texture-allocation-failed"))
            return 0;
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_WORLD_BASE,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
                (int)view.height, format,
                mipmap_mode, small_lod, large_lod, aspect,
                GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED,
                0.0f, FXFALSE);
        /* Other views can still fit. Let them allocate without evicting
         * the arena again if this frame's empty-arena retry failed. */
        if (handle == GR_NULL_MIPMAP_HANDLE)
            r_native_frame_base_retry_failed = 1;
    }
    if (handle == GR_NULL_MIPMAP_HANDLE) {
        /* Glide's cursor and handle count only grow within a generation. */
        r_native_frame_base_failed_shapes[failure_class][large_lod - GR_LOD_256] |=
                1U << (aspect - GR_ASPECT_8x1);
        return 0;
    }
    if (handle < MAX_MIPMAPS_PER_SST)
        guTexDownloadMipMap(handle, base_upload_pixels, NULL);

    if (format == GR_TEXFMT_AP_88) {
        /* Texture alpha distinguishes cutout, diffuse and emissive texels. */
        fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    } else if (r_native_frame_texture_oracle_selected) {
        /* The pixel oracle reads this CPU staging buffer after the base
         * upload; it retires this temporary cache when it completes. */
        fullbright_state = R_NATIVE_FULLBRIGHT_UNCHECKED;
    } else if (lod_probe) {
        fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    } else {
        if (r_native_frame_world_fullbright_p8) {
            fullbright_side = frame_p8_fullbright_side_for_view(&view);
            fullbright_state = frame_world_fullbright_p8_upload(texture,
                    storage_bytes, &view, fullbright_side, lod_dither);
            if (fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED &&
                !retried_fullbright && !frame_p8_fullbright_size_blocked(fullbright_side))
                goto retry_fullbright;
            if (fullbright_state == R_NATIVE_FULLBRIGHT_READY)
                fullbright_handle = r_native_frame_fullbright_p8_scratch_mipmap;
        } else {
            prepared = R_NativeTexturePrepareFullbright(texture,
                    storage_bytes, &r_native_frame_palette, NULL,
                    NQ_TEX_ARGB1555,
                    format == GR_TEXFMT_ARGB_1555 ? 255 : -1,
                    view.source_x, view.source_y, view.width, view.height,
                    view.width, view.height,
                    &r_native_frame_texture_workspace,
                    r_native_frame_texture_pixels,
                    sizeof(r_native_frame_texture_pixels), &has_fullbright);
            if (prepared != NQ_TEX_OK) {
                fullbright_state = R_NATIVE_FULLBRIGHT_FALLBACK;
            } else if (has_fullbright) {
                fullbright_handle = frame_texture_allocate(
                        R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT, GR_TMU0,
                        GR_MIPMAPLEVELMASK_BOTH, (int)view.width,
                        (int)view.height, GR_TEXFMT_ARGB_1555,
                        mipmap_mode, small_lod, large_lod, aspect,
                        GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                        GR_TEXTUREFILTER_POINT_SAMPLED,
                        GR_TEXTUREFILTER_POINT_SAMPLED, 0.0f,
                        FXFALSE);
                if (fullbright_handle == GR_NULL_MIPMAP_HANDLE) {
                    if (!retried_fullbright)
                        goto retry_fullbright;
                    fullbright_state = R_NATIVE_FULLBRIGHT_FALLBACK;
                } else {
                    guTexDownloadMipMap(fullbright_handle,
                            r_native_frame_texture_pixels, NULL);
                    fullbright_state = R_NATIVE_FULLBRIGHT_READY;
                }
            }
        }
    }

    slot = frame_texture_hash(texture, &view, lod_dither);
    for (probe = 0; probe < R_NATIVE_TEXTURE_CACHE_ENTRIES; ++probe) {
        r_native_frame_texture_t *entry = &r_native_frame_textures[slot];
        if (!entry->texture) {
            entry->texture = texture;
            entry->source_x = view.source_x;
            entry->source_y = view.source_y;
            entry->width = view.width;
            entry->height = view.height;
            entry->mipmap = handle;
            entry->fullbright_mipmap = fullbright_handle;
            entry->last_request_frame = r_framecount;
            entry->fullbright_state = fullbright_state;
            entry->lod_dither = (uint8_t)lod_dither;
            ++r_native_frame_texture_count;
            *mipmap = handle;
            if (fullbright_mipmap && fullbright_state == R_NATIVE_FULLBRIGHT_READY)
                *fullbright_mipmap = fullbright_handle;
            if (fullbright_fallback && (fullbright_state == R_NATIVE_FULLBRIGHT_FALLBACK ||
                                        fullbright_state == R_NATIVE_FULLBRIGHT_DEFERRED))
                *fullbright_fallback = 1;
            return 1;
        }
        slot = (slot + 1U) & R_NATIVE_TEXTURE_CACHE_MASK;
    }
    return 0;

retry_fullbright:
    /* A reset invalidates the base texture too, so restart the whole upload.
     * Shared P8 masks reserve their scratch texture during recovery; the
     * ARGB1555 path only needs the same drained arena reset before retrying. */
    if (r_native_frame_world_fullbright_p8) {
        if (!frame_p8_fullbright_recover(fullbright_side, lod_dither)) return 0;
    } else if (!frame_texture_cache_reset(1,
                "world-fullbright-allocation-failed")) {
        return 0;
    }
    retried_fullbright = 1;
    goto retry_upload;
}

static uint32_t frame_lightmap_hash(const msurface_t *surface)
{
    uintptr_t value = (uintptr_t)surface;
    value >>= 4;
    value ^= value >> 11;
    value ^= value >> 19;
    return (uint32_t)value & R_NATIVE_LIGHTMAP_CACHE_MASK;
}

static int frame_lightmap_dimensions(const msurface_t *surface,
        int *columns, int *rows)
{
    return surface && R_NativeLightmapDimensions((int)surface->extents[0],
            (int)surface->extents[1], columns, rows);
}

static int frame_lightmap_texture_shape(int columns, int rows,
        uint32_t *texture_width, uint32_t *texture_height,
        GrLOD_t *lod, GrAspectRatio_t *aspect)
{
    uint32_t width, height, side;
    int ratio;
    if (!texture_width || !texture_height ||
        !R_NativeLightmapTextureSize(columns, rows, &width, &height))
        return 0;
    side = width > height ? width : height;
    if (lod) {
        switch (side) {
        case 1U: *lod = GR_LOD_1; break;
        case 2U: *lod = GR_LOD_2; break;
        case 4U: *lod = GR_LOD_4; break;
        case 8U: *lod = GR_LOD_8; break;
        case 16U: *lod = GR_LOD_16; break;
        case 32U: *lod = GR_LOD_32; break;
        default: return 0;
        }
    }
    if (aspect) {
        if (width == height) *aspect = GR_ASPECT_1x1;
        else if (width > height) {
            ratio = (int)(width / height);
            if (ratio == 2) *aspect = GR_ASPECT_2x1;
            else if (ratio == 4) *aspect = GR_ASPECT_4x1;
            else if (ratio == 8) *aspect = GR_ASPECT_8x1;
            else return 0;
        } else {
            ratio = (int)(height / width);
            if (ratio == 2) *aspect = GR_ASPECT_1x2;
            else if (ratio == 4) *aspect = GR_ASPECT_1x4;
            else if (ratio == 8) *aspect = GR_ASPECT_1x8;
            else return 0;
        }
    }
    *texture_width = width;
    *texture_height = height;
    return 1;
}

typedef struct {
    double coordinate_scale, limit_s, limit_t;
    int ready;
} r_native_frame_lightmap_projection_t;

static int frame_lightmap_projection(const msurface_t *surface,
        r_native_frame_lightmap_projection_t *projection)
{
    int columns, rows;
    uint32_t lightmap_width, lightmap_height, lightmap_side;
    if (!frame_lightmap_dimensions(surface, &columns, &rows) ||
        !frame_lightmap_texture_shape(columns, rows, &lightmap_width,
            &lightmap_height, NULL, NULL))
        return 0;
    /* Glide's 256-unit range describes the long texture axis. The
     * shorter axis uses the same texel step and a proportionally
     * shorter range. The I8 layout still has its compact row stride. */
    lightmap_side = lightmap_width > lightmap_height ? lightmap_width : lightmap_height;
    projection->coordinate_scale = (1.0 / 1024.0) / (double)lightmap_side;
    /* Clamp in the 14.18 coordinate domain. Convert extent/16 samples
     * times 2.30 reciprocal W to 14.18 with one exact binary shift. */
    projection->limit_s = (double)surface->extents[0] / 65536.0;
    projection->limit_t = (double)surface->extents[1] / 65536.0;
    projection->ready = 1;
    return 1;
}

static int frame_lightmap_coordinates(const msurface_t *surface,
        const r_native_bsp_textured_vertex_t triangle[3], float sow[3],
        float tow[3], r_native_frame_lightmap_projection_t *projection,
        unsigned first)
{
    unsigned i;
    if (!projection->ready && !frame_lightmap_projection(surface, projection))
        return 0;
    for (i = first; i < 3; ++i) {
        const r_native_bsp_textured_vertex_t *vertex = &triangle[i];
        double reciprocal_w, center_s, center_t, max_s, max_t, s, t;
        if (!vertex->raster.reciprocal_w_2_30) return 0;
        reciprocal_w = (double)vertex->raster.reciprocal_w_2_30;
        /* Glide window coordinates place the first texel center half a
         * texel inside the texture origin. Keep each Quake light sample on
         * its stored I8 texel center, including the final clamped sample. */
        center_s = reciprocal_w * (1.0 / 8192.0);
        center_t = reciprocal_w * (1.0 / 8192.0);
        max_s = projection->limit_s * reciprocal_w + center_s;
        max_t = projection->limit_t * reciprocal_w + center_t;
        s = (double)vertex->light_s_over_w_14_18 + center_s;
        t = (double)vertex->light_t_over_w_14_18 + center_t;
        if (s < center_s) s = center_s;
        else if (s > max_s) s = max_s;
        if (t < center_t) t = center_t;
        else if (t > max_t) t = max_t;
        sow[i] = (float)(s * projection->coordinate_scale);
        tow[i] = (float)(t * projection->coordinate_scale);
    }
    return 1;
}

#ifdef PROFILE486
static int frame_lightmap_coordinates_profiled(const msurface_t *surface,
        const r_native_bsp_textured_vertex_t triangle[3], float sow[3],
        float tow[3], r_native_frame_lightmap_projection_t *projection,
        unsigned first)
{
    int result;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_LIGHTMAP_COORDINATES);
    result = frame_lightmap_coordinates(surface, triangle, sow, tow,
            projection, first);
    BENCH486_PROFILE_LEAVE ();
    return result;
}
#else
#define frame_lightmap_coordinates_profiled frame_lightmap_coordinates
#endif

static void frame_lightmap_pack_i8(const unsigned *samples, const uint8_t *transfer,
        uint8_t *pixels, int columns, int rows, int width, int height)
{
    R_NativeLightmapPackI8(samples, transfer, pixels, columns, rows, width,
            height, VID_GRADES, VID_CBITS);
}

static void frame_prepare_brush_lights(r_native_brush_lights_t *brush)
{
    uint32_t remaining;
    if (brush->prepared) return;
    /* The current entity and rotation still own this brush pass. */
    for (remaining = brush->active; remaining; remaining &= remaining - 1U) {
        unsigned index = (unsigned)__builtin_ctz(remaining);
        const dlight_t *light = &cl_dlights[index];
        brush->lights[index] = *light;
        VectorSubtract(light->origin, currententity->origin, brush->lights[index].origin);
        R_EntityRotate(brush->lights[index].origin);
    }
    r_native_lightmap_lights = brush->lights;
    brush->prepared = 1;
}

static void frame_lightmap_build(const msurface_t *surface,
        const uint8_t *transfer, const int lightadj[MAXLIGHTMAPS],
        int columns, int rows, int width, int height)
{
    drawsurf_t saved_drawsurf;
    int saved_contributed, i;

    saved_drawsurf = r_drawsurf;
    saved_contributed = r_dlight_contributed;
    r_drawsurf.surf = (msurface_t *)surface;
    for (i = 0; i < MAXLIGHTMAPS; ++i)
        r_drawsurf.lightadj[i] = lightadj[i];
    R_BuildLightMap();
    r_drawsurf = saved_drawsurf;
    r_dlight_contributed = saved_contributed;

    /* blocklights stores Quake's 8.8 inverse-colormap grade. Apply the
     * palette-derived transfer rather than treating it as linear energy. */
    frame_lightmap_pack_i8(blocklights, transfer, r_native_frame_lightmap_pixels,
            columns, rows, width, height);
}

#ifdef NQ_DOS_SST1
/* Trace only actual brush tile uploads in the selected developer capture.
 * Integer word copies preserve the lighting inputs without changing FP state. */
static void frame_brush_lightmap_trace(const msurface_t *surface,
        const texture_t *texture, const r_native_brush_lights_t *brush,
        const int lightadj[MAXLIGHTMAPS], int dynamic, int columns, int rows,
        uint32_t width, uint32_t height, uint32_t address)
{
    const model_t *model = currententity ? currententity->model : NULL;
    uint32_t face, bytes, words[9], offset;
    unsigned i, slot, texture_index, name_length;
    char name_hex[MAX_QPATH * 2U + 1U], hex[129];
    static const char digits[] = "0123456789abcdef";
    if (!model || !brush || brush->pass <= 0 || !surface || !texture ||
            (dynamic && (!brush->prepared || r_native_lightmap_lights != brush->lights)) ||
            !frame_member_index(model->surfaces, (uint32_t)model->numsurfaces,
                sizeof(*surface), surface, &face) ||
            model->firstmodelsurface < 0 || model->nummodelsurfaces <= 0 ||
            face < (uint32_t)model->firstmodelsurface ||
            face - (uint32_t)model->firstmodelsurface >= (uint32_t)model->nummodelsurfaces ||
            !model->textures || model->numtextures <= 0 ||
            columns <= 0 || rows <= 0 || !width || !height ||
            (uint32_t)columns > width || (uint32_t)rows > height ||
            width > sizeof(r_native_frame_lightmap_pixels) / height)
        return;
    for (texture_index = 0; texture_index < (unsigned)model->numtextures; ++texture_index)
        if (model->textures[texture_index] == texture) break;
    if (texture_index == (unsigned)model->numtextures) return;
    for (name_length = 0; name_length < MAX_QPATH && model->name[name_length]; ++name_length) {
        unsigned value = (unsigned char)model->name[name_length];
        name_hex[name_length * 2U] = digits[value >> 4];
        name_hex[name_length * 2U + 1U] = digits[value & 15U];
    }
    if (!name_length || name_length == MAX_QPATH) return;
    name_hex[name_length * 2U] = 0;
    bytes = width * height;
    Con_Printf("NQBRUSH_LIGHTMAP_BEGIN_JSON:{\"schemaVersion\":1,\"frame\":%d,\"pass\":%d,\"modelNameHex\":\"%s\",\"faceIndex\":%lu,\"textureIndex\":%u,\"firstFace\":%d,\"faceCount\":%d,\"sourceSize\":[%d,%d],\"uploadSize\":[%lu,%lu],\"byteCount\":%lu,\"ambient\":%d,\"activeBits\":%lu,\"dynamicLight\":%d,\"prepared\":%d,\"address\":%lu,\"generation\":%lu}\n",
            r_framecount, brush->pass, name_hex, (unsigned long)face, texture_index,
            model->firstmodelsurface, model->nummodelsurfaces, columns, rows,
            (unsigned long)width, (unsigned long)height, (unsigned long)bytes,
            r_refdef.ambientlight, (unsigned long)brush->active, dynamic, brush->prepared,
            (unsigned long)address, (unsigned long)r_native_frame_arena_generation);
    memcpy(words, currententity->origin, sizeof(currententity->origin));
    memcpy(words + 3, currententity->angles, sizeof(currententity->angles));
    Con_Printf("NQBRUSH_LIGHTMAP_POSE_JSON:{\"originBits\":[%lu,%lu,%lu],\"angleBits\":[%lu,%lu,%lu],\"entityFrame\":%d}\n",
            (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2],
            (unsigned long)words[3], (unsigned long)words[4], (unsigned long)words[5], currententity->frame);
    memcpy(words, entity_rotation, sizeof(words));
    Con_Printf("NQBRUSH_LIGHTMAP_MATRIX_JSON:{\"words\":[%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu]}\n",
            (unsigned long)words[0], (unsigned long)words[1], (unsigned long)words[2],
            (unsigned long)words[3], (unsigned long)words[4], (unsigned long)words[5],
            (unsigned long)words[6], (unsigned long)words[7], (unsigned long)words[8]);
    memcpy(words, &cl.time, sizeof(cl.time));
    Con_Printf("NQBRUSH_LIGHTMAP_STYLE_JSON:{\"textureMins\":[%d,%d],\"extents\":[%d,%d],\"styleIds\":[%u,%u,%u,%u],\"styleValues\":[%d,%d,%d,%d],\"timeWords\":[%lu,%lu]}\n",
            (int)surface->texturemins[0], (int)surface->texturemins[1],
            (int)surface->extents[0], (int)surface->extents[1],
            (unsigned)surface->styles[0], (unsigned)surface->styles[1],
            (unsigned)surface->styles[2], (unsigned)surface->styles[3],
            lightadj[0], lightadj[1], lightadj[2], lightadj[3],
            (unsigned long)words[0], (unsigned long)words[1]);
    for (slot = 0; slot < MAX_DLIGHTS; ++slot) {
        if (!(brush->active & (1U << slot))) continue;
        frame_light_input_record("NQBRUSH_LIGHTMAP_WORLD_JSON", (int)slot);
        if (brush->prepared)
            frame_light_input_record_from("NQBRUSH_LIGHTMAP_LOCAL_JSON", (int)slot, &brush->lights[slot]);
    }
    for (offset = 0; offset < bytes; offset += i) {
        uint32_t count = bytes - offset;
        if (count > 64U) count = 64U;
        for (i = 0; i < count; ++i) {
            unsigned value = r_native_frame_lightmap_pixels[offset + i];
            hex[i * 2U] = digits[value >> 4];
            hex[i * 2U + 1U] = digits[value & 15U];
        }
        hex[count * 2U] = 0;
        Con_Printf("NQBRUSH_LIGHTMAP_DATA_JSON:{\"offset\":%lu,\"hex\":\"%s\"}\n", (unsigned long)offset, hex);
    }
    Con_Printf("NQBRUSH_LIGHTMAP_END_JSON:{\"frame\":%d,\"pass\":%d,\"faceIndex\":%lu,\"bytes\":%lu,\"result\":1}\n",
            r_framecount, brush->pass, (unsigned long)face, (unsigned long)bytes);
}
#endif

static int frame_lightmap_gu_block(GrChipID_t tmu, unsigned width,
        unsigned height, GrLOD_t lod, GrAspectRatio_t aspect)
{
    uint32_t total = r_native_frame_tmu_bytes[tmu];
    uint32_t bytes = width * height;
    uint32_t start, end;

    /* Let Gu own and align each block. Individual lightmaps do not consume
     * slots in its shared mipmap table. */
    {
        GrMipMapId_t handle = frame_texture_allocate(
                R_NATIVE_TEXTURE_CLASS_LIGHTMAP, tmu,
                GR_MIPMAPLEVELMASK_BOTH, width, height, GR_TEXFMT_INTENSITY_8,
                GR_MIPMAP_DISABLE, lod, lod, aspect,
                GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP,
                GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR,
                0.0f, FXFALSE);
        if (handle == GR_NULL_MIPMAP_HANDLE ||
            !RNB_TextureAddress(handle, &start))
            return 0;
    }
    /* Bounds come from the allocation itself: since NB-08 free-list
     * reuse, guTexMemQueryAvail is total free bytes, not a cursor
     * position, so avail arithmetic can aim the raw lightmap cursor
     * into unrelated reservations. */
    end = start + bytes;
    if (end > total)
        return 0;
    if ((end & 7U) || (start >> 21) != ((end - 1U) >> 21))
        return 0;
    r_native_frame_lightmap_next = start;
    /* The checked grTexSource rejects an end equal to total. */
    r_native_frame_lightmap_end = end == total ? end - 8U : end;
    if (r_native_texture_oracle.value == 3.0f || r_native_texture_oracle.value == 4.0f)
        Con_DPrintf("Glide: LIGHTMAP_BANK_ORACLE block tmu=%u start=0x%lx end=0x%lx generation=%lu\n",
                (unsigned)tmu, (unsigned long)start, (unsigned long)end,
                (unsigned long)r_native_frame_arena_generation);
    return 1;
}

static int frame_lightmap_compact_block(GrChipID_t tmu, uint32_t needed)
{
    uint32_t remaining = guTexMemQueryAvail(tmu);
    unsigned width = R_NATIVE_LIGHTMAP_BLOCK_SIDE, height = width;
    GrLOD_t lod = GR_LOD_128;

    /* At the aperture end keep the largest legal I8 block that fits.
     * Gu consumes one handle for it and the final eight bytes stay unused. */
    if (remaining <= needed || remaining >= R_NATIVE_LIGHTMAP_BLOCK_BYTES)
        return 0;
    while (width * height > remaining - 8U) {
        if (width == height) {
            height >>= 1;
        } else {
            width >>= 1;
            ++lod; /* Glide LOD enums increase as the texture gets smaller. */
        }
    }
    if (width * height < needed)
        return 0;
    return frame_lightmap_gu_block(tmu, width, height, lod,
            width == height ? GR_ASPECT_1x1 : GR_ASPECT_2x1);
}

static int frame_lightmap_address(GrChipID_t tmu, GrLOD_t lod,
        GrAspectRatio_t aspect, uint32_t *address)
{
    GrTexInfo info;
    uint32_t bytes;

    if (r_native_frame_idle_failed) return 0;
    info.smallLod = info.largeLod = lod;
    info.aspectRatio = aspect;
    info.format = GR_TEXFMT_INTENSITY_8;
    info.data = NULL;
    bytes = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    if (!bytes || (bytes & 7U) || bytes > R_NATIVE_LIGHTMAP_BLOCK_BYTES)
        return 0;
    if (bytes > r_native_frame_lightmap_end - r_native_frame_lightmap_next) {
        if (!frame_lightmap_gu_block(tmu, R_NATIVE_LIGHTMAP_BLOCK_SIDE,
                    R_NATIVE_LIGHTMAP_BLOCK_SIDE, GR_LOD_128, GR_ASPECT_1x1) &&
                !frame_lightmap_tail_block(tmu) &&
                !frame_lightmap_compact_block(tmu, bytes))
            return 0;
        if (bytes > r_native_frame_lightmap_end - r_native_frame_lightmap_next)
            return 0;
    }
    *address = r_native_frame_lightmap_next;
    r_native_frame_lightmap_next += bytes;
    return 1;
}

static void frame_bind_lightmap(const r_native_frame_lightmap_t *lightmap)
{
    GrChipID_t tmu = r_native_frame_tmu_count >= 2U ? GR_TMU1 : GR_TMU0;
    GrTexInfo info;

    info.smallLod = info.largeLod = (GrLOD_t)lightmap->lod;
    info.aspectRatio = (GrAspectRatio_t)lightmap->aspect;
    info.format = GR_TEXFMT_INTENSITY_8;
    info.data = NULL;
    grTexSource(tmu, lightmap->address, GR_MIPMAPLEVELMASK_BOTH, &info);
    if (tmu == GR_TMU0) {
        /* Interpolate neighboring I8 light samples; the following base-texture
         * bind restores point sampling and wrap addressing for diffuse texels. */
        frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
        frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
                GR_TEXTUREFILTER_BILINEAR);
        r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    }
    r_native_frame_bound_lightmap = lightmap;
}

static uint32_t frame_lightmap_world_light_changes(void)
{
    static dlight_t previous[MAX_DLIGHTS];
    static uint32_t changed;
    unsigned i;

    if (r_native_frame_world_light_frame == r_framecount) return changed;
    changed = UINT32_MAX;
    if (r_native_frame_world_light_frame == r_framecount - 1) {
        changed = 0;
        for (i = 0; i < MAX_DLIGHTS; ++i) {
            const dlight_t *light = &cl_dlights[i];
            /* These are the inputs used by R_AddDynamicLights. */
            if (memcmp(light->origin, previous[i].origin, sizeof(light->origin)) ||
                memcmp(&light->radius, &previous[i].radius, sizeof(light->radius)) ||
                memcmp(&light->minlight, &previous[i].minlight, sizeof(light->minlight)))
                changed |= 1U << i;
        }
    }
    memcpy(previous, cl_dlights, sizeof(previous));
    r_native_frame_world_light_frame = r_framecount;
    return changed;
}

static uint32_t frame_brush_light_changes(r_native_brush_light_history_t *previous,
        const entity_t *entity)
{
    uint32_t changed = frame_lightmap_world_light_changes();

    /* A visible-list slot can change owners between frames. Use the exact
     * transform that generated the model-local light positions. */
    if (previous->frame != r_framecount - 1 || previous->entity != entity ||
            previous->model != entity->model ||
            memcmp(previous->origin, entity->origin, sizeof(previous->origin)) ||
            memcmp(previous->angles, entity->angles, sizeof(previous->angles))) {
        changed = UINT32_MAX;
        previous->entity = entity;
        previous->model = entity->model;
        VectorCopy(entity->origin, previous->origin);
        VectorCopy(entity->angles, previous->angles);
    }
    previous->frame = r_framecount;
    return changed;
}

static int frame_lightmap_upload(const msurface_t *surface,
        const texture_t *texture,
        const r_native_frame_lightmap_t **lightmap, int *uploaded,
        r_native_brush_lights_t *brush)
{
    uint32_t slot, probe, lookup_probes, light_bits = 0U, changed_lights = 0U;
    int lightadj[MAXLIGHTMAPS], ambient, fullbright, dynamic;
    int dirty, matching_light, found = 0, i, columns, rows, world_marked;
    uint32_t texture_width, texture_height;
    GrLOD_t lod;
    GrAspectRatio_t aspect;
    GrChipID_t tmu;
    uint32_t address;
    const uint8_t *grade_transfer;
    const texture_t *grade_texture;
    msurface_t brush_surface;
    const msurface_t *light_surface = surface;
    int brush_pass = brush ? brush->pass : 0;
    r_native_frame_lightmap_t *entry;
    if (r_native_frame_idle_failed || !surface || !lightmap || !uploaded || !r_native_frame_tmu_count ||
            r_native_frame_lightmap_allocation_blocked)
        return 0;
    grade_transfer = frame_world_grade_material_transfer(texture,
            &grade_texture);
    tmu = r_native_frame_tmu_count >= 2U ? GR_TMU1 : GR_TMU0;
    *uploaded = 0;
    for (i = 0; i < MAXLIGHTMAPS; ++i) {
        int style = surface->styles[i];
        lightadj[i] = style == 255 ? 0 : d_lightstylevalue[style];
    }
    ambient = r_refdef.ambientlight;
    fullbright = r_fullbright.value != 0.0f;
    world_marked = !brush && surface->dlightframe == r_framecount;
    dynamic = world_marked;
    if (brush) {
        light_bits = brush->active;
        changed_lights = brush->changed;
    } else if (world_marked) {
        light_bits = (uint32_t)surface->dlightbits;
        changed_lights = frame_lightmap_world_light_changes();
    }

    slot = frame_lightmap_hash(surface);
    for (probe = 0; probe < R_NATIVE_LIGHTMAP_CACHE_ENTRIES; ++probe) {
        entry = &r_native_frame_lightmaps[slot];
        if (entry->surface == surface) {
            found = 1;
            break;
        }
        if (!entry->surface) break;
        slot = (slot + 1U) & R_NATIVE_LIGHTMAP_CACHE_MASK;
    }
    /* Keep per-lookup counters out of the normal renderer path. */
    if (developer.value != 0.0f) {
        lookup_probes = probe < R_NATIVE_LIGHTMAP_CACHE_ENTRIES ?
                probe + 1U : R_NATIVE_LIGHTMAP_CACHE_ENTRIES;
        ++r_native_frame_lightmap_probe_lookups;
        r_native_frame_lightmap_probe_total += lookup_probes;
        if (lookup_probes > r_native_frame_lightmap_probe_max)
            r_native_frame_lightmap_probe_max = lookup_probes;
    }
    entry = &r_native_frame_lightmaps[slot];
    matching_light = (dynamic || light_bits) && found && entry->brush_pass == brush_pass &&
        entry->light_bits == light_bits &&
        (entry->frame == r_framecount ||
         (entry->frame == r_framecount - 1 && !(light_bits & changed_lights)));
    if (brush && light_bits) {
        if (matching_light) {
            dynamic = entry->dynamic;
        } else {
            brush_surface = *surface;
            brush_surface.dlightbits = light_bits;
            light_surface = &brush_surface;
            frame_prepare_brush_lights(brush);
            dynamic = R_DlightContributes(&brush_surface);
        }
    } else if (world_marked) {
        /* BSP marking uses a conservative surface extent, so some faces can
         * have marked bits but no lit discrete lightmap sample. Reuse the
         * software cache's exact contribution probe and remember a negative
         * result against this frame's marked-light snapshot. */
        if (matching_light)
            dynamic = entry->dynamic;
        else
            dynamic = R_DlightContributes(surface);
    }
    dirty = !found || entry->grade_texture != grade_texture ||
        entry->ambient != ambient ||
        entry->fullbright != fullbright || entry->dynamic != dynamic ||
        (dynamic && !matching_light) ||
        memcmp(entry->lightadj, lightadj, sizeof(lightadj)) != 0;
    if (!dirty) {
        if (brush || world_marked) {
            /* Cache a negative contribution test under the same owner/light
             * inputs, even when the static texels need no upload. */
            entry->brush_pass = brush_pass;
            entry->light_bits = light_bits;
        }
        if (brush || world_marked) entry->frame = r_framecount;
        entry->read_frame = r_framecount;
        *lightmap = entry;
        return 1;
    }
    /* BSP extents are fixed for a resident entry. Recompute the shape only
     * on upload, and reject an invalid shape before evicting the arena. */
    if (!frame_lightmap_dimensions(surface, &columns, &rows) ||
        !frame_lightmap_texture_shape(columns, rows, &texture_width,
            &texture_height, &lod, &aspect))
        return 0;
    if (probe == R_NATIVE_LIGHTMAP_CACHE_ENTRIES ||
        (!found && r_native_frame_lightmap_count >= R_NATIVE_LIGHTMAP_CACHE_LIMIT)) {
        if (!frame_texture_cache_reset(1, "lightmap-cache-limit")) return 0;
        slot = frame_lightmap_hash(surface);
        entry = &r_native_frame_lightmaps[slot];
    }
    if (brush) {
        if (light_surface == surface) {
            brush_surface = *surface;
            brush_surface.dlightbits = light_bits;
            light_surface = &brush_surface;
        }
        brush_surface.dlightframe = dynamic ? r_framecount : -1;
        if (dynamic) frame_prepare_brush_lights(brush);
    }
    frame_lightmap_build(light_surface, grade_transfer, lightadj,
            columns, rows, (int)texture_width, (int)texture_height);

    if (!found) {
        if (!frame_lightmap_address(tmu, lod, aspect, &address)) {
            if (!frame_texture_cache_reset(1,
                        "lightmap-allocation-failed")) return 0;
            slot = frame_lightmap_hash(surface);
            entry = &r_native_frame_lightmaps[slot];
            if (!frame_lightmap_address(tmu, lod, aspect, &address)) {
                /* Even an empty arena failed. Keep the remaining base
                 * draws and retry lightmaps on the next rendered frame. */
                r_native_frame_lightmap_allocation_blocked = 1;
                return 0;
            }
        }
        entry->surface = surface;
        entry->address = address;
        entry->lod = (uint8_t)lod;
        entry->aspect = (uint8_t)aspect;
        ++r_native_frame_lightmap_count;
    }
    if (found && (!r_native_frame_lightmap_update_idle_done ||
                (entry->read_frame == r_framecount && (!brush || !brush->reuse_drained)))) {
        /* A brush can reuse addresses sampled earlier this frame by another
         * instance. Each instance visits a face once, so one additional
         * drain covers all of its rewrites of those addresses. */
        if (!frame_wait_idle("lightmap-update")) return 0;
        r_native_frame_lightmap_update_idle_done = 1;
        if (brush) brush->reuse_drained = 1;
    }
    grTexDownloadMipMapLevel(tmu, entry->address, lod, lod, aspect,
            GR_TEXFMT_INTENSITY_8, GR_MIPMAPLEVELMASK_BOTH,
            r_native_frame_lightmap_pixels);
#ifdef NQ_DOS_SST1
    if (brush && (r_native_raster_trace.value == 1.0f || r_native_raster_trace.value == 2.0f) &&
            R_NativeFrameAliasTraceEnabled())
        frame_brush_lightmap_trace(surface, texture, brush, lightadj, dynamic,
                columns, rows, texture_width, texture_height, entry->address);
#endif
    memcpy(entry->lightadj, lightadj, sizeof(lightadj));
    entry->grade_texture = grade_texture;
    entry->ambient = ambient;
    entry->fullbright = fullbright;
    entry->dynamic = dynamic;
    entry->light_bits = light_bits;
    entry->frame = r_framecount;
    entry->read_frame = r_framecount;
    entry->brush_pass = brush_pass;
    *lightmap = entry;
    *uploaded = 1;
    return 1;
}

static void frame_use_textured_pipeline_mode(int lightmapped, int opaque_alias,
        int white_base, int opaque_lightmap_base)
{
    uint8_t pipeline;
    int keep_single_tmu_combiners = !lightmapped &&
            r_native_frame_tmu_count == 1U &&
            r_native_frame_texture_pipeline == 3U;
    if (opaque_alias) pipeline = 5U;
    else if (lightmapped) pipeline = opaque_lightmap_base ? R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE : 2U;
    else if (opaque_lightmap_base) pipeline = R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE;
    else pipeline = white_base ? R_NATIVE_WHITE_BASE_PIPELINE : 1U;
    if (r_native_frame_texture_pipeline == pipeline) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    /* Pipeline changes establish a conservative point-sampling baseline.
     * The BSP source binder selects bilinear filtering for diffuse surfaces;
     * alias skins also use bilinear magnification after SST-1 resampling.
     * Skip the base/lightmap toggle used for every one-TMU triangle. */
    if (opaque_alias) {
        grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
        frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
                GR_TEXTURECLAMP_CLAMP);
        frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
                GR_TEXTUREFILTER_BILINEAR);
    } else if (r_native_frame_texture_pipeline != 1U &&
        r_native_frame_texture_pipeline != 2U &&
        r_native_frame_texture_pipeline != 3U &&
        r_native_frame_texture_pipeline != R_NATIVE_WHITE_BASE_PIPELINE &&
        r_native_frame_texture_pipeline != R_NATIVE_OPAQUE_DUAL_LIGHTMAP_PIPELINE &&
        r_native_frame_texture_pipeline != R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE) {
        grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);
        frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
                GR_TEXTUREFILTER_POINT_SAMPLED);
    }
    /* Opaque world faces resolve equal depth in the same draw order, including
     * fullbright/no-lightdata views. The two-pass base must acquire that depth
     * before applying its lightmap; alias spans also overwrite depth ties. */
    grDepthBufferFunction(opaque_alias || opaque_lightmap_base ? GR_CMP_GEQUAL : GR_CMP_GREATER);
    grDepthMask(FXTRUE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    if (lightmapped) {
        guTexCombineFunction(GR_TMU1, GR_TEXTURECOMBINE_DECAL);
        grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_SCALE_OTHER,
                GR_COMBINE_FACTOR_LOCAL, GR_COMBINE_FUNCTION_LOCAL,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    } else {
        if (r_native_frame_tmu_count >= 2U)
            grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                    GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                    GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
        if (!keep_single_tmu_combiners)
            guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
        /* A one-TMU lightmapped face applies all lighting in the second
         * pass. Both passes can use the texture color directly. */
        if (!white_base || !keep_single_tmu_combiners)
            grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER,
                    white_base ? GR_COMBINE_FACTOR_ONE : GR_COMBINE_FACTOR_LOCAL,
                    white_base ? GR_COMBINE_LOCAL_NONE : GR_COMBINE_LOCAL_ITERATED,
                    GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    }
    if (!keep_single_tmu_combiners)
        grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    if (opaque_alias || pipeline == R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE) {
        /* The opaque one-TMU base uses P8 or RGB565. Its I8 lightmap
         * leaves alpha testing disabled on the return to the base pass. */
        if (r_native_frame_texture_pipeline != 3U)
            grAlphaTestFunction(GR_CMP_ALWAYS);
    } else {
        grAlphaTestReferenceValue(0);
        grAlphaTestFunction(GR_CMP_GREATER);
    }
    r_native_frame_texture_pipeline = pipeline;
}

void frame_use_textured_pipeline(int lightmapped)
{
    frame_use_textured_pipeline_mode(lightmapped, 0, 0, 0);
}

static void frame_use_masked_light_pipeline(void)
{
    if (r_native_frame_texture_pipeline == R_NATIVE_MASKED_LIGHT_PIPELINE) return;
    frame_use_textured_pipeline(0);
    grTexDownloadTable(GR_TMU0, GR_TEXTABLE_PALETTE, &r_native_frame_masked_palette);
    grConstantColorValue(0x00ffffffU);
    grAlphaControlsITRGBLighting(FXTRUE);
    r_native_frame_texture_pipeline = R_NATIVE_MASKED_LIGHT_PIPELINE;
}

/* Draw only opaque palette indices 224..255 over the already-lit base pass.
 * Equal depth keeps the mask aligned without a second depth write. ARGB1555
 * and AP88 use texture alpha. Separate P8 masks use framebuffer chromakey. */
void frame_use_fullbright_pipeline(int paletted, int packed)
{
    uint8_t pipeline = packed ? 9U : (paletted ? 8U : 7U);
    if (r_native_frame_texture_pipeline == pipeline) return;
    grDepthBufferFunction(GR_CMP_EQUAL);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    if (r_native_frame_tmu_count >= 2U)
        grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaTestReferenceValue(packed ? 127U : 0U);
    if (paletted) {
        grChromakeyMode(GR_CHROMAKEY_ENABLE);
        grAlphaTestFunction(GR_CMP_ALWAYS);
    } else {
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
        grAlphaTestFunction(GR_CMP_GREATER);
    }
    r_native_frame_texture_pipeline = pipeline;
}

static void frame_use_sky_pipeline(void)
{
    if (r_native_frame_texture_pipeline == 6U) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    grDepthBufferFunction(GR_CMP_GREATER);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    if (r_native_frame_tmu_count >= 2U)
        grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_LOCAL,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    r_native_frame_texture_pipeline = 6U;
}

static void frame_use_single_tmu_lightmap_pipeline(void)
{
    int white_base = r_native_frame_texture_pipeline == R_NATIVE_WHITE_BASE_PIPELINE ||
            r_native_frame_texture_pipeline == R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE;
    int keep_single_tmu_combiners = r_native_frame_tmu_count == 1U &&
            (r_native_frame_texture_pipeline == 1U || white_base);
    if (r_native_frame_texture_pipeline == 3U) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    grDepthBufferFunction(GR_CMP_EQUAL);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_DST_COLOR, GR_BLEND_ZERO,
            GR_BLEND_ZERO, GR_BLEND_ONE);
    /* The one-TMU base pass uses the same TMU and alpha combiners.
     * Both Glide texture binding APIs retain those combine settings. */
    if (!keep_single_tmu_combiners)
        guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    if (!white_base)
        grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    if (!keep_single_tmu_combiners)
        grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    if (r_native_frame_texture_pipeline != R_NATIVE_OPAQUE_LIGHTMAP_BASE_PIPELINE)
        grAlphaTestFunction(GR_CMP_ALWAYS);
    r_native_frame_texture_pipeline = 3U;
}

void frame_use_flat_pipeline(int particles)
{
    unsigned int pipeline = particles ? R_NATIVE_PARTICLE_PIPELINE : 0U;
    if (r_native_frame_texture_pipeline == pipeline) return;
    if (r_native_frame_texture_pipeline == 8U)
        grChromakeyMode(GR_CHROMAKEY_DISABLE);
    /* Quake's particle spans overwrite pixels at equal depth. */
    grDepthBufferFunction(particles ? GR_CMP_GEQUAL : GR_CMP_GREATER);
    grDepthMask(FXTRUE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    r_native_frame_texture_pipeline = pipeline;
}

float frame_glide_uv_scale(uint32_t side)
{
    return 256.0f / (float)side;
}

void frame_submit_triangle(const GrVertex *a, const GrVertex *b,
        const GrVertex *c)
{
    /* A timed-out resource drain invalidates the frame. Do not enqueue more
     * geometry while the caller unwinds to the lifecycle quarantine path. */
    if (r_native_frame_idle_failed) return;
    grDrawTriangle(a, b, c);
#ifdef NQ_DOS_SST1
    if (RNB_LastError()) {
        /* Report the first observed provider fault before quarantine clears
         * ownership. Normal rendering does not evaluate these diagnostics. */
        r_native_frame_idle_failed = 1;
        Con_DPrintf("NQSST_ERROR stage=triangle frame=%d code=%d texture=%lu lightmap=%p\n",
                r_framecount, RNB_LastError(),
                (unsigned long)r_native_frame_bound_texture,
                (void *)r_native_frame_bound_lightmap);
        if (a && b && c) {
            const GrVertex *vertices[3];
            unsigned i;
            vertices[0] = a; vertices[1] = b; vertices[2] = c;
            for (i = 0; i < 3; ++i)
                Con_DPrintf("NQSST_VERTEX index=%u xy=(%.9g,%.9g) rgba=(%.9g,%.9g,%.9g,%.9g) zw=(%.9g,%.9g) st=(%.9g,%.9g)\n",
                        i, vertices[i]->x, vertices[i]->y,
                        vertices[i]->r, vertices[i]->g, vertices[i]->b, vertices[i]->a,
                        vertices[i]->ooz, vertices[i]->oow,
                        vertices[i]->tmuvtx[0].sow, vertices[i]->tmuvtx[0].tow);
        }
    }
#endif
}

#ifdef PROFILE486
static void frame_submit_triangle_profiled(const GrVertex *a, const GrVertex *b,
        const GrVertex *c)
{
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TRIANGLE_SUBMIT);
    frame_submit_triangle(a, b, c);
    BENCH486_PROFILE_LEAVE ();
}
#else
#define frame_submit_triangle_profiled frame_submit_triangle
#endif

/* Compose the BSP face's masked sky at Quake's integer phase. The left half
 * scrolls over the stationary right half, and index zero reveals the latter.
 * The software renderer's shared sky buffer can belong to a different
 * texture or contain a previous world's composite at the same phase. */
static int frame_sky_texture_upload(const texture_t *texture,
        GrMipMapId_t *mipmap, int *uploaded)
{
    const byte *source;
    uint16_t colors[256];
    GrMipMapId_t handle;
    uint32_t generation, palette_hash;
    unsigned phase;
    unsigned x, y;
    if (uploaded) *uploaded = 0;
    if (r_native_frame_idle_failed || !mipmap || !host_basepal || !texture ||
        texture->width != 256U || texture->height != 128U ||
        texture->offsets[0] < sizeof(*texture) ||
        texture->offsets[0] > sizeof(*texture) + (256U * 128U * 21U / 64U) ||
        r_native_frame_sky_allocation_blocked) return 0;

    generation = r_native_frame_arena_generation;
    phase = (unsigned)(int)(skytime * skyspeed) & 127U;
    /* A map can contain many sky source triangles. Fingerprint the palette
     * once per rendered frame, not once per source triangle callback. */
    if (r_native_frame_sky_hash_frame != r_framecount ||
        r_native_frame_sky_hash_palette != host_basepal) {
        r_native_frame_sky_hash_value = frame_overlay_palette_hash(host_basepal);
        r_native_frame_sky_hash_frame = r_framecount;
        r_native_frame_sky_hash_palette = host_basepal;
    }
    palette_hash = r_native_frame_sky_hash_value;
    if (r_native_frame_sky_mipmap != GR_NULL_MIPMAP_HANDLE &&
        r_native_frame_sky_generation == generation &&
        r_native_frame_sky_phase == phase &&
        r_native_frame_sky_palette_hash == palette_hash &&
        r_native_frame_sky_source == texture) {
        *mipmap = r_native_frame_sky_mipmap;
        return 1;
    }

    handle = r_native_frame_sky_mipmap;
    if (handle == GR_NULL_MIPMAP_HANDLE ||
        r_native_frame_sky_generation != generation) {
        handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_SKY,
                GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, 128, 128,
                GR_TEXFMT_RGB_565, GR_MIPMAP_DISABLE,
                GR_LOD_128, GR_LOD_128, GR_ASPECT_1x1,
                GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                GR_TEXTUREFILTER_POINT_SAMPLED,
                GR_TEXTUREFILTER_POINT_SAMPLED, 0.0f, FXFALSE);
        if (handle == GR_NULL_MIPMAP_HANDLE) {
            if (!frame_texture_cache_reset(1, "sky-allocation-failed"))
                return 0;
            generation = r_native_frame_arena_generation;
            handle = frame_texture_allocate(R_NATIVE_TEXTURE_CLASS_SKY,
                    GR_TMU0, GR_MIPMAPLEVELMASK_BOTH, 128, 128,
                    GR_TEXFMT_RGB_565, GR_MIPMAP_DISABLE,
                    GR_LOD_128, GR_LOD_128, GR_ASPECT_1x1,
                    GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP,
                    GR_TEXTUREFILTER_POINT_SAMPLED,
                    GR_TEXTUREFILTER_POINT_SAMPLED, 0.0f, FXFALSE);
        }
        if (handle == GR_NULL_MIPMAP_HANDLE) {
            /* Every sky uses the same reservation. An empty-arena failure
             * cannot be repaired by draining again for another triangle. */
            r_native_frame_sky_allocation_blocked = 1;
            return 0;
        }
        r_native_frame_sky_mipmap = handle;
        r_native_frame_sky_generation = generation;
        r_native_frame_sky_used = 0;
    } else if (r_native_frame_sky_used) {
        /* Retire queued samples before overwriting the resident composite. */
        if (!frame_wait_idle("sky-composite-reuse")) return 0;
        r_native_frame_sky_used = 0;
    }

    for (x = 0; x < 256U; ++x) {
        const byte *rgb = host_basepal + x * 3U;
        colors[x] = (uint16_t)(((rgb[0] >> 3) << 11) |
                ((rgb[1] >> 2) << 5) | (rgb[2] >> 3));
    }
    source = (const byte *)texture + texture->offsets[0];
    for (y = 0; y < 128U; ++y) {
        const byte *foreground = source + ((y + phase) & 127U) * 256U;
        const byte *background = source + y * 256U + 128U;
        uint16_t *destination = r_native_frame_sky_pixels + y * 128U;
        for (x = 0; x < 128U; ++x) {
            unsigned index = foreground[(x + phase) & 127U];
            destination[x] = colors[index ? index : background[x]];
        }
    }
    guTexDownloadMipMap(handle, r_native_frame_sky_pixels, NULL);
    r_native_frame_sky_mipmap = handle;
    r_native_frame_sky_generation = r_native_frame_arena_generation;
    r_native_frame_sky_phase = phase;
    r_native_frame_sky_palette_hash = palette_hash;
    r_native_frame_sky_source = texture;
    *mipmap = handle;
    if (uploaded) *uploaded = 1;
    return 1;
}

/* Alias skins are shaded by an interpolated scalar at each vertex. Keep the
 * scalar transfer fitted to the sampled diffuse texels for this skin; Quake's
 * fullbright indices are drawn in a separate unshaded pass. */
/* Player color translations live in writable per-client colormap arrays.
 * Hash each distinct array once per frame so a grade-only change cannot reuse
 * a stale per-skin fit when its bright-row texture happens to be unchanged. */
/* Recycle only a base whose mask, if any, lives in the same span. The caller
 * drains queued users before overwriting it. Normal tail recycling preserves
 * the eight-frame idle window; a viewmodel allocation that cannot otherwise
 * fit may opt into a recent span after the same drain. The Gu handle still
 * owns the original reservation. */
void frame_use_alias_pipeline(void)
{
    frame_use_textured_pipeline_mode(0, 1, 0, 0);
}


static int frame_palette_shift_compose(uint8_t rgb[3], uint8_t *alpha)
{
    /* Fold Quake's ordered 8-bit shift stages into one Q16 affine transform.
     * The final weight is quantized to Glide's A/255 vertex-alpha scale; this
     * avoids multiple full-screen fills while allowing small rounding error
     * from Quake's per-stage integer shifts and SST-1 RGB565 scanout. */
    uint32_t remaining = 65536U;
    uint32_t offset[3] = { 0U, 0U, 0U };
    uint32_t alpha_q16, alpha_byte, alpha_denominator;
    unsigned shift, channel;

    for (shift = 0; shift < NUM_CSHIFTS; ++shift) {
        const cshift_t *cshift = &cl.cshifts[shift];
        int percent = cshift->percent;
        uint32_t inverse;
        if (percent <= 0) continue;
        if (percent > 256) percent = 256;
        inverse = 256U - (uint32_t)percent;
        remaining = (remaining * inverse) >> 8;
        for (channel = 0; channel < 3U; ++channel) {
            int destination = cshift->destcolor[channel];
            if (destination < 0) destination = 0;
            if (destination > 255) destination = 255;
            offset[channel] = ((offset[channel] * inverse) >> 8) +
                    (uint32_t)destination * (uint32_t)percent * 256U;
        }
    }

    alpha_q16 = 65536U - remaining;
    /* GR_BLEND_SRC_ALPHA uses A/255. Quantize the combined Q16 weight to the
     * nearest representable vertex alpha, rather than treating 255 as 256. */
    alpha_byte = (alpha_q16 * 255U + 32768U) >> 16;
    if (!alpha_byte) return 0;
    if (alpha_byte > 255U) alpha_byte = 255U;
    alpha_denominator = alpha_byte * 65536U;
    for (channel = 0; channel < 3U; ++channel) {
        uint32_t value = (offset[channel] * 255U +
                (alpha_denominator >> 1)) / alpha_denominator;
        if (value > 255U) value = 255U;
        rgb[channel] = (uint8_t)value;
    }
    *alpha = (uint8_t)alpha_byte;
    return 1;
}

static uint16_t frame_texture_oracle_pack565(unsigned red, unsigned green,
        unsigned blue)
{
    unsigned red5 = (red * 31U + 127U) / 255U;
    unsigned green6 = (green * 63U + 127U) / 255U;
    unsigned blue5 = (blue * 31U + 127U) / 255U;
    return (uint16_t)((red5 << 11) | (green6 << 5) | blue5);
}

static uint16_t frame_texture_oracle_composite565(uint16_t base, unsigned i8)
{
    unsigned red5 = (base >> 11) & 31U;
    unsigned green6 = (base >> 5) & 63U;
    unsigned blue5 = base & 31U;
    unsigned red = (red5 * 255U) / 31U;
    unsigned green = (green6 * 255U) / 63U;
    unsigned blue = (blue5 * 255U) / 31U;
    red = (red * i8 + 127U) / 255U;
    green = (green * i8 + 127U) / 255U;
    blue = (blue * i8 + 127U) / 255U;
    return frame_texture_oracle_pack565(red, green, blue);
}

static void frame_texture_oracle_vertex(GrVertex *vertex, float x, float y,
        float s, float t)
{
    memset(vertex, 0, sizeof(*vertex));
    vertex->x = x;
    vertex->y = y;
    vertex->r = 255.0f;
    vertex->g = 255.0f;
    vertex->b = 255.0f;
    vertex->a = 255.0f;
    vertex->oow = 1.0f;
    vertex->ooz = 65535.0f;
    vertex->tmuvtx[0].sow = s;
    vertex->tmuvtx[0].tow = t;
    vertex->tmuvtx[0].oow = 1.0f;
}

static int frame_texture_oracle_repeat_contrast(uint16_t first, uint16_t edge)
{
    int red_delta = (int)((first >> 11) & 31U) - (int)((edge >> 11) & 31U);
    int green_delta = (int)((first >> 5) & 63U) - (int)((edge >> 5) & 63U);
    int blue_delta = (int)(first & 31U) - (int)(edge & 31U);
    if (red_delta < 0) red_delta = -red_delta;
    if (green_delta < 0) green_delta = -green_delta;
    if (blue_delta < 0) blue_delta = -blue_delta;
    /* Leave disjoint one-code capture tolerances for the wrap and clamp
     * outcomes on each RGB565 channel. */
    return red_delta > 2 || green_delta > 2 || blue_delta > 2;
}

static int frame_texture_oracle_sample_matches(uint16_t expected,
        uint16_t actual)
{
    int red_delta = (int)((expected >> 11) & 31U) -
            (int)((actual >> 11) & 31U);
    int green_delta = (int)((expected >> 5) & 63U) -
            (int)((actual >> 5) & 63U);
    int blue_delta = (int)(expected & 31U) - (int)(actual & 31U);
    if (red_delta < 0) red_delta = -red_delta;
    if (green_delta < 0) green_delta = -green_delta;
    if (blue_delta < 0) blue_delta = -blue_delta;
    return red_delta <= 1 && green_delta <= 1 && blue_delta <= 1;
}

/* A fullbright-mask upload reuses the texture staging buffer. Rebuild the
 * canonical diffuse RGB565 reference after production uploads, immediately
 * before the repeat-edge oracle inspects it. */
static int frame_texture_oracle_prepare_base_reference(const texture_t *texture,
        const r_native_world_texture_view_t *view)
{
    uint32_t storage_bytes;
    GrLOD_t small_lod, large_lod;
    GrAspectRatio_t aspect;
    GrTextureFormat_t format;
    if (!frame_texture_shape(texture, view, &storage_bytes, &small_lod,
                &large_lod, &aspect, &format) || format != GR_TEXFMT_RGB_565)
        return 0;
    return R_NativeTexturePrepare(texture, storage_bytes,
            &r_native_frame_palette, &r_native_frame_texture_workspace,
            r_native_frame_texture_pixels,
            sizeof(r_native_frame_texture_pixels)) == NQ_TEX_OK;
}

static int frame_texture_oracle_nearest_choice_matches(
        const uint16_t *expected, unsigned lower_lod, unsigned upper_lod,
        uint16_t actual)
{
    if (!expected || lower_lod > 3U || upper_lod > 3U ||
        lower_lod > upper_lod)
        return 0;
    return frame_texture_oracle_sample_matches(expected[lower_lod], actual) ||
            (upper_lod != lower_lod &&
             frame_texture_oracle_sample_matches(expected[upper_lod], actual));
}

static uint16_t frame_texture_oracle_1555_to_565(uint16_t packed)
{
    unsigned red5 = (packed >> 10) & 31U;
    unsigned green5 = (packed >> 5) & 31U;
    unsigned blue5 = packed & 31U;
    unsigned green6 = (green5 << 1) | (green5 >> 4);
    return (uint16_t)((red5 << 11) | (green6 << 5) | blue5);
}

static int frame_texture_oracle_repeat_samples(const uint8_t *pixels,
        uint32_t byte_count, uint32_t width, uint32_t height,
        uint32_t *s_row, uint16_t *s_origin, uint16_t *s_edge,
        uint32_t *t_column, uint16_t *t_origin, uint16_t *t_edge)
{
    uint32_t x, y, first_offset, edge_offset;
    int found_s = 0, found_t = 0;
    if (!pixels || !width || !height || !s_row || !s_origin || !s_edge ||
            !t_column || !t_origin || !t_edge || width > UINT32_MAX / height ||
            width * height > byte_count / 2U)
        return 0;
    for (y = 0; y < height; ++y) {
        first_offset = y * width * 2U;
        edge_offset = (y * width + width - 1U) * 2U;
        *s_origin = (uint16_t)((uint16_t)pixels[first_offset] |
                ((uint16_t)pixels[first_offset + 1U] << 8));
        *s_edge = (uint16_t)((uint16_t)pixels[edge_offset] |
                ((uint16_t)pixels[edge_offset + 1U] << 8));
        if (frame_texture_oracle_repeat_contrast(*s_origin, *s_edge)) {
            *s_row = y;
            found_s = 1;
            break;
        }
    }
    for (x = 0; x < width; ++x) {
        first_offset = x * 2U;
        edge_offset = ((height - 1U) * width + x) * 2U;
        *t_origin = (uint16_t)((uint16_t)pixels[first_offset] |
                ((uint16_t)pixels[first_offset + 1U] << 8));
        *t_edge = (uint16_t)((uint16_t)pixels[edge_offset] |
                ((uint16_t)pixels[edge_offset + 1U] << 8));
        if (frame_texture_oracle_repeat_contrast(*t_origin, *t_edge)) {
            *t_column = x;
            found_t = 1;
            break;
        }
    }
    return found_s && found_t;
}

/* Split the rectangle so its sample point is not on a shared triangle edge. */
static void frame_texture_oracle_patch_at(int x, int top, float s, float t,
        float s1, float t1)
{
    GrVertex vertex[5];
    unsigned i;
    frame_texture_oracle_vertex(&vertex[0], (float)x, (float)top, s, t);
    frame_texture_oracle_vertex(&vertex[1], (float)(x + 8), (float)top, s, t);
    frame_texture_oracle_vertex(&vertex[2], (float)(x + 32), (float)top, s, t);
    frame_texture_oracle_vertex(&vertex[3], (float)(x + 32), (float)(top + 32), s, t);
    frame_texture_oracle_vertex(&vertex[4], (float)x, (float)(top + 32), s, t);
    for (i = 0; i < 5U; ++i) {
        vertex[i].tmuvtx[1].sow = s1;
        vertex[i].tmuvtx[1].tow = t1;
        vertex[i].tmuvtx[1].oow = 1.0f;
    }
    frame_submit_triangle(&vertex[0], &vertex[1], &vertex[4]);
    frame_submit_triangle(&vertex[1], &vertex[2], &vertex[3]);
    frame_submit_triangle(&vertex[1], &vertex[3], &vertex[4]);
}

static void frame_texture_oracle_patch(int x, float s, float t, float s1, float t1)
{
    frame_texture_oracle_patch_at(x, 8, s, t, s1, t1);
}

static void frame_texture_oracle_draw_texture(GrMipMapId_t mipmap,
        const r_native_frame_lightmap_t *lightmap, int x, float s, float t,
        int write_depth)
{
    r_native_frame_texture_pipeline = 255U;
    frame_use_textured_pipeline(0);
    if (lightmap) {
        frame_bind_lightmap(lightmap);
    } else {
        frame_world_texture_source(mipmap, 0);
        r_native_frame_bound_texture = mipmap;
    }
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
            GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(write_depth ? FXTRUE : FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    frame_texture_oracle_patch(x, s, t, 0.0f, 0.0f);
}

/* Deliberately leave TMU0 clamped and bilinear after a lightmap bind, then
 * restore the ordinary BSP texture through the production world binder. The
 * paired first/period samples prove that both sampler axes wrap to texel zero
 * and that the binder restores point filtering. */
static void frame_texture_oracle_draw_repeat(GrMipMapId_t mipmap,
        const r_native_frame_lightmap_t *lightmap, float s_period,
        float s_row, float t_column, float t_period)
{
    r_native_frame_texture_pipeline = 255U;
    frame_use_textured_pipeline(0);
    frame_bind_lightmap(lightmap);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_BILINEAR,
            GR_TEXTUREFILTER_BILINEAR);
    frame_world_texture_source(mipmap, 0);
    r_native_frame_bound_texture = mipmap;
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    frame_texture_oracle_patch_at(0, 48, 0.0f, s_row, 0.0f, 0.0f);
    frame_texture_oracle_patch_at(40, 48, s_period, s_row, 0.0f, 0.0f);
    frame_texture_oracle_patch_at(80, 48, t_column, 0.0f, 0.0f, 0.0f);
    frame_texture_oracle_patch_at(120, 48, t_column, t_period, 0.0f, 0.0f);
}

static void frame_texture_oracle_draw_dual(GrMipMapId_t base_mipmap,
        const r_native_frame_lightmap_t *lightmap, int x, float s, float t,
        float light_s, float light_t, int composite)
{
    r_native_frame_texture_pipeline = 255U;
    frame_use_textured_pipeline_mode(1, 0, 0, 1);
    frame_world_texture_source(base_mipmap, 0);
    frame_bind_lightmap(lightmap);
    if (!composite)
        guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_OTHER);
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    frame_texture_oracle_patch(x, s, t, light_s, light_t);
}

static void frame_texture_oracle_mip_patch(int x, int y, float texel_footprint,
        int vary_t)
{
    GrVertex vertex[4];
    float span = 32.0f * texel_footprint;
    float right_s = vary_t ? 0.0f : span;
    float bottom_t = vary_t ? span : 0.0f;
    frame_texture_oracle_vertex(&vertex[0], (float)x, (float)y, 0.0f, 0.0f);
    frame_texture_oracle_vertex(&vertex[1], (float)(x + 32), (float)y,
            right_s, 0.0f);
    frame_texture_oracle_vertex(&vertex[2], (float)(x + 32), (float)(y + 32),
            right_s, bottom_t);
    frame_texture_oracle_vertex(&vertex[3], (float)x, (float)(y + 32),
            0.0f, bottom_t);
    frame_submit_triangle(&vertex[0], &vertex[1], &vertex[2]);
    frame_submit_triangle(&vertex[0], &vertex[2], &vertex[3]);
}

static void frame_texture_oracle_green_patch(int x, int y)
{
    GrVertex vertex[4];
    unsigned i;
    frame_use_flat_pipeline(0);
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaTestFunction(GR_CMP_ALWAYS);
    frame_texture_oracle_vertex(&vertex[0], (float)x, (float)y, 0.0f, 0.0f);
    frame_texture_oracle_vertex(&vertex[1], (float)(x + 32), (float)y,
            0.0f, 0.0f);
    frame_texture_oracle_vertex(&vertex[2], (float)(x + 32), (float)(y + 32),
            0.0f, 0.0f);
    frame_texture_oracle_vertex(&vertex[3], (float)x, (float)(y + 32),
            0.0f, 0.0f);
    for (i = 0U; i < 4U; ++i) {
        vertex[i].r = 0.0f;
        vertex[i].g = 255.0f;
        vertex[i].b = 0.0f;
    }
    frame_submit_triangle(&vertex[0], &vertex[1], &vertex[2]);
    frame_submit_triangle(&vertex[0], &vertex[2], &vertex[3]);
}

/* Exercise nearest-LOD selection through the same CPU preparation, allocator,
 * Glide upload, sampler binder, and triangle submission used by world faces.
 * A diagnostic-only indexed texture has one distinct color per Quake mip. */
static int frame_texture_oracle_mip_probe_shape(uint32_t width,
        uint32_t height, int patch_y, int vary_t, const char *aspect_name,
        GrTextureFormat_t format)
{
    enum { mip_sample_count = 9U };
    static const float mip_footprint[mip_sample_count] = {
        1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f, 16.0f
    };
    static const byte mip_lower_lod[mip_sample_count] = {
        0U, 0U, 1U, 1U, 2U, 2U, 3U, 3U, 3U
    };
    static const byte mip_upper_lod[mip_sample_count] = {
        0U, 1U, 1U, 2U, 2U, 3U, 3U, 3U, 3U
    };
    static const byte rgb565_mip_indices[4] = {0U, 85U, 170U, 255U};
    static const byte argb1555_mip_indices[4] = {0U, 85U, 170U, 255U};
    const byte *mip_indices;
    uint32_t mip_widths[4], mip_heights[4], smaller, larger;
    texture_t *texture;
    msurface_t surface;
    GrMipMapId_t mipmap;
    GrLfbInfo_t info;
    const uint16_t *lfb;
    uint16_t expected[4], expected_565[4], actual[mip_sample_count];
    uint32_t mip_data_bytes, storage_bytes, source_offset, mip_offset;
    uint32_t level, texels;
    uint32_t stride_words, sample_x, sample_y;
    int indexed_palette_last, p8_fullbright_supported, mark, locked;
    int cache_reset, passed, failed_level;
    float saved_fullbright;
    uint16_t clear_color;

    smaller = width < height ? width : height;
    larger = width > height ? width : height;
    if ((format != GR_TEXFMT_RGB_565 && format != GR_TEXFMT_ARGB_1555) ||
        smaller < 4U || larger < 32U || larger > 256U ||
        (width & (width - 1U)) || (height & (height - 1U)) ||
        larger / smaller > 8U) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=shape\n",
                aspect_name ? aspect_name : "unknown");
        return 0;
    }
    mip_indices = format == GR_TEXFMT_ARGB_1555 ?
            argb1555_mip_indices : rgb565_mip_indices;
    clear_color = format == GR_TEXFMT_ARGB_1555 ? 0x07e0U : 0U;
    mip_data_bytes = 0U;
    for (level = 0U; level < 4U; ++level) {
        mip_widths[level] = width >> level;
        mip_heights[level] = height >> level;
        if (!mip_widths[level] || !mip_heights[level]) {
            Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=layout\n",
                    aspect_name ? aspect_name : "unknown");
            return 0;
        }
        texels = mip_widths[level] * mip_heights[level];
        if (mip_data_bytes > UINT32_MAX - texels) {
            Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=overflow\n",
                    aspect_name ? aspect_name : "unknown");
            return 0;
        }
        mip_data_bytes += texels;
    }
    mark = Hunk_HighMark();
    storage_bytes = (uint32_t)sizeof(*texture) + mip_data_bytes;
    texture = (texture_t *)Hunk_HighAllocName((int)storage_bytes,
            "texturemip");
    if (!texture) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=ram\n",
                aspect_name ? aspect_name : "unknown");
        return 0;
    }
    memset(texture, 0, storage_bytes);
    memcpy(texture->name, "nq-mip-oracle", sizeof("nq-mip-oracle"));
    if (format == GR_TEXFMT_ARGB_1555)
        texture->name[0] = '{';
    texture->width = width;
    texture->height = height;
    source_offset = 0U;
    for (level = 0U; level < 4U; ++level) {
        texels = mip_widths[level] * mip_heights[level];
        texture->offsets[level] = (uint32_t)sizeof(*texture) + source_offset;
        memset((byte *)texture + texture->offsets[level], mip_indices[level],
                texels);
        source_offset += texels;
    }
    if (source_offset != mip_data_bytes) {
        Hunk_FreeToHighMark(mark);
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=layout\n",
                aspect_name ? aspect_name : "unknown");
        return 0;
    }

    memset(&surface, 0, sizeof(surface));
    indexed_palette_last = r_native_frame_world_indexed_palette_last;
    p8_fullbright_supported = r_native_frame_p8_fullbright_supported;
    saved_fullbright = r_fullbright.value;
    locked = 0;
    cache_reset = 0;
    passed = 0;
    failed_level = -1;
    if (!frame_texture_cache_reset(1, "texture-mip-oracle-start")) {
        Hunk_FreeToHighMark(mark);
        return 0;
    }
    cache_reset = 1;
    /* Keep the mip colors independent of indexed-palette and fullbright
     * shortcuts, then exercise the selected production RGB565 or ARGB1555
     * world-texture conversion branch. */
    r_native_frame_world_indexed_palette_last = 0;
    r_fullbright.value = 0.0f;
    if (format == GR_TEXFMT_ARGB_1555)
        r_native_frame_p8_fullbright_supported = 0;
    if (!frame_texture_upload(texture, &surface, &mipmap, NULL, NULL, 0)) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=upload\n",
                aspect_name ? aspect_name : "unknown");
        goto cleanup;
    }
    r_native_frame_world_indexed_palette_last = indexed_palette_last;

    mip_offset = 0U;
    for (level = 0U; level < 4U; ++level) {
        expected[level] = (uint16_t)((uint16_t)r_native_frame_texture_pixels[
                mip_offset] | ((uint16_t)r_native_frame_texture_pixels[
                mip_offset + 1U] << 8));
        if (format == GR_TEXFMT_ARGB_1555) {
            if ((level < 3U && !(expected[level] & 0x8000U)) ||
                (level == 3U && expected[level] != 0U)) {
                Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=alpha-map\n",
                        aspect_name ? aspect_name : "unknown");
                goto cleanup;
            }
            expected_565[level] = (expected[level] & 0x8000U) ?
                    frame_texture_oracle_1555_to_565(expected[level]) :
                    clear_color;
        } else {
            expected_565[level] = expected[level];
        }
        mip_offset += mip_widths[level] * mip_heights[level] * 2U;
    }
    for (level = 0U; level < 4U; ++level) {
        uint32_t other;
        for (other = level + 1U; other < 4U; ++other) {
            if (!frame_texture_oracle_repeat_contrast(expected_565[level],
                        expected_565[other])) {
                Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=palette\n",
                        aspect_name ? aspect_name : "unknown");
                goto cleanup;
            }
        }
    }

    grCullMode(GR_CULL_DISABLE);
    if (format == GR_TEXFMT_ARGB_1555) {
        for (level = 0U; level < mip_sample_count; ++level)
            frame_texture_oracle_green_patch(8 + (int)level * 40, patch_y);
        r_native_frame_texture_pipeline = 255U;
    }
    frame_use_textured_pipeline(0);
    frame_world_texture_source(mipmap, 0);
    r_native_frame_bound_texture = mipmap;
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);
    frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
    frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
            GR_TEXTUREFILTER_POINT_SAMPLED);
    grTexLodBiasValue(GR_TMU0, 0.0f);
    frame_tmu0_lod_bias_set(0.0f);
    grDepthBufferFunction(GR_CMP_ALWAYS);
    grDepthMask(FXFALSE);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    grAlphaTestReferenceValue(0U);
    grAlphaTestFunction(format == GR_TEXFMT_ARGB_1555 ?
            GR_CMP_GREATER : GR_CMP_ALWAYS);
    for (level = 0U; level < mip_sample_count; ++level)
        frame_texture_oracle_mip_patch(8 + (int)level * 40, patch_y,
                mip_footprint[level], vary_t);

    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (!grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER,
                GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info)) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=lfb-lock\n",
                aspect_name ? aspect_name : "unknown");
        goto cleanup;
    }
    locked = 1;
    if (!info.lfbPtr || info.strideInBytes < 640U * 2U) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=lfb-layout\n",
                aspect_name ? aspect_name : "unknown");
        goto cleanup;
    }
    lfb = (const uint16_t *)info.lfbPtr;
    stride_words = (uint32_t)info.strideInBytes / 2U;
    for (level = 0U; level < mip_sample_count; ++level) {
        sample_x = 24U + level * 40U;
        sample_y = (uint32_t)patch_y + 16U;
        actual[level] = lfb[sample_y * stride_words + sample_x];
        if (!frame_texture_oracle_nearest_choice_matches(expected_565,
                    mip_lower_lod[level], mip_upper_lod[level], actual[level])) {
            failed_level = (int)level;
            break;
        }
    }
    if (!grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER)) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=lfb-unlock\n",
                aspect_name ? aspect_name : "unknown");
        goto cleanup;
    }
    locked = 0;
    if (failed_level >= 0) {
        Con_Printf("Glide: TEXTURE_MIP_ORACLE aspect=%s status=FAIL stage=sample index=%d\n",
                aspect_name ? aspect_name : "unknown", failed_level);
        goto cleanup;
    }
    passed = 1;
    Con_DPrintf("Glide: TEXTURE_MIP_ORACLE aspect=%s format=%s status=PASS footprints=1,1.5,2,3,4,6,8,12,16 actual=%04lx,%04lx,%04lx,%04lx,%04lx,%04lx,%04lx,%04lx,%04lx points=24,%d;64,%d;104,%d;144,%d;184,%d;224,%d;264,%d;304,%d;344,%d\n",
            aspect_name ? aspect_name : "unknown",
            format == GR_TEXFMT_ARGB_1555 ? "ARGB1555" : "RGB565",
            (unsigned long)actual[0], (unsigned long)actual[1],
            (unsigned long)actual[2], (unsigned long)actual[3],
            (unsigned long)actual[4], (unsigned long)actual[5],
            (unsigned long)actual[6], (unsigned long)actual[7],
            (unsigned long)actual[8],
            patch_y + 16, patch_y + 16, patch_y + 16, patch_y + 16,
            patch_y + 16, patch_y + 16, patch_y + 16, patch_y + 16,
            patch_y + 16);

cleanup:
    if (locked)
        (void)grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER);
    r_native_frame_world_indexed_palette_last = indexed_palette_last;
    r_native_frame_p8_fullbright_supported = p8_fullbright_supported;
    r_fullbright.value = saved_fullbright;
    if (cache_reset && !frame_texture_cache_reset(1,
                "texture-mip-oracle-end"))
        passed = 0;
    Hunk_FreeToHighMark(mark);
    return passed;
}

static int frame_texture_oracle_mip_probe(void)
{
    int square_passed, wide_passed, tall_passed;
    int argb_square_passed, argb_wide_passed, argb_tall_passed;
    square_passed = frame_texture_oracle_mip_probe_shape(256U, 256U, 96,
            FXFALSE, "1x1", GR_TEXFMT_RGB_565);
    wide_passed = frame_texture_oracle_mip_probe_shape(256U, 32U, 144,
            FXFALSE, "8x1", GR_TEXFMT_RGB_565);
    tall_passed = frame_texture_oracle_mip_probe_shape(32U, 256U, 192,
            FXTRUE, "1x8", GR_TEXFMT_RGB_565);
    argb_square_passed = frame_texture_oracle_mip_probe_shape(256U, 256U,
            96, FXFALSE, "ARGB1555-1x1", GR_TEXFMT_ARGB_1555);
    argb_wide_passed = frame_texture_oracle_mip_probe_shape(256U, 32U,
            144, FXFALSE, "ARGB1555-8x1", GR_TEXFMT_ARGB_1555);
    argb_tall_passed = frame_texture_oracle_mip_probe_shape(32U, 256U,
            192, FXTRUE, "ARGB1555-1x8", GR_TEXFMT_ARGB_1555);
    return square_passed && wide_passed && tall_passed &&
            argb_square_passed && argb_wide_passed && argb_tall_passed;
}

/* Address the same offset in both banks. Write both units before sampling
 * so address truncation or overlapping memories change a retained tag. */
static void frame_texture_oracle_banks(void)
{
    const uint32_t bank_bytes = 2U << 20, large_bytes = 256U * 256U * 2U;
    const uint32_t tag_bytes = 16U * 16U * 2U, bytes = 4U << 20;
    static const uint16_t colors[2][2] = {{0xf800U, 0x07e0U}, {0x001fU, 0xffffU}};
    GrMipMapId_t tags[2][2];
    uint32_t pixels[16U * 16U / 2U];
    GrTexInfo info;
    unsigned i, unit, bank, raw;

    if (r_native_frame_tmu_count != 2U || r_native_frame_tmu_bytes[0] != bytes ||
        r_native_frame_tmu_bytes[1] != bytes) {
        Con_DPrintf("Glide: TEXTURE_BANK_ORACLE rejected need=2x4MiB\n");
        return;
    }
    if (!frame_texture_cache_reset(1, "texture-bank-oracle-start")) return;
    for (unit = 0; unit < 2U; ++unit) {
        GrChipID_t tmu = (GrChipID_t)unit;
        if (frame_texture_oracle_reserve(tmu, 256, GR_LOD_256) == GR_NULL_MIPMAP_HANDLE)
            goto fail;
        tags[unit][0] = frame_texture_oracle_reserve(tmu, 16, GR_LOD_16);
        if (tags[unit][0] == GR_NULL_MIPMAP_HANDLE ||
            guTexMemQueryAvail(tmu) != bytes - large_bytes - tag_bytes)
            goto fail;
        for (i = 1; i < 15U; ++i) {
            if (frame_texture_oracle_reserve(tmu, 256, GR_LOD_256) == GR_NULL_MIPMAP_HANDLE)
                goto fail;
        }
        /* The next large reservation would straddle 2 MiB. Glide must
         * advance it to bank 1, leaving our next tag at 0x220000. */
        if (guTexMemQueryAvail(tmu) != bytes - 15U * large_bytes - tag_bytes ||
            frame_texture_oracle_reserve(tmu, 256, GR_LOD_256) == GR_NULL_MIPMAP_HANDLE ||
            guTexMemQueryAvail(tmu) != bytes - bank_bytes - large_bytes)
            goto fail;
        tags[unit][1] = frame_texture_oracle_reserve(tmu, 16, GR_LOD_16);
        if (tags[unit][1] == GR_NULL_MIPMAP_HANDLE ||
            guTexMemQueryAvail(tmu) != bytes - bank_bytes - large_bytes - tag_bytes)
            goto fail;
    }
    for (unit = 0; unit < 2U; ++unit) {
        for (bank = 0; bank < 2U; ++bank) {
            uint32_t color = colors[unit][bank];
            for (i = 0; i < sizeof(pixels) / sizeof(pixels[0]); ++i)
                pixels[i] = color | (color << 16);
            guTexDownloadMipMap(tags[unit][bank], pixels, NULL);
        }
    }
    info.smallLod = info.largeLod = GR_LOD_16;
    info.aspectRatio = GR_ASPECT_1x1;
    info.format = GR_TEXFMT_RGB_565;
    info.data = NULL;
    for (unit = 0; unit < 2U; ++unit) {
        r_native_frame_texture_pipeline = 255U;
        frame_use_textured_pipeline_mode(unit != 0U, 0, 0, 1);
        if (unit != 0U)
            guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_OTHER);
        grDepthBufferFunction(GR_CMP_ALWAYS);
        grDepthMask(FXFALSE);
        grAlphaTestFunction(GR_CMP_ALWAYS);
        for (bank = 0; bank < 2U; ++bank) {
            for (raw = 0; raw < 2U; ++raw) {
                int x = 208 + (int)(unit * 4U + bank * 2U + raw) * 40;
                if (raw) {
                    grTexSource((GrChipID_t)unit, bank * bank_bytes + large_bytes,
                            GR_MIPMAPLEVELMASK_BOTH, &info);
                } else {
                    frame_gu_texture_source(tags[unit][bank]);
                }
                frame_texture_oracle_patch(x, 0.0f, 0.0f, 0.0f, 0.0f);
            }
        }
    }
    Con_DPrintf("Glide: TEXTURE_BANK_ORACLE submitted ranges=0x20000,0x220000 bytes=512 tmus=2\n");
    return;

fail:
    Con_Printf("Glide: TEXTURE_BANK_ORACLE reservation failed at TMU%u\n", unit);
}

static void frame_texture_oracle_forget_state(void)
{
    /* The oracle borrows the base-upload scratch buffer and may leave a
     * temporary cache entry without a fullbright companion. Retire both after
     * its diagnostic draws so ordinary frames rebuild a complete pair. */
    if (!frame_texture_cache_reset(1, "texture-oracle-cleanup")) return;
    r_native_frame_texture_pipeline = 255U;
    r_native_frame_overlay_pipeline = 255U;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_bound_lightmap = NULL;
    r_native_frame_gamma_valid = 0;
}

/* Explicit diagnostic output: preserve the entire CPU I8 tile before another
 * diagnostic upload can reuse its staging buffer. No LFB/cache borrow is live. */
static int frame_texture_oracle_lightmap_input(const msurface_t *surface,
        const texture_t *texture, int columns, int rows,
        uint32_t width, uint32_t height)
{
    const model_t *world = cl.worldmodel;
    uintptr_t offset;
    uint32_t face, bytes, light_bits;
    int texture_index, complete, style, style_values[MAXLIGHTMAPS], ended = 0;
    size_t written;
    FILE *output;
    if (!world || !world->surfaces || world->numsurfaces <= 0 ||
            !world->textures || world->numtextures <= 0 || !surface || !texture ||
            (uintptr_t)surface < (uintptr_t)world->surfaces ||
            r_native_lightmap_lights != cl_dlights ||
            columns <= 0 || rows <= 0 || !width || !height ||
            (uint32_t)columns > width || (uint32_t)rows > height ||
            (width & (width - 1U)) || (height & (height - 1U)) ||
            width > UINT32_MAX / height)
        return 0;
    offset = (uintptr_t)surface - (uintptr_t)world->surfaces;
    if (offset % sizeof(*surface) ||
            offset / sizeof(*surface) >= (uintptr_t)world->numsurfaces)
        return 0;
    face = (uint32_t)(offset / sizeof(*surface));
    bytes = width * height;
    if (bytes > sizeof(r_native_frame_lightmap_pixels)) return 0;
    for (texture_index = 0; texture_index < world->numtextures; ++texture_index)
        if (world->textures[texture_index] == texture) break;
    if (texture_index == world->numtextures) return 0;
    output = fopen("NQLMAP.I8", "wb");
    if (!output) return 0;
    written = fwrite(r_native_frame_lightmap_pixels, 1U, bytes, output);
    complete = fclose(output) == 0;
    if (!complete || written != bytes) return 0;
    for (style = 0; style < MAXLIGHTMAPS; ++style) {
        if (surface->styles[style] == 255) ended = 1;
        style_values[style] = ended ? 0 : d_lightstylevalue[surface->styles[style]];
    }
    light_bits = surface->dlightframe == r_framecount ?
        (uint32_t)surface->dlightbits : 0U;
    Con_Printf("NQLIGHTMAP_INPUT_JSON:{\"schemaVersion\":2,\"frame\":%d,\"faceIndex\":%lu,\"textureIndex\":%d,\"textureMins\":[%d,%d],\"extents\":[%d,%d],\"sourceSize\":[%d,%d],\"uploadSize\":[%lu,%lu],\"byteCount\":%lu,\"ambient\":%d,\"dynamicLight\":%d,\"dlightBits\":%lu,\"fullbright\":0,\"styleIds\":[%u,%u,%u,%u],\"styleValues\":[%d,%d,%d,%d],\"file\":\"NQLMAP.I8\"}\n",
            r_framecount, (unsigned long)face, texture_index,
            (int)surface->texturemins[0], (int)surface->texturemins[1],
            (int)surface->extents[0], (int)surface->extents[1], columns, rows,
            (unsigned long)width, (unsigned long)height, (unsigned long)bytes,
            r_refdef.ambientlight, surface->dlightframe == r_framecount,
            (unsigned long)light_bits,
            (unsigned)surface->styles[0], (unsigned)surface->styles[1],
            (unsigned)surface->styles[2], (unsigned)surface->styles[3],
            style_values[0], style_values[1], style_values[2], style_values[3]);
    for (style = 0; style < MAX_DLIGHTS; ++style) {
        if (!(light_bits & (1U << style))) continue;
        frame_light_input_record("NQLIGHTMAP_LIGHT_JSON", style);
    }
    return 1;
}

static int frame_texture_oracle_draw(void)
{
    const msurface_t *surface = r_native_frame_texture_oracle_surface;
    const texture_t *texture = r_native_frame_texture_oracle_texture;
    GrMipMapId_t base_mipmap;
    const r_native_frame_lightmap_t *lightmap;
    float saved_fullbright, base_scale_s, base_scale_t;
    float light_scale;
    uint32_t generation, pixels, i, best_base, best_light, low_light, best_score;
    uint32_t base_coordinate_side;
    uint32_t lightmap_width, lightmap_height, lightmap_pixels, lightmap_side;
    uint32_t repeat_s_row, repeat_t_column;
    uint32_t packed;
    uint16_t base_expected, light_expected, composite_expected;
    uint16_t repeat_s_origin, repeat_s_edge, repeat_t_origin, repeat_t_edge;
    unsigned i8, low_i8, red, green;
    int uploaded, attempt, prepared, lightmap_columns, lightmap_rows;
    int mip_probe_passed;

    if (!r_native_frame_texture_oracle_selected || !surface || !texture)
        return 0;
    if (r_native_frame_tmu_count != 1U && r_native_frame_tmu_count != 2U) {
        Con_Printf("Glide: TEXTURE_ORACLE skipped tmus=%lu\n",
                (unsigned long)r_native_frame_tmu_count);
        r_native_texture_oracle_done = 1;
        r_native_frame_texture_oracle_selected = 0;
        r_native_frame_texture_oracle_surface = NULL;
        r_native_frame_texture_oracle_texture = NULL;
        frame_texture_oracle_forget_state();
        return 0;
    }
#ifdef NQ_DOS_SST1
    /* The dual-TMU composite draws below rely on texture-combine presets
     * the owned backend does not implement (NB-04); skip the diagnostic
     * oracle entirely instead of faulting the device. */
    Con_Printf("Glide: TEXTURE_ORACLE skipped owned backend\n");
    r_native_texture_oracle_done = 1;
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_texture_oracle_surface = NULL;
    r_native_frame_texture_oracle_texture = NULL;
    frame_texture_oracle_forget_state();
    return 0;
#endif

    saved_fullbright = r_fullbright.value;
    r_fullbright.value = 0.0f;
    if (!frame_texture_cache_reset(1, "texture-oracle-start")) {
        r_fullbright.value = saved_fullbright;
        return 0;
    }
    prepared = 0;
    for (attempt = 0; attempt < 3; ++attempt) {
        generation = r_native_frame_arena_generation;
        uploaded = 0;
        if (!frame_texture_upload(texture, surface, &base_mipmap, NULL, NULL, 0) ||
            !frame_lightmap_upload(surface, texture, &lightmap,
                &uploaded, NULL))
            break;
        if (generation == r_native_frame_arena_generation) {
            prepared = 1;
            break;
        }
    }
    r_fullbright.value = saved_fullbright;
    if (!prepared || !texture->width || !texture->height ||
        texture->width > UINT32_MAX / texture->height ||
        !frame_lightmap_dimensions(surface, &lightmap_columns, &lightmap_rows) ||
        !frame_lightmap_texture_shape(lightmap_columns, lightmap_rows,
            &lightmap_width, &lightmap_height, NULL, NULL) ||
        !frame_texture_oracle_lightmap_input(surface, texture,
            lightmap_columns, lightmap_rows, lightmap_width, lightmap_height)) {
        Con_Printf("Glide: TEXTURE_ORACLE preparation failed\n");
        r_native_texture_oracle_done = 1;
        r_native_frame_texture_oracle_selected = 0;
        r_native_frame_texture_oracle_surface = NULL;
        r_native_frame_texture_oracle_texture = NULL;
        frame_texture_oracle_forget_state();
        return 0;
    }

    pixels = (uint32_t)texture->width * (uint32_t)texture->height;
    if (pixels > sizeof(r_native_frame_texture_pixels) / 2U) {
        Con_Printf("Glide: TEXTURE_ORACLE texture exceeds staging capacity\n");
        r_native_texture_oracle_done = 1;
        r_native_frame_texture_oracle_selected = 0;
        r_native_frame_texture_oracle_surface = NULL;
        r_native_frame_texture_oracle_texture = NULL;
        frame_texture_oracle_forget_state();
        return 0;
    }
    if (r_native_frame_tmu_count == 1U &&
            !frame_texture_oracle_repeat_samples(r_native_frame_texture_pixels,
                sizeof(r_native_frame_texture_pixels), texture->width,
                texture->height, &repeat_s_row, &repeat_s_origin,
                &repeat_s_edge, &repeat_t_column, &repeat_t_origin,
                &repeat_t_edge)) {
        Con_Printf("Glide: TEXTURE_REPEAT_ORACLE lost edge contrast after reupload texture=%s size=%ux%u\n",
                texture->name, (unsigned)texture->width,
                (unsigned)texture->height);
        r_native_texture_oracle_done = 1;
        r_native_frame_texture_oracle_selected = 0;
        r_native_frame_texture_oracle_surface = NULL;
        r_native_frame_texture_oracle_texture = NULL;
        frame_texture_oracle_forget_state();
        return 0;
    }
    best_base = 0U;
    best_score = 0U;
    for (i = 0; i < pixels; ++i) {
        packed = (uint32_t)r_native_frame_texture_pixels[i * 2U] |
                ((uint32_t)r_native_frame_texture_pixels[i * 2U + 1U] << 8);
        {
            uint32_t score = ((packed >> 11) & 31U) +
                    ((packed >> 5) & 63U) + (packed & 31U);
            if (score > best_score) {
                best_score = score;
                best_base = i;
            }
        }
    }
    lightmap_pixels = lightmap_width * lightmap_height;
    best_light = 0U;
    low_light = 0U;
    i8 = 0U;
    low_i8 = 255U;
    for (i = 0; i < lightmap_pixels; ++i) {
        unsigned light = r_native_frame_lightmap_pixels[i];
        if (light > i8) {
            i8 = light;
            best_light = i;
        }
        if (light < low_i8) {
            low_i8 = light;
            low_light = i;
        }
    }
    /* Match the production alias/world coordinate contract: Glide keeps the
     * aspect ratio in the shorter axis, so both axes use the longer side's
     * 0..256 scale. Scaling each axis independently stretches rectangular
     * textures and makes this oracle sample a different source texel. */
    base_coordinate_side = texture->width > texture->height ?
            (uint32_t)texture->width : (uint32_t)texture->height;
    base_scale_s = frame_glide_uv_scale(base_coordinate_side);
    base_scale_t = base_scale_s;
    lightmap_side = lightmap_width > lightmap_height ? lightmap_width : lightmap_height;
    light_scale = frame_glide_uv_scale(lightmap_side);
    base_expected = (uint16_t)((uint32_t)r_native_frame_texture_pixels[
            best_base * 2U] | ((uint32_t)r_native_frame_texture_pixels[
            best_base * 2U + 1U] << 8));
    red = (i8 * 31U + 127U) / 255U;
    green = (i8 * 63U + 127U) / 255U;
    light_expected = (uint16_t)((red << 11) | (green << 5) | red);
    composite_expected = frame_texture_oracle_composite565(base_expected, i8);

    grGammaCorrectionValue(1.0f);
    r_native_frame_gamma_value = 1.0f;
    r_native_frame_gamma_valid = 1;
    grCullMode(GR_CULL_DISABLE);
    grDepthMask(FXTRUE);
    grBufferClear(0U, 255U, 0U);
    frame_world_indexed_palette_select(1);
    frame_texture_oracle_draw_texture(base_mipmap, NULL, 8,
            (float)(best_base % texture->width) * base_scale_s,
            (float)(best_base / texture->width) * base_scale_t, 1);
    if (r_native_frame_tmu_count == 2U) {
        float s = ((float)(best_base % texture->width) + 0.5f) * base_scale_s;
        float t = ((float)(best_base / texture->width) + 0.5f) * base_scale_t;
        float high_s = ((float)(best_light % lightmap_width) + 0.5f) * light_scale;
        float high_t = ((float)(best_light / lightmap_width) + 0.5f) * light_scale;
        float low_s = ((float)(low_light % lightmap_width) + 0.5f) * light_scale;
        float low_t = ((float)(low_light / lightmap_width) + 0.5f) * light_scale;

        /* Reuse the startup coordinate hint and the ordinary two-TMU
         * combiner. Keep TMU0's S/T fixed while changing TMU1's sample. */
        frame_texture_oracle_draw_dual(base_mipmap, lightmap, 48, s, t, high_s, high_t, 0);
        frame_texture_oracle_draw_dual(base_mipmap, lightmap, 88, s, t, high_s, high_t, 1);
        frame_texture_oracle_draw_dual(base_mipmap, lightmap, 128, s, t, low_s, low_t, 0);
        frame_texture_oracle_draw_dual(base_mipmap, lightmap, 168, s, t, low_s, low_t, 1);
        Con_DPrintf("Glide: TEXTURE_ORACLE_TMU1 low_i8=%u high_s=%lu high_t=%lu low_s=%lu low_t=%lu\n",
                low_i8, (unsigned long)(best_light % lightmap_width),
                (unsigned long)(best_light / lightmap_width),
                (unsigned long)(low_light % lightmap_width),
                (unsigned long)(low_light / lightmap_width));
    } else {
        frame_texture_oracle_draw_texture(GR_NULL_MIPMAP_HANDLE, lightmap, 48,
                (float)(best_light % lightmap_width) * light_scale,
                (float)(best_light / lightmap_width) * light_scale, 0);
        frame_texture_oracle_draw_texture(base_mipmap, NULL, 88,
                (float)(best_base % texture->width) * base_scale_s,
                (float)(best_base / texture->width) * base_scale_t, 1);
        r_native_frame_texture_pipeline = 255U;
        frame_bind_lightmap(lightmap);
        frame_use_single_tmu_lightmap_pipeline();
        grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
        frame_tmu0_clamp_mode(GR_TEXTURECLAMP_CLAMP,
                GR_TEXTURECLAMP_CLAMP);
        frame_tmu0_filter_mode(GR_TEXTUREFILTER_POINT_SAMPLED,
                GR_TEXTUREFILTER_POINT_SAMPLED);
        frame_texture_oracle_patch(88,
                (float)(best_light % lightmap_width) * light_scale,
                (float)(best_light / lightmap_width) * light_scale, 0.0f, 0.0f);
        frame_texture_oracle_draw_repeat(base_mipmap, lightmap,
                (float)texture->width * base_scale_s,
                (float)repeat_s_row * base_scale_t,
                (float)repeat_t_column * base_scale_s,
                (float)texture->height * base_scale_t);
        Con_DPrintf("Glide: TEXTURE_REPEAT_ORACLE width=%u height=%u s_row=%lu s_origin=0x%04lx s_edge=0x%04lx t_column=%lu t_origin=0x%04lx t_edge=0x%04lx samples=24,64;64,64;104,64;144,64\n",
                (unsigned)texture->width, (unsigned)texture->height,
                (unsigned long)repeat_s_row,
                (unsigned long)repeat_s_origin,
                (unsigned long)repeat_s_edge,
                (unsigned long)repeat_t_column,
                (unsigned long)repeat_t_origin,
                (unsigned long)repeat_t_edge);
    }
    if (r_native_texture_oracle.value == 2.0f)
        frame_texture_oracle_banks();
    mip_probe_passed = frame_texture_oracle_mip_probe();
    if (!mip_probe_passed) {
        Con_Printf("Glide: TEXTURE_ORACLE status=FAIL stage=mipmap\n");
        r_native_texture_oracle_done = 1;
        r_native_frame_texture_oracle_selected = 0;
        r_native_frame_texture_oracle_surface = NULL;
        r_native_frame_texture_oracle_texture = NULL;
        frame_texture_oracle_forget_state();
        return 0;
    }
    /* Restore the normal world pipeline before returning to gameplay. */
    r_native_frame_texture_pipeline = 255U;
    frame_use_textured_pipeline(0);
    grDepthMask(FXTRUE);
    Con_DPrintf("Glide: TEXTURE_ORACLE base_x=24 base_y=24 base_expected=0x%04lx light_x=64 light_y=24 light_expected=0x%04lx composite_x=104 composite_y=24 composite_expected=0x%04lx i8=%u\n",
            (unsigned long)base_expected, (unsigned long)light_expected,
            (unsigned long)composite_expected, i8);
    Con_DPrintf("Glide: TEXTURE_ORACLE_SOURCE base_texel_x=%lu base_texel_y=%lu light_texel_x=%lu light_texel_y=%lu texture_width=%u texture_height=%u\n",
            (unsigned long)(best_base % texture->width),
            (unsigned long)(best_base / texture->width),
            (unsigned long)(best_light % lightmap_width),
            (unsigned long)(best_light / lightmap_width),
            (unsigned)texture->width, (unsigned)texture->height);

    r_native_texture_oracle_done = 1;
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_texture_oracle_surface = NULL;
    r_native_frame_texture_oracle_texture = NULL;
    frame_texture_oracle_forget_state();
    return 1;
}


static const char *frame_alias_model_json_string(const char *model_name)
{
    static const char hex[] = "0123456789abcdef";
    const unsigned char *source = (const unsigned char *)model_name;
    char *destination = r_native_frame_alias_pose_model_json;
    size_t remaining = sizeof(r_native_frame_alias_pose_model_json);
    size_t length = 0;

    if (!source)
        return "";
    while (*source && length < MAX_QPATH) {
        unsigned char value = *source++;
        if (value == '"' || value == '\\') {
            if (remaining < 3U)
                return "";
            *destination++ = '\\';
            *destination++ = (char)value;
            remaining -= 2U;
        } else if (value < 0x20U || value >= 0x7fU) {
            if (remaining < 7U)
                return "";
            *destination++ = '\\';
            *destination++ = 'u';
            *destination++ = '0';
            *destination++ = '0';
            *destination++ = hex[value >> 4];
            *destination++ = hex[value & 15U];
            remaining -= 6U;
        } else {
            if (remaining < 2U)
                return "";
            *destination++ = (char)value;
            --remaining;
        }
        ++length;
    }
    if (*source || remaining < 1U)
        return "";
    *destination = '\0';
    return r_native_frame_alias_pose_model_json;
}

static int frame_capture_lfb(void)
{
    const uint32_t rows = 480U, row_bytes = 640U * sizeof(uint16_t);
    const uint32_t row_words = row_bytes / sizeof(uint32_t);
    const size_t capture_bytes = rows * row_bytes;
    GrLfbInfo_t info;
    uint32_t *capture;
    uint32_t row, word, sprite_index, alias_pose_index;
    const r_native_frame_sprite_selection_t *selection;
    const r_native_frame_alias_pose_selection_t *alias_pose;
    size_t written = 0;
    int complete, unlocked, mark, requested_frame;
    if (r_native_lfb_capture.value == 0.0f || r_native_lfb_capture_attempted)
        return 0;
    requested_frame = 0;
    if (r_native_lfb_capture_frame.value < 0.0f ||
        r_native_lfb_capture_frame.value > 1000000.0f ||
        (r_native_lfb_capture_frame.value > 0.0f &&
         r_native_lfb_capture_frame.value !=
            (float)(int)r_native_lfb_capture_frame.value)) {
        r_native_lfb_capture_attempted = 1;
        Con_Printf("Glide: invalid LFB capture frame target\n");
        return 0;
    }
    if (r_native_lfb_capture_frame.value > 0.0f)
        requested_frame = (int)r_native_lfb_capture_frame.value;
    if (requested_frame > 0 && r_framecount < requested_frame)
        return 0;
    if (requested_frame > 0 && r_framecount != requested_frame) {
        r_native_lfb_capture_attempted = 1;
        Con_Printf("Glide: LFB target frame missed requested=%d actual=%d\n",
                requested_frame, r_framecount);
        return 0;
    }
    if (!r_native_frame_world_scene_ready) {
        if (requested_frame > 0) {
            r_native_lfb_capture_attempted = 1;
            Con_Printf("Glide: LFB target frame has no rendered world requested=%d\n",
                    requested_frame);
        }
        return 0;
    }
    r_native_lfb_capture_attempted = 1;
    if (developer.value != 0.0f) {
        uint32_t particle_records =
                r_native_frame_particle_trace_frame == r_framecount ?
                r_native_frame_particle_trace_sequence : 0U;
        Con_DPrintf("NQPARTICLE_FRAME_JSON:{\"frame\":%d,\"records\":%lu}\n",
                r_framecount, (unsigned long)particle_records);
        for (alias_pose_index = 0;
                alias_pose_index < r_native_frame_alias_pose_selection_count;
                ++alias_pose_index) {
            alias_pose = &r_native_frame_alias_pose_selections[alias_pose_index];
            Con_DPrintf("NQALIAS_POSE_JSON:{\"frame\":%d,\"model\":\"%s\","
                    "\"entityFrame\":%d,\"poseIndex\":%d,\"poseCount\":%d,"
                    "\"clientTime\":%.17g,\"syncbase\":%.9g}\n",
                    r_framecount,
                    frame_alias_model_json_string(alias_pose->model_name),
                    alias_pose->entity_frame, alias_pose->pose_index,
                    alias_pose->pose_count, alias_pose->client_time,
                    (double)alias_pose->syncbase);
        }
        if (r_native_frame_alias_pose_selection_overflow)
            Con_DPrintf("NQALIAS_POSE_OVERFLOW:%lu\n",
                    (unsigned long)r_native_frame_alias_pose_selection_overflow);
        for (sprite_index = 0;
                sprite_index < r_native_frame_sprite_selection_count;
                ++sprite_index) {
            selection = &r_native_frame_sprite_selections[sprite_index];
            Con_DPrintf("NQSPRITE_FRAME_JSON:{\"frame\":%d,"
                    "\"entityFrame\":%d,\"width\":%d,"
                    "\"height\":%d,\"pixelHash\":\"%08lx\","
                    "\"draws\":%lu}\n",
                    r_framecount, selection->entity_frame,
                    selection->width, selection->height,
                    (unsigned long)selection->pixel_hash,
                    (unsigned long)selection->draws);
        }
        if (r_native_frame_sprite_selection_overflow)
            Con_DPrintf("NQSPRITE_FRAME_OVERFLOW:%lu\n",
                    (unsigned long)r_native_frame_sprite_selection_overflow);
        Con_DPrintf("NQVIEWMODEL_FRAME_JSON:{\"frame\":%d,\"model\":\"%s\","
                "\"entityFrame\":%d,\"weaponModelIndex\":%d,"
                "\"weaponFrame\":%d,\"health\":%d,\"items\":%lu,"
                "\"drawViewmodel\":%d,\"fovGreaterThan90\":%d}\n",
                r_framecount,
                frame_alias_model_json_string(r_native_frame_viewmodel_model ?
                        r_native_frame_viewmodel_model->name : ""),
                r_native_frame_viewmodel_frame, cl.stats[STAT_WEAPON],
                cl.stats[STAT_WEAPONFRAME], cl.stats[STAT_HEALTH],
                (unsigned long)cl.items, r_drawviewmodel.value != 0.0f,
                r_fov_greater_than_90);
        Con_DPrintf("NQVIEWMODEL_SELECTED_JSON:{\"frame\":%d,"
                "\"model\":\"%s\",\"frameIndex\":%d,\"type\":%d}\n",
                r_framecount,
                frame_alias_model_json_string(cl.viewent.model ?
                        cl.viewent.model->name : ""),
                cl.viewent.frame,
                cl.viewent.model ? cl.viewent.model->type : -1);
        Con_DPrintf("NQENTITY_FRAME_JSON:{\"frame\":%d,"
                "\"alias\":{\"drawCalls\":%lu,\"triangles\":%lu,"
                "\"skippedTriangles\":%lu,\"skinUploads\":%lu,"
                "\"fullbrightPasses\":%lu,\"fullbrightFallbacks\":%lu},"
                "\"viewmodel\":{\"drawCalls\":%lu,\"triangles\":%lu,"
                "\"skippedTriangles\":%lu,\"frame\":%d},"
                "\"sprite\":{\"drawCalls\":%lu,\"triangles\":%lu,"
                "\"uploads\":%lu,\"skippedTriangles\":%lu}}\n",
                r_framecount,
                (unsigned long)r_native_frame_alias_draw_calls,
                (unsigned long)r_native_frame_alias_triangles,
                (unsigned long)r_native_frame_alias_skipped_triangles,
                (unsigned long)r_native_frame_alias_skin_uploads,
                (unsigned long)r_native_frame_alias_fullbright_passes,
                (unsigned long)r_native_frame_alias_fullbright_fallbacks,
                (unsigned long)r_native_frame_viewmodel_draw_calls,
                (unsigned long)r_native_frame_viewmodel_triangles,
                (unsigned long)r_native_frame_viewmodel_skipped_triangles,
                r_native_frame_viewmodel_frame,
                (unsigned long)r_native_frame_sprite_frame_draw_calls,
                (unsigned long)r_native_frame_sprite_frame_triangles,
                (unsigned long)r_native_frame_sprite_frame_uploads,
                (unsigned long)r_native_frame_sprite_frame_skipped_triangles);
    }
    mark = Hunk_HighMark();
    capture = Hunk_HighAllocName((int)capture_bytes, "lfbcap");
    if (!capture) {
        Con_Printf("Glide: LFB capture could not allocate RAM\n");
        return 0;
    }
    memset(&info, 0, sizeof(info));
    info.size = sizeof(info);
    if (!grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER,
                GR_LFBWRITEMODE_ANY, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info)) {
        Hunk_FreeToHighMark(mark);
        Con_Printf("Glide: LFB capture lock failed\n");
        return 0;
    }
    complete = info.strideInBytes >= row_bytes &&
        info.strideInBytes % sizeof(*capture) == 0 &&
        frame_span(info.lfbPtr, rows, info.strideInBytes, sizeof(*capture));
    if (complete) {
        /* DOS file writes can corrupt reads taken directly from the LFB.
         * Copy packed RGB565 pairs with aligned aperture reads, then unlock. */
        for (row = 0; row < rows; ++row) {
            const volatile uint32_t *source = (const volatile uint32_t *)
                ((const byte *)info.lfbPtr + row * info.strideInBytes);
            uint32_t *destination = capture + row * row_words;
            for (word = 0; word < row_words; ++word)
                destination[word] = source[word];
        }
    }
    unlocked = grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER);
    if (complete && unlocked) {
        FILE *output = fopen("NQFRAME.RAW", "wb");
        if (output) {
            written = fwrite(capture, 1U, capture_bytes, output);
            complete = fclose(output) == 0;
        }
    }
    Hunk_FreeToHighMark(mark);
    if (!complete || !unlocked || written != capture_bytes) {
        Con_Printf("Glide: LFB capture failed bytes=%lu stride=%lu unlock=%d\n",
                (unsigned long)written, (unsigned long)info.strideInBytes,
                unlocked);
        return 0;
    }
    /* This one-shot capture is an explicit diagnostic request. Report its
     * completion even with developer output disabled so automation can verify
     * the file without leaving renderer telemetry on the captured frame. */
    Con_Printf("Glide: LFB capture wrote NQFRAME.RAW bytes=%lu stride=%lu\n",
            (unsigned long)written, (unsigned long)info.strideInBytes);
    if (r_native_lfb_bsp_stats.frame == r_framecount &&
            r_native_lfb_bsp_stats.world == cl.worldmodel &&
            r_native_lfb_bsp_stats.world) {
        const r_native_lfb_bsp_stats_t *stats = &r_native_lfb_bsp_stats;
        Con_DPrintf("Glide: NQLFB_BSP frame=%d result=%d faces=%lu triangles=%lu turbulent_faces=%lu turbulent_triangles=%lu sky_faces=%lu sky_triangles=%lu sky_uploads=%lu TMUs=%lu texture_binds=%lu lightmap_binds=%lu lightmap_uploads=%lu lightmap_passes=%lu lightmap_fallbacks=%lu texture_fallback=%lu unsupported_faces=%lu world=%s\n",
                stats->frame, stats->result,
                (unsigned long)stats->faces,
                (unsigned long)stats->triangles,
                (unsigned long)stats->turbulent_faces,
                (unsigned long)stats->turbulent_triangles,
                (unsigned long)stats->sky_faces,
                (unsigned long)stats->sky_triangles,
                (unsigned long)stats->sky_uploads,
                (unsigned long)r_native_frame_tmu_count,
                (unsigned long)stats->texture_binds,
                (unsigned long)stats->lightmap_binds,
                (unsigned long)stats->lightmap_uploads,
                (unsigned long)stats->lightmap_passes,
                (unsigned long)stats->lightmap_fallbacks,
                (unsigned long)stats->texture_fallbacks,
                (unsigned long)stats->unsupported_faces,
                stats->world->name);
        Con_DPrintf("NQLFB_LIGHTMAP_LOD_JSON:{\"schemaVersion\":1,\"frame\":%d,\"lightmappedFaces\":%lu,\"lodSizes\":[1,2,4,8,16,32],\"lodFaceCounts\":[%lu,%lu,%lu,%lu,%lu,%lu],\"unknownFaces\":%lu}\n",
                stats->frame, (unsigned long)stats->lightmapped_faces,
                (unsigned long)stats->lightmap_lod_face_counts[0],
                (unsigned long)stats->lightmap_lod_face_counts[1],
                (unsigned long)stats->lightmap_lod_face_counts[2],
                (unsigned long)stats->lightmap_lod_face_counts[3],
                (unsigned long)stats->lightmap_lod_face_counts[4],
                (unsigned long)stats->lightmap_lod_face_counts[5],
                (unsigned long)stats->lightmap_lod_unknown_faces);
    } else {
        Con_DPrintf("Glide: NQLFB_BSP unavailable frame=%d\n", r_framecount);
    }
    if (requested_frame > 0) {
        R_PrintViewDiag ();
        Con_DPrintf("NQLFB_CAPTURE_FRAME:%d\n", r_framecount);
    }
    return 1;
}

static int frame_shutdown_failed_view(const char *reason)
{
    r_native_life_result_t result = R_NativeEngineShutdown();

    /* A software handoff is safe only after both Glide ownership and the
     * lifecycle's failed-active state have been released. A sticky failure
     * result is harmless once shutdown has stopped the lifecycle. */
    if (R_NativeEngineFrameFailed() || r_native_frame_owner.glide_open ||
            r_native_frame_owner.glide_initialized) {
        Sys_Error("Native 3dfx cleanup failed after %s (%d)", reason,
                (int)result);
        return 1;
    }
#ifdef NQ_DOS_SST1
    if (r_native_frame_test_tmu_upload_failure_reported) {
        Con_Printf("NQTEST_TMU_UPLOAD_CLEANUP result=PASS glide_open=%d glide_initialized=%d provider_error=%d lifecycle_failed=%d\n",
                r_native_frame_owner.glide_open,
                r_native_frame_owner.glide_initialized, RNB_LastError(),
                R_NativeEngineFrameFailed());
        r_native_frame_test_tmu_upload_failure_reported = 0;
    }
#endif
    r_native_frame_started = 0;
    VID_ResumeSoftwareMode();
    Con_Printf("Renderer: Glide SST-1 stopped after %s; using software renderer\n",
            reason);
    return 1;
}

int R_NativeFramePresent(void)
{
    r_native_life_result_t result;
    float gamma;
    int gamma_white_output;
    uint8_t shift_rgb[3], shift_alpha;
    if (!r_native_frame_owner.glide_open) return 0;
    if (!r_native_frame_started || !r_native_frame_world_pending_present ||
        !r_native_frame_overlay_phase || !r_native_frame_overlay_life_open)
        return 1;
    if (r_native_frame_world_scene_ready) {
        if (!r_native_frame_alias_reported && r_native_frame_alias_draw_calls) {
        Con_DPrintf("Glide: alias draw_calls=%lu triangles=%lu skin_uploads=%lu fullbright_reuses=%lu skipped_triangles=%lu fullbright_passes=%lu fullbright_fallbacks=%lu\n",
                (unsigned long)r_native_frame_alias_draw_calls,
                (unsigned long)r_native_frame_alias_triangles,
                (unsigned long)r_native_frame_alias_skin_uploads,
                (unsigned long)r_native_frame_alias_fullbright_reuses,
                (unsigned long)r_native_frame_alias_skipped_triangles,
                (unsigned long)r_native_frame_alias_fullbright_passes,
                (unsigned long)r_native_frame_alias_fullbright_fallbacks);
            r_native_frame_alias_reported = 1;
        }
        if (r_native_frame_viewmodel_draw_calls &&
                r_native_frame_viewmodel_model &&
                r_native_frame_viewmodel_model !=
                        r_native_frame_viewmodel_reported_model) {
            Con_DPrintf("Glide: viewmodel model=%s skin=%lux%lu draw_calls=%lu triangles=%lu skipped_triangles=%lu\n",
                    r_native_frame_viewmodel_model->name,
                    (unsigned long)r_native_frame_viewmodel_texture_width,
                    (unsigned long)r_native_frame_viewmodel_texture_height,
                    (unsigned long)r_native_frame_viewmodel_draw_calls,
                    (unsigned long)r_native_frame_viewmodel_triangles,
                    (unsigned long)r_native_frame_viewmodel_skipped_triangles);
            r_native_frame_viewmodel_reported_model =
                    r_native_frame_viewmodel_model;
        }
        if (!r_native_frame_sprite_reported && r_native_frame_sprite_draw_calls) {
        Con_DPrintf("Glide: sprites draw_calls=%lu triangles=%lu uploads=%lu skipped_triangles=%lu\n",
                (unsigned long)r_native_frame_sprite_draw_calls,
                (unsigned long)r_native_frame_sprite_triangles,
                (unsigned long)r_native_frame_sprite_uploads,
                (unsigned long)r_native_frame_sprite_skipped_triangles);
            r_native_frame_sprite_reported = 1;
        }
        if (!r_native_frame_particle_reported && r_native_frame_particle_count) {
            Con_DPrintf("Glide: particles visited=%lu quads=%lu skipped=%lu\n",
                    (unsigned long)r_native_frame_particle_count,
                    (unsigned long)r_native_frame_particle_quads,
                    (unsigned long)r_native_frame_particle_skipped);
            r_native_frame_particle_reported = 1;
        }
    }

    /* Native textures contain the unshifted, ungamma-corrected palette. Let
     * the SST-1 apply Quake's gamma at scanout, then apply the composed palette
     * shift with one fixed-function alpha quad. Glide 2 expresses its gamma
     * curve as pow(x, 1/gamma), while Quake uses pow(x, v_gamma). */
    gamma = v_gamma.value;
    gamma_white_output = frame_finite((double)gamma) && !(gamma > 0.0f);
    if (!frame_finite((double)gamma) || !(gamma > 0.0f)) gamma = 1.0f;
    if (!r_native_frame_gamma_valid || gamma != r_native_frame_gamma_value) {
        float glide_gamma = 1.0f / gamma;
        if (!frame_finite((double)glide_gamma) || !(glide_gamma > 0.0f)) {
            glide_gamma = 1.0f;
            gamma_white_output = 1;
        }
        grGammaCorrectionValue(glide_gamma);
        r_native_frame_gamma_value = gamma;
        r_native_frame_gamma_valid = 1;
        if (!r_native_frame_gamma_reported) {
            Con_DPrintf("Glide: gamma correction updated\n");
            r_native_frame_gamma_reported = 1;
        }
    }
    /* UI image/cache borrows have ended, and no LFB lease is active. Break the
     * service gap before fullscreen palette blending and the present wait. */
    if (!r_native_frame_idle_failed
#ifdef NQ_DOS_SST1
            && !RNB_LastError()
#endif
            )
        S_ExtraUpdateDuringRender();
    if (gamma_white_output) {
        /* Quake's positive-input palette curve is all white for gamma <= 0.
         * Glide requires positive gamma, so reproduce that edge case with a
         * single opaque fill and keep the hardware gamma curve linear. */
        frame_overlay_use_solid(0);
        frame_overlay_quad(0.0f, 0.0f, 640.0f, 480.0f,
                255.0f, 255.0f, 255.0f, 255.0f,
                0.0f, 0.0f, 0.0f, 0.0f);
    } else if (frame_palette_shift_compose(shift_rgb, &shift_alpha)) {
        if (!r_native_frame_palette_shift_reported) {
            Con_DPrintf("Glide: palette shift submitted alpha=%u/255\n",
                    (unsigned)shift_alpha);
            r_native_frame_palette_shift_reported = 1;
        }
        frame_overlay_use_solid(1);
        frame_overlay_quad(0.0f, 0.0f, 640.0f, 480.0f,
                (float)shift_rgb[0], (float)shift_rgb[1],
                (float)shift_rgb[2], (float)shift_alpha,
                0.0f, 0.0f, 0.0f, 0.0f);
    }
    if (r_native_frame_texture_oracle_selected)
        frame_texture_oracle_draw();
    frame_overlay_report_drops();
    if (r_native_frame_idle_failed
#ifdef NQ_DOS_SST1
            || RNB_LastError()
#endif
            ) {
        result = R_NativeEngineFailFrame(R_NATIVE_LIFE_BACKEND);
        r_native_frame_overlay_life_open = 0;
        r_native_frame_overlay_phase = 0;
        r_native_frame_world_pending_present = 0;
        if (result != R_NATIVE_LIFE_QUARANTINED)
            Con_Printf("Glide: failed to quarantine frame after idle timeout (%d)\n",
                    (int)result);
        if (R_NativeFrameRecoverFailedView()) return 0;
        Sys_Error("Native 3dfx idle timeout recovery failed");
        return 1;
    }
    frame_capture_lfb();
    grBufferSwap(1);
#ifdef NQ_DOS_SST1
    result = RNB_LastError() ? R_NativeEngineFailFrame(R_NATIVE_LIFE_BACKEND) :
            R_NativeEngineEndFrame();
#else
    result = R_NativeEngineEndFrame();
#endif
    if (result == R_NATIVE_LIFE_OK &&
            !r_native_frame_test_post_swap_failure_consumed &&
            r_native_test_fail_post_swap.value != 0.0f &&
            r_native_frame_world_scene_ready) {
        r_native_frame_test_post_swap_failure_consumed = 1;
        Cvar_SetValue("r_native_test_fail_post_swap", 0.0f);
        /* Glide's grBufferSwap is void. Wait for one real world scene so the
         * fault path proves it can recover after a native BSP present. */
        result = R_NATIVE_LIFE_BACKEND;
        Con_Printf("NQFAIL_POST_SWAP result=%d\n", (int)result);
    }
    r_native_frame_overlay_life_open = 0;
    r_native_frame_overlay_phase = 0;
    r_native_frame_world_pending_present = 0;
    r_native_frame_overlay_pipeline = 255U;
    r_native_frame_texture_pipeline = 255U;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_bound_lightmap = NULL;
    if (result != R_NATIVE_LIFE_OK) {
        /* The native backbuffer has already been swapped; returning false
         * would make VID_Update perform a second, unrelated VESA swap. */
        Con_Printf("Glide: frame cleanup failed after present (%d)\n",
                (int)result);
        (void)R_NativeEngineAbortFrame();
        (void)frame_shutdown_failed_view("post-present lifecycle failure");
    }
    return 1;
}


static float frame_vertex_light(const msurface_t *surface,
        const r_native_bsp_textured_vertex_t *vertex)
{
    double reciprocal_w, sample_s, sample_t;
    int columns, rows, light_s, light_t, map;
    uint32_t lightmap_size;
    int32_t value = 0;
    if (!surface || !vertex) return 255.0f;
    if (r_fullbright.value || !cl.worldmodel || !cl.worldmodel->lightdata)
        return 255.0f;
    if (!surface->samples)
        return frame_light_energy_intensity(r_refdef.ambientlight);
    if (surface->extents[0] < 0 || surface->extents[1] < 0) return 255.0f;
    columns = ((int)surface->extents[0] >> 4) + 1;
    rows = ((int)surface->extents[1] >> 4) + 1;
    if (columns <= 0 || rows <= 0 || columns > 2048 || rows > 2048 ||
        (uint32_t)columns > UINT32_MAX / (uint32_t)rows)
        return 255.0f;

    reciprocal_w = (double)vertex->raster.reciprocal_w_2_30 / 1073741824.0;
    if (!(reciprocal_w > 0.0)) return 255.0f;
    sample_s = ((double)vertex->light_s_over_w_14_18 / 262144.0) /
        reciprocal_w;
    sample_t = ((double)vertex->light_t_over_w_14_18 / 262144.0) /
        reciprocal_w;
    if (!(sample_s >= 0.0)) sample_s = 0.0;
    if (!(sample_t >= 0.0)) sample_t = 0.0;
    if (sample_s > (double)surface->extents[0] / 16.0)
        sample_s = (double)surface->extents[0] / 16.0;
    if (sample_t > (double)surface->extents[1] / 16.0)
        sample_t = (double)surface->extents[1] / 16.0;
    light_s = (int)sample_s;
    light_t = (int)sample_t;
    if (light_s >= columns) light_s = columns - 1;
    if (light_t >= rows) light_t = rows - 1;
    lightmap_size = (uint32_t)columns * (uint32_t)rows;
    for (map = 0; map < MAXLIGHTMAPS && surface->styles[map] != 255; ++map) {
        uint32_t offset = (uint32_t)map * lightmap_size +
            (uint32_t)light_t * (uint32_t)columns + (uint32_t)light_s;
        value += (int32_t)surface->samples[offset] * d_lightstylevalue[surface->styles[map]];
    }
    value >>= 8;
    if (value < r_refdef.ambientlight) value = r_refdef.ambientlight;
    if (value < 0) value = 0;
    if (value > 255) value = 255;
    return frame_light_energy_intensity(value);
}

/* Quake's water mapper perturbs perspective-correct source texels with the
 * same 128-entry sine table as Turbulent8, then wraps the 64x64 texture.
 * Keep this as vertex-coordinate work: SST-1 still performs perspective
 * interpolation, filtering, texture fetch, depth testing, and rasterization.
 * The warp is sampled at submitted vertices, so it approximates the original
 * per-pixel software warp between vertices. */
static int frame_turbulent_uv(const texture_t *texture,
        const nq_sst_textured_vertex_t *vertex, float *sow, float *tow)
{
    double reciprocal_w, source_s, source_t;
    double glide_s, glide_t;
    int32_t s_fixed, t_fixed;
    int32_t warped_s, warped_t;
    int32_t s_index, t_index;
    int phase;
    if (!texture || !vertex || !sow || !tow ||
        texture->width != 64U || texture->height != 64U ||
        !vertex->reciprocal_w_2_30) {
        Con_Printf("Glide: turbulent UV rejected descriptor dims=%lu x %lu oow=%lu\n",
                (unsigned long)(texture ? texture->width : 0U),
                (unsigned long)(texture ? texture->height : 0U),
                (unsigned long)(vertex ? vertex->reciprocal_w_2_30 : 0U));
        return 0;
    }
    reciprocal_w = (double)vertex->reciprocal_w_2_30 / 1073741824.0;
    source_s = ((double)vertex->s_over_w_14_18 / 262144.0) / reciprocal_w;
    source_t = ((double)vertex->t_over_w_14_18 / 262144.0) / reciprocal_w;
    source_s *= (double)texture->width / 256.0;
    source_t *= (double)texture->height / 256.0;
    if (!frame_finite(source_s) || !frame_finite(source_t) ||
        source_s < -32768.0 || source_s >= 32752.0 ||
        source_t < -32768.0 || source_t >= 32752.0) {
        Con_Printf("Glide: turbulent UV range failed source=(%.3f,%.3f) sow/tow=(%ld,%ld) oow=%lu\n",
                source_s, source_t,
                (long)vertex->s_over_w_14_18,
                (long)vertex->t_over_w_14_18,
                (unsigned long)vertex->reciprocal_w_2_30);
        return 0;
    }
    /* C's conversion truncates toward zero, matching the source mapper's
     * fixed-point conversion. The upper 16 bits select the sine-table phase. */
    s_fixed = (int32_t)(source_s * 65536.0);
    t_fixed = (int32_t)(source_t * 65536.0);
    s_index = (s_fixed >> 16) & (CYCLE - 1);
    t_index = (t_fixed >> 16) & (CYCLE - 1);
    phase = ((int)(cl.time * SPEED)) & (CYCLE - 1);
    warped_s = s_fixed + sintable[phase + t_index];
    warped_t = t_fixed + sintable[phase + s_index];
    glide_s = ((double)warped_s / 65536.0) *
        (256.0 / (double)texture->width);
    glide_t = ((double)warped_t / 65536.0) *
        (256.0 / (double)texture->height);
    *sow = (float)(glide_s * reciprocal_w);
    *tow = (float)(glide_t * reciprocal_w);
    if (!frame_finite(*sow) || !frame_finite(*tow)) {
        Con_Printf("Glide: turbulent UV output failed source=(%.3f,%.3f)\n",
                source_s, source_t);
        return 0;
    }
    return 1;
}

/* Match D_Sky_uv_To_st in screen space. The ordinary BSP texture coordinates
 * describe the sky polygon's world plane and are not used by Quake's sky
 * sampler. Glide receives constant texture oow so the generated UVs stay
 * affine across each small screen-space patch. */
static int frame_sky_vertex(float x, float y, GrVertex *vertex)
{
    double sky_temp, u, v, wu, wv;
    double end_x, end_y, end_z, length, offset, s, t;
    if (!vertex || vid.width <= 0 || vid.height <= 0 ||
        r_refdef.vrect.width <= 0 || r_refdef.vrect.height <= 0)
        return 0;
    sky_temp = r_refdef.vrect.width > r_refdef.vrect.height ?
        (double)r_refdef.vrect.width : (double)r_refdef.vrect.height;
    u = (double)x * (double)vid.width / 640.0;
    v = (double)y * (double)vid.height / 480.0;
    wu = 8192.0 * (u - (double)(vid.width >> 1)) / sky_temp;
    wv = 8192.0 * ((double)(vid.height >> 1) - v) / sky_temp;
    end_x = 4096.0 * vpn[0] + wu * vright[0] + wv * vup[0];
    end_y = 4096.0 * vpn[1] + wu * vright[1] + wv * vup[1];
    end_z = (4096.0 * vpn[2] + wu * vright[2] + wv * vup[2]) * 3.0;
    length = frame_sky_sqrt(end_x * end_x + end_y * end_y + end_z * end_z);
    if (!frame_finite(length) || length <= 0.0) return 0;
    offset = (double)skytime * (double)skyspeed;
    s = offset + 378.0 * end_x / length;
    t = offset + 378.0 * end_y / length;
    if (!frame_finite(s) || !frame_finite(t)) return 0;
    /* Quake's sky coordinates address 128 texels with an integer 0..127
     * mask. Glide window coordinates span 0..256 for every texture size, so
     * each texel in this 128x128 sky occupies two coordinate units. */
    s *= 2.0;
    t *= 2.0;
    memset(vertex, 0, sizeof(*vertex));
    vertex->x = x;
    vertex->y = y;
    vertex->r = 255.0f;
    vertex->g = 255.0f;
    vertex->b = 255.0f;
    vertex->a = 255.0f;
    vertex->oow = 1.0f;
    vertex->ooz = 1.0f;
    vertex->tmuvtx[0].sow = (float)s;
    vertex->tmuvtx[0].tow = (float)t;
    vertex->tmuvtx[0].oow = 1.0f;
    return 1;
}

static void frame_sky_grid_point(const float points[3][2], int i, int j,
        int divisions, float *x, float *y)
{
    double b = (double)i / (double)divisions;
    double c = (double)j / (double)divisions;
    double a = 1.0 - b - c;
    *x = (float)(a * points[0][0] + b * points[1][0] + c * points[2][0]);
    *y = (float)(a * points[0][1] + b * points[1][1] + c * points[2][1]);
}

static int frame_sky_draw_vertices(r_native_frame_sink_t *sink,
        const GrVertex *a, const GrVertex *b, const GrVertex *c)
{
    if (!sink || !a || !b || !c) return 0;
    frame_submit_triangle_profiled(a, b, c);
    ++sink->triangles;
    ++sink->sky_triangles;
    return 1;
}

static int frame_sky_grid_vertices(const float points[3][2], int row,
        int divisions, GrVertex *vertices)
{
    int i, count;
    if (!points || !vertices || divisions < 1 ||
        divisions > R_NATIVE_SKY_GRID_MAX_DIVISIONS || row < 0 ||
        row > divisions)
        return 0;
    count = divisions - row + 1;
    for (i = 0; i < count; ++i) {
        float x, y;
        frame_sky_grid_point(points, i, row, divisions, &x, &y);
        if (!frame_sky_vertex(x, y, &vertices[i])) return 0;
    }
    return 1;
}

/* Quake recomputes sky s/t at most every 32 pixels along each span. Subdivide
 * the projected BSP triangle at that scale so SST-1's affine interpolation
 * follows the curved screen-ray mapping without CPU pixel rasterization. */
static int frame_sky_draw_triangle(r_native_frame_sink_t *sink,
        const nq_sst_textured_vertex_t triangle[3])
{
    /* Rendering is single-threaded. Retain only two adjacent rows so each
     * grid point pays for one x87 sky-ray normalization, not once per triangle
     * corner. This keeps scratch off the constrained DOS stack. */
    static GrVertex rows[2][R_NATIVE_SKY_GRID_MAX_DIVISIONS + 1];
    float points[3][2];
    GrVertex *current, *next, *temporary;
    double longest = 0.0;
    int divisions, edge, i, j;
    if (!sink || !triangle) return 0;
    for (edge = 0; edge < 3; ++edge) {
        int next = (edge + 1) % 3;
        double x = (double)triangle[next].screen.x -
                (double)triangle[edge].screen.x;
        double y = (double)triangle[next].screen.y -
                (double)triangle[edge].screen.y;
        double length;
        if (x < 0.0) x = -x;
        if (y < 0.0) y = -y;
        /* Manhattan distance bounds Euclidean length and avoids a libm call. */
        length = (x + y) / 16.0;
        if (!frame_finite(length)) return 0;
        if (length > longest) longest = length;
        points[edge][0] = (float)triangle[edge].screen.x / 16.0f;
        points[edge][1] = (float)triangle[edge].screen.y / 16.0f;
    }
    divisions = (int)(longest / 32.0);
    if ((double)divisions * 32.0 < longest) ++divisions;
    if (divisions < 1) divisions = 1;
    if (divisions > R_NATIVE_SKY_GRID_MAX_DIVISIONS)
        divisions = R_NATIVE_SKY_GRID_MAX_DIVISIONS;
    current = rows[0];
    next = rows[1];
    if (!frame_sky_grid_vertices(points, 0, divisions, current) ||
        !frame_sky_grid_vertices(points, 1, divisions, next))
        return 0;
    for (j = 0; j < divisions; ++j) {
        for (i = 0; i < divisions - j; ++i) {
            if (!frame_sky_draw_vertices(sink, &current[i],
                        &current[i + 1], &next[i]))
                return 0;
            if (i + j + 2 <= divisions) {
                if (!frame_sky_draw_vertices(sink, &current[i + 1],
                            &next[i + 1], &next[i]))
                    return 0;
            }
        }
        if (j + 1 < divisions) {
            temporary = current;
            current = next;
            next = temporary;
            if (!frame_sky_grid_vertices(points, j + 2, divisions, next))
                return 0;
        }
    }
    r_native_frame_sky_used = 1;
    return 1;
}

typedef struct {
    r_native_frame_sink_t *sink;
    r_native_world_texture_view_t view;
    float phase_s, phase_t;
    r_native_frame_lightmap_projection_t lightmap_projection;
    const r_native_frame_lightmap_t *lightmap;
    GrMipMapId_t mipmap, fullbright_mipmap;
    uint32_t generation;
    int base_failed;
    int lightmap_uv_valid;
    int packed_mode;
    float lightmap_sow[3], lightmap_tow[3];
    float base_uv[2][2];
    GrVertex vertices[3];
    int lightmap_pending;
    nq_sst_point_t pending_screen[3];
    GrVertex pending_lightmap[3];
    int masked_ready, masked_columns, masked_rows;
    int lightmap_lod_counted;
} r_native_frame_face_draw_t;

static void frame_count_lightmap_face_lod(r_native_frame_face_draw_t *draw)
{
    uint32_t bucket;
    if (!draw || draw->lightmap_lod_counted) return;
    draw->lightmap_lod_counted = 1;
    ++draw->sink->lightmapped_faces;
    if (!draw->lightmap) {
        ++draw->sink->lightmap_lod_unknown_faces;
        return;
    }
    switch ((GrLOD_t)draw->lightmap->lod) {
    case GR_LOD_1: bucket = 0U; break;
    case GR_LOD_2: bucket = 1U; break;
    case GR_LOD_4: bucket = 2U; break;
    case GR_LOD_8: bucket = 3U; break;
    case GR_LOD_16: bucket = 4U; break;
    case GR_LOD_32: bucket = 5U; break;
    default:
        ++draw->sink->lightmap_lod_unknown_faces;
        return;
    }
    ++draw->sink->lightmap_lod_face_counts[bucket];
}

/* Clip in screen space using L/W - boundary/W. Together with the base
 * texture's S/W and T/W, these are affine in the projected triangle. */
typedef struct {
    float x, y, w;
    float base[2], light[2];
} frame_masked_vertex_t;

static unsigned frame_masked_clip(const frame_masked_vertex_t *in, unsigned count,
        unsigned axis, int boundary, int upper, frame_masked_vertex_t *out)
{
    const frame_masked_vertex_t *previous;
    double past;
    unsigned i, emitted = 0;
    if (!count) return 0;
    previous = &in[count - 1U];
    past = previous->light[axis] - (double)boundary * previous->w;
    for (i = 0; i < count; ++i) {
        const frame_masked_vertex_t *current = &in[i];
        double now = current->light[axis] - (double)boundary * current->w;
        if ((past < 0.0 && now > 0.0) || (past > 0.0 && now < 0.0)) {
            /* Always interpolate from the same signed side so neighboring
             * cells produce identical vertices on the shared boundary. */
            const frame_masked_vertex_t *a = past < 0.0 ? previous : current;
            const frame_masked_vertex_t *b = past < 0.0 ? current : previous;
            const double fraction = (past < 0.0 ? -past : -now) /
                    (past < 0.0 ? now - past : past - now);
            frame_masked_vertex_t *cut = &out[emitted++];
            cut->x = (float)(a->x + (b->x - a->x) * fraction);
            cut->y = (float)(a->y + (b->y - a->y) * fraction);
            cut->w = (float)(a->w + (b->w - a->w) * fraction);
            cut->base[0] = (float)(a->base[0] + (b->base[0] - a->base[0]) * fraction);
            cut->base[1] = (float)(a->base[1] + (b->base[1] - a->base[1]) * fraction);
            cut->light[0] = (float)(a->light[0] + (b->light[0] - a->light[0]) * fraction);
            cut->light[1] = (float)(a->light[1] + (b->light[1] - a->light[1]) * fraction);
            cut->light[axis] = boundary * cut->w;
        }
        if (upper ? now <= 0.0 : now >= 0.0) out[emitted++] = *current;
        previous = current;
        past = now;
    }
    return emitted;
}

static void frame_masked_vertex(GrVertex *vertex, const frame_masked_vertex_t *point, float light)
{
    memset(vertex, 0, sizeof(*vertex));
    vertex->x = point->x;
    vertex->y = point->y;
    vertex->ooz = 65535.0f * point->w;
    vertex->oow = point->w;
    vertex->r = vertex->g = vertex->b = light;
    vertex->a = 255.0f;
    vertex->tmuvtx[0].sow = point->base[0];
    vertex->tmuvtx[0].tow = point->base[1];
    vertex->tmuvtx[0].oow = point->w;
}

static unsigned frame_masked_light_cells(const frame_masked_vertex_t triangle[3],
        int columns, int rows)
{
    /* A triangle clipped by four half-planes yields at most seven corners. */
    frame_masked_vertex_t a[8], b[8], strip[8];
    GrVertex vertices[3];
    int lo[2] = {columns - 1, rows - 1}, hi[2] = {0, 0};
    unsigned emitted = 0, axis, i, count;
    int s, t, last_s, last_t;
    for (i = 0; i < 3U; ++i) {
        for (axis = 0; axis < 2U; ++axis) {
            int cell = (int)((double)triangle[i].light[axis] / triangle[i].w);
            if (cell < lo[axis]) lo[axis] = cell;
            if (cell > hi[axis]) hi[axis] = cell;
        }
    }
    if (hi[0] >= columns) hi[0] = columns - 1;
    if (hi[1] >= rows) hi[1] = rows - 1;
    for (t = lo[1]; t <= hi[1]; t = last_t + 1) {
        const byte *row = r_native_frame_lightmap_pixels + t * columns;
        size_t span = (size_t)(hi[0] - lo[0] + 1);
        unsigned strip_count;
        /* Adjacent cells with the same intensity can share a draw region.
         * A uniformly lit face keeps the original triangle stream. */
        for (last_t = t; last_t < hi[1]; ++last_t) {
            const byte *next = r_native_frame_lightmap_pixels + (last_t + 1) * columns;
            if (memcmp(row + lo[0], next + lo[0], span)) break;
        }
        if (t == lo[1]) {
            memcpy(a, triangle, 3U * sizeof(*a));
            count = 3U;
        } else {
            count = frame_masked_clip(triangle, 3U, 1U, t, 0, a);
        }
        if (last_t == hi[1]) {
            memcpy(strip, a, count * sizeof(*strip));
            strip_count = count;
        } else {
            strip_count = frame_masked_clip(a, count, 1U, last_t + 1, 1, strip);
        }
        if (strip_count < 3U) continue;
        for (s = lo[0]; s <= hi[0]; s = last_s + 1) {
            float light = (float)row[s];
            for (last_s = s; last_s < hi[0] && row[last_s + 1] == row[s]; ++last_s) {}
            if (s == lo[0]) {
                memcpy(a, strip, strip_count * sizeof(*a));
                count = strip_count;
            } else {
                count = frame_masked_clip(strip, strip_count, 0U, s, 0, a);
            }
            if (last_s == hi[0]) {
                memcpy(b, a, count * sizeof(*b));
            } else {
                count = frame_masked_clip(a, count, 0U, last_s + 1, 1, b);
            }
            if (count < 3U) continue;
            frame_masked_vertex(&vertices[0], &b[0], light);
            frame_masked_vertex(&vertices[1], &b[1], light);
            for (i = 2U; i < count; ++i) {
                frame_masked_vertex(&vertices[2], &b[i], light);
                frame_submit_triangle_profiled(&vertices[0], &vertices[1], &vertices[2]);
                vertices[1] = vertices[2];
                ++emitted;
            }
        }
    }
    return emitted;
}

static int frame_draw_masked_light(r_native_frame_face_draw_t *draw,
        const msurface_t *surface, const texture_t *texture,
        const r_native_bsp_textured_vertex_t triangle[3])
{
    frame_masked_vertex_t points[3];
    unsigned i, emitted;
    if (!draw->masked_ready) {
        if (!frame_texture_upload(texture, surface, &draw->mipmap, NULL, NULL,
                    1)) return 0;
        draw->masked_columns = draw->masked_rows = 0;
        if (!draw->sink->unlit_world && frame_lightmap_dimensions(surface,
                    &draw->masked_columns, &draw->masked_rows)) {
            r_native_brush_lights_t *brush = draw->sink->brush_lights;
            msurface_t local_surface;
            int lightadj[MAXLIGHTMAPS];
            for (i = 0; i < MAXLIGHTMAPS; ++i) {
                int style = surface->styles[i];
                lightadj[i] = style == 255 ? 0 : d_lightstylevalue[style];
            }
            if (brush) {
                local_surface = *surface;
                local_surface.dlightbits = brush->active;
                local_surface.dlightframe = brush->active ? r_framecount : -1;
                if (brush->active) frame_prepare_brush_lights(brush);
            }
            frame_lightmap_build(brush ? &local_surface : surface,
                    frame_world_grade_material_transfer(texture, NULL),
                    lightadj, draw->masked_columns, draw->masked_rows,
                    draw->masked_columns, draw->masked_rows);
        }
        frame_use_masked_light_pipeline();
        if (r_native_frame_bound_texture != draw->mipmap) {
            frame_world_texture_source(draw->mipmap, 1);
            r_native_frame_bound_texture = draw->mipmap;
            ++draw->sink->texture_binds;
        }
        frame_world_texture_sampler(1);
        draw->masked_ready = 1;
    }

    for (i = 0; i < 3U; ++i) {
        const nq_sst_textured_vertex_t *raster = &triangle[i].raster;
        frame_masked_vertex_t *point = &points[i];
        float max_s, max_t, s, t;
        point->x = raster->screen.x * 0.0625f;
        point->y = raster->screen.y * 0.0625f;
        point->w = raster->reciprocal_w_2_30 * (1.0f / 1073741824.0f);
        point->base[0] = raster->s_over_w_14_18 * (1.0f / 262144.0f) + draw->phase_s * point->w;
        point->base[1] = raster->t_over_w_14_18 * (1.0f / 262144.0f) + draw->phase_t * point->w;
        max_s = surface->extents[0] * 0.0625f * point->w;
        max_t = surface->extents[1] * 0.0625f * point->w;
        s = triangle[i].light_s_over_w_14_18 * (1.0f / 262144.0f);
        t = triangle[i].light_t_over_w_14_18 * (1.0f / 262144.0f);
        point->light[0] = s < 0.0f ? 0.0f : s > max_s ? max_s : s;
        point->light[1] = t < 0.0f ? 0.0f : t > max_t ? max_t : t;
    }
    if (draw->masked_columns > 0 && draw->masked_rows > 0) {
        emitted = frame_masked_light_cells(points, draw->masked_columns, draw->masked_rows);
    } else {
        for (i = 0; i < 3U; ++i)
            frame_masked_vertex(&draw->vertices[i], &points[i], draw->sink->unlit_world ?
                    255.0f : frame_vertex_light(surface, &triangle[i]));
        frame_submit_triangle_profiled(&draw->vertices[0], &draw->vertices[1], &draw->vertices[2]);
        emitted = 1U;
    }
    draw->sink->triangles += emitted;
    if (draw->sink->brush_model) draw->sink->brush_triangles += emitted;
    return 1;
}

static int frame_lightmap_adjacent(const nq_sst_point_t previous[3],
        const r_native_bsp_textured_vertex_t current[3])
{
    const nq_sst_point_t *a = &previous[0], *c = &previous[2];
    const nq_sst_point_t *first = &current[0].raster.screen;
    const nq_sst_point_t *second = &current[1].raster.screen;
    const nq_sst_point_t *last = &current[2].raster.screen;
    int32_t dx, dy, previous_side, current_side;

    /* A quantized fan edge must match exactly with opposite edge order.
     * The two free vertices must lie strictly on opposite sides. The
     * projected 640x480, 1/16-pixel coordinates keep these products in range. */
    if (first->x != a->x || first->y != a->y ||
        second->x != c->x || second->y != c->y)
        return 0;
    dx = c->x - a->x;
    dy = c->y - a->y;
    previous_side = dx * (previous[1].y - a->y) - dy * (previous[1].x - a->x);
    current_side = dx * (last->y - a->y) - dy * (last->x - a->x);
    return (previous_side < 0 && current_side > 0) ||
           (previous_side > 0 && current_side < 0);
}

static void frame_prepare_pending_lightmap(r_native_frame_face_draw_t *draw)
{
    frame_bind_lightmap(draw->lightmap);
    ++draw->sink->lightmap_binds;
    frame_use_single_tmu_lightmap_pipeline();
}

static void frame_draw_pending_lightmap(r_native_frame_face_draw_t *draw)
{
    GrVertex *vertices = draw->pending_lightmap;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_PENDING_LIGHTMAP);
    if (r_native_frame_idle_failed) {
        draw->lightmap_pending = 0;
        BENCH486_PROFILE_LEAVE ();
        return;
    }
    frame_prepare_pending_lightmap(draw);
    frame_submit_triangle_profiled(&vertices[0], &vertices[1], &vertices[2]);
    ++draw->sink->lightmap_passes;
    frame_count_lightmap_face_lod(draw);
    draw->lightmap_pending = 0;
    BENCH486_PROFILE_LEAVE ();
}

/* State-only second-pass switch for fused base+lightmap submission; the
 * bind and pipeline calls write no registers. The bind counter follows the
 * call, matching the unfused two-submit sequence. */
static void frame_apply_lightmap_pipeline(void *context)
{
    r_native_frame_face_draw_t *draw = context;
    frame_bind_lightmap(draw->lightmap);
    ++draw->sink->lightmap_binds;
    frame_use_single_tmu_lightmap_pipeline();
}

static void frame_apply_noop(void *context)
{
    (void)context;
}

#ifdef PROFILE486
static void frame_submit_triangle_pair_profiled(const GrVertex *a,
        const GrVertex *b, const GrVertex *c,
        void (*switch_pass)(void *), void *context,
        const GrVertex *a2, const GrVertex *b2, const GrVertex *c2)
{
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TRIANGLE_SUBMIT);
    grDrawTrianglePaired(a, b, c, switch_pass, context, a2, b2, c2);
    BENCH486_PROFILE_LEAVE ();
}
#else
#define frame_submit_triangle_pair_profiled grDrawTrianglePaired
#endif

/* Zero preserves first-eligible-face behavior; a positive exact face index
 * lets the one-shot input dump target a specific visible BSP face. */
static int frame_texture_oracle_face_matches(uint32_t surface_index)
{
    float target = r_native_texture_oracle_face.value;
    if (target == 0.0f) return 1;
    return target > 0.0f && target <= 65535.0f &&
            target == (float)surface_index;
}

#ifdef PROFILE486
static int frame_texture_upload_profiled(const texture_t *texture,
        const msurface_t *surface, GrMipMapId_t *mipmap,
        GrMipMapId_t *fullbright_mipmap, int *fullbright_fallback,
        int lod_dither)
{
    int result;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TRIANGLE_UPLOAD);
    result = frame_texture_upload(texture, surface, mipmap,
            fullbright_mipmap, fullbright_fallback, lod_dither);
    BENCH486_PROFILE_LEAVE ();
    return result;
}

static int frame_lightmap_upload_profiled(const msurface_t *surface,
        const texture_t *texture,
        const r_native_frame_lightmap_t **lightmap, int *uploaded,
        r_native_brush_lights_t *brush)
{
    int result;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TRIANGLE_UPLOAD);
    result = frame_lightmap_upload(surface, texture, lightmap, uploaded,
            brush);
    BENCH486_PROFILE_LEAVE ();
    return result;
}

static int frame_sky_texture_upload_profiled(const texture_t *texture,
        GrMipMapId_t *mipmap, int *uploaded)
{
    int result;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TRIANGLE_UPLOAD);
    result = frame_sky_texture_upload(texture, mipmap, uploaded);
    BENCH486_PROFILE_LEAVE ();
    return result;
}
#else
#define frame_texture_upload_profiled frame_texture_upload
#define frame_lightmap_upload_profiled frame_lightmap_upload
#define frame_sky_texture_upload_profiled frame_sky_texture_upload
#endif

static int frame_triangle(void *context, uint32_t surface_index,
        const msurface_t *surface, const mtexinfo_t *texinfo,
        const texture_t *texture,
        const r_native_bsp_textured_vertex_t triangle[3])
{
    r_native_frame_face_draw_t *draw = (r_native_frame_face_draw_t *)context;
    r_native_frame_sink_t *sink = draw->sink;
    GrVertex *vertices = draw->vertices;
    GrVertex fullbright_vertices[3];
    GrVertex base_vertices[3];
    int multipass_immediate;
    GrMipMapId_t mipmap, fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    const r_native_frame_lightmap_t *lightmap;
    float *lightmap_sow = draw->lightmap_sow;
    float *lightmap_tow = draw->lightmap_tow;
    int textured, turbulent, sky, opaque_lightmap_base, lightmapped = 0, multipass = 0;
    int lightmap_uploaded, lightmap_uploaded_any;
    int fullbright_fallback = 0;
    int draw_fullbright;
    int sky_uploaded = 0;
    int coords_valid = 1, attempt;
    int reuse_edge = r_native_frame_workspace.retains_projected_edge;
    int packed_mode;
    uint32_t generation;
    uint32_t repeat_s_row, repeat_t_column;
    uint16_t repeat_s_origin, repeat_s_edge, repeat_t_origin, repeat_t_edge;
    float texture_phase_s = 0.0f, texture_phase_t = 0.0f;
    unsigned i, first = 0U;
    r_native_world_texture_view_t *oracle_view = &draw->view;
    (void)texinfo;
    if (!sink || !triangle || r_native_frame_idle_failed) return 0;
    if (r_native_frame_texture_oracle_selected) return 1;
    /* BSP/inline geometry and textures are hunk-owned, not movable alias data.
     * Poll every eight triangles, including within subdivided sky/water faces.
     * No LFB lease is held here; sound loading cannot invalidate these inputs. */
    if ((sink->triangles & 7U) == 0U)
        S_ExtraUpdateDuringRender();
    turbulent = surface && (surface->flags & SURF_DRAWTURB) != 0;
    sky = surface && (surface->flags & SURF_DRAWSKY) != 0;
    textured = texture != NULL && !draw->base_failed;
    if (!sky && !turbulent && textured && surface) {
        double phase_s, phase_t;
        if (!oracle_view->width) {
            if (!r_native_world_texture_view(texture->width, texture->height,
                    surface->texturemins[0], surface->texturemins[1],
                    surface->extents[0], surface->extents[1], oracle_view) ||
                !r_native_world_texture_phase(texture->width, texture->height,
                    surface->texturemins[0], surface->texturemins[1],
                    oracle_view, &phase_s, &phase_t)) {
                Con_Printf("Glide: BSP texture phase failed surface=%lu dims=%lu x %lu extents=(%d,%d)\n",
                        (unsigned long)surface_index,
                        (unsigned long)texture->width,
                        (unsigned long)texture->height,
                        surface->extents[0], surface->extents[1]);
                return 0;
            }
            draw->phase_s = (float)phase_s;
            draw->phase_t = (float)phase_t;
        }
        texture_phase_s = draw->phase_s;
        texture_phase_t = draw->phase_t;
    }
    if (textured && !sky && !turbulent && surface && frame_masked_ap88(texture)) {
        if (frame_draw_masked_light(draw, surface, texture, triangle)) return 1;
        if (r_native_frame_idle_failed) return 0;
        textured = 0;
    }
    /* The temporary AP88 palette and alpha selector may survive consecutive
     * masked faces. Restore them before another pipeline can sample them. */
    frame_finish_masked_light_run();
    if (sky) {
        textured = frame_sky_texture_upload_profiled(texture, &mipmap, &sky_uploaded);
        if (r_native_frame_idle_failed) return 0;
        if (sky_uploaded) ++sink->sky_uploads;
        coords_valid = 0;
    } else if (textured && !turbulent && !sink->unlit_world &&
            r_native_frame_tmu_count >= 1U) {
        unsigned first_uv = 0U;
        if (reuse_edge && draw->lightmap_uv_valid) {
            lightmap_sow[1] = lightmap_sow[2];
            lightmap_tow[1] = lightmap_tow[2];
            first_uv = 2U;
        }
        coords_valid = frame_lightmap_coordinates_profiled(surface, triangle,
                lightmap_sow, lightmap_tow, &draw->lightmap_projection,
                first_uv);
    } else {
        coords_valid = 0;
    }
    draw->lightmap_uv_valid = coords_valid;
    /* A pending pass borrows the current face's resident lightmap.
     * Drain it before a triangle with different coverage or one that
     * could go through texture allocation and reset the arena. */
    if (draw->lightmap_pending &&
        (!coords_valid || !frame_lightmap_adjacent(draw->pending_screen, triangle)))
        frame_draw_pending_lightmap(draw);

    if (!sky && textured && coords_valid) {
        /* Each visitor covers one contiguous face. Reuse completed uploads
         * only while their arena survives, including the shared mask slot. */
        if (draw->lightmap && draw->generation == r_native_frame_arena_generation) {
            lightmap = draw->lightmap;
            mipmap = draw->mipmap;
            fullbright_mipmap = draw->fullbright_mipmap;
            lightmapped = 1;
        } else {
            lightmap_uploaded_any = 0;
            for (attempt = 0; attempt < 3; ++attempt) {
                lightmap_uploaded = 0;
                lightmapped = frame_lightmap_upload_profiled(surface, texture,
                        &lightmap, &lightmap_uploaded, sink->brush_lights);
                if (lightmap_uploaded) lightmap_uploaded_any = 1;
                /* A successful lightmap upload already accounts for any
                 * reset it caused. Only the following upload can stale it. */
                generation = r_native_frame_arena_generation;
                textured = frame_texture_upload_profiled(texture, surface, &mipmap,
                        &fullbright_mipmap, &fullbright_fallback, 1);
                if (!textured || generation == r_native_frame_arena_generation)
                    break;
                lightmapped = 0;
            }
            if (textured && attempt == 3) {
                lightmapped = 0;
                textured = frame_texture_upload_profiled(texture, surface, &mipmap,
                        &fullbright_mipmap, &fullbright_fallback, 1);
            }
            if (textured && lightmapped) {
                if (lightmap_uploaded_any) ++sink->lightmap_uploads;
                if (!fullbright_fallback) {
                    draw->lightmap = lightmap;
                    draw->mipmap = mipmap;
                    draw->fullbright_mipmap = fullbright_mipmap;
                    draw->generation = r_native_frame_arena_generation;
                }
            }
        }

        /* Keep the diagnostic opt-in and use an un-cropped source so the
         * expected CPU texel offsets address the exact staged upload. */
        if (r_native_texture_oracle.value != 0.0f &&
            !r_native_texture_oracle_done &&
            !r_native_frame_texture_oracle_selected &&
            frame_texture_oracle_face_matches(surface_index) &&
            r_native_frame_tmu_count <= 2U && !sink->brush_model &&
            !sky && !turbulent && surface && texture &&
            texture->name[0] != '{' && textured && lightmapped &&
            !oracle_view->cropped && oracle_view->width == texture->width &&
            oracle_view->height == texture->height) {
            if (r_native_frame_tmu_count != 1U ||
                    (frame_texture_oracle_prepare_base_reference(texture,
                         oracle_view) &&
                     frame_texture_oracle_repeat_samples(
                        r_native_frame_texture_pixels,
                        sizeof(r_native_frame_texture_pixels),
                        texture->width, texture->height,
                        &repeat_s_row, &repeat_s_origin, &repeat_s_edge,
                        &repeat_t_column, &repeat_t_origin, &repeat_t_edge))) {
                r_native_frame_texture_oracle_surface = surface;
                r_native_frame_texture_oracle_texture = texture;
                r_native_frame_texture_oracle_selected = 1;
                return 1;
            }
        }

        if (textured && lightmapped && r_native_frame_tmu_count < 2U) {
            multipass = 1;
            lightmapped = 0;
        }
    } else if (!sky && textured) {
        textured = frame_texture_upload_profiled(texture, surface, &mipmap,
                &fullbright_mipmap, &fullbright_fallback, 1);
    }
    if (r_native_frame_idle_failed) return 0;
    opaque_lightmap_base = textured && texture->name[0] != '{' &&
            (multipass || lightmapped ||
             (sink->unlit_world && !sky && !turbulent));
    if (textured) {
        if (sky) frame_use_sky_pipeline();
        else {
            frame_world_indexed_palette_select(1);
            frame_use_textured_pipeline_mode(lightmapped, 0,
                    multipass || (sink->unlit_world && !turbulent), opaque_lightmap_base);
        }
        if (r_native_frame_bound_texture != mipmap) {
            frame_world_texture_source(mipmap, 1);
            frame_world_texture_trace(texture, surface, mipmap, lightmapped,
                    multipass, turbulent, sky, sink->unlit_world);
            r_native_frame_bound_texture = mipmap;
            ++sink->texture_binds;
        }
        frame_world_texture_sampler(1);
        if (lightmapped && r_native_frame_bound_lightmap != lightmap) {
            frame_bind_lightmap(lightmap);
            ++sink->lightmap_binds;
        }
        if (!sky && !turbulent && !sink->unlit_world && r_native_frame_tmu_count >= 1U &&
            !lightmapped && !multipass)
            ++sink->lightmap_fallbacks;
    } else {
        if (sky) {
            ++sink->texture_fallbacks;
            return 1;
        }
        /* Keep a face consistently flat after its base upload failed. */
        draw->base_failed = 1;
        frame_use_flat_pipeline(0);
        ++sink->texture_fallbacks;
        if (!r_native_frame_texture_fallback_reported) {
            Con_Printf("Glide: a BSP texture could not be uploaded; using flat fallback\n");
            r_native_frame_texture_fallback_reported = 1;
        }
    }
    if (sky) {
        nq_sst_textured_vertex_t raster_triangle[3];
        for (i = 0; i < 3U; ++i)
            raster_triangle[i] = triangle[i].raster;
        return frame_sky_draw_triangle(sink, raster_triangle);
    }
    packed_mode = multipass ? 1 : lightmapped ? 2 : 0;
    if (packed_mode && packed_mode == draw->packed_mode && reuse_edge) {
        vertices[1] = vertices[2];
        if (multipass) {
            /* The previous lightmap pass replaced TMU0's base UVs. */
            vertices[0].tmuvtx[0].sow = draw->base_uv[0][0];
            vertices[0].tmuvtx[0].tow = draw->base_uv[0][1];
            vertices[1].tmuvtx[0].sow = draw->base_uv[1][0];
            vertices[1].tmuvtx[0].tow = draw->base_uv[1][1];
        }
        first = 2U;
    }
    draw->packed_mode = packed_mode;
    for (i = first; i < 3; ++i) {
        const nq_sst_textured_vertex_t *raster = &triangle[i].raster;
        float light = textured && !turbulent && !sink->unlit_world &&
                !lightmapped && !multipass ?
                frame_vertex_light(surface, &triangle[i]) : 255.0f;
        memset(&vertices[i], 0, sizeof(vertices[i]));
        vertices[i].x = (float)raster->screen.x * 0.0625f;
        vertices[i].y = (float)raster->screen.y * 0.0625f;
        vertices[i].oow = (float)raster->reciprocal_w_2_30 / 1073741824.0f;
        if (textured) {
            vertices[i].r = light;
            vertices[i].g = light;
            vertices[i].b = light;
            if (turbulent) {
                if (!frame_turbulent_uv(texture, raster,
                            &vertices[i].tmuvtx[0].sow,
                            &vertices[i].tmuvtx[0].tow)) {
                    Con_Printf("Glide: BSP turbulent UV failed surface=%lu vertex=%u texture=%lu x %lu\n",
                            (unsigned long)surface_index, i,
                            (unsigned long)(texture ? texture->width : 0U),
                            (unsigned long)(texture ? texture->height : 0U));
                    return 0;
                }
            } else {
                float reciprocal_w = (float)raster->reciprocal_w_2_30 / 1073741824.0f;
                vertices[i].tmuvtx[0].sow =
                    (float)raster->s_over_w_14_18 / 262144.0f +
                    texture_phase_s * reciprocal_w;
                vertices[i].tmuvtx[0].tow =
                    (float)raster->t_over_w_14_18 / 262144.0f +
                    texture_phase_t * reciprocal_w;
            }
            vertices[i].tmuvtx[0].oow = (float)raster->reciprocal_w_2_30 / 1073741824.0f;
            if (lightmapped) {
                vertices[i].tmuvtx[1].sow = lightmap_sow[i];
                vertices[i].tmuvtx[1].tow = lightmap_tow[i];
                vertices[i].tmuvtx[1].oow = vertices[i].oow;
            }
        } else {
            uint32_t color = frame_surface_color(surface_index);
            vertices[i].r = (float)((color >> 16) & 255U);
            vertices[i].g = (float)((color >> 8) & 255U);
            vertices[i].b = (float)(color & 255U);
        }
        vertices[i].a = 255.0f;
        vertices[i].ooz = 65535.0f * vertices[i].oow;
    }
    draw_fullbright = textured && !sky && !turbulent && !sink->unlit_world &&
            fullbright_mipmap != GR_NULL_MIPMAP_HANDLE;
    if (draw_fullbright) {
        memcpy(fullbright_vertices, vertices, sizeof(draw->vertices));
        if (r_native_frame_world_fullbright_p8 && oracle_view->width &&
            oracle_view->height) {
            uint32_t texture_side = oracle_view->width > oracle_view->height ?
                    oracle_view->width : oracle_view->height;
            float scale_s = (float)texture_side / (float)oracle_view->width;
            float scale_t = (float)texture_side / (float)oracle_view->height;
            for (i = 0; i < 3; ++i) {
                fullbright_vertices[i].tmuvtx[0].sow *= scale_s;
                fullbright_vertices[i].tmuvtx[0].tow *= scale_t;
            }
        }
    }
    /* The one-TMU lightmap pair fuses its two FIFO bursts when the base
     * submits together with its lightmap pass; the deferred-pair shape keeps
     * the base as its own burst. Compute the shape before the base build so
     * each branch submits exactly what the unfused sequence would. */
    multipass_immediate = textured && multipass && !draw->lightmap_pending &&
            !(draw->lightmap == lightmap && !draw_fullbright &&
              !fullbright_fallback && opaque_lightmap_base);
    if (multipass_immediate)
        memcpy(base_vertices, vertices, sizeof(base_vertices));
    else
        frame_submit_triangle_profiled(&vertices[0], &vertices[1], &vertices[2]);
    if (lightmapped) frame_count_lightmap_face_lod(draw);
    if (textured && multipass) {
        draw->base_uv[0][0] = vertices[0].tmuvtx[0].sow;
        draw->base_uv[0][1] = vertices[0].tmuvtx[0].tow;
        draw->base_uv[1][0] = vertices[2].tmuvtx[0].sow;
        draw->base_uv[1][1] = vertices[2].tmuvtx[0].tow;
        for (i = 0; i < 3; ++i) {
            vertices[i].tmuvtx[0].sow = lightmap_sow[i];
            vertices[i].tmuvtx[0].tow = lightmap_tow[i];
        }
        if (draw->lightmap_pending) {
            /* The second base pass has completed. Submit the pair's two
             * disjoint lightmap triangles with a single texture bind. */
            if (r_native_frame_idle_failed) {
                draw->lightmap_pending = 0;
                ++sink->lightmap_passes;
            } else {
                frame_prepare_pending_lightmap(draw);
                frame_submit_triangle_pair_profiled(
                        &draw->pending_lightmap[0], &draw->pending_lightmap[1],
                        &draw->pending_lightmap[2], frame_apply_noop, NULL,
                        &vertices[0], &vertices[1], &vertices[2]);
                ++sink->lightmap_passes;
                frame_count_lightmap_face_lod(draw);
                draw->lightmap_pending = 0;
                ++sink->lightmap_passes;
            }
        } else if (!multipass_immediate) {
            for (i = 0; i < 3U; ++i)
                draw->pending_screen[i] = triangle[i].raster.screen;
            memcpy(draw->pending_lightmap, vertices, sizeof(draw->vertices));
            draw->lightmap_pending = 1;
        } else {
            frame_submit_triangle_pair_profiled(
                    &base_vertices[0], &base_vertices[1], &base_vertices[2],
                    frame_apply_lightmap_pipeline, draw,
                    &vertices[0], &vertices[1], &vertices[2]);
            ++sink->lightmap_passes;
        }
    }
    if (draw_fullbright) {
        for (i = 0; i < 3; ++i) {
            fullbright_vertices[i].r = 255.0f;
            fullbright_vertices[i].g = 255.0f;
            fullbright_vertices[i].b = 255.0f;
            fullbright_vertices[i].a = 255.0f;
        }
        frame_use_fullbright_pipeline(r_native_frame_world_fullbright_p8, 0);
        if (r_native_frame_bound_texture != fullbright_mipmap) {
            frame_world_texture_source(fullbright_mipmap, 1);
            r_native_frame_bound_texture = fullbright_mipmap;
            ++sink->texture_binds;
        }
        frame_world_texture_sampler(1);
        frame_submit_triangle_profiled(&fullbright_vertices[0], &fullbright_vertices[1],
                &fullbright_vertices[2]);
        if (r_native_frame_world_fullbright_p8)
            r_native_frame_fullbright_p8_scratch_in_flight = 1;
        ++sink->fullbright_passes;
        /* The following surface may use either the one-TMU or two-TMU
         * lightmap path. Restore the normal texture/depth state now. */
        frame_use_textured_pipeline_mode(lightmapped, 0, multipass, opaque_lightmap_base);
    } else if (textured && !sky && !turbulent && !sink->unlit_world &&
            fullbright_fallback) {
        ++sink->fullbright_fallbacks;
    }
    ++sink->triangles;
    if (turbulent) ++sink->turbulent_triangles;
    if (sink->brush_model) ++sink->brush_triangles;
    return 1;
}

#ifdef PROFILE486
static int frame_triangle_profiled(void *context, uint32_t surface_index,
        const msurface_t *surface, const mtexinfo_t *texinfo,
        const texture_t *texture,
        const r_native_bsp_textured_vertex_t triangle[3])
{
    int result;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_TRIANGLE_CALLBACK);
    result = frame_triangle(context, surface_index, surface, texinfo,
            texture, triangle);
    BENCH486_PROFILE_LEAVE ();
    return result;
}
#else
#define frame_triangle_profiled frame_triangle
#endif

static uintptr_t frame_face_texture_key(const r_native_frame_face_t *face)
{
    return face ? (uintptr_t)face->texture : 0U;
}

static void frame_sort_face_batch(uint32_t count)
{
    uint32_t gap, i;
    /* Shell sort keeps the 486 stack flat and bounds scratch to this batch. */
    for (gap = count >> 1; gap; gap >>= 1) {
        for (i = gap; i < count; ++i) {
            r_native_frame_face_t value = r_native_frame_faces[i];
            uint32_t j = i;
            while (j >= gap && frame_face_texture_key(&value) <
                    frame_face_texture_key(&r_native_frame_faces[j - gap])) {
                r_native_frame_faces[j] = r_native_frame_faces[j - gap];
                j -= gap;
            }
            r_native_frame_faces[j] = value;
        }
    }
}

static int frame_face_planes(const r_native_bsp_camera_t *camera,
        r_native_frame_face_plane_t planes[R_NATIVE_FACE_CLIP_PLANES])
{
    const nq_sst_projection_t *view = &camera->projection;
    double along[R_NATIVE_FACE_CLIP_PLANES], across[R_NATIVE_FACE_CLIP_PLANES];
    unsigned axis, index;
    for (axis = 0; axis < 3U; ++axis) {
        if (!(camera->origin[axis] >= -32768.0 && camera->origin[axis] <= 32767.0 &&
            camera->right[axis] >= -2.0 && camera->right[axis] <= 2.0 &&
            camera->up[axis] >= -2.0 && camera->up[axis] <= 2.0 &&
            camera->forward[axis] >= -2.0 && camera->forward[axis] <= 2.0))
            return 0;
    }
    if (!(view->scale_x >= 1.0 / NQ_SST_CLIP_LIMIT && view->scale_x <= 4096.0 &&
          view->scale_y >= 1.0 / NQ_SST_CLIP_LIMIT && view->scale_y <= 4096.0))
        return 0;
    along[0] = 1.0;
    along[1] = view->center_x - view->left;
    along[2] = view->right - view->center_x;
    along[3] = view->center_y - view->top;
    along[4] = view->bottom - view->center_y;
    along[5] = -1.0;
    across[0] = across[5] = 0.0;
    across[1] = view->scale_x;
    across[2] = -view->scale_x;
    across[3] = -view->scale_y;
    across[4] = view->scale_y;
    for (index = 0; index < R_NATIVE_FACE_CLIP_PLANES; ++index) {
        r_native_frame_face_plane_t *plane = &planes[index];
        const double *side = index < 3U ? camera->right : camera->up;
        plane->offset = index == 0U ? -view->near_z :
                (index == 5U ? view->far_z : 0.0);
        for (axis = 0; axis < 3U; ++axis) {
            double n = along[index] * camera->forward[axis] + across[index] * side[axis];
            plane->normal[axis] = n;
            plane->corner[axis] = n < 0.0 ? axis : axis + 3U;
            plane->offset -= n * camera->origin[axis];
        }
    }
    return 1;
}

/* -1 rejects the face, 1 proves containment, and 0 requires clipping. */
static int frame_face_classify(r_native_frame_face_bounds_t *bounds,
        const r_native_frame_face_plane_t planes[R_NATIVE_FACE_CLIP_PLANES])
{
    unsigned tested, index = bounds->first_plane;
    int contained = 1;
    for (tested = 0; tested < R_NATIVE_FACE_CLIP_PLANES; ++tested) {
        const r_native_frame_face_plane_t *plane = &planes[index];
        unsigned x = plane->corner[0], y = plane->corner[1], z = plane->corner[2];
        /* The margin exceeds roundoff for the bounded world and camera inputs.
         * Reject with the maximizing corner and prove containment with the
         * opposite corner. Once containment is lost, only test for rejection. */
        if (plane->offset + plane->normal[0] * bounds->corner[x] +
                plane->normal[1] * bounds->corner[y] +
                plane->normal[2] * bounds->corner[z] < -0.25) {
            bounds->first_plane = (uint8_t)index;
            return -1;
        }
        if (contained && plane->offset +
                plane->normal[0] * bounds->corner[3U - x] +
                plane->normal[1] * bounds->corner[5U - y] +
                plane->normal[2] * bounds->corner[7U - z] <= 0.25)
            contained = 0;
        if (++index == R_NATIVE_FACE_CLIP_PLANES) index = 0;
    }
    return contained;
}

/* VisitGlideFace has just verified the ring and texture. World geometry and
 * static texture inputs are immutable while this map lease is alive. */
static void frame_record_face_bounds(const model_t *world,
        const r_native_frame_face_t *face, r_native_frame_face_bounds_t *bounds)
{
    const msurface_t *surface = &world->surfaces[face->surface_index];
    float minimum[3] = {32767.0f, 32767.0f, 32767.0f};
    float maximum[3] = {-32768.0f, -32768.0f, -32768.0f};
    unsigned i, axis;
    bounds->key = (uint16_t)(face->surface_index + 1U);
    bounds->valid = 0;
    bounds->first_plane = 0;
    if (surface->texinfo->texture != face->texture ||
            face->texture->anim_total || face->texture->alternate_anims)
        return;
    for (i = 0; i < (unsigned)surface->numedges; ++i) {
        int edge = world->surfedges[surface->firstedge + i];
        unsigned vertex = edge < 0 ? world->edges[-edge].v[1] : world->edges[edge].v[0];
        const float *position = world->vertexes[vertex].position;
        for (axis = 0; axis < 3U; ++axis) {
            float value = position[axis];
            if (!(value >= -32768.0f && value <= 32767.0f)) return;
            if (value < minimum[axis]) minimum[axis] = value;
            if (value > maximum[axis]) maximum[axis] = value;
        }
    }
    for (axis = 0; axis < 3U; ++axis) {
        int lo = (int)minimum[axis], hi = (int)maximum[axis];
        bounds->corner[axis] = (int16_t)(lo - (lo > minimum[axis]));
        bounds->corner[axis + 3U] = (int16_t)(hi + (hi < maximum[axis]));
    }
    bounds->valid = 1;
}

static int frame_flush_face_batch(const model_t *model,
        const r_native_bsp_camera_t *camera, uint32_t *face_count,
        r_native_frame_sink_t *sink, r_native_bsp_transform_cache_t *transforms,
        const r_native_frame_face_plane_t *planes)
{
    uint32_t i;
    if (!model || !camera || !face_count || !sink) {
        Con_Printf("Glide: BSP face batch failed reason=1\n");
        return -1;
    }
    if (!*face_count) return 1;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_SORT);
    frame_sort_face_batch(*face_count);
    BENCH486_PROFILE_LEAVE ();
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_LOOP);
    for (i = 0; i < *face_count; ++i) {
        const r_native_frame_face_t *face = &r_native_frame_faces[i];
        r_native_frame_face_bounds_t *bounds = NULL;
        r_native_frame_face_draw_t draw;
        uint32_t emitted = 0;
        int contained = 0, ring_validated = 0;
        nq_bsp_result_t visited;
        BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_SETUP);
        if (planes) {
            uint32_t index = face->surface_index;
            bounds = &r_native_frame_face_bounds[index & (R_NATIVE_FACE_BOUNDS_SLOTS - 1U)];
            /* The key is published only after the checked visitor succeeds
             * for this face in the current world. Bounds may be unavailable
             * independently of the validated ring. */
            ring_validated = bounds->key == index + 1U;
            if (ring_validated && bounds->valid) {
                contained = frame_face_classify(bounds, planes);
                if (0 > contained)
                    BENCH486_PROFILE_LEAVE ();
                if (contained < 0) continue;
            }
        }
        draw.sink = sink;
        draw.view.width = 0U;
        draw.lightmap_projection.ready = 0;
        draw.lightmap = NULL;
        draw.base_failed = 0;
        draw.lightmap_uv_valid = 0;
        draw.packed_mode = 0;
        draw.lightmap_pending = 0;
        draw.lightmap_lod_counted = 0;
        draw.masked_ready = 0;
#ifdef NQ_DOS_SST1
        if (r_native_raster_trace_frame >= 0) {
            r_native_raster_trace_face = face->surface_index;
            frame_raster_trace_surface(model, face->surface_index, face->texture,
                    sink->brush_lights ? sink->brush_lights->pass : 0);
            frame_world_lightmap_surface(model, face->surface_index);
        }
#endif
        BENCH486_PROFILE_LEAVE ();
        BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_VISIT);
        visited = R_NativeBSP_VisitGlideFace(model,
                face->surface_index, face->texture, camera,
                &r_native_frame_workspace, transforms, contained, ring_validated,
                frame_triangle_profiled, &draw, &emitted);
        BENCH486_PROFILE_LEAVE ();
        if (draw.lightmap_pending)
            frame_draw_pending_lightmap(&draw);
        if (visited == NQ_BSP_UNSUPPORTED) {
            ++sink->unsupported_faces;
            continue;
        }
        if (visited != NQ_BSP_OK) {
            Con_Printf("Glide: BSP face batch failed result=%lu batch=%lu surface=%lu faces=%lu\n",
                    (unsigned long)visited, (unsigned long)i,
                    (unsigned long)face->surface_index,
                    (unsigned long)*face_count);
            Con_Printf("Glide: BSP face failure stage=%lu\n",
                    (unsigned long)r_native_frame_workspace.failure_stage);
            if (r_native_frame_workspace.failure_stage == 4U)
                Con_Printf("Glide: BSP UV overflow vertex=%lu s=%.3f t=%.3f reciprocal_z=%.9f uv_scale=%.9f\n",
                        (unsigned long)r_native_frame_workspace.failure_vertex,
                        r_native_frame_workspace.failure_s,
                        r_native_frame_workspace.failure_t,
                        r_native_frame_workspace.failure_reciprocal_z,
                        r_native_frame_workspace.failure_uv_scale);
            if (r_native_frame_workspace.failure_stage == 9U)
                Con_Printf("Glide: BSP lightmap coordinate overflow vertex=%lu sample=(%.3f,%.3f) reciprocal_z=%.9f\n",
                        (unsigned long)r_native_frame_workspace.failure_vertex,
                        r_native_frame_workspace.failure_s,
                        r_native_frame_workspace.failure_t,
                        r_native_frame_workspace.failure_reciprocal_z);
            if (r_native_frame_workspace.failure_stage == 4U) {
                const msurface_t *failed_surface =
                        &model->surfaces[face->surface_index];
                Con_Printf("Glide: UV bounds mins=(%d,%d) extents=(%d,%d) texture=%lu x %lu\n",
                        failed_surface->texturemins[0],
                        failed_surface->texturemins[1],
                        failed_surface->extents[0], failed_surface->extents[1],
                        (unsigned long)face->texture->width,
                        (unsigned long)face->texture->height);
                Con_Printf("Glide: UV inputs bary=(%.4f,%.4f,%.4f) source=(%.3f,%.3f)(%.3f,%.3f)(%.3f,%.3f)\n",
                        r_native_frame_workspace.failure_barycentric[0],
                        r_native_frame_workspace.failure_barycentric[1],
                        r_native_frame_workspace.failure_barycentric[2],
                        r_native_frame_workspace.failure_source_coordinates[0][0],
                        r_native_frame_workspace.failure_source_coordinates[0][1],
                        r_native_frame_workspace.failure_source_coordinates[1][0],
                        r_native_frame_workspace.failure_source_coordinates[1][1],
                        r_native_frame_workspace.failure_source_coordinates[2][0],
                        r_native_frame_workspace.failure_source_coordinates[2][1]);
                Con_Printf("Glide: UV axes s=(%.3f,%.3f,%.3f,%.3f) t=(%.3f,%.3f,%.3f,%.3f)\n",
                        failed_surface->texinfo->vecs[0][0],
                        failed_surface->texinfo->vecs[0][1],
                        failed_surface->texinfo->vecs[0][2],
                        failed_surface->texinfo->vecs[0][3],
                        failed_surface->texinfo->vecs[1][0],
                        failed_surface->texinfo->vecs[1][1],
                        failed_surface->texinfo->vecs[1][2],
                        failed_surface->texinfo->vecs[1][3]);
            }
            BENCH486_PROFILE_LEAVE ();
            return -1;
        }
        if (bounds && bounds->key != face->surface_index + 1U)
            frame_record_face_bounds(model, face, bounds);
        if (emitted) {
            ++sink->faces;
            if (model->surfaces[face->surface_index].flags & SURF_DRAWTURB)
                ++sink->turbulent_faces;
            if (model->surfaces[face->surface_index].flags & SURF_DRAWSKY)
                ++sink->sky_faces;
            if (sink->brush_model) ++sink->brush_faces;
        }
        if (r_native_frame_texture_oracle_selected) break;
    }
    *face_count = 0;
    BENCH486_PROFILE_LEAVE ();
    return 1;
}

static int frame_face_side(const model_t *model, const mplane_t *plane,
        const double camera_origin[3])
{
    uint32_t plane_index;
    double side;
    if (!frame_member_index(model->planes, (uint32_t)model->numplanes,
                sizeof(*model->planes), plane, &plane_index))
        return -2;
    (void)plane_index;
    side = camera_origin[0] * plane->normal[0] +
        camera_origin[1] * plane->normal[1] +
        camera_origin[2] * plane->normal[2] - plane->dist;
    if (!frame_finite(side)) return -2;
    if (side > BACKFACE_EPSILON) return 1;
    if (side < -BACKFACE_EPSILON) return -1;
    return 0;
}

static int frame_face_visible(const model_t *model, const msurface_t *surface,
        const double camera_origin[3], r_native_frame_plane_side_t *cache)
{
    const mplane_t *plane = surface->plane;
    int side;
    if (cache && plane) {
        r_native_frame_plane_side_t *entry = &cache[((uintptr_t)plane >> 2) &
                (R_NATIVE_WORLD_PLANE_SLOTS - 1U)];
        if (entry->plane != plane) {
            side = frame_face_side(model, plane, camera_origin);
            if (side == -2) return -1;
            entry->side = side;
            entry->plane = plane;
        }
        side = entry->side;
    } else {
        side = frame_face_side(model, plane, camera_origin);
        if (side == -2) return -1;
    }
    return side == ((surface->flags & SURF_PLANEBACK) ? -1 : 1);
}

static int frame_render_scene_failure(const char *phase, uint32_t reason,
        uint32_t leaf_index, uint32_t surface_index, uint32_t face_count)
{
    Con_Printf("Glide: BSP %s failed reason=%lu leaf=%lu surface=%lu faces=%lu\n",
            phase, (unsigned long)reason, (unsigned long)leaf_index,
            (unsigned long)surface_index, (unsigned long)face_count);
    return -1;
}

/* The world lease owns immutable marksurface tables. Visibility can change
 * inside that lease, and efrags can change even while the PVS stays fixed.
 * Keep the BSP face order on a cache hit and still collect entities per view. */
static int frame_collect_visible_faces(const model_t *world)
{
    uint32_t leaf_index;
    int reuse = r_native_frame_pvs_valid &&
            r_native_frame_pvs_visframe == r_visframecount;
    if (!reuse) {
        r_native_frame_pvs_valid = 0;
        r_native_frame_pvs_face_count = 0U;
        memset(r_native_frame_seen, 0, sizeof(r_native_frame_seen));
    }
    for (leaf_index = 1; leaf_index <= (uint32_t)world->numleafs; ++leaf_index) {
        mleaf_t *leaf = &world->leafs[leaf_index];
        uint32_t marks_count;
        uint32_t offset, j;
        if (leaf->visframe != r_visframecount || leaf->contents == CONTENTS_SOLID)
            continue;
        if (leaf->nummarksurfaces < 0)
            return frame_render_scene_failure("visible-faces", 2U,
                    leaf_index, 0U, r_native_frame_pvs_face_count);
        /* The classic BSP walk collects entities from each PVS leaf before
         * drawing its surfaces. This renderer owns the leaf walk, so refresh
         * cl_visedicts here; leaves without marksurfaces can still own efrags. */
        if (leaf->efrags) R_StoreEfrags(&leaf->efrags);
        if (reuse || !leaf->nummarksurfaces) continue;
        marks_count = (uint32_t)leaf->nummarksurfaces;
        if (!frame_member_index(world->marksurfaces,
                    (uint32_t)world->nummarksurfaces,
                    sizeof(*world->marksurfaces), leaf->firstmarksurface, &offset) ||
            marks_count > (uint32_t)world->nummarksurfaces - offset)
            return frame_render_scene_failure("visible-faces", 3U,
                    leaf_index, 0U, r_native_frame_pvs_face_count);
        for (j = 0; j < marks_count; ++j) {
            msurface_t *surface = world->marksurfaces[offset + j];
            uint32_t surface_index, bit;
            if (!frame_member_index(world->surfaces, (uint32_t)world->numsurfaces,
                        sizeof(*world->surfaces), surface, &surface_index))
                return frame_render_scene_failure("visible-faces", 4U,
                        leaf_index, 0U, r_native_frame_pvs_face_count);
            bit = 1U << (surface_index & 7U);
            if (r_native_frame_seen[surface_index >> 3] & bit) continue;
            r_native_frame_seen[surface_index >> 3] |= (uint8_t)bit;
            r_native_frame_pvs_faces[r_native_frame_pvs_face_count++] =
                    (uint16_t)surface_index;
        }
    }
    r_native_frame_pvs_visframe = r_visframecount;
    r_native_frame_pvs_valid = 1;
    return 1;
}

static int frame_render_visible_faces(r_native_frame_sink_t *sink)
{
    model_t *world = cl.worldmodel;
    r_native_bsp_camera_t camera;
    r_native_frame_face_plane_t view_planes[R_NATIVE_FACE_CLIP_PLANES];
    const r_native_frame_face_plane_t *planes = NULL;
    uint32_t i;
    uint32_t face_count = 0;
    int result = 1;
    if (!frame_model_tables_valid(world) || !frame_camera(&camera) || !r_viewleaf)
        return frame_render_scene_failure("visible-faces", 1U, 0U, 0U, 0U);
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_BSP_COLLECT);
    result = frame_collect_visible_faces(world);
    BENCH486_PROFILE_LEAVE ();
    if (result < 0) return -1;
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_SCAN);
    if (!r_native_frame_texture_oracle_selected && frame_face_planes(&camera, view_planes))
        planes = view_planes;
    memset(r_native_frame_world_transforms.vertex_keys, 0,
            sizeof(r_native_frame_world_transforms.vertex_keys));
    memset(r_native_frame_world_transforms.texture_members, 0,
            sizeof(r_native_frame_world_transforms.texture_members));
    /* Reuse the camera side of each checked plane within this world view.
     * Brush entities supply their own local camera. */
    memset(r_native_frame_world_plane_sides, 0, sizeof(r_native_frame_world_plane_sides));
    for (i = 0; i < r_native_frame_pvs_face_count; ++i) {
        uint32_t surface_index = r_native_frame_pvs_faces[i];
        const msurface_t *surface = &world->surfaces[surface_index];
        uint32_t texinfo_index;
        texture_t *animated_texture;
        int visible;
        if ((surface->flags & (SURF_DRAWBACKGROUND | SURF_DRAWSPRITE)) ||
            ((surface->flags & SURF_DRAWTILED) &&
             !(surface->flags & (SURF_DRAWTURB | SURF_DRAWSKY))))
            continue;
        visible = frame_face_visible(world, surface, camera.origin,
                r_native_frame_world_plane_sides);
        if (visible < 0) {
            result = frame_render_scene_failure("visible-faces", 5U,
                    0U, surface_index, face_count);
            goto face_scan_done;
        }
        if (!visible) continue;
        if (!frame_member_index(world->texinfo, (uint32_t)world->numtexinfo,
                    sizeof(*world->texinfo), surface->texinfo, &texinfo_index)) {
            result = frame_render_scene_failure("visible-faces", 6U,
                    0U, surface_index, face_count);
            goto face_scan_done;
        }
        animated_texture = world->texinfo[texinfo_index].texture;
        if (!animated_texture) {
            result = frame_render_scene_failure("visible-faces", 7U,
                    0U, surface_index, face_count);
            goto face_scan_done;
        }
        if (!R_NativeBSP_TextureMemberCached(world, animated_texture, &r_native_frame_world_transforms)) {
            result = frame_render_scene_failure("visible-faces", 8U,
                    0U, surface_index, face_count);
            goto face_scan_done;
        }
        animated_texture = R_TextureAnimation(animated_texture);
        if (!animated_texture) {
            result = frame_render_scene_failure("visible-faces", 9U,
                    0U, surface_index, face_count);
            goto face_scan_done;
        }
        r_native_frame_faces[face_count].surface_index = surface_index;
        r_native_frame_faces[face_count].texture = animated_texture;
        ++face_count;
        if (face_count == R_NATIVE_FACE_BATCH_CAPACITY) {
            int batch_result;
            BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_BATCH);
            batch_result = frame_flush_face_batch(world, &camera, &face_count,
                    sink, &r_native_frame_world_transforms, planes);
            BENCH486_PROFILE_LEAVE ();
            if (batch_result < 0) {
                result = frame_render_scene_failure("visible-faces", 10U,
                        0U, surface_index, face_count);
                goto face_scan_done;
            }
            if (r_native_frame_texture_oracle_selected) goto face_scan_done;
        }
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_BATCH);
    result = frame_flush_face_batch(world, &camera, &face_count,
            sink, &r_native_frame_world_transforms, planes);
    BENCH486_PROFILE_LEAVE ();
    if (result < 0)
        result = frame_render_scene_failure("visible-faces", 11U,
                0U, 0U, face_count);
    else
        result = 1;
face_scan_done:
    BENCH486_PROFILE_LEAVE ();
    return result;
}

static int frame_render_brush_model(model_t *model,
        const r_native_bsp_camera_t *camera, r_native_frame_sink_t *sink,
        uint32_t *submitted_faces)
{
    uint32_t face_count = 0;
    uint32_t first, count, i, before;
    int batch_result;
    if (!model || !camera || !sink || !submitted_faces ||
        !frame_model_tables_valid(model) || model->firstmodelsurface < 0 ||
        model->nummodelsurfaces <= 0 ||
        model->firstmodelsurface > model->numsurfaces ||
        model->nummodelsurfaces > model->numsurfaces - model->firstmodelsurface)
        return -1;
    first = (uint32_t)model->firstmodelsurface;
    count = (uint32_t)model->nummodelsurfaces;
    before = sink->faces;
    sink->brush_model = 1;
    for (i = 0; i < count; ++i) {
        uint32_t surface_index = first + i;
        uint32_t texinfo_index;
        msurface_t *surface = &model->surfaces[surface_index];
        texture_t *animated_texture;
        int visible;
        if ((surface->flags & (SURF_DRAWBACKGROUND | SURF_DRAWSPRITE)) ||
            ((surface->flags & SURF_DRAWTILED) &&
             !(surface->flags & (SURF_DRAWTURB | SURF_DRAWSKY))))
            continue;
        visible = frame_face_visible(model, surface, camera->origin, NULL);
        if (visible < 0) {
            sink->brush_model = 0;
            return -1;
        }
        if (!visible) continue;
        if (!frame_member_index(model->texinfo, (uint32_t)model->numtexinfo,
                    sizeof(*model->texinfo), surface->texinfo, &texinfo_index)) {
            sink->brush_model = 0;
            return -1;
        }
        animated_texture = model->texinfo[texinfo_index].texture;
        if (!animated_texture) {
            sink->brush_model = 0;
            return -1;
        }
        if (!R_NativeBSP_TextureMember(model, animated_texture)) {
            sink->brush_model = 0;
            return -1;
        }
        animated_texture = R_TextureAnimation(animated_texture);
        if (!animated_texture) {
            sink->brush_model = 0;
            return -1;
        }
        r_native_frame_faces[face_count].surface_index = surface_index;
        r_native_frame_faces[face_count].texture = animated_texture;
        ++face_count;
        if (face_count == R_NATIVE_FACE_BATCH_CAPACITY) {
            BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_BATCH);
            batch_result = frame_flush_face_batch(model, camera,
                    &face_count, sink, NULL, NULL);
            BENCH486_PROFILE_LEAVE ();
            if (batch_result < 0) {
                sink->brush_model = 0;
                return -1;
            }
        }
    }
    BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_FACE_BATCH);
    batch_result = frame_flush_face_batch(model, camera,
            &face_count, sink, NULL, NULL);
    BENCH486_PROFILE_LEAVE ();
    if (batch_result < 0) {
        sink->brush_model = 0;
        return -1;
    }
    sink->brush_model = 0;
    *submitted_faces = sink->faces - before;
    return 1;
}

static int frame_render_brush_entities(r_native_frame_sink_t *sink)
{
    r_native_brush_lights_t lights;
    const dlight_t *saved_light_source = r_native_lightmap_lights;
    texture_t **saved_grade_textures = r_native_frame_grade_textures;
    int saved_grade_texture_count = r_native_frame_grade_texture_count;
    vec3_t saved_vpn, saved_vup, saved_vright;
    vec3_t saved_modelorg, saved_worldmodelorg, saved_entorigin;
    mvertex_t *saved_vertex_base;
    entity_t *saved_entity;
    int entity_index, result = 1, active_lights_known = 0;
    uint32_t active_lights = 0U;
    if (!sink) return -1;
    if (!r_drawentities.value) return 1;

    saved_entity = currententity;
    saved_vertex_base = r_pcurrentvertbase;
    VectorCopy(vpn, saved_vpn);
    VectorCopy(vup, saved_vup);
    VectorCopy(vright, saved_vright);
    VectorCopy(modelorg, saved_modelorg);
    VectorCopy(r_worldmodelorg, saved_worldmodelorg);
    VectorCopy(r_entorigin, saved_entorigin);
    for (entity_index = 0; entity_index < cl_numvisedicts; ++entity_index) {
        entity_t *entity = cl_visedicts[entity_index];
        model_t *model;
        r_native_bsp_camera_t camera;
        uint32_t submitted_faces = 0;
        if (!entity || !entity->model || entity->model->type != mod_brush)
            continue;
        model = entity->model;
        /* Standalone maps/*.bsp models start their local surface array at 0.
         * Only the world model itself is excluded from this entity pass. */
        if (model == cl.worldmodel)
            continue;
        if (!frame_model_tables_valid(model) || model->hulls[0].firstclipnode < 0 ||
            model->hulls[0].firstclipnode >= model->numnodes) {
            if (!r_native_frame_invalid_model_reported) {
                Con_Printf("Glide: skipping an invalid brush entity model\n");
                r_native_frame_invalid_model_reported = 1;
            }
            continue;
        }
        currententity = entity;
        VectorCopy(entity->origin, r_entorigin);
        VectorSubtract(r_origin, r_entorigin, modelorg);
        VectorCopy(modelorg, r_worldmodelorg);
        r_pcurrentvertbase = model->vertexes;
        /* R_RotateBmodel updates these in place. Each brush starts in world space. */
        VectorCopy(saved_vpn, vpn);
        VectorCopy(saved_vup, vup);
        VectorCopy(saved_vright, vright);
        R_RotateBmodel();
        if (!frame_camera(&camera)) {
            result = -1;
            break;
        }
        camera.origin[0] = modelorg[0];
        camera.origin[1] = modelorg[1];
        camera.origin[2] = modelorg[2];

        if (!active_lights_known) {
            unsigned light_index;
            active_lights_known = 1;
            if (!r_fullbright.value && cl.worldmodel->lightdata) {
                for (light_index = 0; light_index < MAX_DLIGHTS; ++light_index) {
                    const dlight_t *light = &cl_dlights[light_index];
                    if (light->die < cl.time || light->radius <= 0.0f) continue;
                    active_lights |= 1U << light_index;
                }
            }
        }
        lights.active = active_lights;
        lights.changed = 0U;
        lights.pass = entity_index + 1;
        lights.prepared = 0;
        lights.reuse_drained = 0;
        if (lights.active)
            lights.changed = frame_brush_light_changes(
                    &r_native_frame_brush_light_history[entity_index], entity);

        sink->brush_lights = &lights;
        /* Standalone BSP textures are outside the world's table. Resolve
         * their material/animation fit in their owning model, then restore
         * the world context even when the brush traversal reports failure. */
        r_native_frame_grade_textures = model->textures;
        r_native_frame_grade_texture_count = model->numtextures;
        result = frame_render_brush_model(model, &camera, sink,
                &submitted_faces);
        r_native_frame_grade_textures = saved_grade_textures;
        r_native_frame_grade_texture_count = saved_grade_texture_count;
        r_native_lightmap_lights = saved_light_source;
        sink->brush_lights = NULL;
        if (result < 0) {
            result = -1;
            break;
        }
        if (submitted_faces) ++sink->brush_entities;
    }

    currententity = saved_entity;
    r_pcurrentvertbase = saved_vertex_base;
    VectorCopy(saved_vpn, vpn);
    VectorCopy(saved_vup, vup);
    VectorCopy(saved_vright, vright);
    VectorCopy(saved_modelorg, modelorg);
    VectorCopy(saved_worldmodelorg, r_worldmodelorg);
    VectorCopy(saved_entorigin, r_entorigin);
    R_TransformFrustum();
    return result;
}

static int frame_render_scene_with_fp(r_native_frame_sink_t *sink)
{
    uint16_t saved, native;
    int result;
    __asm__ __volatile__("fnstcw %0" : "=m" (saved));
    native = (uint16_t)((saved & (uint16_t)~0x0f00U) | 0x0200U);
    __asm__ __volatile__("fldcw %0" : : "m" (native));
#ifdef NQ_DOS_SST1
    frame_raster_trace_begin();
#endif
    result = frame_render_visible_faces(sink);
#ifdef NQ_DOS_SST1
    if (r_native_raster_trace_mode != 2) frame_raster_trace_end(result);
#endif
    if (result >= 0 && !r_native_frame_texture_oracle_selected) {
        BENCH486_PROFILE_ENTER (BENCH486_PROFILE_NATIVE_BRUSH_ENTITIES);
        result = frame_render_brush_entities(sink);
        BENCH486_PROFILE_LEAVE ();
        if (result < 0)
            Con_Printf("Glide: BSP brush-entity traversal failed\n");
    }
    frame_finish_masked_light_run();
#ifdef NQ_DOS_SST1
    if (r_native_raster_trace_mode == 2) frame_raster_trace_end(result);
#endif
    __asm__ __volatile__("fldcw %0" : : "m" (saved));
    return result;
}

static int frame_render(void *context)
{
    r_native_frame_owner_t *owner = (r_native_frame_owner_t *)context;
    r_native_frame_sink_t sink;
    model_t *world;
    uint32_t view_leaf_index;
    int scene;
    entity_t *saved_entity;
    if (!owner || !owner->glide_open || r_native_frame_overlay_life_open ||
        r_native_frame_idle_failed)
        return -1;
    if (r_native_lfb_capture.value != 0.0f &&
            !r_native_lfb_capture_attempted) {
        r_native_lfb_bsp_stats.frame = -1;
        r_native_lfb_bsp_stats.world = NULL;
    }
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_texture_oracle_surface = NULL;
    r_native_frame_texture_oracle_texture = NULL;
    r_native_frame_lightmap_update_idle_done = 0;
    r_native_frame_lightmap_allocation_blocked = 0;
    if (r_native_frame_base_retry_failed)
        memset(r_native_frame_base_failed_shapes, 0,
                sizeof(r_native_frame_base_failed_shapes));
    r_native_frame_base_retry_failed = 0;
    r_native_frame_alias_retry_failed = 0;
    r_native_frame_sky_allocation_blocked = 0;
    r_native_frame_fullbright_failed_sizes = 0U;
    r_native_frame_alias_draw_calls = 0;
    r_native_frame_alias_triangles = 0;
    r_native_frame_alias_skin_uploads = 0;
    r_native_frame_alias_fullbright_reuses = 0;
    r_native_frame_alias_fullbright_passes = 0;
    r_native_frame_alias_fullbright_fallbacks = 0;
    r_native_frame_alias_skipped_triangles = 0;
    r_native_frame_viewmodel_draw_calls = 0;
    r_native_frame_viewmodel_triangles = 0;
    r_native_frame_viewmodel_skipped_triangles = 0;
    r_native_frame_viewmodel_model = NULL;
    r_native_frame_viewmodel_frame = -1;
    r_native_frame_sprite_frame_draw_calls = 0;
    r_native_frame_sprite_frame_triangles = 0;
    r_native_frame_sprite_frame_uploads = 0;
    r_native_frame_sprite_frame_skipped_triangles = 0;
    r_native_frame_sprite_selection_count = 0U;
    r_native_frame_sprite_selection_overflow = 0U;
    r_native_frame_alias_pose_selection_count = 0U;
    r_native_frame_alias_pose_selection_overflow = 0U;
    r_native_frame_world_pending_present = 0;
    r_native_frame_overlay_phase = 0;
    r_native_frame_overlay_pipeline = 255U;
    world = cl.worldmodel;
    if (!frame_texture_cache_world(world) || r_native_frame_idle_failed)
        return -1;
    /* The overlay pass disables depth writes; Glide also applies that mask
     * to grBufferClear, so restore it before clearing the next frame. */
    grDepthMask(FXTRUE);
    grBufferClear(0x00101018U, 255, 0U);
    r_native_frame_overlay_scale_x_fixed = vid.width > 0 ?
            (640U * 65536U) / (uint32_t)vid.width : 0U;
    r_native_frame_overlay_scale_y_fixed = vid.height > 0 ?
            (480U * 65536U) / (uint32_t)vid.height : 0U;
    if (!frame_overlay_flush_pending_tileclears())
        Con_Printf("Glide: deferred tiled background could not be drawn\n");
    memset(&sink, 0, sizeof(sink));
    /* Glide starts before the first map is loaded and remains active at menus.
     * Present a cleared frame until a valid BSP world is available. */
    if (!world) {
        /* Keep menus and the loading screen alive before a BSP map is current. */
    } else if (!frame_model_tables_valid(world)) {
        if (!r_native_frame_invalid_model_reported) {
            Con_DPrintf("Glide: waiting for a valid BSP world model\n");
            r_native_frame_invalid_model_reported = 1;
        }
    } else {
        /* World and brush texture uploads use these palettes and grades
         * throughout the scene, including the optional texture oracle. */
        frame_world_grade_prepare(world);
        if (r_native_frame_idle_failed) return -1;
        R_SetupFrame();
        /* R_BuildLightMap returns grade zero for the entire world in
         * these cases. The base textures already use colormap row zero. */
        sink.unlit_world = !world->lightdata || r_fullbright.value != 0.0f ||
                r_native_texture_lod_probe.value != 0.0f;
        if (r_viewleaf && frame_member_index(world->leafs,
                (uint32_t)world->numleafs + 1U, sizeof(*world->leafs),
                r_viewleaf, &view_leaf_index) && view_leaf_index != 0U) {
            R_MarkLeaves();
            frame_begin_liquid_projection(r_viewleaf->contents);
            saved_entity = currententity;
            currententity = &cl_entities[0];
            BENCH486_PROFILE_ENTER (BENCH486_PROFILE_WORLD_BSP);
            scene = frame_render_scene_with_fp(&sink);
            BENCH486_PROFILE_LEAVE ();
            currententity = saved_entity;
            if (scene >= 0 && sink.triangles &&
                    r_native_test_fail_scene.value) {
                Cvar_SetValue("r_native_test_fail_scene", 0);
                Con_Printf("NQFAIL_SCENE world=%s triangles=%lu\n",
                        world->name, (unsigned long)sink.triangles);
                scene = -1;
            }
            if (scene >= 0 && sink.triangles &&
                    r_native_test_host_error.value) {
                Cvar_SetValue("r_native_test_host_error", 0);
                Con_Printf("Lifecycle diagnostic: Host_Error after BSP triangles=%lu\n",
                        (unsigned long)sink.triangles);
                Host_Error("Injected Host_Error after native BSP submission");
                return -1;
            }
            if (scene >= 0) r_native_frame_world_scene_ready = 1;
            if (r_native_frame_trace.value != 0.0f &&
                    developer.value != 0.0f) {
                FxU32 device_status = grSstStatus();
                ++r_native_frame_trace_sequence;
                Con_DPrintf("NQRENDER_FRAME_JSON:{\"seq\":%lu,\"frame\":%d,\"result\":%d,\"sstStatus\":\"0x%08lx\",\"faces\":%lu,\"triangles\":%lu,\"lightmapUploads\":%lu,\"lightmapPasses\":%lu,\"lightmapFallbacks\":%lu,\"textureFallbacks\":%lu,\"unsupportedFaces\":%lu}\n",
                        (unsigned long)r_native_frame_trace_sequence,
                        r_framecount, scene, (unsigned long)device_status,
                        (unsigned long)sink.faces,
                        (unsigned long)sink.triangles,
                        (unsigned long)sink.lightmap_uploads,
                        (unsigned long)sink.lightmap_passes,
                        (unsigned long)sink.lightmap_fallbacks,
                        (unsigned long)sink.texture_fallbacks,
                        (unsigned long)sink.unsupported_faces);
            }
            if (r_native_lfb_capture.value != 0.0f &&
                    !r_native_lfb_capture_attempted) {
                r_native_lfb_bsp_stats.world = world;
                r_native_lfb_bsp_stats.frame = r_framecount;
                r_native_lfb_bsp_stats.result = scene;
                r_native_lfb_bsp_stats.faces = sink.faces;
                r_native_lfb_bsp_stats.triangles = sink.triangles;
                r_native_lfb_bsp_stats.turbulent_faces = sink.turbulent_faces;
                r_native_lfb_bsp_stats.turbulent_triangles = sink.turbulent_triangles;
                r_native_lfb_bsp_stats.sky_faces = sink.sky_faces;
                r_native_lfb_bsp_stats.sky_triangles = sink.sky_triangles;
                r_native_lfb_bsp_stats.sky_uploads = sink.sky_uploads;
                r_native_lfb_bsp_stats.texture_binds = sink.texture_binds;
                r_native_lfb_bsp_stats.lightmap_binds = sink.lightmap_binds;
                r_native_lfb_bsp_stats.lightmap_uploads = sink.lightmap_uploads;
                r_native_lfb_bsp_stats.lightmap_passes = sink.lightmap_passes;
                r_native_lfb_bsp_stats.lightmap_fallbacks = sink.lightmap_fallbacks;
                r_native_lfb_bsp_stats.lightmapped_faces = sink.lightmapped_faces;
                memcpy(r_native_lfb_bsp_stats.lightmap_lod_face_counts,
                        sink.lightmap_lod_face_counts,
                        sizeof(r_native_lfb_bsp_stats.lightmap_lod_face_counts));
                r_native_lfb_bsp_stats.lightmap_lod_unknown_faces =
                        sink.lightmap_lod_unknown_faces;
                r_native_lfb_bsp_stats.texture_fallbacks = sink.texture_fallbacks;
                r_native_lfb_bsp_stats.unsupported_faces = sink.unsupported_faces;
            }
            if (sink.brush_entities && !r_native_frame_brush_reported) {
                Con_DPrintf("Glide: brush entities=%lu faces=%lu triangles=%lu\n",
                        (unsigned long)sink.brush_entities,
                        (unsigned long)sink.brush_faces,
                        (unsigned long)sink.brush_triangles);
                r_native_frame_brush_reported = 1;
            }
            if (!r_native_frame_reported) {
                Con_DPrintf("Glide: textured BSP frame result=%d faces=%lu triangles=%lu turbulent_faces=%lu turbulent_triangles=%lu sky_faces=%lu sky_triangles=%lu sky_uploads=%lu TMUs=%lu texture_binds=%lu lightmap_binds=%lu lightmap_uploads=%lu lightmap_passes=%lu lightmap_fallbacks=%lu texture_fallback=%lu unsupported_faces=%lu world=%s fullbright_mask=%s fullbright_passes=%lu fullbright_fallbacks=%lu unlit_world=%d cache_generation=%lu world_ptr=%p surfaces_ptr=%p lightdata_ptr=%p textures_ptr=%p texinfo_ptr=%p vertexes_ptr=%p\n",
                        scene, (unsigned long)sink.faces,
                        (unsigned long)sink.triangles,
                        (unsigned long)sink.turbulent_faces,
                        (unsigned long)sink.turbulent_triangles,
                        (unsigned long)sink.sky_faces,
                        (unsigned long)sink.sky_triangles,
                        (unsigned long)sink.sky_uploads,
                        (unsigned long)r_native_frame_tmu_count,
                        (unsigned long)sink.texture_binds,
                        (unsigned long)sink.lightmap_binds,
                        (unsigned long)sink.lightmap_uploads,
                        (unsigned long)sink.lightmap_passes,
                        (unsigned long)sink.lightmap_fallbacks,
                        (unsigned long)sink.texture_fallbacks,
                        (unsigned long)sink.unsupported_faces,
                        world->name,
                        r_native_frame_world_fullbright_p8 ? "P8" : "ARGB1555",
                        (unsigned long)sink.fullbright_passes,
                        (unsigned long)sink.fullbright_fallbacks,
                        sink.unlit_world,
                        (unsigned long)r_native_frame_arena_generation,
                        (void *)world, (void *)world->surfaces,
                        (void *)world->lightdata, (void *)world->textures,
                        (void *)world->texinfo, (void *)world->vertexes);
                r_native_frame_reported = 1;
            }
            if (scene < 0) {
                Con_Printf("Glide: BSP native scene traversal failed\n");
                return -1;
            }
        } else if (!r_native_frame_waiting_view_reported) {
            Con_DPrintf("Glide: BSP world ready, waiting for a view leaf\n");
            r_native_frame_waiting_view_reported = 1;
        }
    }
    /* SCR_UpdateScreen owns the rest of this display frame. The client opens
     * the overlay phase and calls Present after its crosshair/HUD/menu pass. */
    if (r_native_frame_idle_failed
#ifdef NQ_DOS_SST1
            || RNB_LastError()
#endif
            ) return -1;
    r_native_frame_world_pending_present = 1;
    return 0;
}

static void frame_stop_submissions(void *context)
{
    /* No map pointer, texture address, or command buffer survives a draw call.
     * Glide's context stays usable across Quake map changes. */
    (void)context;
    R_NativeFrameRestoreProjection();
    r_native_frame_world_pending_present = 0;
    r_native_frame_overlay_phase = 0;
    r_native_frame_overlay_life_open = 0;
    r_native_frame_pending_tileclear_count = 0;
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_texture_oracle_surface = NULL;
    r_native_frame_texture_oracle_texture = NULL;
}

int frame_glide_busy_query(void *context)
{
    frame_glide_busy_trace_t *trace =
            (frame_glide_busy_trace_t *)context;
    int busy;
    busy = grSstIsBusy() != FXFALSE;
    if (trace) {
        ++trace->samples;
        if (busy) ++trace->actual_busy_samples;
    }
    /* This test-only cvar forges the engine-visible Glide busy result. It does
     * not write device state. Keep reading the actual status register so the
     * DOSBox-X smoke exercises the real query path and shutdown can prove the
     * emulated device drains after the one-shot injection is consumed. */
    if (r_native_frame_test_idle_failure_active) {
        if (trace) ++trace->returned_busy_samples;
        return FXTRUE;
    }
    if (trace && busy) ++trace->returned_busy_samples;
    return busy;
}

static void frame_log_glide_wait_trace(const char *cause, int idle,
        uint32_t polls, uint32_t queries, int injected_busy,
        uint32_t actual_busy_samples, uint32_t returned_busy_samples)
{
    FxU32 device_status;
    if (r_native_frame_trace.value == 0.0f || developer.value == 0.0f)
        return;
    device_status = grSstStatus();
    ++r_native_glide_wait_trace_sequence;
    Con_DPrintf("NQGLIDE_WAIT_JSON:{\"seq\":%lu,\"cause\":\"%s\",\"result\":\"%s\",\"probes\":%lu,\"queries\":%lu,\"actualBusySamples\":%lu,\"returnedBusySamples\":%lu,\"injected\":%s,\"sstStatus\":\"0x%08lx\"}\n",
            (unsigned long)r_native_glide_wait_trace_sequence,
            cause ? cause : "unspecified", idle ? "IDLE" : "TIMEOUT",
            (unsigned long)polls,
            (unsigned long)queries,
            (unsigned long)actual_busy_samples,
            (unsigned long)returned_busy_samples,
            injected_busy ? "true" : "false",
            (unsigned long)device_status);
}

double frame_glide_clock_query(void *context)
{
    (void)context;
    return Sys_FloatTime();
}

int frame_wait_idle(const char *cause)
{
    frame_glide_busy_trace_t trace;
    uint32_t polls = 0U;
    int injected_busy = 0;
    int trace_enabled = r_native_frame_trace.value != 0.0f &&
            developer.value != 0.0f;
    int idle;
    memset(&trace, 0, sizeof(trace));
    if (!r_native_frame_owner.glide_open) return 1;
    if (r_native_frame_idle_failed) return 0;
    if (!r_native_frame_test_idle_failure_consumed &&
            r_native_test_fail_idle.value != 0.0f) {
        r_native_frame_test_idle_failure_consumed = 1;
        r_native_frame_test_idle_failure_active = 1;
        injected_busy = 1;
    }
    idle = R_NativeLifeWaitIdleBounded(frame_glide_busy_query,
            frame_glide_clock_query, trace_enabled ? &trace : NULL,
            1.0, 1000000U, &polls);
    r_native_frame_test_idle_failure_active = 0;
    if (trace_enabled)
        frame_log_glide_wait_trace(cause, idle, polls, trace.samples,
                injected_busy,
                trace.actual_busy_samples, trace.returned_busy_samples);
    if (injected_busy)
        Cvar_SetValue("r_native_test_fail_idle", 0.0f);
    if (idle) {
        if (injected_busy)
            Con_Printf("NQTEST_IDLE_INJECTION_UNEXPECTED_IDLE cause=%s probes=%lu\n",
                    cause ? cause : "unspecified", (unsigned long)polls);
        return 1;
    }
    r_native_frame_idle_failed = 1;
    if (injected_busy)
        Con_Printf("NQFAIL_IDLE cause=%s probes=%lu\n",
                cause ? cause : "unspecified", (unsigned long)polls);
    Con_Printf("Glide: bounded idle wait failed cause=%s probes=%lu; quarantining frame\n",
            cause ? cause : "unspecified", (unsigned long)polls);
    return 0;
}

static int frame_drain(void *context)
{
#ifdef NQ_DOS_SST1
    (void)context;
    return RNB_Drain() ? 0 : -1;
#else
    r_native_frame_owner_t *owner = (r_native_frame_owner_t *)context;
    frame_glide_busy_trace_t trace;
    uint32_t polls;
    int trace_enabled = r_native_frame_trace.value != 0.0f &&
            developer.value != 0.0f;
    int idle;
    if (!owner || !owner->glide_open) return 0;
    memset(&trace, 0, sizeof(trace));
    idle = R_NativeLifeWaitIdleBounded(frame_glide_busy_query,
            frame_glide_clock_query, trace_enabled ? &trace : NULL,
            1.0, 1000000U, &polls);
    if (trace_enabled)
        frame_log_glide_wait_trace("cleanup", idle, polls, trace.samples, 0,
                trace.actual_busy_samples, trace.returned_busy_samples);
    if (r_native_frame_test_idle_failure_consumed)
        Con_Printf("NQTEST_IDLE_CLEANUP_DRAIN result=%s probes=%lu\n",
                idle ? "PASS" : "FAIL", (unsigned long)polls);
    return idle ? 0 : -1;
#endif
}

static void frame_release_borrows(void *context)
{
    (void)context;
#ifdef NQ_DOS_SST1
    frame_raster_trace_end(-1);
#endif
    r_native_frame_viewmodel_model = NULL;
    r_native_frame_pending_tileclear_count = 0;
    memset(r_native_frame_pending_tileclears, 0,
            sizeof(r_native_frame_pending_tileclears));
}

static void frame_release_map_references(void *context)
{
    (void)context;
    /* This runs even when drain fails. Forget CPU references only; the
     * coordinator quarantines the device and skips arena reset in that case. */
    frame_texture_cache_clear_cpu();
    memset(r_native_frame_brush_light_history, 0, sizeof(r_native_frame_brush_light_history));
    memset(r_native_frame_faces, 0, sizeof(r_native_frame_faces));
    r_native_frame_pvs_valid = 0;
    r_native_frame_cached_world = NULL;
    r_native_frame_cached_surfaces = NULL;
    r_native_frame_cached_lightdata = NULL;
    r_native_frame_cached_textures = NULL;
    r_native_frame_cached_texinfo = NULL;
    r_native_frame_cached_vertexes = NULL;
    r_native_frame_cached_edges = NULL;
    r_native_frame_cached_surfedges = NULL;
    memset(r_native_frame_cached_world_name, 0,
            sizeof(r_native_frame_cached_world_name));
    r_native_frame_world_grade_prepared = 0;
    r_native_frame_world_grade_intensity_valid = 0;
    r_native_frame_world_grade_reported = 0;
    r_native_frame_grade_material_count = 0U;
    r_native_frame_grade_world = NULL;
    r_native_frame_grade_textures = NULL;
    r_native_frame_grade_texture_count = 0;
    memset(r_native_frame_grade_world_name, 0,
            sizeof(r_native_frame_grade_world_name));
    r_native_frame_viewmodel_model = NULL;
    r_native_frame_viewmodel_reported_model = NULL;
    r_native_frame_world_scene_ready = 0;
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_texture_oracle_surface = NULL;
    r_native_frame_texture_oracle_texture = NULL;
    r_native_frame_sky_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_sky_generation = 0;
    r_native_frame_sky_palette_hash = 0;
    r_native_frame_sky_phase = 0;
    r_native_frame_sky_source = NULL;
    r_native_frame_sky_hash_frame = -1;
    r_native_frame_sky_hash_value = 0;
    r_native_frame_sky_hash_palette = NULL;
    r_native_frame_sky_used = 0;
    r_native_frame_pending_tileclear_count = 0;
    memset(r_native_frame_pending_tileclears, 0,
            sizeof(r_native_frame_pending_tileclears));
}

static int frame_reset_arena(void *context)
{
    (void)context;
    return frame_texture_cache_reset(0, "lifecycle-reset") ? 0 : -1;
}

static int frame_stop_device(void *context)
{
    r_native_frame_owner_t *owner = (r_native_frame_owner_t *)context;
    if (!owner) return 0;
    if (owner->glide_open) {
        if (r_native_frame_sprite_draw_calls)
            Con_DPrintf("Glide: sprite totals draw_calls=%lu triangles=%lu uploads=%lu skipped_triangles=%lu\n",
                    (unsigned long)r_native_frame_sprite_draw_calls,
                    (unsigned long)r_native_frame_sprite_triangles,
                    (unsigned long)r_native_frame_sprite_uploads,
                    (unsigned long)r_native_frame_sprite_skipped_triangles);
        grSstWinClose();
#ifndef NQ_DOS_SST1
        owner->glide_open = 0;
#endif
    }
    if (owner->glide_initialized
#ifdef NQ_DOS_SST1
            || owner->glide_open || RNB_LastError()
#endif
            ) {
        grGlideShutdown();
#ifdef NQ_DOS_SST1
        if (RNB_LastError()) return -1;
        owner->glide_open = 0;
#endif
        owner->glide_initialized = 0;
        frame_tmu0_sampler_invalidate();
    }
    r_native_frame_warp_failure_reported = 0;
    r_native_frame_warp_success_reported = 0;
    return 0;
}

static int frame_release_transport(void *context)
{
    (void)context;
#ifdef NQ_DOS_SST1
    return RNB_LastError() ? -1 : 0;
#else
    return 0;
#endif
}

static void R_NativeFrameTestCleanAbort_f(void)
{
    r_native_life_result_t begin_result = R_NATIVE_LIFE_NOT_ATTACHED;
    r_native_life_result_t abort_result = R_NATIVE_LIFE_STATE;
    int frame_failed = 1;

    if (r_native_frame_started && r_native_frame_owner.glide_open) {
        begin_result = R_NativeEngineBeginFrame();
        if (begin_result == R_NATIVE_LIFE_OK) {
            abort_result = R_NativeEngineAbortFrame();
            frame_failed = R_NativeEngineFrameFailed();
        }
    }

    Con_Printf("NQTEST_CLEAN_FRAME_ABORT begin=%d abort=%d frame_failed=%d\n",
            (int)begin_result, (int)abort_result, frame_failed);
}

#ifdef NQ_DOS_SST1
static void R_NativeFrameTestFailTMUUploadAfterSpan_f(void)
{
    if (Cmd_Argc() != 2 || strcmp(Cmd_Argv(1), "1")) {
        Con_Printf("NQTEST_TMU_UPLOAD_ARM result=FAIL arguments=%d\n",
                Cmd_Argc());
        return;
    }
    if (!r_native_frame_started || !r_native_frame_owner.glide_open ||
            r_native_frame_test_tmu_upload_failure_armed ||
            !RNB_TestArmTMUUploadFailure(1U)) {
        Con_Printf("NQTEST_TMU_UPLOAD_ARM result=FAIL after_spans=1\n");
        return;
    }
    r_native_frame_test_tmu_upload_failure_armed = 1;
    Con_Printf("NQTEST_TMU_UPLOAD_ARM result=PASS after_spans=1\n");
}
#endif

static const r_native_life_ops_t frame_life_ops = {
    frame_render,
    frame_stop_submissions,
    frame_drain,
    frame_release_borrows,
    frame_release_map_references,
    frame_reset_arena,
    frame_stop_device,
    frame_release_transport
};

static void frame_start_report_failure(const char *stage, int detail,
        int detail_valid)
{
    if (detail_valid)
        Con_Printf("Glide: startup failed at %s (detail=%d)\n",
                stage, detail);
    else
        Con_Printf("Glide: startup failed at %s\n", stage);
}

static int frame_check_video_size(void)
{
#if defined(NQ_NATIVE_3DFX_QEMU_HLE) || defined(NQ_DOS_SST1)
    FxU32 width = grSstScreenWidth();
    FxU32 height = grSstScreenHeight();

    /* GlidePT exposes the Glide API, not SST-1 init-library entry points.
     * Query the mode through Glide only in this HLE-specific build. */
    if (width != 640U || height != 480U) {
        Con_Printf("Glide: startup failed at drawable size (got %lux%lu, expected 640x480)\n",
                (unsigned long)width, (unsigned long)height);
        return 0;
    }
    return 1;
#else
    sst1DeviceInfoStruct board;
    FxU32 *base = sst1InitGetBaseAddr(0);

    /* Glide's screen size query returns the requested mode when the SST-1
     * initializer has applied SST_SCREENREZ. Read Glide's saved board mode
     * before using the engine's fixed 640x480 drawable. */
    if (!base || !sst1InitGetDeviceInfo(base, &board)) {
        frame_start_report_failure("SST-1 drawable size unavailable", 0, 0);
        return 0;
    }
    if (board.fbiVideoWidth != 640U || board.fbiVideoHeight != 480U) {
        Con_Printf("Glide: startup failed at drawable size (got %lux%lu, expected 640x480)\n",
                (unsigned long)board.fbiVideoWidth, (unsigned long)board.fbiVideoHeight);
        return 0;
    }
    return 1;
#endif
}

static int frame_check_texture_memory(const GrVoodooConfig_t *config)
{
    unsigned i;
    for (i = 0; i < r_native_frame_tmu_count; ++i) {
        GrChipID_t tmu = (GrChipID_t)i;
        uint32_t bytes = (uint32_t)config->tmuConfig[i].tmuRam << 20;
        uint32_t start = grTexMinAddress(tmu), last = grTexMaxAddress(tmu);
        uint32_t free_bytes = guTexMemQueryAvail(tmu);
        /* Glide reports the last eight-byte start address. At open the
         * Gu allocator is empty and raw users require a zero-based range. */
        if (start != 0U || last != bytes - 8U || free_bytes != bytes) {
            frame_start_report_failure("inconsistent texture memory aperture", (int)i, 1);
            return 0;
        }
        r_native_frame_tmu_bytes[i] = bytes;
        Con_Printf("Glide: TMU%u revision=%d bytes=%lu first=%lu last=%lu free=%lu\n",
                i, config->tmuConfig[i].tmuRev, (unsigned long)bytes,
                (unsigned long)start, (unsigned long)last, (unsigned long)free_bytes);
    }
    return 1;
}

r_native_life_result_t R_NativeFrameStart(void)
{
    r_native_life_result_t attached;
    r_native_frame_owner_t *owner = &r_native_frame_owner;
    GrHwConfiguration hwconfig;
    const GrVoodooConfig_t *config = &hwconfig.SSTs[0].sstBoard.VoodooConfig;
    const char *capability_failure;
    int capability_detail, capability_detail_valid, i;
    int workspace_result;
    if (r_native_frame_started) return R_NATIVE_LIFE_STATE;
#ifdef NQ_DOS_SST1
    /* A failed cleanup retains these flags and the provider's release state.
     * Retry it before clearing the owner or attempting another discovery. */
    if (frame_stop_device(owner)) return R_NATIVE_LIFE_BACKEND;
#endif
    r_native_texture_oracle_done = 0;
    r_native_frame_texture_lod_probe_reported = 0;
    r_native_frame_texture_lod_probe_state = 0;
    r_native_frame_trace_sequence = 0U;
    r_native_glide_wait_trace_sequence = 0U;
    if (!r_native_texture_oracle_registered) {
        Cvar_RegisterVariable(&r_native_texture_oracle);
        r_native_texture_oracle_registered = 1;
    }
    if (!r_native_texture_oracle_face_registered) {
        Cvar_RegisterVariable(&r_native_texture_oracle_face);
        r_native_texture_oracle_face_registered = 1;
    }
    if (!r_native_texture_lod_probe_registered) {
        Cvar_RegisterVariable(&r_native_texture_lod_probe);
        r_native_texture_lod_probe_registered = 1;
    }
    if (!r_native_texture_lod_probe_dither_registered) {
        Cvar_RegisterVariable(&r_native_texture_lod_probe_dither);
        r_native_texture_lod_probe_dither_registered = 1;
    }
    if (!r_native_bsp_lod_bias_registered) {
        Cvar_RegisterVariable(&r_native_bsp_lod_bias);
        r_native_bsp_lod_bias_registered = 1;
    }
    if (!r_native_test_fail_scene_registered) {
        Cvar_RegisterVariable(&r_native_test_fail_scene);
        r_native_test_fail_scene_registered = 1;
    }
    if (!r_native_test_host_error_registered) {
        Cvar_RegisterVariable(&r_native_test_host_error);
        r_native_test_host_error_registered = 1;
    }
    if (!r_native_test_fail_alias_registered) {
        Cvar_RegisterVariable(&r_native_test_fail_alias);
        r_native_test_fail_alias_registered = 1;
    }
    if (!r_native_test_fail_idle_registered) {
        Cvar_RegisterVariable(&r_native_test_fail_idle);
        r_native_test_fail_idle_registered = 1;
    }
    if (!r_native_test_fail_post_swap_registered) {
        Cvar_RegisterVariable(&r_native_test_fail_post_swap);
        r_native_test_fail_post_swap_registered = 1;
    }
    if (!r_native_test_fail_texture_allocation_registered) {
        Cvar_RegisterVariable(&r_native_test_fail_texture_allocation);
        r_native_test_fail_texture_allocation_registered = 1;
    }
    if (!r_native_test_fail_texture_allocation_count_registered) {
        Cvar_RegisterVariable(&r_native_test_fail_texture_allocation_count);
        r_native_test_fail_texture_allocation_count_registered = 1;
    }
#ifdef NQ_DOS_SST1
    r_native_frame_test_tmu_upload_failure_armed = 0;
    r_native_frame_test_tmu_upload_failure_reported = 0;
#endif
    r_native_frame_test_alias_failure_consumed = 0;
    r_native_frame_alias_failure_pending = 0;
    if (!r_native_lfb_capture_registered) {
        Cvar_RegisterVariable(&r_native_lfb_capture);
        r_native_lfb_capture_registered = 1;
    }
    if (!r_native_lfb_capture_frame_registered) {
        Cvar_RegisterVariable(&r_native_lfb_capture_frame);
        r_native_lfb_capture_frame_registered = 1;
    }
    if (!r_native_frame_trace_registered) {
        Cvar_RegisterVariable(&r_native_frame_trace);
        r_native_frame_trace_registered = 1;
    }
#ifdef NQ_DOS_SST1
    if (!r_native_raster_trace_registered) {
        Cvar_RegisterVariable(&r_native_raster_trace);
        r_native_raster_trace_registered = 1;
    }
#endif
    r_native_lfb_capture_attempted = 0;
    r_native_frame_sprite_draw_calls = 0;
    r_native_frame_sprite_triangles = 0;
    r_native_frame_sprite_uploads = 0;
    r_native_frame_sprite_skipped_triangles = 0;
    r_native_frame_sprite_selection_count = 0U;
    r_native_frame_sprite_selection_overflow = 0U;
    r_native_frame_alias_pose_selection_count = 0U;
    r_native_frame_alias_pose_selection_overflow = 0U;
    r_native_frame_sprite_reported = 0;
    r_native_frame_overlay_drop_glyphs = 0;
    r_native_frame_overlay_drop_pictures = 0;
    r_native_frame_overlay_drop_fades = 0;
    r_native_frame_overlay_drop_reported = 0;
    memset(owner, 0, sizeof(*owner));
    /* grGlideInit reports a fatal error when no SST is present. Probe with
     * Glide's documented pre-init query so an explicit renderer request can
     * return cleanly to Quake's software renderer. */
    memset(&hwconfig, 0, sizeof(hwconfig));
    if (!grSstQueryBoards(&hwconfig)) {
        frame_start_report_failure("board query", 0, 0);
#ifdef NQ_DOS_SST1
        if (RNB_UnsupportedCardSeen())
            Con_Printf("Glide: SST-2 board (121a:0002) is unsupported by "
                       "the SST-1 driver; falling back to software renderer\n");
        (void)frame_stop_device(owner);
#endif
        return R_NATIVE_LIFE_BACKEND;
    }
    if (hwconfig.num_sst <= 0) {
        frame_start_report_failure("board query found no SST boards",
                hwconfig.num_sst, 1);
        return R_NATIVE_LIFE_BACKEND;
    }
    frame_tmu0_sampler_invalidate();
    grGlideInit();
    owner->glide_initialized = 1;
    /* Glide 2.4 requires the full board query after library init but before
     * grSstSelect/grSstWinOpen. Restrict this renderer to its SST-1 target and
     * reject incomplete capability records instead of guessing at one TMU. */
    memset(&hwconfig, 0, sizeof(hwconfig));
    capability_failure = NULL;
    capability_detail = 0;
    capability_detail_valid = 0;
    if (!grSstQueryHardware(&hwconfig)) {
        capability_failure = "hardware capability query";
    } else if (hwconfig.num_sst <= 0) {
        capability_failure = "capability query found no SST boards";
        capability_detail = hwconfig.num_sst;
        capability_detail_valid = 1;
    } else if (hwconfig.SSTs[0].type != GR_SSTTYPE_VOODOO) {
        capability_failure = "unsupported board type (expected Voodoo Graphics)";
        capability_detail = hwconfig.SSTs[0].type;
        capability_detail_valid = 1;
    } else if (config->nTexelfx <= 0 || config->nTexelfx > GLIDE_NUM_TMU) {
        capability_failure = "unsupported TMU count (expected 1..GLIDE_NUM_TMU)";
        capability_detail = config->nTexelfx;
        capability_detail_valid = 1;
    } else {
        for (i = 0; i < config->nTexelfx; ++i) {
            int mib = config->tmuConfig[i].tmuRam;
            /* These are the three memory sizes SST-1 Glide can detect. */
            if (mib != 1 && mib != 2 && mib != 4) {
                capability_failure = "unsupported TMU memory (expected 1, 2, or 4 MiB)";
                capability_detail = mib;
                capability_detail_valid = 1;
                break;
            }
        }
    }
    if (capability_failure) {
        frame_start_report_failure(capability_failure, capability_detail,
                capability_detail_valid);
#ifdef NQ_DOS_SST1
        (void)frame_stop_device(owner);
#else
        grGlideShutdown();
        memset(owner, 0, sizeof(*owner));
#endif
        return R_NATIVE_LIFE_BACKEND;
    }
    r_native_frame_tmu_count = (uint32_t)config->nTexelfx;
#ifdef NQ_DOS_SST1
    r_native_frame_p8_fullbright_supported = RNB_PaletteSupported();
#else
    r_native_frame_p8_fullbright_supported = config->tmuConfig[0].tmuRev >= 1;
#endif
    r_native_frame_fullbright_palette_checked = 0;
    r_native_frame_fullbright_palette_source = NULL;
    r_native_frame_world_fullbright_p8 = 0;
    r_native_frame_palette_source = NULL;
    r_native_frame_colormap_source = NULL;
    r_native_frame_world_indexed_palette_last = 0;
    r_native_frame_world_indexed_palette_active = 0;
    grSstSelect(0);
    if (!grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz,
            GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1)) {
        frame_start_report_failure("grSstWinOpen (640x480 at 60 Hz)", 0, 0);
#ifdef NQ_DOS_SST1
        (void)frame_stop_device(owner);
#else
        grGlideShutdown();
        memset(owner, 0, sizeof(*owner));
#endif
        return R_NATIVE_LIFE_BACKEND;
    }
    owner->glide_open = 1;
#ifdef NQ_DOS_SST1
    /* Opening the window completes TMU identity observation in the owned
     * backend; refresh the capability record so texture-memory checks and
     * the startup print below use detected (or declared-fallback) values. */
    if (!grSstQueryHardware(&hwconfig)) {
        frame_start_report_failure("post-open hardware capability query", 0, 0);
        (void)frame_stop_device(owner);
        return R_NATIVE_LIFE_BACKEND;
    }
#endif
    /* Glide resets its hint state when opening a context. Allow dithered
     * nearest-mip selection before managed textures request that sampler. */
    grHints(GR_HINT_ALLOW_MIPMAP_DITHER, FXTRUE);
    r_native_frame_idle_failed = 0;
    r_native_frame_test_idle_failure_active = 0;
    r_native_frame_test_idle_failure_consumed = 0;
    r_native_frame_test_post_swap_failure_consumed = 0;
    frame_tmu0_sampler_invalidate();
    if (!frame_check_video_size() || !frame_check_texture_memory(config)) {
        frame_stop_device(owner);
        return R_NATIVE_LIFE_BACKEND;
    }
#ifdef NQ_DOS_SST1
    if (RNB_TMUObserved()) {
        Con_Printf("Glide: TMU identity observed rev=%d count=%lu bytes=%lu MiB (operating TMU0 bank %lu MiB)\n",
                RNB_ObservedTMURev(), (unsigned long)RNB_ObservedTMUCount(),
                (unsigned long)RNB_ObservedTMUMiB(),
                (unsigned long)(config->tmuConfig[0].tmuRam));
    } else {
        Con_Printf("Glide: TMU identity unobserved; declared 1 TMU / 2 MiB profile in use\n");
    }
    if (RNB_BoardsFound() > 1U) {
        Con_Printf("Glide: %lu SST-1 boards found; operating board 0 only\n",
                (unsigned long)RNB_BoardsFound());
    }
#endif
    grChromakeyMode(GR_CHROMAKEY_DISABLE);
    r_native_frame_gamma_valid = 0;
    r_native_frame_gamma_reported = 0;
    r_native_frame_palette_shift_reported = 0;
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    grCullMode(GR_CULL_DISABLE);
    grDepthBufferMode(GR_DEPTHBUFFER_ZBUFFER);
    grDepthBufferFunction(GR_CMP_GREATER);
    grDepthMask(FXTRUE);
    frame_texture_cache_reset(0, "device-open");
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);
    if (r_native_frame_tmu_count >= 2U) {
        /* Glide shares TMU0's S/T gradients unless the context requests
         * separate TMU1 gradients. Both units share framebuffer W. */
        grHints(GR_HINT_STWHINT, GR_STWHINT_ST_DIFF_TMU1);
        /* TMU1 is dedicated to lightmaps and direct sourcing preserves
         * its bilinear filter and clamp settings. */
        grTexClampMode(GR_TMU1, GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
        grTexFilterMode(GR_TMU1, GR_TEXTUREFILTER_BILINEAR,
                GR_TEXTUREFILTER_BILINEAR);
        grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_ZERO,
                GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    }
    guTexCombineFunction(GR_TMU0, GR_TEXTURECOMBINE_DECAL);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_LOCAL,
            GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
            GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grAlphaTestReferenceValue(0);
    grAlphaTestFunction(GR_CMP_GREATER);
    grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO,
            GR_BLEND_ONE, GR_BLEND_ZERO);
    r_native_frame_texture_pipeline = 1;
    r_native_frame_bound_texture = GR_NULL_MIPMAP_HANDLE;
#ifdef NQ_DOS_SST1
    if (RNB_LastError()) {
        frame_start_report_failure("owned provider state", RNB_LastError(), 1);
        (void)frame_stop_device(owner);
        return R_NATIVE_LIFE_BACKEND;
    }
#endif
    Con_Printf("Glide: opened SST-1 at 640x480, 60 Hz, TMUs=%lu\n",
            (unsigned long)r_native_frame_tmu_count);
    attached = R_NativeEngineAttach(&frame_life_ops, owner,
            R_NATIVE_LIFE_OWNS_COMPLETE);
    if (attached != R_NATIVE_LIFE_OK) {
        frame_start_report_failure("engine attach", (int)attached, 1);
#ifdef NQ_DOS_SST1
        (void)frame_stop_device(owner);
#else
        grSstWinClose();
        grGlideShutdown();
        memset(owner, 0, sizeof(*owner));
#endif
        return attached;
    }
    workspace_result = (int)NQ_BSP_WorkspaceInit(
            &r_native_frame_workspace.topology);
    if (workspace_result != NQ_BSP_OK) {
        frame_start_report_failure("BSP workspace init", workspace_result, 1);
        (void)R_NativeEngineShutdown();
        return R_NATIVE_LIFE_BACKEND;
    }
    r_native_frame_started = 1;
#ifdef NQ_DOS_SST1
    if (!r_native_test_fail_tmu_upload_command_registered) {
        Cmd_AddCommand("r_native_test_fail_tmu_upload_after_span",
                R_NativeFrameTestFailTMUUploadAfterSpan_f);
        r_native_test_fail_tmu_upload_command_registered = 1;
    }
#endif
    if (!r_native_test_clean_abort_command_registered) {
        Cmd_AddCommand("r_native_test_clean_abort",
                R_NativeFrameTestCleanAbort_f);
        r_native_test_clean_abort_command_registered = 1;
    }
    return R_NATIVE_LIFE_OK;
}

int R_NativeFrameIsActive(void)
{
    return r_native_frame_started && r_native_frame_owner.glide_open;
}

int R_NativeFrameAliasTraceEnabled(void)
{
    return R_NativeFrameIsActive() && developer.value != 0.0f &&
            r_native_lfb_capture.value != 0.0f &&
            !r_native_lfb_capture_attempted &&
            (r_native_lfb_capture_frame.value <= 0.0f ||
             r_native_lfb_capture_frame.value == (float)r_framecount);
}

int R_NativeFrameDefersConsoleUpdate(void)
{
    return r_native_frame_owner.glide_open &&
            (!r_native_frame_started || R_NativeEngineCleanupInProgress());
}

int R_NativeFrameRecoverFailedView(void)
{
    if (!R_NativeEngineFrameFailed()) return 0;
#ifdef NQ_DOS_SST1
    if (r_native_frame_test_tmu_upload_failure_armed) {
        uint32_t spans_effected, offset, words;
        if (RNB_TestTMUUploadFailureInfo(&spans_effected, &offset, &words)) {
            r_native_frame_test_tmu_upload_failure_reported = 1;
            Con_Printf("NQFAIL_TMU_UPLOAD_AFTER_EFFECT spans=%lu offset=%08lx words=%lu error=%d quarantined=1\n",
                    (unsigned long)spans_effected, (unsigned long)offset,
                    (unsigned long)words, RNB_LastError());
        } else {
            Con_Printf("NQTEST_TMU_UPLOAD_EFFECT result=FAIL provider_error=%d\n",
                    RNB_LastError());
        }
        r_native_frame_test_tmu_upload_failure_armed = 0;
    }
#endif
    if (r_native_frame_alias_failure_pending)
        return frame_shutdown_failed_view("alias submission failure");
    return frame_shutdown_failed_view("frame failure");
}

int R_NativeFrameCanDispatchView(void)
{
    model_t *world;
    /* A failed/unattached native startup must retain the software path. */
    if (!R_NativeFrameIsActive()) return 1;
    if (cls.signon != SIGNONS) return 0;
    world = cl.worldmodel;
    if (!world || cl_entities[0].model != world) return 0;
    /* The render callback recalculates r_viewleaf with R_SetupFrame. Check
     * the loaded world tables here so it cannot mark GPU work for an
     * incomplete map or later read a stale leaf through the dispatch path. */
    return frame_model_tables_valid(world);
}

static int frame_warp_failure(const char *phase)
{
    /* Scene dispatch has ended its frame; reopen ownership if needed before
     * quarantining possible world/alias/LFB work. Never present a partial warp. */
    (void)R_NativeEngineBeginFrame();
    (void)R_NativeEngineMarkGpuWork();
    (void)R_NativeEngineFailFrame(R_NATIVE_LIFE_BACKEND);
    if (phase && !r_native_frame_warp_failure_reported) {
        Con_DPrintf("Glide: underwater screen warp failed at %s\n", phase);
        r_native_frame_warp_failure_reported = 1;
    }
    return 0;
}

int R_NativeFrameWarpScreen(void)
{
    enum { band_rows = 16 };
    GrLfbInfo_t info;
    nq_native_warp_plan_t plan;
    uint8_t *lfb;
    const volatile uint32_t *source_words;
    const volatile uint16_t *source_halfwords;
    volatile uint16_t *destination;
    size_t source_pixels;
    uint32_t source_x, source_y, source_width, source_height;
    uint32_t source_lfb_left, source_lfb_top, source_lfb_right, source_lfb_bottom;
    uint32_t destination_x, destination_y, destination_width, destination_height;
    uint32_t destination_right, destination_bottom;
    uint32_t destination_physical_width, destination_physical_height;
    uint32_t destination_logical_right, destination_logical_bottom;
    uint32_t video_width, video_height;
    uint32_t overlay_scale_x, overlay_scale_y;
    uint32_t source_lfb_y, source_lfb_x;
    uint32_t row, word, words_per_row, pixel_pair, first_row, rows;
    uint32_t logical_x, logical_y, logical_row, physical_row;
    uint32_t band_top, band_bottom, pixel_left, pixel_right, pixel_x;
    uint32_t destination_row_top, destination_row_bottom;
    uint16_t *scratch_row;
    uint32_t turbulence_count;
    int phase, warped;
    FxBool unlocked;

    if (!R_NativeFrameIsActive()) return 0;
    if (r_native_frame_alias_failure_pending) return 0;
    if (vid.width <= 0 || vid.width > 640 ||
            vid.height <= 0 || vid.height > 480 ||
            r_refdef.vrect.x < 0 || r_refdef.vrect.y < 0 ||
            r_refdef.vrect.width <= 0 || r_refdef.vrect.height <= 0 ||
            scr_vrect.x < 0 || scr_vrect.y < 0 ||
            scr_vrect.width <= 0 || scr_vrect.height <= 0 ||
            r_refdef.vrect.x > vid.width - r_refdef.vrect.width ||
            r_refdef.vrect.y > vid.height - r_refdef.vrect.height ||
            scr_vrect.x > vid.width - scr_vrect.width ||
            scr_vrect.y > vid.height - scr_vrect.height) {
        if (!r_native_frame_warp_failure_reported) {
            Con_DPrintf("Glide: underwater screen warp skipped for invalid view rectangles\n");
            r_native_frame_warp_failure_reported = 1;
        }
        return 0;
    }
    video_width = (uint32_t)vid.width;
    video_height = (uint32_t)vid.height;
    source_x = (uint32_t)r_refdef.vrect.x;
    source_y = (uint32_t)r_refdef.vrect.y;
    source_width = (uint32_t)r_refdef.vrect.width;
    source_height = (uint32_t)r_refdef.vrect.height;
    if (source_width > WARP_WIDTH || source_height > WARP_HEIGHT ||
            scr_vrect.width > 640 || scr_vrect.height > 480) {
        if (!r_native_frame_warp_failure_reported) {
            Con_DPrintf("Glide: underwater screen warp skipped for oversized logical viewport\n");
            r_native_frame_warp_failure_reported = 1;
        }
        return 0;
    }
    /* Match frame_camera's physical raster bounds. The source copy below
     * samples the center of each logical pixel from this scaled LFB rect. */
    source_lfb_left = source_x * 640U / video_width;
    source_lfb_top = source_y * 480U / video_height;
    source_lfb_right = ((source_x + source_width) * 640U + video_width - 1U) /
            video_width;
    source_lfb_bottom = ((source_y + source_height) * 480U + video_height - 1U) /
            video_height;
    /* Overlay rectangles use the same fixed-point endpoint mapping as the
     * screen UI: floor both edges, with the far edge clamped to the LFB. */
    overlay_scale_x = (640U * 65536U) / video_width;
    overlay_scale_y = (480U * 65536U) / video_height;
    destination_logical_right = (uint32_t)(scr_vrect.x + scr_vrect.width);
    destination_logical_bottom = (uint32_t)(scr_vrect.y + scr_vrect.height);
    destination_x = ((uint32_t)scr_vrect.x * overlay_scale_x) >> 16;
    destination_y = ((uint32_t)scr_vrect.y * overlay_scale_y) >> 16;
    destination_right = destination_logical_right >= video_width ? 640U :
            (destination_logical_right * overlay_scale_x) >> 16;
    destination_bottom = destination_logical_bottom >= video_height ? 480U :
            (destination_logical_bottom * overlay_scale_y) >> 16;
    destination_physical_width = destination_right - destination_x;
    destination_physical_height = destination_bottom - destination_y;
    destination_width = (uint32_t)scr_vrect.width;
    destination_height = (uint32_t)scr_vrect.height;
    if (source_lfb_left >= source_lfb_right || source_lfb_top >= source_lfb_bottom ||
            source_lfb_right > 640U || source_lfb_bottom > 480U ||
            !destination_physical_width || !destination_physical_height ||
            destination_physical_width > 640U || destination_physical_height > 480U ||
            destination_x + destination_physical_width > 640U ||
            destination_y + destination_physical_height > 480U) {
        if (!r_native_frame_warp_failure_reported) {
            Con_DPrintf("Glide: underwater screen warp skipped for unsupported viewport bounds\n");
            r_native_frame_warp_failure_reported = 1;
        }
        return 0;
    }
    source_pixels = (size_t)source_width * source_height;
    if ((source_height && source_pixels / source_height != source_width) ||
            source_pixels > sizeof(r_native_frame_warp_scratch) /
                sizeof(r_native_frame_warp_scratch[0])) {
        if (!r_native_frame_warp_failure_reported) {
            Con_DPrintf("Glide: underwater screen warp skipped for oversized source\n");
            r_native_frame_warp_failure_reported = 1;
        }
        return 0;
    }

    /* These lookups are temporary until NQ_NativeWarpPrepare replaces them
     * with the row and column tables for the software-compatible warp. */
    for (word = 0; word < source_width; ++word) {
        source_lfb_x = ((source_x + word) * 2U + 1U) * 640U /
                (video_width * 2U);
        if (source_lfb_x < source_lfb_left || source_lfb_x >= source_lfb_right)
            return frame_warp_failure("source column mapping");
        r_native_frame_warp_columns[word] =
                (int)(source_lfb_x - source_lfb_left);
    }
    for (row = 0; row < source_height; ++row) {
        source_lfb_y = ((source_y + row) * 2U + 1U) * 480U /
                (video_height * 2U);
        if (source_lfb_y < source_lfb_top || source_lfb_y >= source_lfb_bottom)
            return frame_warp_failure("source row mapping");
        r_native_frame_warp_rows[row] = source_lfb_y;
    }

    phase = (int)(cl.time * SPEED) & (CYCLE - 1);
    turbulence_count = destination_width > destination_height ?
            destination_width : destination_height;
    /* Complete the logical RGB565 source before writing its scaled LFB view.
     * This preserves source samples even when source and destination overlap. */
    for (first_row = 0; first_row < source_height; first_row += rows) {
        rows = source_height - first_row;
        if (rows > band_rows) rows = band_rows;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (!grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER,
                    GR_LFBWRITEMODE_ANY, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info))
            /* A mode write may fail after effect while restore ownership is
             * retained. Quarantine without a console/cache callback. */
            return frame_warp_failure(NULL);
        if (!info.lfbPtr || info.strideInBytes < 640U * 2U ||
                (info.strideInBytes & 3U) || ((uintptr_t)info.lfbPtr & 3U)) {
            unlocked = grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER);
            return frame_warp_failure(unlocked ? "LFB read layout" : NULL);
        }
        lfb = (uint8_t *)info.lfbPtr;
        for (row = first_row; row < first_row + rows; ++row) {
            scratch_row = r_native_frame_warp_scratch + (size_t)row * source_width;
            source_lfb_y = r_native_frame_warp_rows[row];
            if (video_width == 640U && video_height == 480U &&
                    !(source_lfb_left & 1U) && !(source_width & 1U)) {
                source_words = (const volatile uint32_t *)(lfb +
                        source_lfb_y * info.strideInBytes + source_lfb_left * 2U);
                words_per_row = source_width / 2U;
                for (word = 0; word < words_per_row; ++word) {
                    pixel_pair = source_words[word];
                    scratch_row[word * 2U] = (uint16_t)pixel_pair;
                    scratch_row[word * 2U + 1U] = (uint16_t)(pixel_pair >> 16);
                }
            } else {
                source_halfwords = (const volatile uint16_t *)(lfb +
                        source_lfb_y * info.strideInBytes + source_lfb_left * 2U);
                for (word = 0; word < source_width; ++word)
                    scratch_row[word] = source_halfwords[
                            (uint32_t)r_native_frame_warp_columns[word]];
            }
        }
        if (!grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER))
            return frame_warp_failure(NULL);
        S_ExtraUpdateDuringRender();
    }

    if (!NQ_NativeWarpPrepare(&plan, source_width, source_width, source_height,
                destination_width, destination_height, intsintable + phase,
                turbulence_count, r_native_frame_warp_rows,
                (uint32_t)(sizeof(r_native_frame_warp_rows) / sizeof(r_native_frame_warp_rows[0])),
                r_native_frame_warp_columns,
                (uint32_t)(sizeof(r_native_frame_warp_columns) / sizeof(r_native_frame_warp_columns[0]))))
        return frame_warp_failure("sampling preparation");

    for (first_row = 0; first_row < destination_physical_height; first_row += rows) {
        rows = destination_physical_height - first_row;
        if (rows > band_rows) rows = band_rows;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        if (!grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER,
                    GR_LFBWRITEMODE_565, GR_ORIGIN_UPPER_LEFT, FXFALSE, &info))
            return frame_warp_failure(NULL);
        if (!info.lfbPtr || info.strideInBytes < 640U * 2U ||
                (info.strideInBytes & 3U) || ((uintptr_t)info.lfbPtr & 3U)) {
            unlocked = grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
            return frame_warp_failure(unlocked ? "LFB write layout" : NULL);
        }
        lfb = (uint8_t *)info.lfbPtr;
        band_top = destination_y + first_row;
        band_bottom = band_top + rows;
        for (logical_row = 0; logical_row < destination_height; ++logical_row) {
            logical_y = (uint32_t)scr_vrect.y + logical_row;
            destination_row_top = (logical_y * overlay_scale_y) >> 16;
            destination_row_bottom = logical_y + 1U >= video_height ? 480U :
                    ((logical_y + 1U) * overlay_scale_y) >> 16;
            if (destination_row_bottom <= band_top || destination_row_top >= band_bottom)
                continue;
            warped = NQ_NativeWarpRow(&plan, r_native_frame_warp_scratch,
                    logical_row, r_native_frame_warp_output_row);
            if (!warped) {
                unlocked = grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
                return frame_warp_failure(unlocked ? "LFB row sampling" : NULL);
            }
            for (physical_row = destination_row_top;
                    physical_row < destination_row_bottom;
                    ++physical_row) {
                if (physical_row < band_top || physical_row >= band_bottom) continue;
                destination = (volatile uint16_t *)(lfb +
                        physical_row * info.strideInBytes + destination_x * 2U);
                for (logical_x = 0; logical_x < destination_width; ++logical_x) {
                    uint32_t destination_logical_x =
                            (uint32_t)scr_vrect.x + logical_x;
                    pixel_left = (destination_logical_x * overlay_scale_x) >> 16;
                    pixel_right = destination_logical_x + 1U >= video_width ? 640U :
                            ((destination_logical_x + 1U) * overlay_scale_x) >> 16;
                    if (pixel_left < destination_x) pixel_left = destination_x;
                    if (pixel_right > destination_x + destination_physical_width)
                        pixel_right = destination_x + destination_physical_width;
                    for (pixel_x = pixel_left; pixel_x < pixel_right; ++pixel_x)
                        destination[pixel_x - destination_x] =
                                r_native_frame_warp_output_row[logical_x];
                }
            }
        }
        unlocked = grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER);
        if (!unlocked) return frame_warp_failure(NULL);
        S_ExtraUpdateDuringRender();
    }
    if (!r_native_frame_warp_success_reported) {
        Con_DPrintf("Glide: underwater RGB565 screen warp active source=%ux%u destination=%ux%u logical=%ux%u->%ux%u\n",
                source_lfb_right - source_lfb_left,
                source_lfb_bottom - source_lfb_top,
                destination_physical_width, destination_physical_height,
                source_width, source_height, destination_width, destination_height);
        r_native_frame_warp_success_reported = 1;
    }
    return 1;
}
