"""Exercise the native renderer's engine-owned lifetime coordinator.
SPDX-License-Identifier: GPL-2.0-or-later
"""
import hashlib
import importlib.util
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'src/renderer/r_native_lifecycle.c'
ENGINE_HOOKS = {
    'Host_EndGame': ('src/core/host.c', 'Host_EndGame'),
    'Host_Error': ('src/core/host.c', 'Host_Error'),
    'Host_ClearMemory': ('src/core/host.c', 'Host_ClearMemory'),
    'Host_Shutdown': ('src/core/host.c', 'Host_Shutdown'),
    'CL_ClearState': ('src/client/cl_main.c', 'CL_ClearState'),
    'CL_Disconnect': ('src/client/cl_main.c', 'CL_Disconnect'),
    'R_NewMap': ('src/renderer/r_main.c', 'R_NewMap'),
}

HARNESS = r'''
#include <assert.h>
#include <stdint.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "r_native_lifecycle.h"

static jmp_buf frame_error_return;

typedef struct {
    const int *states;
    unsigned state_count;
    unsigned state_index;
    int default_busy;
    double clock_value;
    double clock_step;
    unsigned clock_calls;
} idle_fixture_t;

static int idle_fixture_busy(void *context)
{
    idle_fixture_t *f = (idle_fixture_t *)context;
    if (f->state_index < f->state_count)
        return f->states[f->state_index++];
    ++f->state_index;
    return f->default_busy;
}

static double idle_fixture_clock(void *context)
{
    idle_fixture_t *f = (idle_fixture_t *)context;
    ++f->clock_calls;
    f->clock_value += f->clock_step;
    return f->clock_value;
}

typedef struct {
    r_native_life_t *life;
    char events[64];
    unsigned used;
    unsigned render_calls;
    int omit_gpu_mark;
    int render_failures;
    int drain_failures;
    int device_failures;
    int transport_failures;
    int cleanup_observed;
    int engine_cleanup_observed;
    int reenter;
    r_native_life_result_t reentry_result;
    int reenter_dispatch;
    r_native_life_result_t dispatch_reentry_result;
    int longjmp_after_abort;
    r_native_life_result_t engine_abort_result;
} fixture_t;

static void event(fixture_t *f, char value)
{
    assert(f->used + 1 < sizeof(f->events));
    f->events[f->used++] = value;
    f->events[f->used] = 0;
}

static void stop_submissions(void *p)
{
    fixture_t *f = (fixture_t *)p;
    event(f, 'S');
    if (f->reenter)
        f->reentry_result = R_NativeLifeReleaseMap(f->life);
}

static int drain(void *p)
{
    fixture_t *f = (fixture_t *)p;
    event(f, 'D');
    if (f->drain_failures) {
        --f->drain_failures;
        return -1;
    }
    return 0;
}

static int render_frame(void *p)
{
    fixture_t *f = (fixture_t *)p;
    event(f, 'R');
    ++f->render_calls;
    if (f->reenter_dispatch)
        f->dispatch_reentry_result = R_NativeLifeDispatchFrame(f->life);
    if (f->longjmp_after_abort) {
        f->longjmp_after_abort = 0;
        f->engine_abort_result = R_NativeEngineAbortFrame();
        longjmp(frame_error_return, 1);
    }
    if (!f->omit_gpu_mark)
        assert(R_NativeLifeMarkGpuWork(f->life) == R_NATIVE_LIFE_OK);
    if (f->render_failures) {
        --f->render_failures;
        return -1;
    }
    return 0;
}

static void release_frame(void *p) { event((fixture_t *)p, 'F'); }
static void release_map(void *p) { event((fixture_t *)p, 'M'); }
static int reset_arena(void *p)
{
    fixture_t *f = (fixture_t *)p;
    if (f->life)
        f->cleanup_observed = R_NativeLifeCleanupInProgress(f->life);
    f->engine_cleanup_observed = R_NativeEngineCleanupInProgress();
    event(f, 'A');
    return 0;
}
static int stop_device(void *p)
{
    fixture_t *f = (fixture_t *)p;
    event(f, 'V');
    if (f->device_failures) { --f->device_failures; return -1; }
    return 0;
}
static int release_transport(void *p)
{
    fixture_t *f = (fixture_t *)p;
    event(f, 'T');
    if (f->transport_failures) { --f->transport_failures; return -1; }
    return 0;
}

static const r_native_life_ops_t ops = {
    render_frame, stop_submissions, drain, release_frame, release_map,
    reset_arena, stop_device, release_transport
};

static void setup(r_native_life_t *life, fixture_t *f)
{
    memset(life, 0, sizeof(*life));
    memset(f, 0, sizeof(*f));
    f->life = life;
    assert(R_NativeLifeInit(life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeAttach(life, &ops, f,
            R_NATIVE_LIFE_OWNS_COMPLETE) == R_NATIVE_LIFE_OK);
}

static void test_unattached_engine_is_noop(void)
{
    assert(!R_NativeEngineCleanupInProgress());
    assert(R_NativeEngineDispatchFrame() == R_NATIVE_LIFE_NOT_ATTACHED);
    assert(R_NativeEngineBeginFrame() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineMarkGpuWork() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineEndFrame() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineReleaseMap() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineReleaseClientView() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineAbortFrame() == R_NATIVE_LIFE_OK);
    assert(R_NativeEnginePublishMap() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineShutdown() == R_NATIVE_LIFE_OK);
}

static void test_engine_frame_failure_blocks_fallback_until_release(void)
{
    fixture_t f = {0};
    f.omit_gpu_mark = 1;
    f.render_failures = 1;
    f.drain_failures = 1;
    assert(!R_NativeEngineFrameFailed());
    assert(R_NativeEngineAttach(&ops, &f,
            R_NATIVE_LIFE_OWNS_COMPLETE) == R_NATIVE_LIFE_OK);
    assert(R_NativeEnginePublishMap() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineDispatchFrame() == R_NATIVE_LIFE_QUARANTINED);
    assert(R_NativeEngineFrameFailed());
    assert(strcmp(f.events, "RSF") == 0);
    assert(R_NativeEngineShutdown() == R_NATIVE_LIFE_QUARANTINED);
    assert(R_NativeEngineFrameFailed());
    assert(R_NativeEngineDispatchFrame() == R_NATIVE_LIFE_QUARANTINED);
    assert(strcmp(f.events, "RSFSDM") == 0);
    assert(R_NativeEngineShutdown() == R_NATIVE_LIFE_QUARANTINED);
    assert(!R_NativeEngineFrameFailed());
    assert(R_NativeEngineDispatchFrame() == R_NATIVE_LIFE_NOT_ATTACHED);
    assert(strcmp(f.events, "RSFSDMSDMVT") == 0);
}

static void test_native_dispatch_and_failure_quarantine(void)
{
    r_native_life_t life;
    fixture_t f;
    r_native_life_ops_t incomplete_ops = ops;

    memset(&life, 0, sizeof(life));
    assert(R_NativeLifeInit(&life) == R_NATIVE_LIFE_OK);
    incomplete_ops.render_frame = 0;
    assert(R_NativeLifeAttach(&life, &incomplete_ops, &f,
            R_NATIVE_LIFE_OWNS_COMPLETE) == R_NATIVE_LIFE_INVALID);
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_NOT_ATTACHED);

    setup(&life, &f);
    f.omit_gpu_mark = 1;
    f.reenter_dispatch = 1;
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_OK);
    assert(f.render_calls == 1U && life.frame_generation == 1U);
    assert(f.dispatch_reentry_result == R_NATIVE_LIFE_STATE);
    assert(!strcmp(f.events, "RF"));
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "RFSDMVT")); /* premark guarantees shutdown drain */
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_STATE);

    setup(&life, &f);
    f.render_failures = 1;
    f.omit_gpu_mark = 1;
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(f.render_calls == 1U && life.frame_generation == 1U);
    assert(life.first_error == R_NATIVE_LIFE_BACKEND);
    assert(!strcmp(f.events, "RSF"));
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "RSF"));
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "RSFSDMVT"));
}

static void test_frames_release_borrows_without_gpu_wait(void)
{
    r_native_life_t life;
    fixture_t f;
    setup(&life, &f);
    assert(R_NativeLifePublishMap(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeBeginFrame(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeMarkGpuWork(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeEndFrame(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "F"));
    assert(R_NativeLifeReleaseMap(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "FSDMA"));
    assert(f.cleanup_observed);
    assert(!R_NativeLifeCleanupInProgress(&life));
}

static void test_abort_and_client_view_release_allow_reentry(void)
{
    r_native_life_t life;
    fixture_t f;
    setup(&life, &f);
    assert(R_NativeLifePublishMap(&life) == R_NATIVE_LIFE_OK);

    assert(R_NativeLifeBeginFrame(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeMarkGpuWork(&life) == R_NATIVE_LIFE_OK);
    f.reenter = 1;
    assert(R_NativeLifeAbortFrame(&life) == R_NATIVE_LIFE_OK);
    assert(f.reentry_result == R_NATIVE_LIFE_REENTRANT);
    assert(!strcmp(f.events, "SF")); /* stop and release; no per-frame drain */
    assert(R_NativeLifeEndFrame(&life) == R_NATIVE_LIFE_STATE);

    f.reenter = 0;
    assert(R_NativeLifeBeginFrame(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeMarkGpuWork(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeReleaseClientView(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "SFSF"));
    assert(R_NativeLifeEndFrame(&life) == R_NATIVE_LIFE_STATE);

    /* A clean later frame proves abort did not leave submissions disabled. */
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "SFSFRF"));
    assert(R_NativeLifeReleaseMap(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "SFSFRFSDMA"));
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "SFSFRFSDMASMVT"));
}

static void test_failed_frame_quarantines_and_releases_borrows(void)
{
    r_native_life_t life;
    fixture_t f;
    setup(&life, &f);
    assert(R_NativeLifeBeginFrame(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeMarkGpuWork(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeFailFrame(&life, R_NATIVE_LIFE_BACKEND) ==
            R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SF"));
    assert(R_NativeLifeDispatchFrame(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SFSDMVT"));
}

static void test_engine_cleanup_query(void)
{
    fixture_t f;
    memset(&f, 0, sizeof(f));
    assert(!R_NativeEngineCleanupInProgress());
    assert(R_NativeEngineAttach(&ops, &f,
            R_NATIVE_LIFE_OWNS_COMPLETE) == R_NATIVE_LIFE_OK);
    assert(R_NativeEnginePublishMap() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineReleaseMap() == R_NATIVE_LIFE_OK);
    assert(f.engine_cleanup_observed);
    assert(!R_NativeEngineCleanupInProgress());
    assert(R_NativeEngineShutdown() == R_NATIVE_LIFE_OK);
}

static void test_nonlocal_error_aborts_and_reenters_engine_frame(void)
{
    static fixture_t f;
    memset(&f, 0, sizeof(f));
    f.omit_gpu_mark = 1; /* Dispatch pre-marks possible GPU work. */
    f.longjmp_after_abort = 1;

    assert(R_NativeEngineAttach(&ops, &f,
            R_NATIVE_LIFE_OWNS_COMPLETE) == R_NATIVE_LIFE_OK);
    assert(R_NativeEnginePublishMap() == R_NATIVE_LIFE_OK);
    if (setjmp(frame_error_return) == 0) {
        (void)R_NativeEngineDispatchFrame();
        assert(!"expected a simulated Host_Error longjmp");
    }

    /* Host_Error's abort hook must stop and release the active frame before
     * the engine's nonlocal jump abandons R_NativeLifeDispatchFrame. */
    assert(f.engine_abort_result == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "RSF"));

    /* Retiring and publishing a map drains the pre-marked GPU work, releases
     * old-map references, then permits a clean frame on the new world. */
    assert(R_NativeEngineReleaseMap() == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "RSFSDMA"));
    assert(R_NativeEnginePublishMap() == R_NATIVE_LIFE_OK);
    assert(R_NativeEngineDispatchFrame() == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "RSFSDMARF"));
    assert(R_NativeEngineShutdown() == R_NATIVE_LIFE_OK);
    assert(!strcmp(f.events, "RSFSDMARFSDMAVT"));
}

static void test_failed_drain_quarantines_and_retains_transport(void)
{
    r_native_life_t life;
    fixture_t f;
    setup(&life, &f);
    assert(R_NativeLifePublishMap(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeBeginFrame(&life) == R_NATIVE_LIFE_OK);
    assert(R_NativeLifeMarkGpuWork(&life) == R_NATIVE_LIFE_OK);
    f.drain_failures = 2;
    assert(R_NativeLifeReleaseMap(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SFDM"));
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SFDMSDM"));
    f.drain_failures = 0;
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SFDMSDMSDMVT"));
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SFDMSDMSDMVT"));
}

static void test_bounded_idle_wait(void)
{
    static const int immediate_idle[] = {0, 0, 0};
    static const int interrupted_idle[] = {0, 0, 1, 0, 0, 0};
    idle_fixture_t f;
    uint32_t polls;

    memset(&f, 0, sizeof(f));
    f.states = immediate_idle;
    f.state_count = sizeof(immediate_idle) / sizeof(immediate_idle[0]);
    assert(R_NativeLifeWaitIdleBounded(idle_fixture_busy, idle_fixture_clock,
            &f, 1.0, 1000U, &polls));
    assert(polls == 3U && f.clock_calls == 0U);

    memset(&f, 0, sizeof(f));
    f.states = interrupted_idle;
    f.state_count = sizeof(interrupted_idle) / sizeof(interrupted_idle[0]);
    assert(R_NativeLifeWaitIdleBounded(idle_fixture_busy, idle_fixture_clock,
            &f, 1.0, 1000U, &polls));
    assert(polls == 6U && f.clock_calls == 1U);

    memset(&f, 0, sizeof(f));
    f.default_busy = 1;
    f.clock_step = 0.25;
    assert(!R_NativeLifeWaitIdleBounded(idle_fixture_busy, idle_fixture_clock,
            &f, 0.5, 900U, &polls));
    assert(polls == 512U && f.clock_calls == 3U);

    memset(&f, 0, sizeof(f));
    f.default_busy = 1;
    assert(!R_NativeLifeWaitIdleBounded(idle_fixture_busy, idle_fixture_clock,
            &f, 10.0, 10U, &polls));
    assert(polls == 10U && f.clock_calls == 1U);

    polls = 123U;
    assert(!R_NativeLifeWaitIdleBounded(0, idle_fixture_clock,
            &f, 1.0, 10U, &polls));
    assert(polls == 0U);
    assert(!R_NativeLifeWaitIdleBounded(idle_fixture_busy, idle_fixture_clock,
            &f, 1.0, 0U, &polls));
    assert(polls == 0U);
}

static void test_reentry_and_shutdown_retry(void)
{
    r_native_life_t life;
    fixture_t f;
    setup(&life, &f);
    assert(R_NativeLifePublishMap(&life) == R_NATIVE_LIFE_OK);
    f.reenter = 1;
    assert(R_NativeLifeReleaseMap(&life) == R_NATIVE_LIFE_OK);
    assert(f.reentry_result == R_NATIVE_LIFE_REENTRANT);
    assert(!strcmp(f.events, "SMA"));

    setup(&life, &f);
    f.device_failures = 1;
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_BACKEND);
    assert(!strcmp(f.events, "SMV"));
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);
    assert(!strcmp(f.events, "SMVSMVT"));
}

static void test_identity_exhaustion_does_not_wrap(void)
{
    r_native_life_t life;
    fixture_t f;
    setup(&life, &f);
    life.frame_generation = UINT32_MAX;
    assert(R_NativeLifeBeginFrame(&life) == R_NATIVE_LIFE_EXHAUSTED);
    assert(life.frame_generation == UINT32_MAX);
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);

    setup(&life, &f);
    life.map_generation = UINT32_MAX;
    assert(R_NativeLifePublishMap(&life) == R_NATIVE_LIFE_EXHAUSTED);
    assert(life.map_generation == UINT32_MAX);
    assert(R_NativeLifeShutdown(&life) == R_NATIVE_LIFE_QUARANTINED);

    memset(&life, 0, sizeof(life));
    memset(&f, 0, sizeof(f));
    assert(R_NativeLifeInit(&life) == R_NATIVE_LIFE_OK);
    life.session_generation = UINT32_MAX;
    assert(R_NativeLifeAttach(&life, &ops, &f,
            R_NATIVE_LIFE_OWNS_COMPLETE) == R_NATIVE_LIFE_EXHAUSTED);
    assert(life.session_generation == UINT32_MAX);
}

int main(void)
{
    test_unattached_engine_is_noop();
    test_native_dispatch_and_failure_quarantine();
    test_frames_release_borrows_without_gpu_wait();
    test_abort_and_client_view_release_allow_reentry();
    test_failed_frame_quarantines_and_releases_borrows();
    test_engine_cleanup_query();
    test_nonlocal_error_aborts_and_reenters_engine_frame();
    test_failed_drain_quarantines_and_retains_transport();
    test_bounded_idle_wait();
    test_reentry_and_shutdown_retry();
    test_identity_exhaustion_does_not_wrap();
    test_engine_frame_failure_blocks_fallback_until_release();
    puts("PASS: native lifecycle ownership, bounded idle, abort, nonlocal exit, reentry and retry");
    return 0;
}
'''


def load_host_compiler(path=None):
    spec = importlib.util.spec_from_file_location(
        'assembler', ROOT / 'tools/djgpp-assembler-tool.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module.host_compiler_command(module.host_compiler(path))


def extract_function(text, name):
    matches = re.findall(
        r'(?ms)^void\s+' + name + r'\s*\([^)]*\)\s*\n\{.*?^\}', text)
    if len(matches) != 1:
        raise ValueError('Expected one engine lifecycle hook function: ' + name)
    return matches[0]


FRAME_WAIT_HARNESS = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "r_native_lifecycle.h"

#define FXFALSE 0
#define FXTRUE 1
typedef struct {
    uint32_t samples;
    uint32_t actual_busy_samples;
    uint32_t returned_busy_samples;
} frame_glide_busy_trace_t;
typedef struct { int glide_open; } r_native_frame_owner_t;
static r_native_frame_owner_t r_native_frame_owner;
static int r_native_frame_idle_failed;
static struct { float value; } r_native_test_fail_idle;
static struct { float value; } r_native_frame_trace, developer;
static int r_native_frame_test_idle_failure_active;
static int r_native_frame_test_idle_failure_consumed;
static int fake_busy, busy_calls;
static double fake_clock, fake_clock_step;
static char log_message[1024];

static int grSstIsBusy(void)
{
    ++busy_calls;
    return fake_busy;
}

static double Sys_FloatTime(void)
{
    fake_clock += fake_clock_step;
    return fake_clock;
}

static void Con_Printf(const char *format, ...)
{
    size_t used = strlen(log_message);
    if (used >= sizeof(log_message)) return;
    va_list args;
    va_start(args, format);
    vsnprintf(log_message + used, sizeof(log_message) - used, format, args);
    va_end(args);
}

static void Cvar_SetValue(const char *name, float value)
{
    assert(strcmp(name, "r_native_test_fail_idle") == 0);
    r_native_test_fail_idle.value = value;
}

static void frame_log_glide_wait_trace(const char *cause, int idle,
        uint32_t polls, uint32_t queries, int injected_busy,
        uint32_t actual_busy_samples, uint32_t returned_busy_samples)
{
    (void)cause;
    (void)idle;
    (void)polls;
    (void)queries;
    (void)injected_busy;
    (void)actual_busy_samples;
    (void)returned_busy_samples;
}

__FRAME_GLIDE_BUSY_QUERY__
__FRAME_GLIDE_CLOCK_QUERY__
__FRAME_WAIT_IDLE__
__FRAME_DRAIN__

int main(void)
{
    int calls;
    r_native_frame_owner.glide_open = 0;
    assert(frame_wait_idle("closed-device"));
    assert(busy_calls == 0);

    r_native_frame_owner.glide_open = 1;
    assert(frame_wait_idle("idle-device"));
    assert(busy_calls == 3 && !r_native_frame_idle_failed);

    busy_calls = 0;
    fake_busy = 0;
    fake_clock = 0.0;
    fake_clock_step = 0.25;
    r_native_test_fail_idle.value = 1.0f;
    assert(!frame_wait_idle("injected-stuck-busy"));
    assert(busy_calls == 1024 && r_native_frame_idle_failed);
    assert(r_native_frame_test_idle_failure_consumed &&
            !r_native_frame_test_idle_failure_active &&
            r_native_test_fail_idle.value == 0.0f);
    assert(strstr(log_message, "NQFAIL_IDLE cause=injected-stuck-busy") != NULL);
    assert(strstr(log_message, "cause=injected-stuck-busy") != NULL);
    calls = busy_calls;

    /* A failed frame remains quarantined even if the device later idles. */
    fake_busy = 0;
    assert(!frame_wait_idle("draw-retry"));
    assert(busy_calls == calls);

    /* Shutdown uses an independent bounded drain so transient busy state can
     * recover without clearing the failed-frame latch or resuming drawing. */
    assert(frame_drain(&r_native_frame_owner) == 0);
    assert(busy_calls == calls + 3 && r_native_frame_idle_failed);
    assert(strstr(log_message, "NQTEST_IDLE_CLEANUP_DRAIN result=PASS") != NULL);
    puts("PASS: production frame-wait quarantine and cleanup retry");
    return 0;
}
'''


def extract_static_frame_helper(source, name):
    matches = re.findall(
        r'(?ms)^(?:static\s+)?(?:int|double)\s+' + re.escape(name) +
        r'\s*\([^)]*\)\s*\n\{.*?^\}', source)
    if len(matches) != 1:
        raise ValueError('Expected one native frame helper definition: ' + name)
    return matches[0]


def check_frame_wait_helpers(compiler, work):
    frame_path = ROOT / 'src/renderer/r_native_frame.c'
    frame_source = frame_path.read_text(encoding='utf-8').replace('\r\n', '\n')
    replacements = {
        '__FRAME_GLIDE_BUSY_QUERY__': 'frame_glide_busy_query',
        '__FRAME_GLIDE_CLOCK_QUERY__': 'frame_glide_clock_query',
        '__FRAME_WAIT_IDLE__': 'frame_wait_idle',
        '__FRAME_DRAIN__': 'frame_drain',
    }
    harness = FRAME_WAIT_HARNESS
    for placeholder, helper in replacements.items():
        harness = harness.replace(placeholder,
                extract_static_frame_helper(frame_source, helper))
    fixture = work / 'frame-wait-fixture.c'
    fixture.write_text(harness, encoding='utf-8')
    executable = work / 'frame-wait-fixture.exe'
    subprocess.run([*compiler, '-std=c99', '-O2', '-Wall', '-Wextra',
                    '-Werror', '-UNDEBUG', '-I' + str(SOURCE.parent),
                    str(SOURCE), str(fixture), '-o', str(executable)], check=True)
    result = subprocess.run([str(executable)], capture_output=True, text=True,
                            timeout=15)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    print(result.stdout.strip())


def check_engine_hooks():
    functions = {}
    for name, (path, function) in ENGINE_HOOKS.items():
        source = (ROOT / path).read_text(encoding='utf-8').replace('\r\n', '\n')
        functions[name] = extract_function(source, function)
    checks = {
        'Host_EndGame': ('R_NativeEngineAbortFrame', 'va_start'),
        'Host_Error': ('R_NativeEngineAbortFrame', 'SCR_EndLoadingPlaque'),
        'Host_ClearMemory': ('R_NativeEngineReleaseMap', 'PF_ClearCheckClientLeafCache'),
        'Host_Shutdown': ('R_NativeEngineShutdown', 'Host_WriteConfiguration'),
        'CL_ClearState': ('R_NativeEngineReleaseClientView', 'Host_ClearMemory'),
        'CL_Disconnect': ('R_NativeEngineAbortFrame', 'S_StopAllSounds'),
        'R_NewMap': ('CreatePassages', 'R_NativeEnginePublishMap'),
    }
    for function, (before, after) in checks.items():
        body = functions[function]
        if before not in body or after not in body or body.index(before) >= body.index(after):
            raise ValueError(function + ' lifecycle hook is missing or ordered incorrectly')
        if '#ifdef NQ_NATIVE_3DFX_ENGINE' not in body:
            raise ValueError(function + ' lifecycle hook is not native-product conditional')
    host_shutdown = functions['Host_Shutdown']
    if not (host_shutdown.index('scr_disabled_for_loading = true') <
            host_shutdown.index('R_NativeEngineShutdown') <
            host_shutdown.index('Host_WriteConfiguration')):
        raise ValueError('Host_Shutdown lifecycle hook must follow its latch/screen guard')
    transitions = (ROOT / 'src/core/host_cmd.c').read_text(encoding='utf-8')
    for command, teardown in (
            ('Host_Map_f', 'CL_Disconnect'),
            ('Host_Changelevel_f', 'SV_SaveSpawnparms')):
        body = extract_function(transitions, command)
        check = body.find('if (!Host_CheckMap (Cmd_Argv(1)))')
        mutation = body.find(teardown)
        if not 0 <= check < mutation:
            raise ValueError(command + ' must check the target before retiring the current world')
    source = (ROOT / 'src/renderer/r_main.c').read_text(encoding='utf-8').replace('\r\n', '\n')
    dispatch_matches = re.findall(
        r'(?ms)^void\s+R_RenderViewDispatch\s*\('
        r'void\s+\(\*render_view\)\s*\(void\)\)\s*\n\{.*?^\}', source)
    if len(dispatch_matches) != 1:
        raise ValueError('Expected one R_RenderViewDispatch function definition')
    dispatch = dispatch_matches[0]
    native_call = dispatch.find('R_NativeEngineDispatchFrame ()')
    native_ok = dispatch.find('if (native_result == R_NATIVE_LIFE_OK)')
    not_attached = dispatch.find('if (native_result != R_NATIVE_LIFE_NOT_ATTACHED)')
    fatal = dispatch.find('Sys_Error ("Native 3dfx frame failed')
    software_preflight = dispatch.find('R_RenderStackRequirement (&normal_required)')
    if min(native_call, native_ok, not_attached, fatal, software_preflight) < 0:
        raise ValueError('Native renderer dispatch/fallback contract is incomplete')
    if not (native_call < native_ok < not_attached < fatal < software_preflight):
        raise ValueError('Native dispatch must precede software rendering and fail closed')
    if '#ifdef NQ_NATIVE_3DFX_ENGINE' not in dispatch[:native_call]:
        raise ValueError('Native frame dispatch is not limited to the native product')
    contents_update = dispatch.find('V_SetContentsColor (r_viewleaf->contents)')
    overlay_ready = dispatch.find('R_NativeFrameOverlayReady ()')
    if contents_update < 0 or overlay_ready < 0 or contents_update >= overlay_ready:
        raise ValueError('Native frame must update water/slime/lava contents shifts before overlays')
    overlay_failure = re.search(
        r'(?ms)if\s*\(!R_NativeFrameOverlayReady\s*\(\)\)\s*\n\s*\{.*?^\s*\}',
        dispatch)
    if not overlay_failure or 'Sys_Error' in overlay_failure.group(0):
        raise ValueError('Recoverable overlay failure must return to the screen handoff')
    view_source = (ROOT / 'src/client/view.c').read_text(
        encoding='utf-8').replace('\r\n', '\n')
    view_match = re.search(
        r'(?ms)^void\s+V_RenderView\s*\([^)]*\)\s*\n\{.*?^\}',
        view_source)
    if not view_match:
        raise ValueError('Expected one V_RenderView function definition')
    view_body = view_match.group(0)
    frame_failed = view_body.find('if (R_NativeEngineFrameFailed ())')
    crosshair = view_body.find('if (crosshair.value)')
    if frame_failed < 0 or crosshair < 0 or frame_failed >= crosshair:
        raise ValueError('V_RenderView must skip overlays after native frame quarantine')
    frame_source = (ROOT / 'src/renderer/r_native_frame.c').read_text(
        encoding='utf-8').replace('\r\n', '\n')
    # NB-16: OverlayReady moved to the overlay TU.
    overlay_source = (ROOT / 'src/renderer/r_native_overlay.c').read_text(
        encoding='utf-8').replace('\r\n', '\n')
    entity_source = (ROOT / 'src/renderer/r_native_entity.c').read_text(
        encoding='utf-8').replace('\r\n', '\n')
    overlay_match = re.search(
        r'(?ms)^int\s+R_NativeFrameOverlayReady\s*\([^)]*\)\s*\n\{.*?^\}',
        overlay_source) or re.search(
        r'(?ms)^int\s+R_NativeFrameOverlayReady\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not overlay_match:
        raise ValueError('Expected one R_NativeFrameOverlayReady function definition')
    overlay_ready_fn = overlay_match.group(0)
    cleanup_guard = overlay_ready_fn.find(
        'if (R_NativeEngineCleanupInProgress()) return 1;')
    begin_frame = overlay_ready_fn.find('R_NativeEngineBeginFrame()')
    if cleanup_guard < 0 or begin_frame < 0 or cleanup_guard >= begin_frame:
        raise ValueError('Native overlay must skip frame creation during lifecycle cleanup')
    overlay_gpu_work = overlay_ready_fn.find('R_NativeEngineMarkGpuWork()')
    alias_failure = overlay_ready_fn.find(
        'if (r_native_frame_alias_failure_pending)')
    alias_fail_frame = overlay_ready_fn.find(
        'R_NativeEngineFailFrame(R_NATIVE_LIFE_BACKEND)', alias_failure)
    alias_quarantine = overlay_ready_fn.find(
        'NQTEST_ALIAS_QUARANTINE result=PASS', alias_fail_frame)
    if not (0 <= overlay_gpu_work < alias_failure < alias_fail_frame <
            alias_quarantine < overlay_ready_fn.find('return 0;', alias_fail_frame)):
        raise ValueError('Alias adapter failure must quarantine an open overlay frame before returning')
    present = re.search(
        r'(?ms)^int\s+R_NativeFramePresent\s*\([^)]*\)\s*\n\{.*?^\}', frame_source)
    if not present:
        raise ValueError('Expected one R_NativeFramePresent function definition')
    present_body = present.group(0)
    release = present_body.find('if (!r_native_frame_owner.glide_open) return 0;')
    # The owned backend also admits its sticky IO error in this condition.
    # Match the leading guard across the conditional-preprocessor branch.
    failure_guard = re.search(r'if\s*\(\s*r_native_frame_idle_failed\b', present_body)
    failure = failure_guard.start() if failure_guard else -1
    failed_frame = present_body.find('R_NativeEngineFailFrame', failure)
    software_handoff = present_body.find('if (R_NativeFrameRecoverFailedView()) return 0;', failure)
    swap = present_body.find('grBufferSwap(1);')
    if not (0 <= release < swap and 0 <= failure < failed_frame <
            software_handoff < swap):
        raise ValueError('Presentation must follow a healthy frame or a closed-device software handoff')
    end_frame = present_body.find('result = R_NativeEngineEndFrame();', swap)
    post_present_error = present_body.find(
        'if (result != R_NATIVE_LIFE_OK)', end_frame)
    abort_after_present = present_body.find(
        'R_NativeEngineAbortFrame();', post_present_error)
    shutdown_after_present = present_body.find(
        'frame_shutdown_failed_view("post-present lifecycle failure")',
        abort_after_present)
    if not (0 <= swap < end_frame < post_present_error <
            abort_after_present < shutdown_after_present):
        raise ValueError('A post-present lifecycle error must abort, shut Glide down, and hand off safely')
    shutdown_match = re.search(
        r'(?ms)^static int\s+frame_shutdown_failed_view\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not shutdown_match:
        raise ValueError('Expected one verified post-failure Glide shutdown helper')
    shutdown_body = shutdown_match.group(0)
    shutdown_call = shutdown_body.find('R_NativeEngineShutdown()')
    ownership_check = shutdown_body.find('R_NativeEngineFrameFailed()')
    software_resume = shutdown_body.find('VID_ResumeSoftwareMode()')
    if not (0 <= shutdown_call < ownership_check < software_resume):
        raise ValueError('Software mode may resume only after Glide shutdown and ownership checks')
    injected_result = present_body.find('NQFAIL_POST_SWAP result=')
    injection_guard = present_body.find(
        'r_native_frame_world_scene_ready', end_frame)
    if not (0 <= end_frame < injection_guard < injected_result <
            post_present_error):
        raise ValueError('Post-swap failure injection must wait for a rendered native world and target the after-present cleanup result')
    alias_draw = re.search(
        r'(?ms)^int\s+R_NativeFrameDrawAliasTriangles\s*\([^)]*\)\s*\n\{.*?^\}',
        entity_source) or re.search(
        r'(?ms)^int\s+R_NativeFrameDrawAliasTriangles\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not alias_draw:
        raise ValueError('Expected one native alias-triangle adapter')
    alias_body = alias_draw.group(0)
    alias_guard = alias_body.find(
        'if (r_native_frame_alias_failure_pending) return 1;')
    alias_injection = alias_body.find(
        'if (!r_native_frame_test_alias_failure_consumed')
    alias_marker = alias_body.find('NQFAIL_ALIAS model=')
    alias_handled = alias_body.find('return 1;', alias_marker)
    alias_submit = alias_body.find('frame_submit_triangle(&output[0]')
    if not (0 <= alias_guard < alias_injection < alias_marker <
            alias_handled < alias_submit):
        raise ValueError('Alias failure must stop subsequent adapter calls before submitting the selected triangle')
    alias_recovery = re.search(
        r'(?ms)^int\s+R_NativeFrameRecoverFailedView\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if (not alias_recovery or
            'frame_shutdown_failed_view("alias submission failure")' not in
            alias_recovery.group(0)):
        raise ValueError('Alias quarantine must report its failure reason during software handoff')
    stop_submissions = re.search(
        r'(?ms)^static void\s+frame_stop_submissions\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if (not stop_submissions or
            'r_native_frame_alias_failure_pending' in stop_submissions.group(0)):
        raise ValueError('Alias failure reason must survive lifecycle submission shutdown until recovery')
    for function_name in ('R_NativeFrameDrawSprite',
                          'R_NativeFrameDrawParticle'):
        draw_match = re.search(
            r'(?ms)^int\s+' + function_name +
            r'\s*\([^)]*\)\s*\n\{.*?^\}', entity_source) or re.search(
            r'(?ms)^int\s+' + function_name +
            r'\s*\([^)]*\)\s*\n\{.*?^\}', frame_source)
        if (not draw_match or
                'if (r_native_frame_alias_failure_pending) return 1;' not in
                draw_match.group(0)):
            raise ValueError(function_name + ' must not submit into an alias-failed frame')
    warp = re.search(
        r'(?ms)^int\s+R_NativeFrameWarpScreen\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if (not warp or
            'if (r_native_frame_alias_failure_pending) return 0;' not in
            warp.group(0)):
        raise ValueError('Screen warp must not touch the frame after alias failure')
    submit_triangle = re.search(
        r'(?ms)^(?:static\s+)?void\s+frame_submit_triangle\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if (not submit_triangle or
            'if (r_native_frame_idle_failed) return;' not in submit_triangle.group(0) or
            frame_source.count('grDrawTriangle(') != 1):
        raise ValueError('All Glide triangle submissions must stop after a failed resource drain')
    face_sink = re.search(
        r'(?ms)^static int\s+frame_triangle\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not face_sink or 'r_native_frame_idle_failed' not in face_sink.group(0):
        raise ValueError('BSP face traversal must stop when a resource drain fails')
    cache_reset = re.search(
        r'(?ms)^(?:static\s+)?int\s+frame_texture_cache_reset\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not cache_reset:
        raise ValueError('Expected one native texture-cache reset function')
    reset_body = cache_reset.group(0)
    failed_wait = reset_body.find('if (!frame_wait_idle(cause)) return 0;')
    allocator_reset = reset_body.find('guTexMemReset();')
    cpu_cache_clear = reset_body.find('frame_texture_cache_clear_cpu();')
    if not (0 <= failed_wait < allocator_reset < cpu_cache_clear):
        raise ValueError('Failed drain must return before resetting Gu or CPU texture caches')
    texture_allocate = re.search(
        r'(?ms)^(?:static\s+)?GrMipMapId_t\s+frame_texture_allocate\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if (not texture_allocate or
            not (0 <= texture_allocate.group(0).find('if (r_native_frame_idle_failed)') <
                 texture_allocate.group(0).find('guTexAllocateMemory('))):
        raise ValueError('Texture allocation must stay disabled after a failed frame wait')
    console = (ROOT / 'src/client/console.c').read_text(encoding='utf-8')
    output = extract_function(console, 'CON_PRINTF_C_ENTRY')
    if not (output.index('CON_PRINT_C_CALL (msg);') <
            output.index('if (R_NativeFrameDefersConsoleUpdate ())') <
            output.index('CON_OUTPUT_UPDATE_SCREEN ();')):
        raise ValueError('Glide ownership can defer console display after logging')
    frame_match = re.search(
        r'(?ms)^r_native_life_result_t\s+R_NativeFrameStart\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not frame_match:
        raise ValueError('Expected one R_NativeFrameStart function definition')
    frame_start = frame_match.group(0)
    if ('Cvar_RegisterVariable(&r_native_test_fail_alias);' not in frame_start or
            'r_native_frame_test_alias_failure_consumed = 0;' not in frame_start or
            'r_native_frame_alias_failure_pending = 0;' not in frame_start):
        raise ValueError('Alias failure test control must be registered and reset at native startup')
    glide_calls = ('grSstQueryBoards', 'grGlideInit', 'grSstQueryHardware',
                   'grSstSelect', 'grSstWinOpen')
    positions = [frame_start.find(call + '(') for call in glide_calls]
    if min(positions) < 0 or positions != sorted(positions):
        raise ValueError('Glide board discovery/capability query/open order is invalid')
    capability_check = frame_start[positions[2]:positions[3]]
    if ('hwconfig.SSTs[0].type != GR_SSTTYPE_VOODOO' not in capability_check or
            'config->nTexelfx <= 0 || config->nTexelfx > GLIDE_NUM_TMU' not in capability_check):
        raise ValueError('Native Glide startup must reject unsupported boards before selection')
    rejection = re.search(r'(?s)if \(capability_failure\) \{([^}]+)\}', capability_check)
    if not rejection or not all(token in rejection.group(1) for token in
                                ('grGlideShutdown();', 'return R_NATIVE_LIFE_BACKEND;')):
        raise ValueError('Glide capability failure must shut down before board selection')
    leaf_match = re.search(
        r'(?ms)^static\s+int\s+frame_collect_visible_faces\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    world_pass = re.search(
        r'(?ms)^static\s+int\s+frame_render_visible_faces\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not leaf_match or not world_pass or 'frame_collect_visible_faces(world)' not in world_pass[0]:
        raise ValueError('Expected one native visible-leaf traversal')
    leaf_walk = leaf_match.group(0)
    store_efrags = leaf_walk.find('R_StoreEfrags(&leaf->efrags)')
    skip_empty_surfaces = leaf_walk.find('if (reuse || !leaf->nummarksurfaces) continue;')
    if (store_efrags < 0 or skip_empty_surfaces < 0 or
            store_efrags >= skip_empty_surfaces):
        raise ValueError('Native PVS traversal must collect efrags even from empty leaves')
    brush_match = re.search(
        r'(?ms)^static\s+int\s+frame_render_brush_entities\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not brush_match:
        raise ValueError('Expected one native brush-entity traversal')
    brush_walk = brush_match.group(0)
    if ('if (model == cl.worldmodel)' not in brush_walk or
            'model->firstmodelsurface == 0' in brush_walk or
            'frame_render_brush_model(model, &camera, sink,' not in brush_walk):
        raise ValueError('Standalone brush models with surface index zero must be rendered')
    draw = brush_walk.find('result = frame_render_brush_model(model, &camera, sink,')
    failure = brush_walk.find('if (result < 0)', draw)
    for field, saved, owner in [('r_native_frame_grade_textures', 'saved_grade_textures', 'model->textures'),
                                ('r_native_frame_grade_texture_count', 'saved_grade_texture_count', 'model->numtextures')]:
        preserve = brush_walk.find(saved + ' = ' + field + ';')
        enter = brush_walk.find(field + ' = ' + owner + ';')
        restore = brush_walk.find(field + ' = ' + saved + ';', draw)
        if not 0 <= preserve < enter < draw < restore < failure:
            raise ValueError('Brush material lookup must borrow and restore its model texture context: ' + field)
    sky_match = re.search(
        r'(?ms)^static\s+int\s+frame_sky_vertex\s*\([^)]*\)\s*\n\{.*?^\}',
        frame_source)
    if not sky_match or not all(token in sky_match.group(0) for token in
            ('s *= 2.0;', 't *= 2.0;', 'vertex->tmuvtx[0].sow = (float)s;',
             'vertex->tmuvtx[0].tow = (float)t;')):
        raise ValueError('128x128 Quake sky texels must scale to Glide 0..256 window coordinates')
    print('PASS: native lifecycle engine hooks preserve required ordering')


def main():
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host-compiler', type=Path)
    parser.add_argument('--zig', type=Path,
                        help='optional Zig compiler targeting the current Windows host')
    args = parser.parse_args()
    zig = args.zig
    if not zig and not args.host_compiler:
        try:
            load_host_compiler()
        except ValueError:
            candidate = shutil.which('zig.exe') or shutil.which('zig')
            if candidate:
                zig = Path(candidate)
    if zig:
        target = subprocess.run([str(zig), 'cc', '-dumpmachine'],
                                capture_output=True, text=True, check=True).stdout.strip()
        if 'windows' not in target.lower():
            raise ValueError('The Zig C compiler must target Windows; got ' + target)
        compiler = [str(zig), 'cc']
    else:
        compiler = load_host_compiler(args.host_compiler)
    with tempfile.TemporaryDirectory(prefix='native-lifecycle-') as temporary:
        work = Path(temporary)
        fixture = work / 'lifecycle-fixture.c'
        fixture.write_text(HARNESS, encoding='utf-8')
        executable = work / 'lifecycle-fixture.exe'
        subprocess.run([*compiler, '-std=c99', '-O2', '-Wall', '-Wextra',
                        '-Werror', '-UNDEBUG', '-I' + str(SOURCE.parent), str(SOURCE),
                        str(fixture), '-o', str(executable)], check=True)
        result = subprocess.run([str(executable)], capture_output=True,
                                text=True, timeout=15)
        if result.returncode:
            raise RuntimeError(result.stdout + result.stderr)
        digest = hashlib.sha256(SOURCE.read_bytes()).hexdigest()
        print(result.stdout.strip())
        print('SOURCE_SHA256=' + digest)
        check_frame_wait_helpers(compiler, work)
    check_engine_hooks()


if __name__ == '__main__':
    main()
