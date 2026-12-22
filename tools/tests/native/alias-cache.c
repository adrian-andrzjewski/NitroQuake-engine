/* Host fixture for production alias-cache and indexed-palette helpers.
 * Source extraction is performed by test-native-alias-cache.py.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char byte;
typedef int GrChipID_t;
typedef int GrMipMapId_t;
typedef int GrLOD_t;
typedef int GrAspectRatio_t;
typedef int GrTextureFormat_t;
typedef struct {
    GrLOD_t smallLod, largeLod;
    GrAspectRatio_t aspectRatio;
    GrTextureFormat_t format;
    byte *data;
} GrTexInfo;
typedef struct { uint32_t data[256]; } GuTexPalette;
typedef struct { char name[16]; } texture_t;
#define R_NATIVE_TEXTURE_CACHE_ENTRIES 128U
#define GR_MIPMAPLEVELMASK_BOTH 3
#define R_NATIVE_FULLBRIGHT_ABSENT 1U
#define GR_NULL_MIPMAP_HANDLE (-1)
#define R_NATIVE_ALIAS_P8_UNMAPPED 256U
#define R_NATIVE_ALIAS_TEXTURE_RESERVE_BYTES (128U * 1024U)
#define GR_TEXFMT_P_8 5
#define GR_TMU0 0
#define GR_TMU1 1
#define VID_GRADES 64
#define GR_TEXTABLE_PALETTE 2
#define MAX_MIPMAPS_PER_SST 1024
#define RNB_MAX_TEXTURES 1024U
#define R_NATIVE_TEXTURE_CLASS_WORLD_BASE 0
typedef enum {
    R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT = 1,
    R_NATIVE_TEXTURE_CLASS_LIGHTMAP = 2,
    R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN = 3,
    R_NATIVE_TEXTURE_CLASS_OVERLAY = 4
} r_native_texture_class_t;
#define GR_TEXTURECLAMP_WRAP 0
#define GR_TEXTUREFILTER_POINT_SAMPLED 0
#define FXFALSE 0
typedef int GrMipMapMode_t;
#define R_NATIVE_WORLD_TAIL_SLOTS 16U
#define R_NATIVE_LIGHTMAP_BLOCK_BYTES (16U * 1024U)

typedef struct {
    const texture_t *texture;
    uint32_t source_x, source_y, width, height;
    GrMipMapId_t mipmap, fullbright_mipmap;
    int last_request_frame;
    uint8_t fullbright_state;
    uint8_t lod_dither;
} r_native_frame_texture_t;

typedef struct {
    GrTexInfo info;
    uint32_t address;
    uint8_t lod_dither;
} r_native_world_tail_texture_t;

static char debug_log[1024];
static int capture_debug_log;
static void Con_DPrintf(const char *format, ...)
{
    size_t used;
    va_list args;
    if (!capture_debug_log)
        return;
    used = strlen(debug_log);
    va_start(args, format);
    vsnprintf(debug_log + used, sizeof(debug_log) - used, format, args);
    va_end(args);
}

static unsigned checks;

#define CHECK(expression) do { \
    if (!(expression)) { \
        fprintf(stderr, "CHECK failed at %s:%d: %s\n", __FILE__, \
                __LINE__, #expression); \
        return 1; \
    } \
    ++checks; \
} while (0)

/* PRODUCTION_ALIAS_SKIN_TYPE_INSERTED_HERE */
static r_native_alias_skin_t r_native_frame_alias_skins[4];
static uint32_t r_native_frame_alias_skin_count;
static uint32_t r_native_frame_arena_generation;
static int r_framecount;
static uint32_t r_native_frame_tmu_bytes[2] = {4U * 1024U * 1024U};
static uint32_t r_native_frame_tmu_count = 1U;
static uint32_t r_native_frame_lightmap_next, r_native_frame_lightmap_end;
static uint32_t r_native_frame_world_tail_count;
static r_native_frame_texture_t
r_native_frame_textures[R_NATIVE_TEXTURE_CACHE_ENTRIES];
static r_native_world_tail_texture_t
r_native_frame_world_tail[R_NATIVE_WORLD_TAIL_SLOTS];
static uint32_t r_native_frame_texture_count;
static int r_native_frame_texture_oracle_selected;
static struct { float value; } developer;
static int r_native_frame_world_fullbright_p8;
static GuTexPalette r_native_frame_fullbright_palette;
static uint16_t r_native_frame_alias_palette_slots[256];
static GuTexPalette r_native_frame_world_indexed_palette;
static struct { byte index[256]; } r_native_frame_world_indexed_slots;
static unsigned r_native_frame_world_indexed_palette_last;
static int r_native_frame_world_indexed_palette_active;
static struct { byte rgb[256][3]; } r_native_frame_palette;
static unsigned palette_downloads;
static int downloaded_tmu, downloaded_type, downloaded_first, downloaded_last;
static const GuTexPalette *downloaded_palette;
static GrMipMapId_t r_native_frame_bound_texture;
static unsigned texture_downloads;
static int downloaded_texture_tmu, downloaded_texture_mask;
static uint32_t downloaded_texture_address;
static GrTexInfo downloaded_texture_info;
static byte *downloaded_texture_pixels;
static int frame_wait_idle(const char *cause);
static r_native_alias_skin_t *frame_alias_tail_find(uint32_t bytes);
static r_native_alias_skin_t *frame_alias_tail_evict(uint32_t bytes);
static uint32_t frame_alias_tail_claim(r_native_alias_skin_t *owner,
        uint32_t bytes);

static void grTexDownloadTablePartial(int tmu, int type, void *palette,
        int first, int last)
{
    ++palette_downloads;
    downloaded_tmu = tmu;
    downloaded_type = type;
    downloaded_palette = palette;
    downloaded_first = first;
    downloaded_last = last;
}

static uint32_t grTexTextureMemRequired(int mask, const GrTexInfo *info)
{
    if (mask != GR_MIPMAPLEVELMASK_BOTH || info->largeLod < 0 ||
            info->largeLod > 14)
        return 0U;
    if (info->largeLod == 2 && info->smallLod == 5 && info->format == 10)
        return 10880U;
    return 1024U << (uint32_t)info->largeLod;
}

static void grTexDownloadMipMap(int tmu, uint32_t address, int mask,
        const GrTexInfo *info)
{
    ++texture_downloads;
    downloaded_texture_tmu = tmu;
    downloaded_texture_address = address;
    downloaded_texture_mask = mask;
    downloaded_texture_info = *info;
    downloaded_texture_pixels = info->data;
}

static void frame_world_texture_remove(uint32_t hole)
{
    if (hole >= R_NATIVE_TEXTURE_CACHE_ENTRIES ||
            !r_native_frame_textures[hole].texture)
        return;
    r_native_frame_textures[hole].texture = NULL;
    --r_native_frame_texture_count;
}

static uint32_t r_native_frame_texture_handles_used;
static int r_native_frame_idle_failed;
static int r_native_frame_world_pending_present;
static int r_native_frame_test_failed_allocation_class = -1;
static int r_native_frame_test_failed_allocation_tmu;
static int r_native_frame_test_failed_allocation_width;
static int r_native_frame_test_failed_allocation_height;
static uint32_t frame_alias_recycle_slot(uint32_t bytes, uint32_t total,
        int last_request_frame);
static int texture_device_error, reject_texture_free;
static unsigned freed_textures, retry_allocations;
static GrMipMapId_t freed_handles[2];
static uint32_t guTexMemQueryAvail(int tmu);
static int frame_world_texture_evict(int last_request_frame, int *drained);
static int frame_world_crop_evict(uint32_t required, int *drained);

typedef struct {
    int valid, tmu, lod_min, lod_max, aspect_ratio, format;
} GrMipMapInfo;
typedef struct {
    const texture_t *texture;
    GrMipMapId_t mipmap;
    uint32_t last_request_frame;
    uint8_t lod_dither, small_lod, format;
} r_native_frame_crop_slot_t;
typedef struct {
    r_native_frame_crop_slot_t slots[2];
    unsigned recent;
    int recent_was_hit;
} r_native_frame_crop_pair_t;
static r_native_frame_crop_pair_t r_native_frame_crop_stream[5][7];
static unsigned r_native_frame_crop_slot_mask = 1U;

static const GrMipMapInfo *guTexGetMipMapInfo(GrMipMapId_t handle)
{
    static const GrMipMapInfo info[] = {
        {1, GR_TMU0, 3, 3, 3, 10},
        {1, GR_TMU0, 4, 4, 3, 10},
        {1, GR_TMU0, 5, 5, 3, 10}
    };
    return handle >= 30 && handle < 33 ? &info[handle - 30] : NULL;
}

static int RNB_LastError(void)
{
    return texture_device_error;
}

static uint32_t RNB_TextureManagedCount(void)
{
    return r_native_frame_texture_handles_used;
}

static int RNB_TextureFree(GrMipMapId_t handle)
{
    if (reject_texture_free || freed_textures >= 2U) {
        texture_device_error = 1;
        return 0;
    }
    freed_handles[freed_textures++] = handle;
    return 1;
}

static GrMipMapId_t frame_texture_allocate(int class_id, int tmu, int lod_mask,
        int width, int height, int format, int mip_mode, int small_lod,
        int large_lod, int aspect, int clamp_s, int clamp_t,
        int min_filter, int mag_filter, float bias, int lod_blend)
{
    ++retry_allocations;
    if (class_id != R_NATIVE_TEXTURE_CLASS_WORLD_BASE || tmu != GR_TMU0 ||
            lod_mask != GR_MIPMAPLEVELMASK_BOTH || width != 64 || height != 64 ||
            format != 10 || mip_mode != 1 || small_lod != 5 || large_lod != 2 ||
            aspect != 3 || clamp_s || clamp_t || min_filter || mag_filter ||
            bias != 0.0f || lod_blend) {
        texture_device_error = 1;
        return GR_NULL_MIPMAP_HANDLE;
    }
    /* Aggregate space is ample from the start. Only freeing both adjacent
     * owners makes a suitable span available in the mock allocator. */
    return freed_textures == 2U ? 50 : GR_NULL_MIPMAP_HANDLE;
}

/* PRODUCTION_FUNCTION_INSERTED_HERE */

static uint32_t expected_color_hash(const byte *translation, const byte *palette)
{
    byte combined[1024];
    uint32_t hash = 2166136261U, i;
    memcpy(combined, translation, 256U);
    memcpy(combined + 256U, palette, 768U);
    for (i = 0; i < sizeof(combined); ++i)
        hash = (hash ^ combined[i]) * 16777619U;
    return hash;
}

static int check_color_hash(void)
{
    byte player[256], other[256], palette[768], changed_palette[768];
    uint32_t first, i;
    for (i = 0; i < 256U; ++i) {
        player[i] = (byte)(i * 13U);
        other[i] = (byte)(i * 19U);
    }
    for (i = 0; i < 768U; ++i)
        palette[i] = (byte)(i * 17U + i / 256U);
    memcpy(changed_palette, palette, sizeof(palette));
    changed_palette[201] ^= 1U;
    r_framecount = 17;
    r_native_frame_arena_generation = 5U;
    first = expected_color_hash(player, palette);
    CHECK(frame_alias_color_hash(player, palette) == first);
    CHECK(frame_alias_color_hash(player, palette) == first);
    CHECK(frame_alias_color_hash(other, palette) == expected_color_hash(other, palette));
    CHECK(frame_alias_color_hash(player, palette) == first);
    CHECK(frame_alias_color_hash(player, changed_palette) ==
            expected_color_hash(player, changed_palette));
    CHECK(frame_alias_color_hash(player, palette) == first);
    ++r_framecount;
    player[17] ^= 1U;
    CHECK(frame_alias_color_hash(player, palette) == expected_color_hash(player, palette));
    CHECK(frame_alias_color_hash(player, palette) != first);
    ++r_native_frame_arena_generation;
    palette[610] ^= 1U;
    CHECK(frame_alias_color_hash(player, palette) == expected_color_hash(player, palette));
    return 0;
}

static int r_native_frame_alias_retry_failed;
static uint32_t available_bytes, reset_available_bytes;
static unsigned allocation_attempts, allocation_failures, resets;
static unsigned overwrite_drains;
static unsigned idle_wait_failures;
static const char *last_idle_cause;
static const char *last_reset_cause;
static int frame_wait_idle(const char *cause)
{
    ++overwrite_drains;
    last_idle_cause = cause;
    if (idle_wait_failures) {
        --idle_wait_failures;
        return 0;
    }
    return 1;
}

static uint32_t guTexMemQueryAvail(int tmu)
{
    return tmu == GR_TMU0 ? available_bytes : 0U;
}

static GrMipMapId_t frame_alias_skin_allocate(uint32_t width, uint32_t height,
        int lod, int aspect, int format)
{
    (void)width;
    (void)height;
    (void)lod;
    (void)aspect;
    (void)format;
    ++allocation_attempts;
    if (allocation_failures) {
        --allocation_failures;
        return GR_NULL_MIPMAP_HANDLE;
    }
    return 1;
}

static int frame_texture_cache_reset(int drain, const char *cause)
{
    if (drain) ++resets;
    last_reset_cause = cause;
    available_bytes = reset_available_bytes;
    return 1;
}

static GrMipMapId_t reserve_skin_for_draw(uint32_t width, uint32_t height,
        int arena_reset, int viewmodel)
{
    const struct { const char *name; } model_data = { "fixture" }, *model = &model_data;
    uint32_t bytes = width * height * (viewmodel ? 2U : 1U), available, slot = 0;
    uint32_t new_slot = r_native_frame_alias_skin_count;
    uint32_t total = r_native_frame_tmu_bytes[GR_TMU0];
    uint32_t span_address = 0, span_bytes = 0;
    int mipmap_lod = 0, aspect = 0, base_format = 0, has_fullbright = 0;
    int recycled = 0, suballocated = 0;
    GrMipMapId_t handle;
/* PRODUCTION_ALIAS_RESERVATION_INSERTED_HERE */
    (void)span_address;
    (void)span_bytes;
    (void)slot;
    (void)recycled;
    (void)suballocated;
    return handle;
cache_miss:
    return GR_NULL_MIPMAP_HANDLE;
}

static GrMipMapId_t reserve_skin(uint32_t width, uint32_t height, int arena_reset)
{
    return reserve_skin_for_draw(width, height, arena_reset, 0);
}

static int RNB_TextureAddress(GrMipMapId_t handle, uint32_t *address)
{
    if (handle != 1) return 0;
    *address = 192U * 1024U;
    return 1;
}

static int check_owned_alias_reservation(int reuse)
{
    const struct { const char *name; } model_data = { "fixture" }, *model = &model_data;
    uint32_t width = reuse ? 256 : 32, height = reuse ? 128 : 32;
    uint32_t bytes = reuse ? 65536U : 1024U;
    uint32_t available, slot = 0, new_slot, total = 2U << 20;
    uint32_t span_address = 0, span_bytes = 0;
    int mipmap_lod = 0, aspect = 0, base_format = 0, has_fullbright = 0;
    int recycled = 0, suballocated = 0, arena_reset = 0, viewmodel = 0;
    GrMipMapId_t handle;
    unsigned previous_resets = resets;
    unsigned previous_drains = overwrite_drains;

    r_native_frame_tmu_bytes[GR_TMU0] = total;
    r_native_frame_alias_skin_count = new_slot = reuse ? 2 : 0;
    r_native_frame_alias_retry_failed = 0;
    /* The mock allocation succeeds once overlay scratch has been released,
     * even if the free bytes before the allocating call were too low. */
    available_bytes = bytes - 8U;
    allocation_failures = reuse;
    if (reuse) {
        r_native_alias_skin_t *entries = r_native_frame_alias_skins;
        memset(entries, 0, 2 * sizeof(*entries));
        entries[0].generation = r_native_frame_arena_generation;
        entries[0].span_address = 192U * 1024U;
        entries[0].span_bytes = entries[0].live_bytes = bytes;
        entries[0].mipmap = 26;
        entries[0].fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
        entries[0].last_request_frame = r_framecount;
        entries[1] = entries[0];
        entries[1].span_address += bytes;
        entries[1].mipmap = 27;
        entries[1].last_request_frame = r_framecount - 1;
        r_native_frame_world_pending_present = 1;
    }
#define NQ_DOS_SST1 1
/* PRODUCTION_ALIAS_RESERVATION_INSERTED_HERE */
#undef NQ_DOS_SST1
    CHECK(resets == previous_resets && !suballocated && span_bytes == bytes);
    if (reuse) {
        CHECK(recycled && handle == 27 && slot == 1 && span_address == 256U * 1024U);
        CHECK(overwrite_drains == previous_drains + 1U);
    } else {
        CHECK(!recycled && handle == 1 && slot == new_slot &&
                span_address == 192U * 1024U &&
                span_address != total - available_bytes - bytes);
    }
    r_native_frame_world_pending_present = 0;
    return 0;
cache_miss:
    return 1;
}

static int check_skin_retry(void)
{
    r_native_frame_alias_skin_count = 0U;
    available_bytes = reset_available_bytes = 1024U;
    allocation_failures = 2;
    CHECK(reserve_skin(32, 32, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(allocation_attempts == 2 && resets == 1 && r_native_frame_alias_retry_failed);
    CHECK(!strcmp(last_reset_cause, "alias-skin-allocation-failed"));
    allocation_failures = 1;
    CHECK(reserve_skin(32, 32, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(allocation_attempts == 3 && resets == 1);
    CHECK(reserve_skin(64, 64, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(allocation_attempts == 3 && resets == 1);
    CHECK(reserve_skin(16, 16, 0) == 1);
    CHECK(allocation_attempts == 4 && resets == 1);

    r_native_frame_alias_retry_failed = 0;
    available_bytes = 1023U;
    CHECK(reserve_skin(32, 32, 0) == 1);
    CHECK(allocation_attempts == 5 && resets == 2 && !r_native_frame_alias_retry_failed);
    CHECK(!strcmp(last_reset_cause, "alias-skin-memory-pressure"));
    allocation_failures = 1;
    CHECK(reserve_skin(32, 32, 1) == GR_NULL_MIPMAP_HANDLE);
    CHECK(allocation_attempts == 6 && resets == 2 && r_native_frame_alias_retry_failed);

    r_native_frame_alias_retry_failed = 0;
    available_bytes = 0;
    allocation_failures = 1;
    CHECK(reserve_skin(32, 32, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(allocation_attempts == 7 && resets == 3 && r_native_frame_alias_retry_failed);
    CHECK(!strcmp(last_reset_cause, "alias-skin-memory-pressure"));

    r_native_frame_alias_retry_failed = 0;
    available_bytes = reset_available_bytes = 0;
    CHECK(reserve_skin(32, 32, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(allocation_attempts == 7 && resets == 4 && r_native_frame_alias_retry_failed);
    return 0;
}

static int check_shared_spans(void)
{
    r_native_alias_skin_t *owner = &r_native_frame_alias_skins[0];
    r_native_alias_skin_t *other = &r_native_frame_alias_skins[1];
    const uint32_t total = r_native_frame_tmu_bytes[GR_TMU0];
    memset(r_native_frame_alias_skins, 0, sizeof(r_native_frame_alias_skins));
    r_native_frame_alias_skin_count = 2U;
    r_framecount = 40;
    r_native_frame_arena_generation = 9U;
    owner->generation = 9U;
    owner->last_request_frame = 31;
    owner->mipmap = owner->fullbright_mipmap = 7;
    owner->span_address = 0U;
    owner->live_bytes = 65536U;
    owner->span_bytes = 131072U;
    owner->raw_source = 1;
    *other = *owner;
    other->span_address = 256U * 1024U;
    other->span_bytes = 98304U;
    other->last_request_frame = 33;
    CHECK(frame_alias_recycle_slot(65536U, total, r_framecount - 8) == 0U);
    other->last_request_frame = 32;
    CHECK(frame_alias_recycle_slot(65536U, total, r_framecount - 8) == 1U);
    other->fullbright_mipmap = 8;
    CHECK(frame_alias_recycle_slot(65536U, total, r_framecount - 8) == 0U);
    other->generation = 8U;
    CHECK(frame_alias_tail_find(16384U) == owner);
    other->generation = 9U;
    CHECK(frame_alias_tail_find(16384U) == other);
    other->raw_source = 0;
    CHECK(frame_alias_tail_find(16384U) == owner);
    CHECK(frame_alias_tail_claim(owner, 10880U) == 120192U);
    CHECK(frame_alias_tail_claim(owner, 16384U) == 103808U);
    CHECK(owner->live_bytes == 65536U && owner->span_bytes == 103808U);
    CHECK(frame_alias_tail_find(38272U) == owner);
    CHECK(frame_alias_tail_find(38280U) == NULL);
    CHECK(frame_alias_recycle_slot(103816U, total, r_framecount - 8) == 2U);
    CHECK(frame_alias_recycle_slot(103808U, total, r_framecount - 8) == 0U);
    owner->span_address = total - owner->span_bytes;
    CHECK(frame_alias_tail_find(16384U) == NULL);
    owner->span_address = 2097152U - 32768U;
    CHECK(frame_alias_tail_find(16384U) == NULL);
    owner->span_address = 0U;
    owner->span_bytes = 103807U;
    CHECK(frame_alias_tail_find(16384U) == NULL);
    owner->span_bytes = 103808U;
    r_native_frame_tmu_bytes[GR_TMU0] = 1U << 20;
    owner->span_address = r_native_frame_tmu_bytes[GR_TMU0] - owner->span_bytes;
    CHECK(frame_alias_tail_find(16384U) == NULL);
    owner->span_address -= 8U;
    CHECK(frame_alias_tail_find(16384U) == owner);
    r_native_frame_tmu_bytes[GR_TMU0] = total;
    owner->span_address = 0U;
    available_bytes = 0U;
    CHECK(reserve_skin(256U, 256U, 0) == 7);
    CHECK(overwrite_drains == 1 && r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    return 0;
}

static int check_viewmodel_span_recovery(void)
{
    const uint32_t total = 1024U * 1024U;
    const uint32_t bytes = 128U * 1024U, half = bytes / 2U;
    unsigned before_drains = overwrite_drains, before_resets = resets;
    uint32_t upper, i;
    r_native_alias_skin_t *entries = r_native_frame_alias_skins;
    memset(entries, 0, sizeof(r_native_frame_alias_skins));
    r_native_frame_alias_skin_count = 4;
    r_native_frame_arena_generation = 11;
    r_framecount = 927;
    for (i = 0; i < 4; ++i) {
        entries[i].generation = r_native_frame_arena_generation;
        entries[i].span_bytes = entries[i].live_bytes = half;
        entries[i].mipmap = entries[i].fullbright_mipmap = 12 + i;
    }
    entries[0].span_address = 714096;
    entries[0].last_request_frame = 927;
    entries[1].span_address = entries[0].span_address + half;
    entries[1].last_request_frame = 926;
    entries[2].span_address = half;
    entries[3].span_address = half * 2;
    entries[2].last_request_frame = entries[3].last_request_frame = 915;
    CHECK(frame_alias_viewmodel_pair(bytes, total, &upper) == 2 && upper == 3);
    entries[3].fullbright_mipmap = 42;
    CHECK(frame_alias_viewmodel_pair(bytes, total, &upper) == 0 && upper == 1);
    entries[3].fullbright_mipmap = entries[3].mipmap;
    entries[3].span_address += 8;
    CHECK(frame_alias_viewmodel_pair(bytes, total, &upper) == 0 && upper == 1);
    entries[1].span_address -= 8;
    CHECK(frame_alias_viewmodel_pair(bytes, total, &upper) == 4);
    entries[1].span_address += 8;
    entries[1].mipmap = GR_NULL_MIPMAP_HANDLE;
    CHECK(frame_alias_viewmodel_pair(bytes, total, &upper) == 4);
    entries[1].mipmap = 13;
    entries[1].fullbright_mipmap = 13;
    r_native_frame_tmu_bytes[GR_TMU0] = total;
    r_native_frame_alias_retry_failed = 0;
    available_bytes = 4576;
    debug_log[0] = '\0';
    capture_debug_log = 1;
    CHECK(reserve_skin_for_draw(256, 256, 0, 1) == 12);
    CHECK(entries[0].generation == 11 && entries[1].generation == 0);
    CHECK(entries[2].generation == 11 && entries[3].generation == 11);
    CHECK(overwrite_drains == before_drains + 1 && resets == before_resets);
    CHECK(strstr(debug_log, "range=714096+131072 lower=0@927 upper=1@926"));
    CHECK(strstr(debug_log, "bytes=131072 capacity=131072"));

    /* A recent single viewmodel span can be reused after a drain when no
     * idle span or adjacent pair can satisfy the constrained allocation. */
    memset(entries, 0, sizeof(r_native_frame_alias_skins));
    r_native_frame_alias_skin_count = 1U;
    entries[0].generation = r_native_frame_arena_generation;
    entries[0].last_request_frame = r_framecount - 1;
    entries[0].span_address = 789856U;
    entries[0].span_bytes = entries[0].live_bytes = bytes;
    entries[0].mipmap = entries[0].fullbright_mipmap = 26;
    CHECK(frame_alias_recycle_slot(bytes, total, r_framecount - 8) ==
            r_native_frame_alias_skin_count);
    CHECK(frame_alias_recycle_slot(bytes, total, r_framecount) == 0U);
    available_bytes = 4576U;
    before_drains = overwrite_drains;
    before_resets = resets;
    debug_log[0] = '\0';
    CHECK(reserve_skin_for_draw(256, 256, 0, 1) == 26);
    CHECK(overwrite_drains == before_drains + 1 && resets == before_resets);
    CHECK(strstr(debug_log, "alias span recycled frame=927 owner_frame=926"));
    CHECK(strstr(debug_log, "bytes=131072 capacity=131072"));
    capture_debug_log = 0;
    return 0;
}

static int check_world_eviction(void)
{
    r_native_alias_skin_t *owner = &r_native_frame_alias_skins[0];
    unsigned drains = overwrite_drains;
    uint32_t required = 43520U;

    memset(r_native_frame_alias_skins, 0, sizeof(r_native_frame_alias_skins));
    r_native_frame_alias_skin_count = 1U;
    r_native_frame_arena_generation = 9U;
    r_framecount = 40;
    owner->load_id = 5U;
    owner->generation = 9U;
    owner->last_request_frame = 32;
    owner->span_address = 131072U;
    owner->span_bytes = owner->live_bytes = 65536U;
    owner->mipmap = owner->fullbright_mipmap = 7;
    r_native_frame_bound_texture = 7;

    CHECK(frame_alias_tail_evict(required) == NULL);
    r_native_frame_tmu_bytes[GR_TMU0] = 1U << 20;
    owner->last_request_frame = 33;
    CHECK(frame_alias_tail_evict(required) == NULL);
    owner->last_request_frame = 32;
    owner->fullbright_mipmap = 8;
    CHECK(frame_alias_tail_evict(required) == NULL);
    owner->fullbright_mipmap = 7;
    owner->span_address += 4U;
    CHECK(frame_alias_tail_evict(required) == NULL);
    owner->span_address -= 4U;
    CHECK(overwrite_drains == drains && owner->load_id == 5U);
    CHECK(frame_alias_tail_find(required) == NULL);

    idle_wait_failures = 1U;
    CHECK(frame_alias_tail_evict(required) == NULL);
    CHECK(overwrite_drains == drains + 1U &&
            !strcmp(last_idle_cause, "alias-tail-recycle"));
    CHECK(owner->load_id == 5U && owner->live_bytes == 65536U &&
            owner->fullbright_mipmap == 7 && !owner->raw_source);
    CHECK(r_native_frame_bound_texture == 7);

    CHECK(frame_alias_tail_evict(required) == owner);
    CHECK(overwrite_drains == drains + 2U);
    CHECK(owner->load_id == 0U && owner->mipmap == 7 && owner->live_bytes == 0U);
    CHECK(owner->fullbright_mipmap == GR_NULL_MIPMAP_HANDLE && owner->raw_source);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    drains = overwrite_drains;
    CHECK(frame_alias_tail_claim(owner, required) == 153088U);
    CHECK(owner->span_bytes == 22016U);
    CHECK(frame_alias_tail_find(16384U) == owner);
    CHECK(frame_alias_tail_claim(owner, 16384U) == 136704U);
    CHECK(frame_alias_recycle_slot(5640U, 1U << 20, r_framecount - 8) == 1U);
    CHECK(frame_alias_recycle_slot(5632U, 1U << 20, r_framecount - 8) == 0U);

    /* The base remains live while a separate raw handle uses the tail. */
    owner->live_bytes = 8192U;
    owner->last_request_frame = r_framecount;
    owner->span_bytes = 5632U;
    CHECK(frame_alias_tail_find(4096U) == NULL);
    owner->span_address = 0U;
    owner->span_bytes = 131072U;
    available_bytes = 0U;
    CHECK(reserve_skin(256U, 128U, 0) == MAX_MIPMAPS_PER_SST + R_NATIVE_WORLD_TAIL_SLOTS + 1U);
    CHECK(owner->span_bytes == 98304U && owner->live_bytes == 8192U);
    /* The earlier eviction drained readers before this free tail was loaned. */
    CHECK(overwrite_drains == drains);
    r_native_frame_tmu_bytes[GR_TMU0] = 4U << 20;
    return 0;
}

static int check_lightmap_tail_reuse(void)
{
    r_native_alias_skin_t *owner = &r_native_frame_alias_skins[0];
    unsigned drains = overwrite_drains;
    uint32_t bytes = R_NATIVE_LIGHTMAP_BLOCK_BYTES;

    memset(r_native_frame_alias_skins, 0, sizeof(r_native_frame_alias_skins));
    r_native_frame_alias_skin_count = 1U;
    r_native_frame_arena_generation = 12U;
    r_framecount = 40;
    r_native_frame_tmu_bytes[GR_TMU0] = 1U << 20;
    owner->load_id = 9U;
    owner->generation = 12U;
    owner->last_request_frame = 31;
    owner->span_address = 128U * 1024U;
    owner->span_bytes = owner->live_bytes = 2U * bytes;
    owner->mipmap = owner->fullbright_mipmap = 19;
    r_native_frame_bound_texture = 19;
    r_native_frame_lightmap_next = r_native_frame_lightmap_end = 0U;

    CHECK(frame_alias_tail_find(bytes) == NULL);
    CHECK(frame_lightmap_tail_block(GR_TMU0));
    CHECK(r_native_frame_lightmap_next == owner->span_address + bytes);
    CHECK(r_native_frame_lightmap_end == owner->span_address + 2U * bytes);
    CHECK(owner->span_bytes == bytes && owner->live_bytes == 0U);
    CHECK(owner->load_id == 0U && owner->raw_source &&
            owner->fullbright_mipmap == GR_NULL_MIPMAP_HANDLE);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    CHECK(overwrite_drains == drains + 1U);

    /* A live/recent skin must not be retired to satisfy lightmap pressure. */
    owner->raw_source = 0;
    owner->load_id = 10U;
    owner->mipmap = owner->fullbright_mipmap = 20;
    owner->span_bytes = owner->live_bytes = 2U * bytes;
    owner->last_request_frame = r_framecount;
    r_native_frame_lightmap_next = r_native_frame_lightmap_end = 0U;
    drains = overwrite_drains;
    CHECK(!frame_lightmap_tail_block(GR_TMU0));
    CHECK(overwrite_drains == drains && owner->load_id == 10U);

    /* Preserve the ordinary allocator path for standard 2 MiB SST-1 TMUs. */
    owner->last_request_frame = r_framecount - 8;
    r_native_frame_tmu_bytes[GR_TMU0] = 2U << 20;
    CHECK(!frame_lightmap_tail_block(GR_TMU0));
    CHECK(overwrite_drains == drains && owner->load_id == 10U);
    CHECK(!frame_lightmap_tail_block(GR_TMU1));
    CHECK(overwrite_drains == drains);

    /* An already-free alias tail remains the no-drain fast path. */
    r_native_frame_tmu_bytes[GR_TMU0] = 1U << 20;
    owner->raw_source = 1;
    owner->span_address = 64U * 1024U;
    owner->span_bytes = bytes;
    owner->live_bytes = 0U;
    r_native_frame_lightmap_next = r_native_frame_lightmap_end = 0U;
    CHECK(frame_lightmap_tail_block(GR_TMU0));
    CHECK(r_native_frame_lightmap_next == owner->span_address);
    CHECK(r_native_frame_lightmap_end == owner->span_address + bytes);
    CHECK(owner->span_bytes == 0U && overwrite_drains == drains);
    r_native_frame_tmu_bytes[GR_TMU0] = 4U << 20;
    return 0;
}

static int check_world_tail_recycle(void)
{
    texture_t old_texture = { "old-tail" }, newer_texture = { "newer-tail" };
    texture_t replacement = { "replacement" };
    byte pixels[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    unsigned drains, downloads;
    GrMipMapId_t handle;

    memset(r_native_frame_textures, 0, sizeof(r_native_frame_textures));
    memset(r_native_frame_world_tail, 0, sizeof(r_native_frame_world_tail));
    r_native_frame_texture_count = 2U;
    r_native_frame_world_tail_count = 2U;
    r_native_frame_tmu_count = 1U;
    r_native_frame_tmu_bytes[GR_TMU0] = 1U << 20;
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_bound_texture = (GrMipMapId_t)MAX_MIPMAPS_PER_SST;
    r_framecount = 100;

    r_native_frame_textures[0].texture = &old_texture;
    r_native_frame_textures[0].mipmap = (GrMipMapId_t)MAX_MIPMAPS_PER_SST;
    r_native_frame_textures[0].last_request_frame = 80;
    r_native_frame_textures[0].fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    r_native_frame_textures[0].fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_textures[1].texture = &newer_texture;
    r_native_frame_textures[1].mipmap = (GrMipMapId_t)(MAX_MIPMAPS_PER_SST + 1U);
    r_native_frame_textures[1].last_request_frame = 90;
    r_native_frame_textures[1].fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    r_native_frame_textures[1].fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_world_tail[0].address = 0x30000U;
    r_native_frame_world_tail[0].info.smallLod = 1;
    r_native_frame_world_tail[0].info.largeLod = 2;
    r_native_frame_world_tail[0].info.aspectRatio = 3;
    r_native_frame_world_tail[0].info.format = GR_TEXFMT_P_8;
    r_native_frame_world_tail[1].address = 0x40000U;
    r_native_frame_world_tail[1].info.smallLod = 1;
    r_native_frame_world_tail[1].info.largeLod = 3;
    r_native_frame_world_tail[1].info.aspectRatio = 3;
    r_native_frame_world_tail[1].info.format = GR_TEXFMT_P_8;

    drains = overwrite_drains;
    downloads = texture_downloads;
    handle = frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0);
    CHECK(handle == (GrMipMapId_t)MAX_MIPMAPS_PER_SST);
    CHECK(overwrite_drains == drains + 1U);
    CHECK(texture_downloads == downloads + 1U);
    CHECK(downloaded_texture_tmu == GR_TMU0);
    CHECK(downloaded_texture_address == 0x30000U);
    CHECK(downloaded_texture_mask == GR_MIPMAPLEVELMASK_BOTH);
    CHECK(downloaded_texture_pixels == pixels);
    CHECK(downloaded_texture_info.smallLod == 1 &&
            downloaded_texture_info.largeLod == 2 &&
            downloaded_texture_info.aspectRatio == 3 &&
            downloaded_texture_info.format == GR_TEXFMT_P_8);
    CHECK(r_native_frame_world_tail[0].lod_dither == 0U);
    CHECK(r_native_frame_world_tail[0].info.data == NULL);
    CHECK(r_native_frame_textures[0].texture == NULL &&
            r_native_frame_texture_count == 1U);
    CHECK(r_native_frame_world_tail_count == 2U);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);

    /* A recently requested texture cannot be overwritten. */
    memset(r_native_frame_textures, 0, sizeof(r_native_frame_textures));
    r_native_frame_texture_count = 1U;
    r_native_frame_textures[0].texture = &old_texture;
    r_native_frame_textures[0].mipmap = (GrMipMapId_t)MAX_MIPMAPS_PER_SST;
    r_native_frame_textures[0].last_request_frame = 95;
    r_native_frame_textures[0].fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    r_native_frame_textures[0].fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    drains = overwrite_drains;
    downloads = texture_downloads;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(overwrite_drains == drains && texture_downloads == downloads);

    /* Fullbright-owned, undersized, non-P8 and diagnostic configurations stay untouched. */
    r_native_frame_textures[0].last_request_frame = 80;
    r_native_frame_textures[0].fullbright_state = 2U;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    r_native_frame_textures[0].fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    r_native_frame_world_tail[0].info.largeLod = 1;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    r_native_frame_world_tail[0].info.largeLod = 2;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3, 4,
            pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    r_native_frame_tmu_count = 2U;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    r_native_frame_tmu_count = 1U;
    r_native_frame_texture_oracle_selected = 1;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(overwrite_drains == drains && texture_downloads == downloads);
    r_native_frame_texture_oracle_selected = 0;
    r_native_frame_tmu_bytes[GR_TMU0] = 2U << 20;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(overwrite_drains == drains && texture_downloads == downloads);
    r_native_frame_tmu_bytes[GR_TMU0] = 4U << 20;

    /* A world-tail cache entry is reusable only for the same LOD mode. */
    memset(r_native_frame_textures, 0, sizeof(r_native_frame_textures));
    memset(r_native_frame_world_tail, 0, sizeof(r_native_frame_world_tail));
    r_native_frame_texture_count = 1U;
    r_native_frame_world_tail_count = 1U;
    r_native_frame_tmu_bytes[GR_TMU0] = 1U << 20;
    r_native_frame_textures[0].texture = &old_texture;
    r_native_frame_textures[0].mipmap = (GrMipMapId_t)MAX_MIPMAPS_PER_SST;
    r_native_frame_textures[0].last_request_frame = 80;
    r_native_frame_textures[0].fullbright_state = R_NATIVE_FULLBRIGHT_ABSENT;
    r_native_frame_textures[0].fullbright_mipmap = GR_NULL_MIPMAP_HANDLE;
    r_native_frame_textures[0].lod_dither = 1U;
    r_native_frame_world_tail[0].address = 0x50000U;
    r_native_frame_world_tail[0].info.smallLod = 1;
    r_native_frame_world_tail[0].info.largeLod = 2;
    r_native_frame_world_tail[0].info.aspectRatio = 3;
    r_native_frame_world_tail[0].info.format = GR_TEXFMT_P_8;
    r_native_frame_world_tail[0].lod_dither = 1U;
    drains = overwrite_drains;
    downloads = texture_downloads;
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 0) == GR_NULL_MIPMAP_HANDLE);
    CHECK(overwrite_drains == drains && texture_downloads == downloads);
    CHECK(frame_world_tail_recycle(&replacement, 1, 2, 3,
            GR_TEXFMT_P_8, pixels, 1) == (GrMipMapId_t)MAX_MIPMAPS_PER_SST);
    CHECK(overwrite_drains == drains + 1U && texture_downloads == downloads + 1U);
    CHECK(r_native_frame_world_tail[0].lod_dither == 1U);
    r_native_frame_tmu_bytes[GR_TMU0] = 4U << 20;
    return 0;
}

static int check_world_palette(void)
{
    unsigned index;
    r_native_frame_world_fullbright_p8 = 1;
    r_native_frame_fullbright_palette.data[1] = 0x123456U;
    for (index = 224U; index < 256U; ++index)
        r_native_frame_fullbright_palette.data[index] = (index << 16) | 0xffU;
    r_native_frame_palette.rgb[1][0] = 248U;
    r_native_frame_palette.rgb[1][1] = 252U;
    r_native_frame_palette.rgb[1][2] = 248U;
    r_native_frame_palette.rgb[2][1] = r_native_frame_palette.rgb[3][1] = 4U;
    r_native_frame_palette.rgb[4][0] = 224U;
    r_native_frame_palette.rgb[4][2] = 248U;
    r_native_frame_fullbright_palette.data[224] = 0xe700ffU;
    frame_world_indexed_palette_prepare();
    CHECK(r_native_frame_world_indexed_palette_last == 2);
    CHECK(r_native_frame_world_indexed_slots.index[0] == 0);
    CHECK(r_native_frame_world_indexed_slots.index[1] == 1);
    CHECK(r_native_frame_world_indexed_palette.data[1] == 0xffffffU);
    CHECK(r_native_frame_world_indexed_slots.index[2] == 2);
    CHECK(r_native_frame_world_indexed_slots.index[3] == 2);
    CHECK(r_native_frame_world_indexed_palette.data[2] == 0x000400U);
    CHECK(r_native_frame_world_indexed_slots.index[4] == 224);
    CHECK(!memcmp(r_native_frame_world_indexed_palette.data + 224,
                  r_native_frame_fullbright_palette.data + 224,
                  32U * sizeof(uint32_t)));

    frame_world_indexed_palette_select(1);
    CHECK(palette_downloads == 1 && downloaded_tmu == GR_TMU0);
    CHECK(downloaded_type == GR_TEXTABLE_PALETTE);
    CHECK(downloaded_first == 1 && downloaded_last == 2);
    CHECK(downloaded_palette == &r_native_frame_world_indexed_palette);
    frame_world_indexed_palette_select(1);
    CHECK(palette_downloads == 1);
    frame_world_indexed_palette_select(0);
    CHECK(palette_downloads == 2);
    CHECK(downloaded_palette == &r_native_frame_fullbright_palette);
    CHECK(downloaded_palette->data[1] == 0x123456U);

    for (index = 0; index < 256U; ++index) {
        r_native_frame_palette.rgb[index][0] = (byte)((index >> 3) << 3);
        r_native_frame_palette.rgb[index][1] = (byte)((index & 7U) << 2);
        r_native_frame_palette.rgb[index][2] = 0;
    }
    frame_world_indexed_palette_prepare();
    CHECK(!r_native_frame_world_indexed_palette_last);
    frame_world_indexed_palette_select(1);
    CHECK(palette_downloads == 2);
    r_native_frame_world_fullbright_p8 = 0;
    frame_world_indexed_palette_prepare();
    CHECK(!r_native_frame_world_indexed_palette_last);
    memset(&r_native_frame_fullbright_palette, 0,
            sizeof(r_native_frame_fullbright_palette));
    return 0;
}

static int paletted;

static GrMipMapId_t find_mask(unsigned int load_id, uintptr_t skin_offset,
        int width, int height, const uint16_t *colors)
{
    return frame_alias_fullbright_cache_find(load_id, skin_offset, width,
            height, colors, &paletted);
}

static void fill_entry(r_native_alias_skin_t *entry, unsigned int load_id,
        uintptr_t skin_offset,
        int width, int height, uint32_t generation, GrMipMapId_t mipmap,
        GrMipMapId_t fullbright_mipmap, const uint16_t *colors)
{
    memset(entry, 0, sizeof(*entry));
    entry->load_id = load_id;
    entry->skin_offset = skin_offset;
    entry->width = width;
    entry->height = height;
    entry->generation = generation;
    entry->mipmap = mipmap;
    entry->fullbright_mipmap = fullbright_mipmap;
    if (colors)
        memcpy(entry->fullbright_colors, colors,
                sizeof(entry->fullbright_colors));
}

static int check_pressure_report(void)
{
    const char name[16] = {'1','2','3','4','5','6','7','8','9','0','A','B','C','D','E','F'};
    r_native_alias_skin_t *entry = &r_native_frame_alias_skins[0];
    capture_debug_log = 1;
    r_native_frame_arena_generation = 7U;
    r_native_frame_alias_skin_count = 3U;
    r_framecount = 21;
    entry->generation = 7U;
    entry->span_address = 32768U;
    entry->span_bytes = 65536U;
    entry->live_bytes = 16384U;
    entry->last_request_frame = 11;
    entry->raw_source = 1;
    entry->mipmap = 3;
    entry->fullbright_mipmap = 4;
    entry[1] = *entry;
    entry[1].generation = 6U;
    entry[2] = *entry;
    entry[2].span_bytes = 0U;
    r_native_frame_world_tail_count = 2U;
    frame_texture_pressure_report("world-base", name, 131072U, 4096U);
    CHECK(!debug_log[0]);
    developer.value = 1.0f;
    frame_texture_pressure_report("world-base", name, 131072U, 4096U);
    CHECK(!strcmp(debug_log,
            "Glide: TMU0 pressure frame=21 generation=7 kind=world-base asset=1234567890ABCDEF bytes=131072 capacity=4194304 gu_free=4096 world_tails=2/16\n"
            "Glide: TMU0 pressure alias slot=0 offset=32768 bytes=65536 live=16384 last_use=11 raw=1 separate_mask=1\n"));
    developer.value = 0.0f;
    capture_debug_log = 0;
    r_native_frame_world_tail_count = 0U;
    return 0;
}

static int check_crop_victim(void)
{
    const texture_t brick = { "brick" };
    uint32_t frame = (uint32_t)r_framecount;
    r_native_frame_crop_pair_t pair = {
        .slots = {
            {.texture = &brick, .last_request_frame = frame - 1U,
                .small_lod = 3, .format = 10},
            {.texture = &brick, .last_request_frame = frame,
                .small_lod = 3, .format = 10},
        },
        .recent = 1,
    };

    CHECK(frame_crop_victim(&pair, 3, 10, 0) == 1U);
    pair.recent_was_hit = 1;
    CHECK(frame_crop_victim(&pair, 3, 10, 0) == 0U);
    pair.recent_was_hit = 0;
    CHECK(frame_crop_victim(&pair, 4, 10, 0) == 0U);
    CHECK(frame_crop_victim(&pair, 3, 9, 0) == 0U);
    CHECK(frame_crop_victim(&pair, 3, 10, 1) == 0U);
    pair.slots[0].last_request_frame = frame - 2U;
    CHECK(frame_crop_victim(&pair, 3, 10, 0) == 0U);
    pair.slots[0].last_request_frame = frame - 1U;
    pair.slots[0].texture = NULL;
    CHECK(frame_crop_victim(&pair, 3, 10, 0) == 0U);
    memset(&pair, 0, sizeof(pair));
    r_native_frame_crop_slot_mask = 0U;
    CHECK(frame_crop_victim(&pair, 3, 10, 0) == 0U);
    r_native_frame_crop_slot_mask = 1U;
    return 0;
}

static int check_world_texture_pressure(void)
{
    const texture_t door = { "door" }, wall = { "wall" };
    const GrTexInfo info = {5, 2, 3, 10, NULL};
    r_native_frame_texture_t *entries = r_native_frame_textures;
    unsigned drains = overwrite_drains;

    memset(entries, 0, sizeof(r_native_frame_textures));
    r_framecount = 100;
    r_native_frame_arena_generation = 7U;
    r_native_frame_texture_count = 4;
    r_native_frame_bound_texture = 13;
    available_bytes = 12128U;
    entries[0] = (r_native_frame_texture_t){&wall, 0, 0, 64, 64, 12,
        GR_NULL_MIPMAP_HANDLE, 92, R_NATIVE_FULLBRIGHT_ABSENT, 0};
    entries[1] = entries[0];
    entries[1].mipmap = 13;
    entries[1].last_request_frame = 10;
    entries[2] = entries[0];
    entries[2].mipmap = 14;
    entries[2].last_request_frame = 93;
    entries[3] = entries[1];
    entries[3].mipmap = 15;
    entries[3].fullbright_mipmap = 16;

    r_native_frame_texture_handles_used = RNB_MAX_TEXTURES;
    CHECK(frame_world_texture_retry(&door, 64, 64, 1, &info) == GR_NULL_MIPMAP_HANDLE);
    CHECK(!freed_textures && overwrite_drains == drains);
    r_native_frame_texture_handles_used = 20;
    idle_wait_failures = 1;
    CHECK(frame_world_texture_retry(&door, 64, 64, 1, &info) == GR_NULL_MIPMAP_HANDLE);
    CHECK(!freed_textures && !retry_allocations && overwrite_drains == drains + 1U);
    CHECK(r_native_frame_texture_count == 4 && r_native_frame_bound_texture == 13);

    reject_texture_free = 1;
    CHECK(frame_world_texture_retry(&door, 64, 64, 1, &info) == GR_NULL_MIPMAP_HANDLE);
    CHECK(texture_device_error && r_native_frame_idle_failed && !freed_textures &&
            overwrite_drains == drains + 2U);
    CHECK(r_native_frame_texture_count == 4 && r_native_frame_bound_texture == 13);

    reject_texture_free = texture_device_error = r_native_frame_idle_failed = 0;
    CHECK(frame_world_texture_retry(&door, 64, 64, 1, &info) == 50);
    CHECK(freed_textures == 2 && freed_handles[0] == 13 && freed_handles[1] == 12);
    CHECK(retry_allocations == 2 && overwrite_drains == drains + 3U);
    CHECK(r_native_frame_arena_generation == 7U && r_native_frame_texture_count == 2);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE &&
            entries[2].mipmap == 14 && entries[3].fullbright_mipmap == 16);
    CHECK(frame_world_texture_retry(&door, 64, 64, 1, &info) == GR_NULL_MIPMAP_HANDLE);
    CHECK(overwrite_drains == drains + 3U && retry_allocations == 2);

    r_native_frame_tmu_bytes[GR_TMU0] = 2U << 20;
    freed_textures = retry_allocations = 0;
    entries[0] = entries[2];
    entries[0].mipmap = 17;
    entries[0].last_request_frame = r_framecount - 1;
    entries[1] = entries[0];
    entries[1].mipmap = 18;
    entries[1].last_request_frame = r_framecount;
    r_native_frame_texture_count = 4;
    CHECK(frame_world_texture_retry(&door, 64, 64, 1, &info) == 50);
    CHECK(freed_textures == 2 && freed_handles[0] == 14 && freed_handles[1] == 17);
    CHECK(retry_allocations == 2 && overwrite_drains == drains + 4U);
    CHECK(entries[1].mipmap == 18 && entries[3].fullbright_mipmap == 16);
    return 0;
}

static int check_pressure_donor_phase(void)
{
    const texture_t brick = { "brick" };
    r_native_frame_texture_t *entries = r_native_frame_textures;
    unsigned drains = overwrite_drains;
    int drained = 0;

    r_native_frame_tmu_bytes[GR_TMU0] = 2U << 20;
    memset(entries, 0, sizeof(r_native_frame_textures));
    r_native_frame_texture_count = 3;
    freed_textures = 0;
    r_native_frame_alias_skin_count = 0;
    entries[0] = (r_native_frame_texture_t){&brick, 0, 0, 128, 256, 21,
        GR_NULL_MIPMAP_HANDLE, r_framecount - 1, R_NATIVE_FULLBRIGHT_ABSENT, 0};
    entries[1] = entries[0];
    entries[1].mipmap = 22;
    entries[1].last_request_frame = r_framecount;
    entries[2] = entries[0];
    entries[2].mipmap = 23;
    entries[2].fullbright_mipmap = 24;
    r_native_frame_bound_texture = 22;

    CHECK(!frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN,
                0, 65536U, &drained));
    idle_wait_failures = 1;
    CHECK(!frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT,
                1, 65536U, &drained));
    CHECK(!freed_textures && !drained && r_native_frame_texture_count == 3);
    CHECK(frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_WORLD_FULLBRIGHT,
                1, 65536U, &drained));
    CHECK(freed_textures == 1 && freed_handles[0] == 21 && drained);
    CHECK(!frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_OVERLAY,
                0, 65536U, &drained));

    r_native_frame_world_pending_present = 1;
    CHECK(frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_ALIAS_SKIN,
                0, 65536U, &drained));
    CHECK(freed_textures == 2 && freed_handles[1] == 22 &&
            overwrite_drains == drains + 2U);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    CHECK(!frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_OVERLAY,
                0, 65536U, &drained));
    CHECK(r_native_frame_texture_count == 1 && entries[2].fullbright_mipmap == 24);
    r_native_frame_crop_stream[0][0].slots[0] = (r_native_frame_crop_slot_t){.texture = &brick, .mipmap = 30};
    r_native_frame_crop_stream[0][0].slots[1] = (r_native_frame_crop_slot_t){.texture = &brick, .mipmap = 31,
        .last_request_frame = (uint32_t)r_framecount};
    r_native_frame_crop_stream[0][1].slots[0] = (r_native_frame_crop_slot_t){.texture = &brick, .mipmap = 32};
    r_native_frame_crop_stream[0][0].recent = 1;
    r_native_frame_crop_stream[0][0].recent_was_hit = 1;
    r_native_frame_bound_texture = 31;
    freed_textures = 0;
    drained = 0;
    idle_wait_failures = 1;
    CHECK(!frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_OVERLAY,
                0, 16384U, &drained));
    CHECK(!freed_textures && !drained &&
            r_native_frame_crop_stream[0][0].slots[1].texture == &brick &&
            r_native_frame_crop_stream[0][0].recent_was_hit);
    drained = 1;
    CHECK(frame_texture_pressure_evict_world(R_NATIVE_TEXTURE_CLASS_OVERLAY,
                0, 16384U, &drained));
    CHECK(freed_textures == 1 && freed_handles[0] == 31 &&
            overwrite_drains == drains + 3U);
    CHECK(r_native_frame_crop_stream[0][0].slots[0].texture &&
            !r_native_frame_crop_stream[0][0].slots[1].texture &&
            !r_native_frame_crop_stream[0][0].slots[1].last_request_frame &&
            !r_native_frame_crop_stream[0][0].recent_was_hit &&
            r_native_frame_crop_stream[0][0].recent == 0 &&
            r_native_frame_crop_stream[0][1].slots[0].texture);
    CHECK(r_native_frame_bound_texture == GR_NULL_MIPMAP_HANDLE);
    r_native_frame_world_pending_present = 0;
    return 0;
}

int main(void)
{
    byte original[16], relocated[16], palette[768];
    const unsigned int load_id = 5U;
    const uintptr_t skin_offset = (uintptr_t)(&original[4] - original);
    const uintptr_t relocated_offset = (uintptr_t)(&relocated[4] - relocated);
    uint16_t colors[32], changed[32];
    unsigned index;

    if (check_world_palette() || check_color_hash() || check_pressure_report()) return 1;
    for (index = 0; index < 32U; ++index)
        colors[index] = (uint16_t)(0x8000U | (index * 0x101U));
    memcpy(changed, colors, sizeof(colors));
    r_native_frame_alias_skin_count = 0;
    r_native_frame_arena_generation = 7U;
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);
    CHECK(find_mask(0, skin_offset, 2, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);
    CHECK(find_mask(load_id, skin_offset, 2, 2, NULL) ==
            GR_NULL_MIPMAP_HANDLE);

    fill_entry(&r_native_frame_alias_skins[0], load_id, skin_offset, 2, 2, 7U,
            10, 100, colors);
    r_native_frame_alias_skin_count = 1U;
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) == 100);
    CHECK(paletted == 0);
    /* A packed mask lives in its own base texture and cannot be borrowed
     * by a separately shaded skin with a matching mask color table. */
    r_native_frame_alias_skins[0].fullbright_mipmap = 10;
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) == GR_NULL_MIPMAP_HANDLE);
    r_native_frame_alias_skins[0].fullbright_mipmap = 100;
    r_native_frame_alias_skins[0].fullbright_paletted = 1;
    /* Relocating the blob preserves the skin offset. A reload can reuse the
     * exact address and offset, but receives a different load ID. */
    CHECK(find_mask(load_id, relocated_offset,
            2, 2, colors) == 100);
    CHECK(paletted == 1);
    CHECK(find_mask(load_id + 1, skin_offset,
            2, 2, colors) == GR_NULL_MIPMAP_HANDLE);
    CHECK(find_mask(load_id, skin_offset + 4,
            2, 2, colors) == GR_NULL_MIPMAP_HANDLE);
    CHECK(find_mask(load_id, skin_offset, 4, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);
    CHECK(find_mask(load_id, skin_offset, 2, 4, colors) ==
            GR_NULL_MIPMAP_HANDLE);

    for (index = 0; index < 32U; ++index) {
        changed[index] ^= 1U;
        CHECK(find_mask(load_id, skin_offset, 2, 2, changed) ==
                GR_NULL_MIPMAP_HANDLE);
        changed[index] ^= 1U;
    }

    r_native_frame_arena_generation = 8U;
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);
    r_native_frame_arena_generation = 7U;
    fill_entry(&r_native_frame_alias_skins[0], load_id, skin_offset, 2, 2, 6U,
            10, 100, colors);
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);
    fill_entry(&r_native_frame_alias_skins[0], load_id, skin_offset, 2, 2, 7U,
            GR_NULL_MIPMAP_HANDLE, 100, colors);
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);
    fill_entry(&r_native_frame_alias_skins[0], load_id, skin_offset, 2, 2, 7U,
            10, GR_NULL_MIPMAP_HANDLE, colors);
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) ==
            GR_NULL_MIPMAP_HANDLE);

    fill_entry(&r_native_frame_alias_skins[0], load_id, skin_offset, 2, 2, 6U,
            10, 99, colors);
    fill_entry(&r_native_frame_alias_skins[1], load_id, skin_offset, 2, 2, 7U,
            11, 101, colors);
    r_native_frame_alias_skin_count = 2U;
    CHECK(find_mask(load_id, skin_offset, 2, 2, colors) == 101);

    CHECK(frame_alias_fullbright_rgb(0xfc00U) == 0xff0000U);
    CHECK(frame_alias_fullbright_rgb(0x820fU) == 0x00847bU);
    for (index = 0; index < 32U; ++index) {
        colors[index] = (uint16_t)(0x801fU | (index << 5));
        r_native_frame_fullbright_palette.data[index + 1U] =
                frame_alias_fullbright_rgb(colors[index]);
        r_native_frame_alias_palette_slots[index + 224U] = (uint16_t)(index + 1U);
    }
    CHECK(!frame_alias_can_use_paletted_mask(colors));
    r_native_frame_world_fullbright_p8 = 1;
    CHECK(frame_alias_can_use_paletted_mask(colors));
    colors[31] ^= 1U;
    CHECK(!frame_alias_can_use_paletted_mask(colors));
    colors[31] = 0x8000U;
    r_native_frame_alias_palette_slots[255] = 0;
    CHECK(!frame_alias_can_use_paletted_mask(colors));

    memset(&r_native_frame_fullbright_palette, 0,
            sizeof(r_native_frame_fullbright_palette));
    for (index = 224U; index < 256U; ++index)
        r_native_frame_fullbright_palette.data[index] = 0x010000U | index;
    for (index = 0; index < 256U; ++index) {
        palette[index * 3U] = (byte)((index & 31U) << 3);
        palette[index * 3U + 1U] = (byte)((index >> 5) << 3);
        palette[index * 3U + 2U] = 0;
    }
    frame_alias_build_palette_map(palette);
    CHECK(r_native_frame_alias_palette_slots[0] == 0);
    CHECK(r_native_frame_alias_palette_slots[223] == 223);
    CHECK(r_native_frame_alias_palette_slots[224] == R_NATIVE_ALIAS_P8_UNMAPPED);
    CHECK(r_native_frame_alias_palette_slots[255] == R_NATIVE_ALIAS_P8_UNMAPPED);
    for (index = 224U; index < 256U; ++index)
        CHECK(r_native_frame_fullbright_palette.data[index] == (0x010000U | index));

    r_native_frame_fullbright_palette.data[224] = 0x080000U;
    memcpy(&palette[255U * 3U], &palette[2U * 3U], 3);
    frame_alias_build_palette_map(palette);
    CHECK(r_native_frame_alias_palette_slots[1] == 224);
    CHECK(r_native_frame_alias_palette_slots[224] == 223);
    CHECK(r_native_frame_alias_palette_slots[225] == R_NATIVE_ALIAS_P8_UNMAPPED);
    CHECK(r_native_frame_alias_palette_slots[255] == r_native_frame_alias_palette_slots[2]);

    if (check_skin_retry() || check_shared_spans() || check_world_eviction() ||
            check_lightmap_tail_reuse() || check_world_tail_recycle() ||
            check_viewmodel_span_recovery() || check_world_texture_pressure() ||
            check_crop_victim() ||
            check_owned_alias_reservation(0) || check_owned_alias_reservation(1) ||
            check_pressure_donor_phase()) return 1;
    printf("ALIAS_CACHE_PASS CHECKS=%u\n", checks);
    return 0;
}
