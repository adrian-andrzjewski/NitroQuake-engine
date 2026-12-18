/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "renderer/r_native_lightmap_layout.h"

#define SOURCE_COUNT 256U
#define GRADE_COUNT 64U

static uint8_t palette[3U * SOURCE_COUNT];
static uint8_t colormap[GRADE_COUNT * SOURCE_COUNT];
static uint32_t weights[SOURCE_COUNT];
static uint8_t dense_frame_a[5000U];
static uint8_t dense_frame_b[5000U];
static struct {
    uint8_t before[4];
    uint8_t transfer[GRADE_COUNT];
    uint8_t after[4];
} guarded;
static uint32_t random_state = UINT32_C(0x4e51554c);
static unsigned checks;

static uint32_t next_random(void)
{
    uint32_t value = random_state;
    value ^= value << 13;
    value ^= value >> 17;
    value ^= value << 5;
    random_state = value;
    return value;
}

static uint8_t reference_grade(unsigned grade, unsigned source_count,
        const uint32_t *source_weights)
{
    uint64_t dot = 0U, magnitude = 0U;
    unsigned source, channel;
    for (source = 0U; source < source_count; ++source) {
        uint32_t weight = source_weights ? source_weights[source] : 1U;
        unsigned base_index, target_index;
        if (!weight) continue;
        base_index = colormap[source];
        target_index = colormap[grade * SOURCE_COUNT + source];
        for (channel = 0U; channel < 3U; ++channel) {
            uint32_t base = palette[base_index * 3U + channel];
            uint32_t target = palette[target_index * 3U + channel];
            dot += (uint64_t)weight * base * target;
            magnitude += (uint64_t)weight * base * base;
        }
    }
    if (!magnitude || dot >= magnitude) return 255U;
    return (uint8_t)((dot * 255U + magnitude / 2U) / magnitude);
}

static void check_fit(unsigned source_count, const uint32_t *source_weights)
{
    unsigned grade;
    memset(guarded.before, 0xa5, sizeof(guarded.before));
    memset(guarded.transfer, 0x5a, sizeof(guarded.transfer));
    memset(guarded.after, 0xa5, sizeof(guarded.after));
    assert(R_NativeLightmapBuildIntensityTransfer(palette, colormap,
                source_weights, source_count, GRADE_COUNT,
                guarded.transfer));
    for (grade = 0U; grade < GRADE_COUNT; ++grade)
        assert(guarded.transfer[grade] ==
                reference_grade(grade, source_count, source_weights));
    assert(guarded.before[0] == 0xa5 && guarded.before[3] == 0xa5);
    assert(guarded.after[0] == 0xa5 && guarded.after[3] == 0xa5);
    ++checks;
}

static void fill_random_case(unsigned weighted)
{
    unsigned i;
    uint32_t weight_sum = 0U;
    for (i = 0U; i < sizeof(palette); ++i)
        palette[i] = (uint8_t)next_random();
    for (i = 0U; i < sizeof(colormap); ++i)
        colormap[i] = (uint8_t)next_random();
    for (i = 0U; i < SOURCE_COUNT; ++i) {
        weights[i] = weighted ? next_random() % 5U : 0U;
        weight_sum += weights[i];
    }
    assert(!weighted || weight_sum <= 1024U);
}

static void check_zero_and_clamped_magnitude(void)
{
    unsigned i;
    memset(palette, 0, sizeof(palette));
    memset(colormap, 0, sizeof(colormap));
    memset(weights, 0, sizeof(weights));
    check_fit(SOURCE_COUNT, NULL);
    check_fit(SOURCE_COUNT, weights);

    palette[0] = 10U;
    palette[1] = 20U;
    palette[2] = 30U;
    palette[3] = 20U;
    palette[4] = 40U;
    palette[5] = 60U;
    for (i = 0U; i < GRADE_COUNT; ++i) {
        colormap[i * SOURCE_COUNT] = (uint8_t)(i ? 1U : 0U);
        weights[0] = 1U;
    }
    check_fit(1U, weights);
    assert(guarded.transfer[0] == 255U && guarded.transfer[1] == 255U);
}

static void check_weight_bound(void)
{
    unsigned i;
    memset(palette, 0, sizeof(palette));
    memset(colormap, 0, sizeof(colormap));
    for (i = 0U; i < 3U; ++i) {
        palette[i] = 255U;
        palette[3U + i] = 254U;
    }
    for (i = 1U; i < GRADE_COUNT; ++i)
        colormap[i * SOURCE_COUNT] = 1U;
    memset(weights, 0, sizeof(weights));
    weights[0] = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT;
    check_fit(1U, weights);
    assert(guarded.transfer[0] == 255U);
    assert(guarded.transfer[1] == 254U);

    memset(guarded.transfer, 0x6d, sizeof(guarded.transfer));
    weights[0] = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT + 1U;
    assert(!R_NativeLightmapBuildIntensityTransfer(palette, colormap,
                weights, 1U, GRADE_COUNT, guarded.transfer));
    for (i = 0U; i < GRADE_COUNT; ++i) assert(guarded.transfer[i] == 0x6d);
    ++checks;
}

static void check_invalid_inputs(void)
{
    unsigned i;
    memset(guarded.transfer, 0x39, sizeof(guarded.transfer));
    assert(!R_NativeLightmapBuildIntensityTransfer(NULL, colormap, NULL,
                SOURCE_COUNT, GRADE_COUNT, guarded.transfer));
    assert(!R_NativeLightmapBuildIntensityTransfer(palette, colormap, NULL,
                SOURCE_COUNT + 1U, GRADE_COUNT, guarded.transfer));
    assert(!R_NativeLightmapBuildIntensityTransfer(palette, colormap, NULL,
                SOURCE_COUNT, GRADE_COUNT + 1U, guarded.transfer));
    assert(!R_NativeLightmapBuildIntensityTransfer(palette, colormap, NULL,
                SOURCE_COUNT, GRADE_COUNT, NULL));
    for (i = 0U; i < GRADE_COUNT; ++i) assert(guarded.transfer[i] == 0x39);
    ++checks;
}

static void check_texture_set_fit(void)
{
    static const uint8_t frame_a[] = {1U, 1U, 2U, 224U, 255U, 4U, 7U};
    static const uint8_t frame_b[] = {2U, 3U, 3U, 8U, 224U, 1U};
    uint8_t combined[sizeof(frame_a) + sizeof(frame_b)];
    uint8_t actual[GRADE_COUNT];
    const uint8_t *textures[2];
    uint32_t texel_counts[2];
    uint32_t shaded, weighted_sources, budget, scale;
    unsigned frame, texel, grade;

    fill_random_case(0U);
    memset(weights, 0, sizeof(weights));
    textures[0] = frame_a;
    textures[1] = frame_b;
    texel_counts[0] = sizeof(frame_a);
    texel_counts[1] = sizeof(frame_b);
    for (frame = 0U; frame < 2U; ++frame)
        for (texel = 0U; texel < texel_counts[frame]; ++texel)
            if (textures[frame][texel] < 224U)
                ++weights[textures[frame][texel]];
    check_fit(224U, weights);
    assert(R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 2U, 224U, GRADE_COUNT,
                actual));
    for (grade = 0U; grade < GRADE_COUNT; ++grade)
        assert(actual[grade] == guarded.transfer[grade]);
    ++checks;

    memcpy(combined, frame_a, sizeof(frame_a));
    memcpy(combined + sizeof(frame_a), frame_b, sizeof(frame_b));
    textures[0] = combined;
    texel_counts[0] = sizeof(combined);
    assert(R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 1U, 224U, GRADE_COUNT,
                actual));
    for (grade = 0U; grade < GRADE_COUNT; ++grade)
        assert(actual[grade] == guarded.transfer[grade]);
    ++checks;

    for (texel = 0U; texel < sizeof(dense_frame_a); ++texel) {
        dense_frame_a[texel] = (uint8_t)(texel % 224U);
        dense_frame_b[texel] = (uint8_t)((texel * 3U + 17U) % 224U);
    }
    textures[0] = dense_frame_a;
    textures[1] = dense_frame_b;
    texel_counts[0] = sizeof(dense_frame_a);
    texel_counts[1] = sizeof(dense_frame_b);
    memset(weights, 0, sizeof(weights));
    shaded = 0U;
    for (frame = 0U; frame < 2U; ++frame)
        for (texel = 0U; texel < texel_counts[frame]; ++texel) {
            ++weights[textures[frame][texel]];
            ++shaded;
        }
    weighted_sources = 0U;
    for (texel = 0U; texel < 224U; ++texel)
        if (weights[texel]) ++weighted_sources;
    budget = R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT - weighted_sources;
    scale = shaded / budget + (shaded % budget != 0U);
    for (texel = 0U; texel < 224U; ++texel) {
        uint32_t raw = weights[texel];
        weights[texel] = raw ? raw / scale : 0U;
        if (raw && !weights[texel]) weights[texel] = 1U;
    }
    check_fit(224U, weights);
    assert(R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 2U, 224U, GRADE_COUNT,
                actual));
    for (grade = 0U; grade < GRADE_COUNT; ++grade)
        assert(actual[grade] == guarded.transfer[grade]);
    ++checks;
}

static void check_texture_set_invalid_inputs(void)
{
    static const uint8_t pixel[] = {1U};
    const uint8_t *textures[2] = {pixel, pixel};
    uint32_t texel_counts[2] = {1U, 1U};
    unsigned i;

    memset(guarded.transfer, 0x6d, sizeof(guarded.transfer));
    assert(!R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 0U, 224U, GRADE_COUNT,
                guarded.transfer));
    assert(!R_NativeLightmapBuildTextureSetIntensityTransfer(NULL,
                colormap, textures, texel_counts, 1U, 224U, GRADE_COUNT,
                guarded.transfer));
    assert(!R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 129U, 224U, GRADE_COUNT,
                guarded.transfer));
    textures[0] = NULL;
    assert(!R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 1U, 224U, GRADE_COUNT,
                guarded.transfer));
    textures[0] = pixel;
    texel_counts[0] = R_NATIVE_LIGHTMAP_TRANSFER_TEXEL_LIMIT + 1U;
    assert(!R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 1U, 224U, GRADE_COUNT,
                guarded.transfer));
    assert(!R_NativeLightmapBuildTextureSetIntensityTransfer(palette,
                colormap, textures, texel_counts, 1U, 224U,
                GRADE_COUNT + 1U, guarded.transfer));
    for (i = 0U; i < GRADE_COUNT; ++i)
        assert(guarded.transfer[i] == 0x6d);
    ++checks;
}

int main(void)
{
    unsigned seed;
    check_zero_and_clamped_magnitude();
    for (seed = 0U; seed < 32U; ++seed) {
        fill_random_case(0U);
        check_fit(SOURCE_COUNT, NULL);
        fill_random_case(1U);
        check_fit(224U, weights);
    }
    check_weight_bound();
    check_invalid_inputs();
    check_texture_set_fit();
    check_texture_set_invalid_inputs();
    assert(checks == 76U);
    return 0;
}
