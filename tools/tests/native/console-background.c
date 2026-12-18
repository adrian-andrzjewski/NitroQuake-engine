/* Host fixture for the production Draw_NativeConsoleBackground helper.
   SPDX-License-Identifier: GPL-2.0-or-later */
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char byte;

typedef struct {
    int width;
    int height;
    byte *data;
} qpic_t;

typedef struct {
    int conwidth;
    int conheight;
    int width;
    int height;
} viddef_t;

#define NATIVE_CONBACK_TILE_SIDE 256
static byte native_conback_tile[NATIVE_CONBACK_TILE_SIDE *
        NATIVE_CONBACK_TILE_SIDE];
static byte palette[768];
static byte *host_basepal = palette;
static viddef_t vid;
static byte rendered[640 * 480];
static int draw_calls;
static int failed_call;
static int checks;

#define CHECK(condition) do { \
    ++checks; \
    if (!(condition)) { \
        fprintf(stderr, "console background check failed at line %d\n", \
                __LINE__); \
        return 1; \
    } \
} while (0)

static int R_NativeFrameDrawIndexed(int x, int y, int width, int height,
        const byte *pixels, int source_rowbytes, const byte *palette_rgb,
        int transparent_index, const byte *translation)
{
    int row;
    ++draw_calls;
    if (failed_call == draw_calls) return 0;
    if (!pixels || palette_rgb != palette || source_rowbytes != 256 ||
        transparent_index != -1 || translation != NULL || x < 0 || y < 0 ||
        width <= 0 || height <= 0 || width > 256 || height > 256 ||
        x + width > vid.conwidth || y + height > vid.conheight)
        return 0;
    for (row = 0; row < height; ++row)
        memcpy(rendered + (y + row) * vid.conwidth + x,
                pixels + row * source_rowbytes, (size_t)width);
    return 1;
}

/* PRODUCTION_FUNCTIONS_INSERTED_HERE */

static void fill_conback(byte *pixels)
{
    int x, y;
    for (y = 0; y < 200; ++y)
        for (x = 0; x < 320; ++x)
            pixels[y * 320 + x] = (byte)((x * 7 + y * 13) & 255);
}

static int check_scaled(const byte *conback, int width, int height, int lines)
{
    int x, y, fstep, source_y, f;
    qpic_t pic;
    pic.width = 320;
    pic.height = 200;
    pic.data = (byte *)conback;
    vid.conwidth = vid.width = width;
    vid.conheight = vid.height = height;
    memset(rendered, 0xcd, sizeof(rendered));
    draw_calls = 0;
    failed_call = 0;
    if (!Draw_NativeConsoleBackground(&pic, lines))
        return 0;
    if (draw_calls != ((width + 255) / 256) * ((lines + 255) / 256))
        return 0;
    fstep = 320 * 0x10000 / width;
    for (y = 0; y < lines; ++y)
    {
        source_y = (height - lines + y) * 200 / height;
        f = 0;
        for (x = 0; x < width; ++x)
        {
            if (rendered[y * width + x] !=
                    conback[source_y * 320 + (f >> 16)])
                return 0;
            f += fstep;
        }
    }
    return 1;
}

int main(void)
{
    static byte conback[320 * 200];
    qpic_t pic;
    int result;

    fill_conback(conback);
    CHECK(check_scaled(conback, 320, 200, 100));
    CHECK(check_scaled(conback, 640, 480, 240));
    CHECK(check_scaled(conback, 640, 480, 200));

    pic.width = 320;
    pic.height = 200;
    pic.data = conback;
    vid.conwidth = 640;
    vid.conheight = 480;
    vid.width = 320;
    vid.height = 480;
    draw_calls = 0;
    result = Draw_NativeConsoleBackground(&pic, 240);
    CHECK(!result && draw_calls == 0);
    vid.width = vid.conwidth;
    vid.height = vid.conheight;
    draw_calls = 0;
    failed_call = 1;
    result = Draw_NativeConsoleBackground(&pic, 240);
    CHECK(!result && draw_calls == 1);

    printf("CONBACK_PASS CHECKS=%d\n", checks);
    return 0;
}
