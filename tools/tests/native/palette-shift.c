/* Host fixture for the production Glide palette-shift composition helper.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define NUM_CSHIFTS 4

typedef struct {
    int destcolor[3];
    int percent;
} cshift_t;

static struct {
    cshift_t cshifts[NUM_CSHIFTS];
} cl;

/* PRODUCTION_FUNCTION_INSERTED_HERE */

typedef struct {
    int percent;
    int color[3];
} shift_stage_t;

typedef struct {
    const char *name;
    shift_stage_t stages[NUM_CSHIFTS];
    unsigned max_error;
} shift_case_t;

static unsigned checks;

#define CHECK(expression) do { \
    ++checks; \
    if (!(expression)) { \
        printf("PALETTE_SHIFT_FAIL line=%u check=%u\n", \
                (unsigned)__LINE__, checks); \
        return 0; \
    } \
} while (0)

static int clamp_byte(int value)
{
    if (value < 0) return 0;
    if (value > 255) return 255;
    return value;
}

static int oracle_channel(int source, unsigned channel)
{
    unsigned stage;
    int value = source;

    for (stage = 0; stage < NUM_CSHIFTS; ++stage) {
        int percent = cl.cshifts[stage].percent;
        int destination;
        if (percent <= 0) continue;
        if (percent > 256) percent = 256;
        destination = clamp_byte(cl.cshifts[stage].destcolor[channel]);
        /* Match Quake's ordered 8-bit palette operation, including its
         * arithmetic right shift after each stage. */
        value += (percent * (destination - value)) >> 8;
    }
    return value;
}

static unsigned blend_channel(unsigned source, unsigned tint,
        unsigned alpha)
{
    return (source * (255U - alpha) + tint * alpha + 127U) / 255U;
}

/* The overlap allowance covers quantizing ordered 8-bit stages to one Glide
 * vertex alpha and tint; it is the maximum error over the RGB test lattice. */
static int run_case(const shift_case_t *test)
{
    uint8_t tint[3] = { 0U, 0U, 0U };
    uint8_t alpha = 0U;
    unsigned red, green, blue, max_error = 0U;

    memset(&cl, 0, sizeof(cl));
    for (red = 0; red < NUM_CSHIFTS; ++red) {
        unsigned channel;
        cl.cshifts[red].percent = test->stages[red].percent;
        for (channel = 0; channel < 3U; ++channel)
            cl.cshifts[red].destcolor[channel] =
                    test->stages[red].color[channel];
    }

    CHECK(frame_palette_shift_compose(tint, &alpha));
    CHECK(alpha > 0U);
    for (red = 0; red <= 255U; red += 17U) {
        for (green = 0; green <= 255U; green += 17U) {
            for (blue = 0; blue <= 255U; blue += 17U) {
                unsigned source[3], channel;
                source[0] = red;
                source[1] = green;
                source[2] = blue;
                for (channel = 0; channel < 3U; ++channel) {
                    int expected = oracle_channel((int)source[channel],
                            channel);
                    int actual = (int)blend_channel(source[channel],
                            tint[channel], alpha);
                    unsigned error = (unsigned)(expected > actual ?
                            expected - actual : actual - expected);
                    if (error > max_error) max_error = error;
                }
            }
        }
    }
    printf("PALETTE_SHIFT_CASE %s max_error=%u limit=%u\n",
            test->name, max_error, test->max_error);
    CHECK(max_error <= test->max_error);
    return 1;
}

static int test_zero_shift(void)
{
    uint8_t tint[3] = { 7U, 11U, 13U };
    uint8_t alpha = 17U;
    memset(&cl, 0, sizeof(cl));
    CHECK(!frame_palette_shift_compose(tint, &alpha));
    CHECK(tint[0] == 7U && tint[1] == 11U && tint[2] == 13U);
    CHECK(alpha == 17U);
    return 1;
}

int main(void)
{
    static const shift_case_t cases[] = {
        { "damage", {
            { 0, { 0, 0, 0 } }, { 150, { 255, 0, 0 } },
            { 0, { 0, 0, 0 } }, { 0, { 0, 0, 0 } } }, 1U },
        { "bonus", {
            { 0, { 0, 0, 0 } }, { 0, { 0, 0, 0 } },
            { 49, { 215, 186, 69 } }, { 0, { 0, 0, 0 } } }, 1U },
        { "water", {
            { 128, { 130, 80, 50 } }, { 0, { 0, 0, 0 } },
            { 0, { 0, 0, 0 } }, { 0, { 0, 0, 0 } } }, 1U },
        { "slime", {
            { 150, { 0, 25, 5 } }, { 0, { 0, 0, 0 } },
            { 0, { 0, 0, 0 } }, { 0, { 0, 0, 0 } } }, 1U },
        { "lava", {
            { 150, { 255, 80, 0 } }, { 0, { 0, 0, 0 } },
            { 0, { 0, 0, 0 } }, { 0, { 0, 0, 0 } } }, 1U },
        { "overlap", {
            { 128, { 130, 80, 50 } }, { 150, { 255, 0, 0 } },
            { 49, { 215, 186, 69 } }, { 30, { 0, 0, 255 } } }, 3U },
        { "clamped", {
            { 300, { 300, -20, 120 } }, { -1, { 0, 0, 0 } },
            { 80, { -15, 400, 40 } }, { 10, { 10, 20, 30 } } }, 2U },
        { "opaque-last", {
            { 256, { 255, 0, 0 } }, { 256, { 0, 255, 0 } },
            { 256, { 0, 0, 255 } }, { 256, { 255, 255, 255 } } }, 0U }
    };
    unsigned i;

    if (!test_zero_shift()) return 1;
    for (i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (!run_case(&cases[i])) {
            printf("case=%s\n", cases[i].name);
            return 1;
        }
    }
    printf("PALETTE_SHIFT_PASS CHECKS=%u\n", checks);
    return 0;
}
