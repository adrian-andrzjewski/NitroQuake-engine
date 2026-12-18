/* Production RGB565 oracle math and texture aperture admission with fake Glide. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned GrChipID_t;
typedef struct { struct { int tmuRam, tmuRev; } tmuConfig[2]; } GrVoodooConfig_t;
typedef int GrLOD_t;
typedef int GrAspectRatio_t;
typedef int GrTextureFormat_t;
enum { GR_LOD_256, GR_LOD_128, GR_LOD_64, GR_LOD_32, GR_LOD_16,
    GR_LOD_8, GR_LOD_4, GR_LOD_2 };
enum { GR_ASPECT_8x1, GR_ASPECT_4x1, GR_ASPECT_2x1, GR_ASPECT_1x1,
    GR_ASPECT_1x2, GR_ASPECT_1x4, GR_ASPECT_1x8 };
enum { GR_TEXFMT_RGB_565, GR_TEXFMT_ARGB_1555, MIPLEVELS = 4 };
typedef struct { char name[16]; uint32_t width, height, offsets[MIPLEVELS]; } texture_t;
typedef struct { uint8_t rgb[256][3]; } nq_tex_palette_t;
typedef struct { uint8_t reserved; } r_native_texture_workspace_t;
typedef struct { uint32_t width, height, source_x, source_y; int cropped; }
    r_native_world_texture_view_t;
#define NQ_TEX_OK 0
#define NQ_TEX_FAIL 1
static nq_tex_palette_t r_native_frame_palette;
static r_native_texture_workspace_t r_native_frame_texture_workspace;
static uint8_t r_native_frame_texture_pixels[65536];
typedef struct { float value; } texture_oracle_test_cvar_t;
static texture_oracle_test_cvar_t r_native_texture_oracle_face;

static int R_NativeTexturePrepare(const texture_t *texture,
        uint32_t storage_bytes, const nq_tex_palette_t *palette,
        r_native_texture_workspace_t *workspace, uint8_t *output,
        uint32_t output_capacity)
{
    const uint8_t *source;
    uint32_t i, count;
    if (!texture || !palette || !workspace || !output || !texture->width ||
            !texture->height || texture->width > UINT32_MAX / texture->height)
        return NQ_TEX_FAIL;
    count = texture->width * texture->height;
    if (count > output_capacity / 2U ||
            texture->offsets[0] > storage_bytes ||
            count > storage_bytes - texture->offsets[0])
        return NQ_TEX_FAIL;
    source = (const uint8_t *)texture + texture->offsets[0];
    for (i = 0U; i < count; ++i) {
        uint16_t color = (uint16_t)((uint16_t)source[i] * 0x0101U);
        output[i * 2U] = (uint8_t)color;
        output[i * 2U + 1U] = (uint8_t)(color >> 8);
    }
    return NQ_TEX_OK;
}
static unsigned r_native_frame_tmu_count;
static uint32_t r_native_frame_tmu_bytes[2];
static uint32_t first[2], last[2], available[2];
static int failed_tmu = -1;

static uint32_t grTexMinAddress(GrChipID_t tmu) { return first[tmu]; }
static uint32_t grTexMaxAddress(GrChipID_t tmu) { return last[tmu]; }
static uint32_t guTexMemQueryAvail(GrChipID_t tmu) { return available[tmu]; }
static void Con_Printf(const char *format, ...) { (void)format; }

static void frame_start_report_failure(const char *stage, int tmu, int has_detail)
{
    failed_tmu = stage && has_detail ? tmu : -2;
}

/* PRODUCTION_TEXTURE_ORACLE_HELPERS_INSERTED_HERE */

static void set_repeat_pixel(uint8_t *pixels, uint32_t offset, uint16_t color)
{
    pixels[offset * 2U] = (uint8_t)color;
    pixels[offset * 2U + 1U] = (uint8_t)(color >> 8);
}

static int check_repeat_samples(void)
{
    uint8_t pixels[4U * 4U * 2U];
    uint32_t x, y, s_row, t_column;
    uint16_t s_origin, s_edge, t_origin, t_edge;
    for (y = 0; y < 4U; ++y)
        for (x = 0; x < 4U; ++x)
            set_repeat_pixel(pixels, y * 4U + x, 0x8410U);
    set_repeat_pixel(pixels, 0U, 0xf800U);
    set_repeat_pixel(pixels, 3U, 0x001fU);
    set_repeat_pixel(pixels, 12U, 0x07e0U);
    if (!frame_texture_oracle_repeat_samples(pixels, sizeof(pixels), 4U, 4U,
                &s_row, &s_origin, &s_edge,
                &t_column, &t_origin, &t_edge) ||
            s_row != 0U || s_origin != 0xf800U || s_edge != 0x001fU ||
            t_column != 0U || t_origin != 0xf800U || t_edge != 0x07e0U)
        return 0;
    for (y = 0; y < 4U; ++y)
        for (x = 0; x < 4U; ++x)
            set_repeat_pixel(pixels, y * 4U + x, 0x8410U);
    if (frame_texture_oracle_repeat_samples(pixels, sizeof(pixels), 4U, 4U,
                &s_row, &s_origin, &s_edge,
                &t_column, &t_origin, &t_edge))
        return 0;
    return !frame_texture_oracle_repeat_samples(pixels, sizeof(pixels),
            UINT32_MAX, 2U, &s_row, &s_origin, &s_edge,
            &t_column, &t_origin, &t_edge);
}

static int check_base_reference_restore(void)
{
    uint8_t storage[sizeof(texture_t) + 340U];
    texture_t *texture = (texture_t *)storage;
    const r_native_world_texture_view_t view = {16U, 16U, 0U, 0U, 0};
    uint32_t bytes, texels, level, i, s_row, t_column;
    uint16_t s_origin, s_edge, t_origin, t_edge;
    memset(storage, 0, sizeof(storage));
    texture->name[0] = 'w';
    texture->width = 16U;
    texture->height = 16U;
    bytes = (uint32_t)sizeof(*texture);
    texels = 256U;
    for (level = 0U; level < MIPLEVELS; ++level) {
        texture->offsets[level] = bytes;
        bytes += texels;
        texels >>= 2;
    }
    for (i = 0U; i < 256U; ++i)
        storage[texture->offsets[0] + i] = 32U;
    storage[texture->offsets[0]] = 0U;
    storage[texture->offsets[0] + 15U] = 255U;
    storage[texture->offsets[0] + 15U * 16U] = 255U;
    memset(r_native_frame_texture_pixels, 0xaa,
            sizeof(r_native_frame_texture_pixels));
    if (frame_texture_oracle_repeat_samples(r_native_frame_texture_pixels,
                sizeof(r_native_frame_texture_pixels), 16U, 16U,
                &s_row, &s_origin, &s_edge,
                &t_column, &t_origin, &t_edge) ||
            !frame_texture_oracle_prepare_base_reference(texture, &view) ||
            !frame_texture_oracle_repeat_samples(r_native_frame_texture_pixels,
                sizeof(r_native_frame_texture_pixels), 16U, 16U,
                &s_row, &s_origin, &s_edge,
                &t_column, &t_origin, &t_edge))
        return 0;
    return 1;
}

static int check_oracle_face_selector(void)
{
    r_native_texture_oracle_face.value = 0.0f;
    if (!frame_texture_oracle_face_matches(5341U)) return 0;
    r_native_texture_oracle_face.value = 5341.0f;
    if (!frame_texture_oracle_face_matches(5341U)) return 0;
    if (frame_texture_oracle_face_matches(5340U)) return 0;
    r_native_texture_oracle_face.value = 5341.5f;
    if (frame_texture_oracle_face_matches(5341U)) return 0;
    r_native_texture_oracle_face.value = 65536.0f;
    if (frame_texture_oracle_face_matches(65535U)) return 0;
    r_native_texture_oracle_face.value = -1.0f;
    if (frame_texture_oracle_face_matches(5341U)) return 0;
    return 1;
}

static int check_nearest_lod_choice(void)
{
    static const uint16_t levels[4] = {
        0xf800U, 0x07e0U, 0x001fU, 0xffffU
    };
    return frame_texture_oracle_nearest_choice_matches(levels, 0U, 0U,
                0xf800U) &&
            frame_texture_oracle_nearest_choice_matches(levels, 0U, 1U,
                0xf800U) &&
            frame_texture_oracle_nearest_choice_matches(levels, 0U, 1U,
                0x07e0U) &&
            !frame_texture_oracle_nearest_choice_matches(levels, 0U, 1U,
                0x7be0U) &&
            frame_texture_oracle_nearest_choice_matches(levels, 3U, 3U,
                0xffffU) &&
            !frame_texture_oracle_nearest_choice_matches(levels, 1U, 0U,
                0x07e0U) &&
            !frame_texture_oracle_nearest_choice_matches(levels, 0U, 4U,
                0xf800U) &&
            !frame_texture_oracle_nearest_choice_matches(NULL, 0U, 0U,
                0xf800U);
}

static int check_liquid_lods(void)
{
    texture_t texture = {{'w'}, 64, 64, {0}};
    const r_native_world_texture_view_t view = {64, 64, 0, 0, 0};
    GrLOD_t small, large;
    GrAspectRatio_t aspect;
    GrTextureFormat_t format;
    uint32_t bytes, texels = 4096;
    unsigned i;

    bytes = sizeof(texture);
    for (i = 0; i < MIPLEVELS; ++i) {
        texture.offsets[i] = bytes;
        bytes += texels;
        texels >>= 2;
    }
    if (!frame_texture_shape(&texture, &view, &bytes, &small, &large, &aspect, &format) ||
        large != GR_LOD_64 || small != GR_LOD_8 || bytes != sizeof(texture) + 5440 ||
        aspect != GR_ASPECT_1x1 || format != GR_TEXFMT_RGB_565)
        return 0;
    texture.name[0] = '*';
    if (!frame_texture_shape(&texture, &view, &bytes, &small, &large, &aspect, &format) ||
        small != GR_LOD_64 || large != GR_LOD_64 || bytes != sizeof(texture) + 5440 ||
        aspect != GR_ASPECT_1x1 || format != GR_TEXFMT_RGB_565)
        return 0;
    texture.name[0] = '{';
    if (!frame_texture_shape(&texture, &view, &bytes, &small, &large, &aspect, &format) ||
        small != GR_LOD_8 || large != GR_LOD_64 || bytes != sizeof(texture) + 5440 ||
        aspect != GR_ASPECT_1x1 || format != GR_TEXFMT_ARGB_1555)
        return 0;
    ++texture.offsets[3];
    return !frame_texture_shape(&texture, &view, &bytes, &small, &large, &aspect, &format);
}

static int check_apertures(void)
{
    GrVoodooConfig_t config;
    const int size_mib[] = {1, 2, 4};
    unsigned i;

    r_native_frame_tmu_count = 1;
    config.tmuConfig[0].tmuRev = 1;
    for (i = 0; i < 3; ++i) {
        config.tmuConfig[0].tmuRam = size_mib[i];
        available[0] = (uint32_t)size_mib[i] << 20;
        last[0] = available[0] - 8U;
        if (!frame_check_texture_memory(&config) || failed_tmu != -1 ||
            r_native_frame_tmu_bytes[0] != available[0])
            return 0;
    }
    r_native_frame_tmu_count = 2;
    config.tmuConfig[1] = config.tmuConfig[0];
    available[1] = available[0];
    last[1] = last[0];
    if (!frame_check_texture_memory(&config) || failed_tmu != -1 ||
        r_native_frame_tmu_bytes[1] != available[1])
        return 0;

    first[1] = 8;
    if (frame_check_texture_memory(&config) || failed_tmu != 1) return 0;
    first[1] = 0;
    failed_tmu = -1;
    last[1] += 8;
    if (frame_check_texture_memory(&config) || failed_tmu != 1) return 0;
    last[1] -= 8;
    failed_tmu = -1;
    available[1] -= 8;
    return !frame_check_texture_memory(&config) && failed_tmu == 1;
}

int main(void)
{
    unsigned checks = 0U;
    if (frame_texture_oracle_pack565(0U, 0U, 0U) != 0x0000U) return 1;
    ++checks;
    if (frame_texture_oracle_pack565(255U, 255U, 255U) != 0xffffU) return 2;
    ++checks;
    if (frame_texture_oracle_composite565(0xffffU, 128U) != 0x8410U)
        return 3;
    ++checks;
    if (frame_texture_oracle_composite565(0xf800U, 128U) != 0x8000U)
        return 4;
    ++checks;
    if (frame_texture_oracle_composite565(0x07e0U, 128U) != 0x0400U)
        return 5;
    ++checks;
    if (frame_texture_oracle_composite565(0xa3c7U, 133U) != 0x5204U)
        return 6;
    ++checks;
    if (!frame_texture_oracle_sample_matches(0x7befU, 0x7befU))
        return 10;
    ++checks;
    if (!frame_texture_oracle_sample_matches(0x7befU, 0x8410U))
        return 11;
    ++checks;
    if (frame_texture_oracle_sample_matches(0x7befU, 0x8befU))
        return 12;
    ++checks;
    if (frame_texture_oracle_1555_to_565(0xfc00U) != 0xf800U)
        return 13;
    ++checks;
    if (frame_texture_oracle_1555_to_565(0x83e0U) != 0x07e0U)
        return 14;
    ++checks;
    if (frame_texture_oracle_1555_to_565(0x801fU) != 0x001fU)
        return 15;
    ++checks;
    if (!check_apertures()) return 7;
    if (!check_liquid_lods()) return 8;
    if (!check_repeat_samples()) return 9;
    checks += 3U;
    if (!check_base_reference_restore()) return 17;
    ++checks;
    if (!check_oracle_face_selector()) return 18;
    checks += 6U;
    if (!check_nearest_lod_choice()) return 16;
    ++checks;
    printf("TEXTURE_ORACLE_HOST_PASS checks=%u startup_ranges=7 liquid_lods=3\n", checks);
    return 0;
}
