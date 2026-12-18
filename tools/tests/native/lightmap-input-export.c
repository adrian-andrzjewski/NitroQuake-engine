/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define MAXLIGHTMAPS 4
#define MAX_DLIGHTS 32
#define MAX_LIGHTSTYLES 64
#define MAX_QPATH 64
typedef struct { int unused; } texture_t;
typedef struct { float origin[3], radius, minlight, die; } dlight_t;
typedef struct { short texturemins[2], extents[2]; int dlightframe; unsigned int dlightbits; unsigned char styles[4]; } msurface_t;
typedef struct { msurface_t *surfaces; int numsurfaces; texture_t **textures; int numtextures;
                 int firstmodelsurface, nummodelsurfaces; char name[MAX_QPATH]; } model_t;
typedef struct { model_t *model; float origin[3], angles[3]; int frame; } entity_t;
typedef struct { dlight_t lights[MAX_DLIGHTS]; uint32_t active, changed;
                 int pass, prepared, reuse_drained; } r_native_brush_lights_t;
static texture_t textures[2];
static texture_t *texture_pointers[2] = {textures, textures + 1};
static msurface_t surfaces[2];
static model_t world = {surfaces, 2, texture_pointers, 2, 0, 2, "maps/test.bsp"};
static entity_t entity = {&world, {1, 2, 3}, {0, 90, 0}, 0};
static entity_t *currententity = &entity;
static float entity_rotation[3][3] = {{0, 1, 0}, {-1, 0, 0}, {0, 0, 1}};
static uint32_t r_native_frame_arena_generation = 7;
static struct { model_t *worldmodel; double time; } cl = {&world, 0};
static struct { int ambientlight; } r_refdef;
static int r_framecount = 2, d_lightstylevalue[256];
static dlight_t cl_dlights[MAX_DLIGHTS];
static const dlight_t *r_native_lightmap_lights = cl_dlights;
static int r_native_raster_trace_frame = 2;
static uint32_t r_native_raster_lightmap_faces;
static unsigned char r_native_frame_lightmap_pixels[32 * 32], copied[32 * 32];
static unsigned opens, writes, closes, logs;
static int fail_open, fail_write, fail_close;
static char metadata[32768];

static FILE *test_open(const char *path, const char *mode)
{
    assert(!strcmp(path, "NQLMAP.I8") && !strcmp(mode, "wb"));
    ++opens;
    return fail_open ? NULL : (FILE *)(uintptr_t)1;
}
static size_t test_write(const void *data, size_t size, size_t count, FILE *file)
{
    assert(file == (FILE *)(uintptr_t)1 && size == 1 && count <= sizeof(copied));
    ++writes;
    memcpy(copied, data, count);
    return fail_write ? count - 1 : count;
}
static int test_close(FILE *file)
{
    assert(file == (FILE *)(uintptr_t)1);
    ++closes;
    return fail_close ? -1 : 0;
}
static void Con_Printf(const char *format, ...)
{
    va_list args;
    ++logs;
    va_start(args, format);
    vsnprintf(metadata + strlen(metadata), sizeof(metadata) - strlen(metadata), format, args);
    va_end(args);
}
#define fopen test_open
#define fwrite test_write
#define fclose test_close
#define Con_DPrintf Con_Printf
#include "lightmap-input-function.h"
#undef fclose
#undef fwrite
#undef fopen

static void reset(void)
{
    unsigned i;
    cl.worldmodel = &world;
    cl.time = 0;
    r_native_raster_trace_frame = r_framecount;
    memset(surfaces, 0, sizeof(surfaces));
    memset(cl_dlights, 0, sizeof(cl_dlights));
    r_native_lightmap_lights = cl_dlights;
    surfaces[1].texturemins[0] = -32;
    surfaces[1].extents[0] = 32;
    surfaces[1].extents[1] = 16;
    surfaces[1].styles[0] = 0;
    surfaces[1].styles[1] = 4;
    surfaces[1].styles[2] = surfaces[1].styles[3] = 255;
    d_lightstylevalue[0] = 264;
    d_lightstylevalue[4] = 286;
    for (i = 0; i < sizeof(r_native_frame_lightmap_pixels); ++i)
        r_native_frame_lightmap_pixels[i] = (unsigned char)i;
    opens = writes = closes = logs = 0;
    fail_open = fail_write = fail_close = 0;
    metadata[0] = 0;
}

int main(void)
{
    unsigned fault;
    const int lightadj[4] = {264, 286, 0, 0};
    r_native_brush_lights_t brush;
    reset();
    assert(frame_texture_oracle_lightmap_input(surfaces + 1, textures + 1, 3, 2, 4, 2));
    assert(opens == 1 && writes == 1 && closes == 1 && logs == 1);
    assert(!memcmp(copied, r_native_frame_lightmap_pixels, 8));
    assert(strstr(metadata, "\"faceIndex\":1,\"textureIndex\":1"));
    assert(strstr(metadata, "\"textureMins\":[-32,0]"));
    assert(strstr(metadata, "\"byteCount\":8"));
    assert(strstr(metadata, "\"schemaVersion\":2"));
    assert(strstr(metadata, "\"dynamicLight\":0,\"dlightBits\":0"));
    assert(strstr(metadata, "\"styleIds\":[0,4,255,255],\"styleValues\":[264,286,0,0]"));
    reset();
    surfaces[1].dlightframe = r_framecount;
    surfaces[1].dlightbits = 0x80000001U;
    cl_dlights[0].origin[0] = 1.0f;
    cl_dlights[0].radius = 32.0f;
    cl_dlights[31].origin[2] = -2.0f;
    cl_dlights[31].radius = 64.0f;
    cl_dlights[31].minlight = 4.0f;
    assert(frame_texture_oracle_lightmap_input(surfaces + 1, textures, 3, 2, 4, 2));
    assert(logs == 3 && strstr(metadata, "\"dynamicLight\":1,\"dlightBits\":2147483649"));
    assert(strstr(metadata, "\"slot\":0,\"originBits\":[1065353216,0,0],\"radiusBits\":1107296256,\"minlightBits\":0"));
    assert(strstr(metadata, "\"slot\":31,\"originBits\":[0,0,3221225472],\"radiusBits\":1115684864,\"minlightBits\":1082130432"));
    reset();
    surfaces[1].dlightframe = r_framecount;
    surfaces[1].dlightbits = ~0U;
    assert(frame_texture_oracle_lightmap_input(surfaces + 1, textures, 3, 2, 4, 2));
    assert(logs == 33 && strlen(metadata) < sizeof(metadata) - 1);
    reset();
    surfaces[1].dlightframe = r_framecount - 1;
    surfaces[1].dlightbits = ~0U;
    assert(frame_texture_oracle_lightmap_input(surfaces + 1, textures, 3, 2, 4, 2));
    assert(logs == 1 && strstr(metadata, "\"dynamicLight\":0,\"dlightBits\":0"));
    for (fault = 0; fault < 3; ++fault) {
        reset();
        fail_open = fault == 0; fail_write = fault == 1; fail_close = fault == 2;
        assert(!frame_texture_oracle_lightmap_input(surfaces + 1, textures, 3, 2, 4, 2));
        assert(opens == 1 && closes == (fault != 0) && !logs);
    }
    reset();
    assert(!frame_texture_oracle_lightmap_input(NULL, textures, 3, 2, 4, 2));
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures, 5, 2, 4, 2));
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures, 3, 2, 3, 2));
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures, 1, 1, 512, 512));
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures, 1, 1, 0x80000000U, 4));
    assert(!frame_texture_oracle_lightmap_input(surfaces + 2, textures, 3, 2, 4, 2));
    assert(!frame_texture_oracle_lightmap_input((msurface_t *)((char *)surfaces + 1), textures, 3, 2, 4, 2));
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures + 2, 3, 2, 4, 2));
    r_native_lightmap_lights = NULL;
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures, 3, 2, 4, 2));
    cl.worldmodel = NULL;
    assert(!frame_texture_oracle_lightmap_input(surfaces, textures, 3, 2, 4, 2));
    assert(!opens && !logs);
    reset();
    cl.time = 1.0;
    cl_dlights[0].radius = 32.0f;
    cl_dlights[0].origin[0] = 1.0f;
    cl_dlights[0].die = 1.0f; /* equality remains active */
    cl_dlights[1].radius = 64.0f;
    cl_dlights[1].die = 0.5f; /* expired nonzero radius is not active */
    cl_dlights[31].radius = 64.0f;
    cl_dlights[31].origin[2] = -2.0f;
    cl_dlights[31].die = 2.0f;
    surfaces[1].dlightframe = r_framecount;
    surfaces[1].dlightbits = 0x80000001U;
    frame_world_lightmap_begin();
    frame_world_lightmap_surface(&world, 1);
    assert(logs == 4 && !opens && r_native_raster_lightmap_faces == 1);
    assert(strstr(metadata, "\"worldSpace\":1,\"ambient\":0,\"activeBits\":2147483649"));
    assert(strstr(metadata, "NQWORLD_LIGHTMAP_LIGHT_JSON:{\"schemaVersion\":1,\"frame\":2,\"slot\":31"));
    assert(strstr(metadata, "\"textureMins\":[-32,0],\"extents\":[32,16],\"dynamicLight\":1,\"dlightBits\":2147483649"));
    assert(!strstr(metadata, "\"slot\":1,"));
    reset();
    surfaces[1].dlightbits = ~0U; /* stale frame must not leak its mask */
    surfaces[1].dlightframe = r_framecount - 1;
    frame_world_lightmap_begin();
    frame_world_lightmap_surface(&world, 1);
    assert(logs == 2 && strstr(metadata, "\"dynamicLight\":0,\"dlightBits\":0"));
    frame_world_lightmap_surface(NULL, 0);
    frame_world_lightmap_surface(&world, 2);
    r_native_raster_trace_frame = -1;
    frame_world_lightmap_surface(&world, 0);
    assert(logs == 2 && r_native_raster_lightmap_faces == 1);
    reset();
    for (fault = 0; fault < MAX_DLIGHTS; ++fault) cl_dlights[fault].radius = 1.0f;
    for (fault = 0; fault < MAX_LIGHTSTYLES; ++fault) d_lightstylevalue[fault] = 2147483647;
    r_native_lightmap_lights = NULL;
    frame_world_lightmap_begin();
    assert(logs == 33 && strlen(metadata) < 8191);
    assert(strstr(metadata, "\"worldSpace\":0,\"ambient\":0,\"activeBits\":4294967295"));
    reset();
    memset(&brush, 0, sizeof(brush));
    brush.active = 0x80000001U;
    brush.pass = 2;
    brush.prepared = 1;
    cl_dlights[0].origin[0] = 4;
    cl_dlights[0].radius = 32;
    brush.lights[0] = cl_dlights[0];
    brush.lights[0].origin[0] = 8;
    r_native_lightmap_lights = brush.lights;
    frame_brush_lightmap_trace(surfaces + 1, textures + 1, &brush, lightadj, 1, 3, 2, 4, 2, 64);
    assert(logs == 10 && !opens);
    assert(strstr(metadata, "\"pass\":2,\"modelNameHex\":\"6d6170732f746573742e627370\""));
    assert(strstr(metadata, "\"address\":64,\"generation\":7"));
    assert(strstr(metadata, "\"originBits\":[1065353216,1073741824,1077936128]"));
    assert(strstr(metadata, "\"angleBits\":[0,1119092736,0]"));
    assert(strstr(metadata, "NQBRUSH_LIGHTMAP_WORLD_JSON:{\"schemaVersion\":1,\"frame\":2,\"slot\":0,\"originBits\":[1082130432,0,0]"));
    assert(strstr(metadata, "NQBRUSH_LIGHTMAP_LOCAL_JSON:{\"schemaVersion\":1,\"frame\":2,\"slot\":0,\"originBits\":[1090519040,0,0]"));
    assert(strstr(metadata, "\"hex\":\"0001020304050607\""));
    assert(strstr(metadata, "NQBRUSH_LIGHTMAP_END_JSON:{\"frame\":2,\"pass\":2,\"faceIndex\":1,\"bytes\":8,\"result\":1}"));
    metadata[0] = 0;
    logs = 0;
    currententity = NULL;
    frame_brush_lightmap_trace(surfaces, textures, &brush, lightadj, 1, 1, 1, 1, 1, 0);
    currententity = &entity;
    frame_brush_lightmap_trace(surfaces + 2, textures, &brush, lightadj, 1, 1, 1, 1, 1, 0);
    frame_brush_lightmap_trace(surfaces, textures + 2, &brush, lightadj, 1, 1, 1, 1, 1, 0);
    frame_brush_lightmap_trace(surfaces, textures, &brush, lightadj, 1, 1, 1, UINT32_MAX, 2, 0);
    r_native_lightmap_lights = cl_dlights;
    frame_brush_lightmap_trace(surfaces, textures, &brush, lightadj, 1, 1, 1, 1, 1, 0);
    assert(!logs);
    brush.prepared = 0;
    frame_brush_lightmap_trace(surfaces, textures, &brush, lightadj, 0, 1, 1, 1, 1, 0);
    assert(logs == 8 && !strstr(metadata, "NQBRUSH_LIGHTMAP_LOCAL_JSON:"));
    puts("LIGHTMAP_INPUT_EXPORT_PASS exact bytes, identity, bounds and file failures");
    return 0;
}
