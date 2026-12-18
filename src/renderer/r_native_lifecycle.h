/* SPDX-License-Identifier: GPL-2.0-or-later
 * Engine-owned native renderer lifetime coordinator.
 */
#ifndef R_NATIVE_LIFECYCLE_H
#define R_NATIVE_LIFECYCLE_H

#include <stdint.h>

typedef enum {
    R_NATIVE_LIFE_OK = 0,
    /* CPU borrows are detached, but device work/resources remain quarantined. */
    R_NATIVE_LIFE_QUARANTINED = 1,
    /* No native owner is attached; the caller may select software rendering. */
    R_NATIVE_LIFE_NOT_ATTACHED = 2,
    R_NATIVE_LIFE_INVALID = -1,
    R_NATIVE_LIFE_STATE = -2,
    R_NATIVE_LIFE_EXHAUSTED = -3,
    R_NATIVE_LIFE_REENTRANT = -4,
    R_NATIVE_LIFE_BACKEND = -5
} r_native_life_result_t;

enum {
    R_NATIVE_LIFE_OWNS_DEVICE = 1U,
    R_NATIVE_LIFE_OWNS_TRANSPORT = 2U,
    R_NATIVE_LIFE_OWNS_COMPLETE = 3U
};

/* Callbacks run synchronously. DispatchFrame marks possible GPU work before
 * entering render_frame; the callback draws a complete native view and returns
 * zero only when it has successfully submitted/presented it. It must not call
 * the software renderer. Any nonzero result is ambiguous and quarantines owner.
 * Stop/release callbacks must not allocate, draw, call back into engine error
 * handling, or retain model/cache/frame pointers. A zero return from
 * drain/arena/device/transport callbacks means success.
 */
typedef struct {
    int (*render_frame)(void *context);
    void (*stop_submissions)(void *context);
    int (*drain)(void *context);
    void (*release_frame_borrows)(void *context);
    void (*release_map_references)(void *context);
    int (*reset_texture_arena)(void *context);
    int (*stop_device)(void *context);
    int (*release_transport)(void *context);
} r_native_life_ops_t;

typedef struct {
    uint32_t magic;
    uint32_t session_generation;
    uint32_t map_generation;
    uint32_t frame_generation;
    uint32_t flags;
    int32_t first_error;
    void *context;
    r_native_life_ops_t ops;
} r_native_life_t;

/* Bounded SST drain primitive shared with the Glide adapter and host tests.
 * Success requires three consecutive idle observations, matching SST-1 init's
 * idle loop. The clock is sampled only after the device first reports busy,
 * and then periodically; poll_budget remains a hard bound if the clock stalls.
 */
typedef int (*r_native_life_busy_query_t)(void *context);
typedef double (*r_native_life_clock_query_t)(void *context);
int R_NativeLifeWaitIdleBounded(r_native_life_busy_query_t busy_query,
        r_native_life_clock_query_t clock_query, void *context,
        double timeout_seconds, uint32_t poll_budget, uint32_t *poll_count);

/* The first call requires a zero-initialized object. Reinitializing an active
 * or previously initialized owner is rejected; clean shutdown before reuse.
 */
r_native_life_result_t R_NativeLifeInit(r_native_life_t *life);
r_native_life_result_t R_NativeLifeAttach(r_native_life_t *life,
        const r_native_life_ops_t *ops, void *context, uint32_t ownership);
r_native_life_result_t R_NativeLifeDispatchFrame(r_native_life_t *life);
r_native_life_result_t R_NativeLifeBeginFrame(r_native_life_t *life);
/* Manual frame users must call this before the first possibly mutating device
 * write. DispatchFrame pre-marks possible work before its render callback. */
r_native_life_result_t R_NativeLifeMarkGpuWork(r_native_life_t *life);
r_native_life_result_t R_NativeLifeEndFrame(r_native_life_t *life);
r_native_life_result_t R_NativeLifeAbortFrame(r_native_life_t *life);
/* Mark an open frame unsafe, quarantine its owner, and release CPU borrows. */
r_native_life_result_t R_NativeLifeFailFrame(r_native_life_t *life,
        int32_t error);
r_native_life_result_t R_NativeLifeReleaseClientView(r_native_life_t *life);
r_native_life_result_t R_NativeLifePublishMap(r_native_life_t *life);
r_native_life_result_t R_NativeLifeReleaseMap(r_native_life_t *life);
r_native_life_result_t R_NativeLifeShutdown(r_native_life_t *life);
/* Cleanup callbacks may run while engine diagnostics request a screen update.
 * Such an update must not start a frame against the owner being torn down. */
int R_NativeLifeCleanupInProgress(const r_native_life_t *life);

/* These entry points are called only by the separately built native engine.
 * An unattached coordinator is a no-op, preserving software-only products.
 */
r_native_life_result_t R_NativeEngineAttach(const r_native_life_ops_t *ops,
        void *context, uint32_t ownership);
r_native_life_result_t R_NativeEngineDispatchFrame(void);
/* A failed coordinator stays active until its device and transport close. */
int R_NativeEngineFrameFailed(void);
r_native_life_result_t R_NativeEngineBeginFrame(void);
r_native_life_result_t R_NativeEngineMarkGpuWork(void);
r_native_life_result_t R_NativeEngineEndFrame(void);
r_native_life_result_t R_NativeEngineFailFrame(int32_t error);
r_native_life_result_t R_NativeEngineReleaseMap(void);
int R_NativeEngineCleanupInProgress(void);
r_native_life_result_t R_NativeEngineReleaseClientView(void);
r_native_life_result_t R_NativeEngineAbortFrame(void);
r_native_life_result_t R_NativeEnginePublishMap(void);
r_native_life_result_t R_NativeEngineShutdown(void);

#endif
