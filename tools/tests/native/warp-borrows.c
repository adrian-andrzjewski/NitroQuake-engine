/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "renderer/r_native_warp.h"

#define WARP_WIDTH 320
#define WARP_HEIGHT 200
#define MAXWIDTH 640
#define MAXHEIGHT 480
#define AMP2 3
#define SPEED 20
#define CYCLE 128
#define GR_LFB_READ_ONLY 1
#define GR_LFB_WRITE_ONLY 2
#define GR_BUFFER_BACKBUFFER 1
#define GR_LFBWRITEMODE_ANY 0
#define GR_LFBWRITEMODE_565 2
#define GR_ORIGIN_UPPER_LEFT 0
#define FXFALSE 0
#define R_NATIVE_LIFE_BACKEND -1
typedef int FxBool;
typedef struct { uint32_t size, strideInBytes; void *lfbPtr; } GrLfbInfo_t;
typedef struct { int x, y, width, height; } rect_t;
static struct { int width, height; } vid = {640, 480};
static struct { rect_t vrect; } r_refdef = {{4, 0, 312, 180}};
static rect_t scr_vrect = {4, 0, 632, 432};
static struct { double time; } cl;
static int intsintable[1024];
static int r_native_frame_alias_failure_pending;
static int r_native_frame_warp_failure_reported, r_native_frame_warp_success_reported;
static uint16_t r_native_frame_warp_scratch[WARP_WIDTH * WARP_HEIGHT];
static uint16_t r_native_frame_warp_output_row[640U];
static uint32_t r_native_frame_warp_rows[MAXHEIGHT + AMP2 * 2];
static int r_native_frame_warp_columns[MAXWIDTH + AMP2 * 2];

static uint16_t device[1024 * 480], expected[1024 * 480];
static uint16_t windows[2][1024 * 480], compact[WARP_WIDTH * WARP_HEIGHT];
static uint16_t reference_row[640U];
static unsigned locks, unlocks, read_bands, write_bands, services;
static unsigned fault_lock, fault_unlock, fault_layout, fault_lock_after_effect;
static int held, held_mode, active_window, quarantined, frame_open;

static uint32_t edge_floor(int coordinate, uint32_t scale, int logical_extent)
{
    return (uint32_t)coordinate * scale / (uint32_t)logical_extent;
}

static uint32_t edge_ceil(int coordinate, uint32_t scale, int logical_extent)
{
    return ((uint32_t)coordinate * scale + (uint32_t)logical_extent - 1U) /
            (uint32_t)logical_extent;
}

static rect_t physical_source_rect(rect_t logical)
{
    rect_t physical;
    uint32_t right, bottom;
    physical.x = (int)edge_floor(logical.x, 640U, vid.width);
    physical.y = (int)edge_floor(logical.y, 480U, vid.height);
    right = edge_ceil(logical.x + logical.width, 640U, vid.width);
    bottom = edge_ceil(logical.y + logical.height, 480U, vid.height);
    physical.width = (int)right - physical.x;
    physical.height = (int)bottom - physical.y;
    return physical;
}

static rect_t physical_destination_rect(rect_t logical)
{
    rect_t physical;
    uint32_t right, bottom, scale_x, scale_y;
    scale_x = (640U * 65536U) / (uint32_t)vid.width;
    scale_y = (480U * 65536U) / (uint32_t)vid.height;
    physical.x = (int)(((uint32_t)logical.x * scale_x) >> 16);
    physical.y = (int)(((uint32_t)logical.y * scale_y) >> 16);
    right = logical.x + logical.width >= vid.width ? 640U :
            (((uint32_t)(logical.x + logical.width) * scale_x) >> 16);
    bottom = logical.y + logical.height >= vid.height ? 480U :
            (((uint32_t)(logical.y + logical.height) * scale_y) >> 16);
    physical.width = (int)right - physical.x;
    physical.height = (int)bottom - physical.y;
    return physical;
}

static unsigned source_band_count(void)
{
    return (unsigned)(r_refdef.vrect.height + 15) / 16U;
}

static int R_NativeFrameIsActive(void) { return 1; }
static int R_NativeEngineBeginFrame(void) { frame_open = 1; return 0; }
static int R_NativeEngineMarkGpuWork(void) { assert(frame_open); return 0; }
static int R_NativeEngineFailFrame(int error)
{
    assert(frame_open && error == R_NATIVE_LIFE_BACKEND);
    frame_open = 0;
    quarantined = 1;
    return -2;
}
static void Con_DPrintf(const char *format, ...)
{
    (void)format;
    assert(!held);
}
static void S_ExtraUpdateDuringRender(void)
{
    assert(!held && !quarantined);
    ++services;
}
static int grLfbLock(int mode, int buffer, int format, int origin, int pipeline, GrLfbInfo_t *info)
{
    assert(!held && !quarantined && buffer == GR_BUFFER_BACKBUFFER);
    assert(origin == GR_ORIGIN_UPPER_LEFT && pipeline == FXFALSE);
    assert((mode == GR_LFB_READ_ONLY && format == GR_LFBWRITEMODE_ANY) ||
           (mode == GR_LFB_WRITE_ONLY && format == GR_LFBWRITEMODE_565));
    if (++locks == fault_lock) return 0;
    if (mode == GR_LFB_READ_ONLY) {
        assert(write_bands == 0);
        ++read_bands;
    } else {
        assert(read_bands == source_band_count());
        ++write_bands;
    }
    active_window = (int)(locks & 1U);
    memcpy(windows[active_window], device, sizeof(device));
    held = 1;
    held_mode = mode;
    /* The owned provider retains restore ownership before a mode-register
     * write which may fail after effect, without publishing an LFB pointer. */
    if (locks == fault_lock_after_effect) return 0;
    info->lfbPtr = windows[active_window];
    info->strideInBytes = locks == fault_layout ? 1278U : 2048U;
    return 1;
}
static int grLfbUnlock(int mode, int buffer)
{
    assert(held && mode == held_mode && buffer == GR_BUFFER_BACKBUFFER);
    /* A failed restore retains cleanup ownership and forbids mixer callbacks. */
    if (++unlocks == fault_unlock) return 0;
    memcpy(device, windows[active_window], sizeof(device));
    memset(windows[active_window], 0xa5, sizeof(device));
    held = 0;
    return 1;
}
#include "warp-frame-functions.h"

static void reset(void)
{
    unsigned x, y;
    locks = unlocks = read_bands = write_bands = services = 0;
    fault_lock = fault_unlock = fault_layout = fault_lock_after_effect = 0;
    held = quarantined = frame_open = 0;
    vid.width = 640;
    vid.height = 480;
    r_refdef.vrect = (rect_t){4, 0, 312, 180};
    scr_vrect = (rect_t){4, 0, 632, 432};
    cl.time = 0.0;
    r_native_frame_warp_failure_reported = r_native_frame_warp_success_reported = 0;
    for (x = 0; x < 1024U; ++x) intsintable[x] = (int)((x * 3U + x / 7U) % 7U);
    for (y = 0; y < 480U; ++y)
        for (x = 0; x < 1024U; ++x) device[y * 1024U + x] = (uint16_t)(x + y * 17U);
}

static void build_expected(unsigned phase)
{
    nq_native_warp_plan_t plan;
    rect_t physical_source, physical_destination;
    uint32_t logical_width, logical_height, scale_x, scale_y;
    uint32_t x, y, physical_x, physical_y, x0, x1, y0, y1;
    uint32_t turbulence_count;

    physical_source = physical_source_rect(r_refdef.vrect);
    physical_destination = physical_destination_rect(scr_vrect);
    logical_width = (uint32_t)r_refdef.vrect.width;
    logical_height = (uint32_t)r_refdef.vrect.height;
    scale_x = (640U * 65536U) / (uint32_t)vid.width;
    scale_y = (480U * 65536U) / (uint32_t)vid.height;
    memcpy(expected, device, sizeof(device));
    for (y = 0; y < logical_height; ++y) {
        uint32_t logical_y = (uint32_t)r_refdef.vrect.y + y;
        physical_y = ((logical_y * 2U + 1U) * 480U) /
                ((uint32_t)vid.height * 2U);
        assert(physical_y >= (uint32_t)physical_source.y &&
                physical_y < (uint32_t)(physical_source.y + physical_source.height));
        for (x = 0; x < logical_width; ++x) {
            uint32_t logical_x = (uint32_t)r_refdef.vrect.x + x;
            physical_x = ((logical_x * 2U + 1U) * 640U) /
                    ((uint32_t)vid.width * 2U);
            assert(physical_x >= (uint32_t)physical_source.x &&
                    physical_x < (uint32_t)(physical_source.x + physical_source.width));
            compact[y * logical_width + x] = device[physical_y * 1024U + physical_x];
        }
    }
    turbulence_count = scr_vrect.width > scr_vrect.height ?
            (uint32_t)scr_vrect.width : (uint32_t)scr_vrect.height;
    assert(NQ_NativeWarpPrepare(&plan, logical_width,
                logical_width, logical_height,
                (uint32_t)scr_vrect.width, (uint32_t)scr_vrect.height,
                intsintable + phase, turbulence_count,
                r_native_frame_warp_rows, MAXHEIGHT + AMP2 * 2,
                r_native_frame_warp_columns, MAXWIDTH + AMP2 * 2));
    for (y = 0; y < (uint32_t)scr_vrect.height; ++y) {
        uint32_t logical_y = (uint32_t)scr_vrect.y + y;
        y0 = (logical_y * scale_y) >> 16;
        y1 = logical_y + 1U >= (uint32_t)vid.height ? 480U :
                ((logical_y + 1U) * scale_y) >> 16;
        assert(NQ_NativeWarpRow(&plan, compact, y, reference_row));
        for (physical_y = y0; physical_y < y1; ++physical_y) {
            for (x = 0; x < (uint32_t)scr_vrect.width; ++x) {
                uint32_t logical_x = (uint32_t)scr_vrect.x + x;
                x0 = (logical_x * scale_x) >> 16;
                x1 = logical_x + 1U >= (uint32_t)vid.width ? 640U :
                        ((logical_x + 1U) * scale_x) >> 16;
                if (x0 < (uint32_t)physical_destination.x)
                    x0 = (uint32_t)physical_destination.x;
                if (x1 > (uint32_t)(physical_destination.x + physical_destination.width))
                    x1 = (uint32_t)(physical_destination.x + physical_destination.width);
                for (physical_x = x0; physical_x < x1; ++physical_x)
                    expected[physical_y * 1024U + physical_x] = reference_row[x];
            }
        }
    }
}

static void successful_view(int video_width, int video_height,
        rect_t source, rect_t destination, double time)
{
    unsigned x, y, bands, phase;
    rect_t physical_destination;
    uint16_t saved_control, changed_control;
    reset();
    vid.width = video_width;
    vid.height = video_height;
    r_refdef.vrect = source;
    scr_vrect = destination;
    cl.time = time;
    physical_destination = physical_destination_rect(destination);
    phase = (unsigned)((int)(cl.time * SPEED) & (CYCLE - 1));
    build_expected(phase);
    assert(R_NativeFrameWarpScreen() == 1);
    bands = (unsigned)(source.height + 15) / 16U +
            (unsigned)(physical_destination.height + 15) / 16U;
    assert(!held && !quarantined && locks == bands && unlocks == bands && services == bands);
    assert(memcmp(device, expected, sizeof(device)) == 0);
    /* A fresh 3D image with another sine phase retains exact sampling. */
    for (y = 0; y < 480U; ++y)
        for (x = 0; x < 1024U; ++x) device[y * 1024U + x] = (uint16_t)(x + y * 17U);
    cl.time += 0.25;
    phase = (unsigned)((int)(cl.time * SPEED) & (CYCLE - 1));
    build_expected(phase);
    locks = unlocks = read_bands = write_bands = services = 0;
    assert(R_NativeFrameWarpScreen() == 1);
    assert(!held && !quarantined && services == bands && locks == bands);
    assert(memcmp(device, expected, sizeof(device)) == 0);
    __asm__ __volatile__("fnstcw %0" : "=m" (saved_control));
    changed_control = (uint16_t)((saved_control & ~0x0300U) |
            ((saved_control & 0x0300U) == 0x0200U ? 0x0300U : 0x0200U));
    __asm__ __volatile__("fldcw %0" : : "m" (changed_control));
    for (y = 0; y < 480U; ++y)
        for (x = 0; x < 1024U; ++x) device[y * 1024U + x] = (uint16_t)(x + y * 17U);
    build_expected(phase);
    locks = unlocks = read_bands = write_bands = services = 0;
    assert(R_NativeFrameWarpScreen() == 1);
    assert(!held && !quarantined && services == bands && locks == bands);
    assert(memcmp(device, expected, sizeof(device)) == 0);
    __asm__ __volatile__("fldcw %0" : : "m" (saved_control));
}

int main(void)
{
    unsigned fault, kind;
    successful_view(640, 480, (rect_t){4, 0, 312, 180},
            (rect_t){4, 0, 632, 432}, 0.0);
    successful_view(640, 480, (rect_t){12, 24, 128, 65},
            (rect_t){32, 48, 400, 301}, 0.25);
    successful_view(640, 480, (rect_t){8, 3, 8, 6},
            (rect_t){10, 9, 16, 12}, 0.85);
    successful_view(640, 480, (rect_t){3, 5, 311, 177},
            (rect_t){5, 7, 315, 201}, 0.35);
    successful_view(320, 200, (rect_t){4, 2, 312, 180},
            (rect_t){0, 0, 320, 152}, 0.5);
    for (kind = 0; kind < 4U; ++kind) {
        for (fault = 1; fault <= 39U; ++fault) {
            reset();
            if (kind == 0) fault_lock = fault;
            if (kind == 1) fault_unlock = fault;
            if (kind == 2) fault_layout = fault;
            if (kind == 3) fault_lock_after_effect = fault;
            assert(R_NativeFrameWarpScreen() == 0);
            assert(quarantined && !frame_open && locks == fault);
            assert(services == fault - 1U);
            assert(held == (kind == 1 || kind == 3));
        }
    }
    puts("NATIVE_WARP_BORROWS_PASS viewports=5 logical_modes=320x200,640x480 phase_x87=15 pixel_checks=7372800 fault_positions=156");
    return 0;
}
