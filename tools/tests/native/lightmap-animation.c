/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "renderer/r_native_lightmap_layout.h"

#define MAX_MAP_TEXTURES 512U
#define VID_CBITS 6U
#define VID_GRADES (1U << VID_CBITS)
#define R_NATIVE_WORLD_GRADE_MAX_TEXTURES MAX_MAP_TEXTURES
#define R_NATIVE_WORLD_GRADE_MAX_TEXELS R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT
#define R_NATIVE_WORLD_GRADE_SHADED_COLORS 224U
#define R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES \
    R_NATIVE_LIGHTMAP_TRANSFER_TEXTURE_LIMIT

typedef uint8_t byte;
typedef struct texture_s texture_t;
struct texture_s {
    char name[16];
    unsigned width, height;
    int anim_total, anim_min, anim_max;
    texture_t *anim_next;
    texture_t *alternate_anims;
    unsigned offsets[4];
};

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

typedef struct {
    texture_t texture;
    uint8_t tail[128];
} fixture_texture_t;

static uint8_t palette[3U * 256U];
static uint8_t colormap[VID_GRADES * 256U];
static uint8_t world_fallback[VID_GRADES];
static uint8_t global_fallback[VID_GRADES];
static uint8_t *host_basepal = palette;
static int r_native_frame_world_grade_intensity_valid = 1;
static int r_native_frame_grade_intensity_valid = 1;
static uint8_t r_native_frame_world_grade_intensity[VID_GRADES];
static uint8_t r_native_frame_grade_intensity[VID_GRADES];
static r_native_frame_grade_material_t
    r_native_frame_grade_materials[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
static uint32_t r_native_frame_grade_material_count;
static texture_t **r_native_frame_grade_textures;
static int r_native_frame_grade_texture_count;
static fixture_texture_t primary[4], alternate[4];
static texture_t *world_textures[8];
static uint32_t random_state = UINT32_C(0x4e51554c);

static const byte *Host_GetColormap(void)
{
    return colormap;
}

/* PRODUCTION_LIGHTMAP_ANIMATION_INSERTED_HERE */

static uint32_t next_random(void)
{
    uint32_t value = random_state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    random_state = value;
    return value;
}

static void init_color_tables(void)
{
    unsigned i;
    for (i = 0U; i < sizeof(palette); ++i)
        palette[i] = (uint8_t)next_random();
    for (i = 0U; i < sizeof(colormap); ++i)
        colormap[i] = (uint8_t)next_random();
}

static uint8_t *texture_pixels(texture_t *texture)
{
    return (uint8_t *)texture + texture->offsets[0];
}

static void clear_material_cache(void)
{
    memset(r_native_frame_grade_materials, 0,
            sizeof(r_native_frame_grade_materials));
    r_native_frame_grade_material_count = 0U;
}

static void init_animation_pair(void)
{
    static const unsigned world_order[8] = {5U, 2U, 7U, 0U, 4U, 3U, 1U, 6U};
    unsigned group, frame, pixel;

    memset(primary, 0, sizeof(primary));
    memset(alternate, 0, sizeof(alternate));
    memset(world_textures, 0, sizeof(world_textures));
    for (frame = 0U; frame < 4U; ++frame) {
        texture_t *p = &primary[frame].texture;
        texture_t *a = &alternate[frame].texture;
        p->width = a->width = 8U;
        p->height = a->height = 8U;
        p->offsets[0] = a->offsets[0] = (unsigned)sizeof(texture_t);
        p->anim_total = a->anim_total = 4;
        p->anim_min = a->anim_min = (int)frame;
        p->anim_max = a->anim_max = (int)frame + 1;
        p->anim_next = &primary[(frame + 1U) & 3U].texture;
        a->anim_next = &alternate[(frame + 1U) & 3U].texture;
        p->alternate_anims = &alternate[0].texture;
        a->alternate_anims = &primary[0].texture;

        for (pixel = 0U; pixel < 64U; ++pixel) {
            unsigned p_index = (frame * 37U + pixel * 13U +
                    frame * (pixel % 7U)) % 224U;
            unsigned a_index = (frame * 53U + pixel * 19U +
                    frame * (pixel % 11U)) % 224U;
            if (pixel % 13U == 0U) p_index = 224U;
            if (pixel % 17U == 0U) a_index = 255U;
            texture_pixels(p)[pixel] = (uint8_t)p_index;
            texture_pixels(a)[pixel] = (uint8_t)a_index;
        }
    }
    for (group = 0U; group < 8U; ++group) {
        unsigned index = world_order[group];
        world_textures[group] = index < 4U ?
                &primary[index].texture : &alternate[index - 4U].texture;
    }
    r_native_frame_grade_textures = world_textures;
    r_native_frame_grade_texture_count = 8;
    clear_material_cache();
}

static void check_complete_primary_alternate_union(void)
{
    const texture_t *frames[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    const uint8_t *pixels[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    uint32_t texel_counts[R_NATIVE_WORLD_GRADE_MATERIAL_CACHE_ENTRIES];
    uint32_t weights[R_NATIVE_WORLD_GRADE_SHADED_COLORS] = {0U};
    uint8_t actual[VID_GRADES], expected[VID_GRADES], single[VID_GRADES];
    const texture_t *grade_texture = NULL;
    r_native_frame_grade_group_t group;
    const uint8_t *shared = NULL;
    uint32_t frame_count = 0U;
    unsigned frame, pixel, grade;
    int differs_from_single = 0;

    init_animation_pair();
    assert(frame_world_grade_material_group(&primary[2].texture, &group));
    assert(group.animated && group.primary == &primary[0].texture);
    assert(group.alternate == &alternate[0].texture);
    assert(group.key == ((uintptr_t)group.primary < (uintptr_t)group.alternate ?
                group.primary : group.alternate));

    assert(frame_world_grade_animation_collect(group.primary, group.alternate,
                frames, pixels, texel_counts, &frame_count));
    assert(frame_count == 4U);
    for (frame = 0U; frame < 4U; ++frame) {
        assert(frames[frame] == &primary[frame].texture);
        assert(pixels[frame] == texture_pixels(&primary[frame].texture));
        assert(texel_counts[frame] == 64U);
    }
    assert(frame_world_grade_animation_collect(group.alternate, group.primary,
                frames, pixels, texel_counts, &frame_count));
    assert(frame_count == 8U);
    for (frame = 0U; frame < 4U; ++frame)
        assert(frames[frame + 4U] == &alternate[frame].texture);

    assert(frame_world_grade_material_fit(&group, actual));
    for (frame = 0U; frame < 8U; ++frame) {
        const texture_t *texture = world_textures[frame];
        const uint8_t *source_pixels = texture_pixels((texture_t *)texture);
        for (pixel = 0U; pixel < 64U; ++pixel)
            if (source_pixels[pixel] < R_NATIVE_WORLD_GRADE_SHADED_COLORS)
                ++weights[source_pixels[pixel]];
    }
    assert(R_NativeLightmapBuildIntensityTransfer(palette, colormap, weights,
                R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES, expected));
    assert(memcmp(actual, expected, sizeof(actual)) == 0);

    for (frame = 0U; frame < 8U; ++frame) {
        const texture_t *texture = world_textures[frame];
        const uint8_t *one_pixels[1] = {texture_pixels((texture_t *)texture)};
        uint32_t one_count[1] = {64U};
        assert(R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                    colormap, one_pixels, one_count, 1U,
                    R_NATIVE_WORLD_GRADE_SHADED_COLORS, VID_GRADES, single));
        if (memcmp(single, expected, sizeof(single)) != 0)
            differs_from_single = 1;

        grade_texture = NULL;
        {
            const uint8_t *transfer = frame_world_grade_material_transfer(
                    texture, &grade_texture);
            assert(transfer != world_fallback && transfer != global_fallback);
            assert(grade_texture == group.key);
            if (!shared) shared = transfer;
            assert(transfer == shared);
        }
    }
    assert(differs_from_single);
    assert(r_native_frame_grade_material_count == 1U);
    assert(memcmp(shared, expected, sizeof(expected)) == 0);

    for (grade = 0U; grade < VID_GRADES; ++grade) {
        r_native_frame_world_grade_intensity[grade] = 0x35U;
        r_native_frame_grade_intensity[grade] = 0x62U;
    }
}

static void expect_fallback(const texture_t *texture,
        const uint8_t *expected_fallback, const char *label)
{
    const texture_t *grade_texture = (const texture_t *)(uintptr_t)1U;
    const uint8_t *transfer = frame_world_grade_material_transfer(texture,
            &grade_texture);
    if (transfer != expected_fallback)
        fprintf(stderr, "fallback mismatch: %s got=%p expected=%p entries=%u\n",
                label, (const void *)transfer, (const void *)expected_fallback,
                (unsigned)r_native_frame_grade_material_count);
    assert(transfer == expected_fallback);
    assert(grade_texture == NULL);
    assert(r_native_frame_grade_material_count <= 1U);
    if (r_native_frame_grade_material_count)
        assert(!r_native_frame_grade_materials[0].valid);
}

static void check_malformed_animation_rejected(void)
{
    fixture_texture_t outsider;

    init_animation_pair();
    primary[2].texture.anim_next = &primary[2].texture;
    expect_fallback(&primary[0].texture, r_native_frame_world_grade_intensity,
            "cycle");

    init_animation_pair();
    primary[1].texture.anim_max = 3;
    expect_fallback(&primary[0].texture, r_native_frame_world_grade_intensity,
            "overlap");

    init_animation_pair();
    alternate[0].texture.alternate_anims = &primary[1].texture;
    expect_fallback(&primary[0].texture, r_native_frame_world_grade_intensity,
            "alternate-link");

    init_animation_pair();
    memset(&outsider, 0, sizeof(outsider));
    world_textures[2] = &outsider.texture;
    expect_fallback(&primary[0].texture, r_native_frame_world_grade_intensity,
            "missing-frame");

    init_animation_pair();
    r_native_frame_world_grade_intensity_valid = 0;
    primary[1].texture.anim_max = 3;
    expect_fallback(&primary[0].texture, r_native_frame_grade_intensity,
            "global-fit-fallback");
    r_native_frame_world_grade_intensity_valid = 1;

    init_animation_pair();
    expect_fallback((const texture_t *)(uintptr_t)1U,
            r_native_frame_world_grade_intensity, "unknown-texture");
}

static void check_static_texture_path(void)
{
    const texture_t *grade_texture = NULL;
    const uint8_t *transfer;
    texture_t *texture;

    init_animation_pair();
    texture = &primary[0].texture;
    texture->anim_total = 0;
    texture->anim_min = 0;
    texture->anim_max = 0;
    texture->anim_next = NULL;
    texture->alternate_anims = NULL;
    transfer = frame_world_grade_material_transfer(texture, &grade_texture);
    assert(transfer != r_native_frame_world_grade_intensity);
    assert(grade_texture == texture);
    assert(r_native_frame_grade_material_count == 1U);
}

int main(void)
{
    init_color_tables();
    check_complete_primary_alternate_union();
    check_malformed_animation_rejected();
    check_static_texture_path();
    puts("NATIVE_LIGHTMAP_ANIMATION_PASS: primary=4 alternate=4 exact_union=1 malformed=6 cache_entries=1");
    return 0;
}
