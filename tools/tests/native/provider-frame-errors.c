/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual frame submission/presentation with actual services and modeled IO.
 * Quake globals and lifecycle endpoints are modeled, not the DOS engine ABI.
 */
#define main services_contract_main
#include "provider-services.c"
#undef main
#define NQ_DOS_SST1
#include "renderer/r_native_backend.h"
#include "renderer/r_native_lifecycle.h"
#include <stdarg.h>

static struct { int glide_open; } r_native_frame_owner;
static struct { float value; } v_gamma, r_native_test_fail_post_swap;
static struct model { char name[16]; } *r_native_frame_viewmodel_model,
    *r_native_frame_viewmodel_reported_model;
static unsigned r_native_frame_alias_reported, r_native_frame_alias_draw_calls,
    r_native_frame_alias_triangles, r_native_frame_alias_skin_uploads,
    r_native_frame_alias_fullbright_reuses, r_native_frame_alias_skipped_triangles,
    r_native_frame_alias_fullbright_passes, r_native_frame_alias_fullbright_fallbacks,
    r_native_frame_viewmodel_draw_calls, r_native_frame_viewmodel_texture_width,
    r_native_frame_viewmodel_texture_height, r_native_frame_viewmodel_triangles,
    r_native_frame_viewmodel_skipped_triangles, r_native_frame_sprite_reported,
    r_native_frame_sprite_draw_calls, r_native_frame_sprite_triangles,
    r_native_frame_sprite_uploads, r_native_frame_sprite_skipped_triangles,
    r_native_frame_particle_reported, r_native_frame_particle_count,
    r_native_frame_particle_quads, r_native_frame_particle_skipped;
static int r_native_frame_started, r_native_frame_world_pending_present,
    r_native_frame_overlay_phase, r_native_frame_overlay_life_open,
    r_native_frame_world_scene_ready, r_native_frame_gamma_valid,
    r_native_frame_gamma_reported, r_native_frame_palette_shift_reported,
    r_native_frame_texture_oracle_selected, r_native_frame_idle_failed,
    r_native_frame_test_post_swap_failure_consumed;
static float r_native_frame_gamma_value;
static unsigned r_native_frame_overlay_pipeline, r_native_frame_texture_pipeline;
static GrMipMapId_t r_native_frame_bound_texture;
static void *r_native_frame_bound_lightmap;
static unsigned ended, failed, aborted, recovered, shutdowns, captures, triangles;
static int capture_enabled;
static int r_framecount;
static void S_ExtraUpdateDuringRender(void) { assert(!device.lfb_locked); }

int RNB_LastError(void) { return device.error; }
void RNB_DrawTriangle(const rnb_vertex_t *a, const rnb_vertex_t *b, const rnb_vertex_t *c)
{
    (void)a; (void)b; (void)c; ++triangles;
    if (write32(0, 0x100, 0)) RNB_DeviceFail(NQ_SST_IO_ERROR);
}
static void Con_DPrintf(const char *format, ...) { (void)format; }
static void Con_Printf(const char *format, ...) { (void)format; }
static void Sys_Error(const char *format, ...) { (void)format; assert(!"unexpected fatal error"); }
static int frame_finite(double x) { return isfinite(x); }
static void frame_overlay_use_solid(int blend) { (void)blend; }
static void frame_overlay_quad(float x, ...) { (void)x; }
static int frame_palette_shift_compose(uint8_t *rgb, uint8_t *alpha)
{ (void)rgb; (void)alpha; return 0; }
static void frame_texture_oracle_draw(void) { assert(!"unexpected oracle"); }
static void frame_overlay_report_drops(void) {}
static void Cvar_SetValue(const char *name, float value) { (void)name; (void)value; }
r_native_life_result_t R_NativeEngineEndFrame(void)
{ ++ended; assert(!device.error && !failed); return R_NATIVE_LIFE_OK; }
r_native_life_result_t R_NativeEngineFailFrame(int32_t reason)
{ assert(reason == R_NATIVE_LIFE_BACKEND && device.error); ++failed; return R_NATIVE_LIFE_QUARANTINED; }
r_native_life_result_t R_NativeEngineAbortFrame(void)
{ ++aborted; assert(failed); return R_NATIVE_LIFE_OK; }
static void release_failed(void)
{
    assert(failed && !ended); fault = 0;
    assert(RNB_ServicesRelease()); r_native_frame_owner.glide_open = 0;
}
static int R_NativeFrameRecoverFailedView(void) { ++recovered; release_failed(); return 1; }
static int frame_shutdown_failed_view(const char *reason)
{ (void)reason; ++shutdowns; release_failed(); return 1; }
static int frame_capture_lfb(void)
{
    rnb_lfb_t view = {sizeof(view),0,0};
    ++captures;
    if (!capture_enabled) return 1;
    if (!RNB_LfbLock(RNB_LFB_READ_ONLY, RNB_BUFFER_BACKBUFFER,
            RNB_LFBWRITEMODE_ANY, RNB_ORIGIN_UPPER_LEFT, 0, &view)) return 0;
    return RNB_LfbUnlock(RNB_LFB_READ_ONLY, RNB_BUFFER_BACKBUFFER);
}
#include "frame-present-fixture.h"

static void reset_frame(void)
{
    reset(); ended = failed = aborted = recovered = shutdowns = captures = triangles = 0;
    capture_enabled = r_native_frame_idle_failed = 0;
    r_native_frame_owner.glide_open = r_native_frame_started = 1;
    r_native_frame_world_pending_present = r_native_frame_overlay_phase = r_native_frame_overlay_life_open = 1;
    r_native_frame_gamma_valid = 1; r_native_frame_gamma_value = v_gamma.value = 1;
}
int main(void)
{
    unsigned after, phase, site, swap_operations;
    GrVertex v = {0};
    reset_frame();
    assert(R_NativeFramePresent() == 1 && ended == 1 && !failed && visible == 1);
    swap_operations = operations;
    assert(!r_native_frame_overlay_phase && !r_native_frame_overlay_life_open &&
           !r_native_frame_world_pending_present);
    for (after = 0; after < 2; ++after) for (phase = 0; phase < 4; ++phase)
    for (site = 1; site <= (phase == 3 ? swap_operations : 1); ++site) {
        reset_frame(); fault = site; after_effect = after;
        if (phase == 0) {
            frame_submit_triangle(&v,&v,&v);
            assert(r_native_frame_idle_failed && triangles == 1);
            frame_submit_triangle(&v,&v,&v); assert(triangles == 1);
        }
        if (phase == 1) r_native_frame_gamma_valid = 0;
        if (phase == 2) capture_enabled = 1;
        assert(R_NativeFramePresent() == (phase < 2 ? 0 : 1));
        assert(failed == 1 && !ended && operations >= 1 && device.error == NQ_SST_IO_ERROR);
        assert(!late && !device.lfb_locked && !r_native_frame_owner.glide_open);
        assert(recovered == (phase < 2) && shutdowns == (phase >= 2));
        assert(captures == (phase >= 2));
        assert(!r_native_frame_overlay_phase && !r_native_frame_overlay_life_open &&
               !r_native_frame_world_pending_present);
    }
    puts("Owned frame error propagation PASS: actual submission/present, gamma/capture/swap IO faults, quarantine before EndFrame, cleanup and no extra submissions");
    return 0;
}
