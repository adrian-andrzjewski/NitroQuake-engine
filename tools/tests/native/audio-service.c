/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static int sound_started = 1, snd_blocked, fakedma;
static struct { float value; } snd_noextraupdate;
static struct { int samples, channels, speed; } dma = {2048, 2, 11025}, *shm = &dma;
static double snd_render_update_time = -1.0;
static int snd_service_stats_enabled;
static unsigned long snd_service_calls, snd_service_render_calls;
static unsigned long snd_service_caller, snd_service_last_caller;
static unsigned long snd_service_gap_from, snd_service_gap_to;
static double snd_service_last_time, snd_service_max_gap, snd_service_max_mix;
static double clock_value, mix_duration;
static int clock_calls, mixer_calls;
static const char *command = "reset";
static char output[1024];

static double Sys_FloatTime(void) { ++clock_calls; return clock_value; }
static int Cmd_Argc(void) { return 2; }
static const char *Cmd_Argv(int index) { assert(index == 1); return command; }
#define Q_strcmp strcmp
static void Con_Printf(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    vsnprintf(output, sizeof(output), format, args);
    va_end(args);
}
static void S_ExtraUpdate(void);
#include "audio-service-functions.h"

static void S_ExtraUpdate(void)
{
    unsigned short changed = 0x0f7f;
    double start = S_ServiceStart();
    ++mixer_calls;
    clock_value += mix_duration;
    /* A sound/cache callback changing x87 mode must not leak into geometry. */
    __asm__ __volatile__("fldcw %0" : : "m" (changed));
    S_ServiceEnd(start);
}

static void reset(void)
{
    sound_started = 1; snd_blocked = fakedma = 0;
    snd_noextraupdate.value = 0;
    shm = &dma; dma.samples = 2048; dma.channels = 2; dma.speed = 11025;
    snd_render_update_time = -1.0;
    snd_service_stats_enabled = 0;
    clock_value = mix_duration = 0;
    clock_calls = mixer_calls = 0;
}

int main(void)
{
    unsigned short before, after;
    reset();
    __asm__ __volatile__("fnstcw %0" : "=m" (before));
    S_ExtraUpdateDuringRender();
    __asm__ __volatile__("fnstcw %0" : "=m" (after));
    assert(mixer_calls == 1 && before == after);
    clock_value = 0.019;
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 1);
    clock_value = 0.021;
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 2);
    clock_value = 0.001; /* A reset/regressing clock must not starve audio. */
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 3);

    clock_value = 0.002;
    S_ExtraUpdateAtRenderBoundary(); assert(mixer_calls == 4);
    __asm__ __volatile__("fnstcw %0" : "=m" (after));
    assert(before == after);
    clock_value = 0.003;
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 4);

    reset(); dma.samples = 128; /* Quarter of a smaller ring, not fixed 20 ms. */
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 1);
    clock_value = 0.001;
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 1);
    clock_value = 0.002;
    S_ExtraUpdateDuringRender(); assert(mixer_calls == 2);

    reset(); sound_started = 0;
    S_ExtraUpdateDuringRender(); assert(clock_calls == 0 && mixer_calls == 0);
    sound_started = 1; snd_blocked = 1;
    S_ExtraUpdateDuringRender(); assert(clock_calls == 0 && mixer_calls == 0);
    snd_blocked = 0; snd_noextraupdate.value = 1;
    S_ExtraUpdateDuringRender(); assert(clock_calls == 0 && mixer_calls == 0);
    snd_noextraupdate.value = 0; fakedma = 1;
    S_ExtraUpdateDuringRender(); assert(clock_calls == 0 && mixer_calls == 0);
    fakedma = 0; shm = NULL;
    S_ExtraUpdateDuringRender(); assert(clock_calls == 0 && mixer_calls == 0);
    shm = &dma; dma.speed = 0;
    S_ExtraUpdateDuringRender(); assert(clock_calls == 0 && mixer_calls == 0);

    reset(); sound_started = 0;
    S_ExtraUpdateAtRenderBoundary(); assert(clock_calls == 0 && mixer_calls == 0);
    sound_started = 1; snd_noextraupdate.value = 1;
    S_ExtraUpdateAtRenderBoundary(); assert(clock_calls == 0 && mixer_calls == 0);

    reset(); command = "reset"; S_ServiceStats_f();
    mix_duration = 0.001;
    clock_value = 0.1; S_ExtraUpdateDuringRender();
    clock_value = 0.13; S_ExtraUpdateDuringRender();
    command = "report"; S_ServiceStats_f();
    assert(snd_service_calls == 2 && snd_service_render_calls == 2);
    assert(snd_service_max_gap > 0.0299 && snd_service_max_gap < 0.0301);
    assert(snd_service_max_mix > 0.0009 && snd_service_max_mix < 0.0011);
    assert(strstr(output, "NQAUDIO_SERVICE_JSON:") && strstr(output, "\"calls\":2"));
    command = "off"; S_ServiceStats_f();
    assert(!snd_service_stats_enabled);
    puts("Native audio service throttle, disabled paths, x87 and diagnostics PASS");
    return 0;
}
