/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party engine resource-lifetime coordinator for the native renderer.
 * No device profile, hardware capability, or borrowed engine pointer is stored.
 */
#include "r_native_lifecycle.h"

#define LIFE_MAGIC 0x4e514c46UL

#define LIFE_ACTIVE       0x0001U
#define LIFE_FAILED       0x0002U
#define LIFE_MAP_LIVE     0x0004U
#define LIFE_FRAME_OPEN   0x0008U
#define LIFE_GPU_ACTIVE   0x0010U
#define LIFE_QUARANTINED  0x0020U
#define LIFE_DEVICE_OWNED 0x0040U
#define LIFE_TRANSPORT    0x0080U
#define LIFE_SHUTTING     0x0100U
#define LIFE_STOPPED      0x0200U
#define LIFE_CLEANUP      0x0400U

static r_native_life_t engine_life;

int R_NativeLifeWaitIdleBounded(r_native_life_busy_query_t busy_query,
        r_native_life_clock_query_t clock_query, void *context,
        double timeout_seconds, uint32_t poll_budget, uint32_t *poll_count)
{
    uint32_t polls = 0;
    uint32_t idle_observations = 0;
    double busy_since = 0.0;
    int observed_busy = 0;

    if (poll_count) *poll_count = 0;
    if (!busy_query || !clock_query || !(timeout_seconds > 0.0) ||
            !poll_budget)
        return 0;

    while (polls < poll_budget) {
        int busy = busy_query(context);
        ++polls;

        if (busy) {
            idle_observations = 0;
            if (!observed_busy) {
                busy_since = clock_query(context);
                observed_busy = 1;
            }
        } else if (++idle_observations >= 3U) {
            if (poll_count) *poll_count = polls;
            return 1;
        }

        /* Amortize clock reads while keeping the timeout responsive. The
         * independent poll budget still bounds clocks with coarse ticks.
         */
        if (observed_busy && (polls & 0xFFU) == 0U &&
                clock_query(context) - busy_since >= timeout_seconds) {
            if (poll_count) *poll_count = polls;
            return 0;
        }
    }

    if (poll_count) *poll_count = polls;
    return 0;
}

static int initialized(const r_native_life_t *life)
{
    return life && life->magic == LIFE_MAGIC;
}

static int active(const r_native_life_t *life)
{
    return initialized(life) && (life->flags & LIFE_ACTIVE) != 0;
}

static void fail(r_native_life_t *life, int32_t error, int quarantine)
{
    if (!(life->flags & LIFE_FAILED))
        life->first_error = error;
    life->flags |= LIFE_FAILED;
    if (quarantine)
        life->flags |= LIFE_QUARANTINED;
}

static r_native_life_result_t public_state(const r_native_life_t *life)
{
    if (!initialized(life)) return R_NATIVE_LIFE_INVALID;
    if (life->flags & LIFE_CLEANUP) return R_NATIVE_LIFE_REENTRANT;
    if (!active(life) || (life->flags & (LIFE_FAILED | LIFE_SHUTTING)))
        return R_NATIVE_LIFE_STATE;
    return R_NATIVE_LIFE_OK;
}

static int valid_ops(const r_native_life_ops_t *ops)
{
    return ops && ops->render_frame && ops->stop_submissions && ops->drain &&
        ops->release_frame_borrows && ops->release_map_references &&
        ops->reset_texture_arena && ops->stop_device && ops->release_transport;
}

r_native_life_result_t R_NativeLifeInit(r_native_life_t *life)
{
    if (!life) return R_NATIVE_LIFE_INVALID;
    if (life->magic == LIFE_MAGIC) return R_NATIVE_LIFE_STATE;
    life->magic = LIFE_MAGIC;
    life->session_generation = 0;
    life->map_generation = 0;
    life->frame_generation = 0;
    life->flags = 0;
    life->first_error = 0;
    life->context = 0;
    life->ops.render_frame = 0;
    life->ops.stop_submissions = 0;
    life->ops.drain = 0;
    life->ops.release_frame_borrows = 0;
    life->ops.release_map_references = 0;
    life->ops.reset_texture_arena = 0;
    life->ops.stop_device = 0;
    life->ops.release_transport = 0;
    return R_NATIVE_LIFE_OK;
}

r_native_life_result_t R_NativeLifeAttach(r_native_life_t *life,
        const r_native_life_ops_t *ops, void *context, uint32_t ownership)
{
    if (!initialized(life) || !valid_ops(ops) ||
        ownership != R_NATIVE_LIFE_OWNS_COMPLETE)
        return R_NATIVE_LIFE_INVALID;
    if (life->flags & (LIFE_ACTIVE | LIFE_DEVICE_OWNED | LIFE_TRANSPORT |
                       LIFE_MAP_LIVE | LIFE_FRAME_OPEN | LIFE_CLEANUP))
        return R_NATIVE_LIFE_STATE;
    if (life->session_generation == UINT32_MAX)
        return R_NATIVE_LIFE_EXHAUSTED;

    ++life->session_generation;
    life->flags = LIFE_ACTIVE | LIFE_DEVICE_OWNED | LIFE_TRANSPORT;
    life->first_error = 0;
    life->context = context;
    life->ops = *ops;
    return R_NATIVE_LIFE_OK;
}

static r_native_life_result_t drain_if_needed(r_native_life_t *life)
{
    if (!(life->flags & LIFE_GPU_ACTIVE)) return R_NATIVE_LIFE_OK;
    if (life->ops.drain(life->context) != 0) {
        fail(life, R_NATIVE_LIFE_BACKEND, 1);
        return R_NATIVE_LIFE_QUARANTINED;
    }
    life->flags &= ~LIFE_GPU_ACTIVE;
    return R_NATIVE_LIFE_OK;
}

r_native_life_result_t R_NativeLifeBeginFrame(r_native_life_t *life)
{
    r_native_life_result_t result = public_state(life);
    if (result != R_NATIVE_LIFE_OK) return result;
    if (life->flags & LIFE_FRAME_OPEN) return R_NATIVE_LIFE_STATE;
    if (life->frame_generation == UINT32_MAX) {
        fail(life, R_NATIVE_LIFE_EXHAUSTED, 0);
        return R_NATIVE_LIFE_EXHAUSTED;
    }
    ++life->frame_generation;
    life->flags |= LIFE_FRAME_OPEN;
    return R_NATIVE_LIFE_OK;
}

r_native_life_result_t R_NativeLifeDispatchFrame(r_native_life_t *life)
{
    r_native_life_result_t result;

    if (!initialized(life)) return R_NATIVE_LIFE_INVALID;
    if (life->flags & LIFE_CLEANUP) return R_NATIVE_LIFE_REENTRANT;
    if (life->flags & LIFE_FAILED) return R_NATIVE_LIFE_QUARANTINED;
    if (life->flags & (LIFE_SHUTTING | LIFE_STOPPED)) return R_NATIVE_LIFE_STATE;
    if (!active(life)) return R_NATIVE_LIFE_NOT_ATTACHED;

    result = R_NativeLifeBeginFrame(life);
    if (result != R_NATIVE_LIFE_OK) return result;

    /* A callback may fail after an MMIO write. Track possible GPU work before
     * entering it so every failure path drains before device/transport release. */
    life->flags |= LIFE_GPU_ACTIVE;

    if (life->ops.render_frame(life->context) != 0) {
        fail(life, R_NATIVE_LIFE_BACKEND, 1);
        (void)R_NativeLifeAbortFrame(life);
        return R_NATIVE_LIFE_QUARANTINED;
    }

    return R_NativeLifeEndFrame(life);
}

r_native_life_result_t R_NativeLifeMarkGpuWork(r_native_life_t *life)
{
    r_native_life_result_t result = public_state(life);
    if (result != R_NATIVE_LIFE_OK) return result;
    life->flags |= LIFE_GPU_ACTIVE;
    return R_NATIVE_LIFE_OK;
}

r_native_life_result_t R_NativeLifeEndFrame(r_native_life_t *life)
{
    r_native_life_result_t result = public_state(life);
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(life->flags & LIFE_FRAME_OPEN)) return R_NATIVE_LIFE_STATE;
    life->flags |= LIFE_CLEANUP;
    life->ops.release_frame_borrows(life->context);
    life->flags &= ~(LIFE_FRAME_OPEN | LIFE_CLEANUP);
    return R_NATIVE_LIFE_OK;
}

r_native_life_result_t R_NativeLifeAbortFrame(r_native_life_t *life)
{
    r_native_life_result_t result;
    if (!initialized(life)) return R_NATIVE_LIFE_INVALID;
    if (!(life->flags & LIFE_FRAME_OPEN)) return R_NATIVE_LIFE_OK;
    if (life->flags & LIFE_CLEANUP) return R_NATIVE_LIFE_REENTRANT;
    life->flags |= LIFE_CLEANUP;
    life->ops.stop_submissions(life->context);
    life->ops.release_frame_borrows(life->context);
    life->flags &= ~(LIFE_FRAME_OPEN | LIFE_CLEANUP);
    result = (life->flags & LIFE_FAILED) ? R_NATIVE_LIFE_QUARANTINED : R_NATIVE_LIFE_OK;
    return result;
}

r_native_life_result_t R_NativeLifeFailFrame(r_native_life_t *life,
        int32_t error)
{
    if (!initialized(life)) return R_NATIVE_LIFE_INVALID;
    if (!(life->flags & LIFE_FRAME_OPEN)) return R_NATIVE_LIFE_STATE;
    if (life->flags & LIFE_CLEANUP) return R_NATIVE_LIFE_REENTRANT;
    fail(life, error ? error : R_NATIVE_LIFE_BACKEND, 1);
    return R_NativeLifeAbortFrame(life);
}

r_native_life_result_t R_NativeLifeReleaseClientView(r_native_life_t *life)
{
    return R_NativeLifeAbortFrame(life);
}

r_native_life_result_t R_NativeLifePublishMap(r_native_life_t *life)
{
    r_native_life_result_t result = public_state(life);
    if (result != R_NATIVE_LIFE_OK) return result;
    if (life->flags & LIFE_MAP_LIVE) return R_NATIVE_LIFE_STATE;
    if (life->map_generation == UINT32_MAX) {
        fail(life, R_NATIVE_LIFE_EXHAUSTED, 0);
        return R_NATIVE_LIFE_EXHAUSTED;
    }
    ++life->map_generation;
    life->flags |= LIFE_MAP_LIVE;
    return R_NATIVE_LIFE_OK;
}

static r_native_life_result_t release_map(r_native_life_t *life, int from_shutdown)
{
    r_native_life_result_t result = R_NATIVE_LIFE_OK;
    int had_map;
    if (!initialized(life)) return R_NATIVE_LIFE_INVALID;
    if (!active(life)) return (life->flags & LIFE_STOPPED) ? R_NATIVE_LIFE_OK : R_NATIVE_LIFE_STATE;
    if (life->flags & LIFE_CLEANUP) return R_NATIVE_LIFE_REENTRANT;
    if (!from_shutdown && (life->flags & (LIFE_FAILED | LIFE_SHUTTING)))
        return R_NATIVE_LIFE_STATE;

    life->flags |= LIFE_CLEANUP;
    had_map = (life->flags & LIFE_MAP_LIVE) != 0;
    life->ops.stop_submissions(life->context);
    if (life->flags & LIFE_FRAME_OPEN) {
        life->ops.release_frame_borrows(life->context);
        life->flags &= ~LIFE_FRAME_OPEN;
    }

    if ((had_map || (life->flags & LIFE_GPU_ACTIVE)) &&
        drain_if_needed(life) != R_NATIVE_LIFE_OK) {
        fail(life, R_NATIVE_LIFE_BACKEND, 1);
        result = R_NATIVE_LIFE_QUARANTINED;
    }

    /* This callback only detaches stable CPU side tables; it must not follow
     * pointers into the map being retired. It runs even when GPU drain fails.
     */
    life->ops.release_map_references(life->context);
    life->flags &= ~LIFE_MAP_LIVE;

    if (result == R_NATIVE_LIFE_OK && had_map &&
        life->ops.reset_texture_arena(life->context) != 0) {
        fail(life, R_NATIVE_LIFE_BACKEND, 1);
        result = R_NATIVE_LIFE_QUARANTINED;
    }
    life->flags &= ~LIFE_CLEANUP;
    return result;
}

r_native_life_result_t R_NativeLifeReleaseMap(r_native_life_t *life)
{
    return release_map(life, 0);
}

r_native_life_result_t R_NativeLifeShutdown(r_native_life_t *life)
{
    r_native_life_result_t result = R_NATIVE_LIFE_OK;
    if (!initialized(life)) return R_NATIVE_LIFE_INVALID;
    if (life->flags & LIFE_STOPPED)
        return (life->flags & LIFE_FAILED) ? R_NATIVE_LIFE_QUARANTINED : R_NATIVE_LIFE_OK;
    if (!active(life)) return R_NATIVE_LIFE_STATE;
    if (life->flags & LIFE_CLEANUP) return R_NATIVE_LIFE_REENTRANT;

    life->flags |= LIFE_SHUTTING;
    if (life->flags & LIFE_MAP_LIVE) {
        result = release_map(life, 1);
    } else {
        life->flags |= LIFE_CLEANUP;
        life->ops.stop_submissions(life->context);
        if (life->flags & LIFE_FRAME_OPEN) {
            life->ops.release_frame_borrows(life->context);
            life->flags &= ~LIFE_FRAME_OPEN;
        }
        if (drain_if_needed(life) != R_NATIVE_LIFE_OK)
            result = R_NATIVE_LIFE_QUARANTINED;
        life->ops.release_map_references(life->context);
        life->flags &= ~LIFE_CLEANUP;
    }

    /* A failed drain means the board may still be reading texture addresses.
     * Keep both device and transport ownership until a later bounded retry
     * proves quiescence. Never unmap underneath unknown GPU work.
     */
    if (life->flags & LIFE_GPU_ACTIVE)
        return R_NATIVE_LIFE_QUARANTINED;

    life->flags |= LIFE_CLEANUP;
    if (life->flags & LIFE_DEVICE_OWNED) {
        if (life->ops.stop_device(life->context) != 0) {
            fail(life, R_NATIVE_LIFE_BACKEND, 1);
            life->flags &= ~LIFE_CLEANUP;
            return R_NATIVE_LIFE_BACKEND;
        }
        life->flags &= ~(LIFE_DEVICE_OWNED | LIFE_GPU_ACTIVE | LIFE_QUARANTINED);
    }
    if (life->flags & LIFE_TRANSPORT) {
        if (life->flags & LIFE_DEVICE_OWNED) {
            life->flags &= ~LIFE_CLEANUP;
            return R_NATIVE_LIFE_STATE;
        }
        if (life->ops.release_transport(life->context) != 0) {
            fail(life, R_NATIVE_LIFE_BACKEND, 0);
            life->flags &= ~LIFE_CLEANUP;
            return R_NATIVE_LIFE_BACKEND;
        }
        life->flags &= ~LIFE_TRANSPORT;
    }
    life->flags &= ~(LIFE_ACTIVE | LIFE_SHUTTING | LIFE_CLEANUP);
    life->flags |= LIFE_STOPPED;
    if (life->flags & LIFE_FAILED) return R_NATIVE_LIFE_QUARANTINED;
    return result;
}

int R_NativeLifeCleanupInProgress(const r_native_life_t *life)
{
    return initialized(life) && (life->flags & LIFE_CLEANUP) != 0;
}

static r_native_life_result_t engine_init(void)
{
    if (engine_life.magic == LIFE_MAGIC) return R_NATIVE_LIFE_OK;
    return R_NativeLifeInit(&engine_life);
}

r_native_life_result_t R_NativeEngineAttach(const r_native_life_ops_t *ops,
        void *context, uint32_t ownership)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    return R_NativeLifeAttach(&engine_life, ops, context, ownership);
}

r_native_life_result_t R_NativeEngineDispatchFrame(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (engine_life.flags & LIFE_STOPPED) return R_NATIVE_LIFE_NOT_ATTACHED;
    return R_NativeLifeDispatchFrame(&engine_life);
}

int R_NativeEngineFrameFailed(void)
{
    return active(&engine_life) && (engine_life.flags & LIFE_FAILED) != 0;
}

r_native_life_result_t R_NativeEngineBeginFrame(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeBeginFrame(&engine_life);
}

r_native_life_result_t R_NativeEngineMarkGpuWork(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeMarkGpuWork(&engine_life);
}

r_native_life_result_t R_NativeEngineEndFrame(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeEndFrame(&engine_life);
}

r_native_life_result_t R_NativeEngineFailFrame(int32_t error)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_NOT_ATTACHED;
    return R_NativeLifeFailFrame(&engine_life, error);
}

r_native_life_result_t R_NativeEngineReleaseMap(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeReleaseMap(&engine_life);
}

int R_NativeEngineCleanupInProgress(void)
{
    if (engine_init() != R_NATIVE_LIFE_OK) return 0;
    return R_NativeLifeCleanupInProgress(&engine_life);
}

r_native_life_result_t R_NativeEngineReleaseClientView(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeReleaseClientView(&engine_life);
}

r_native_life_result_t R_NativeEngineAbortFrame(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeAbortFrame(&engine_life);
}

r_native_life_result_t R_NativeEnginePublishMap(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifePublishMap(&engine_life);
}

r_native_life_result_t R_NativeEngineShutdown(void)
{
    r_native_life_result_t result = engine_init();
    if (result != R_NATIVE_LIFE_OK) return result;
    if (!(engine_life.flags & LIFE_ACTIVE)) return R_NATIVE_LIFE_OK;
    return R_NativeLifeShutdown(&engine_life);
}
