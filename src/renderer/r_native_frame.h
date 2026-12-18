/* SPDX-License-Identifier: GPL-2.0-or-later
 * Opt-in DOS Glide frame adapter; borrows Quake globals during each frame.
 */
#ifndef R_NATIVE_FRAME_H
#define R_NATIVE_FRAME_H

#include "r_native_lifecycle.h"

/* Start the Glide context used by the optional DOS renderer. */
r_native_life_result_t R_NativeFrameStart(void);
int R_NativeFrameIsActive(void);
/* Capture-only alias pose diagnostics. Callers must gate expensive pose lookup
 * behind the enabled predicate; records are emitted with the selected LFB. */
int R_NativeFrameAliasTraceEnabled(void);
void R_NativeFrameRecordAliasPose(const char *model_name, int entity_frame,
        int pose_index, int pose_count, double client_time, float syncbase);
/* Keep logging, but defer console redraws while the open context is changing. */
int R_NativeFrameDefersConsoleUpdate(void);
/* At a view boundary, retire a failed frame and discard its pending display. */
int R_NativeFrameRecoverFailedView(void);
/* Gate native scene dispatch before lifecycle BeginFrame/GPU-work marking.
 * A valid client world is enough: R_SetupFrame computes the current leaf in
 * the callback, so the first view after map setup need not have r_viewleaf. */
int R_NativeFrameCanDispatchView(void);
/* Apply Quake's underwater sine warp to the current Glide RGB565 backbuffer.
 * Call after the 3D scene and before contents tint/crosshair/UI composition. */
int R_NativeFrameWarpScreen(void);
/* End the liquid projection scope after the 3D scene or on frame failure. */
void R_NativeFrameRestoreProjection(void);
/* Developer probe using Quake's client light pool in a local game. */
void R_NativeFrameLightProbe_f(void);

/* Submit Quake-prepared alias-model triangles through Glide. The descriptor is
 * an affinetridesc_t, kept opaque here to avoid pulling renderer internals into
 * callers that only need the public Native frame hooks. When seam_corrected
 * is nonzero, the clipped fan has already had Quake's back-face seam offset. */
#define R_NATIVE_ALIAS_MAX_TRIANGLES 65536
int R_NativeFrameDrawAliasTriangles(const void *affine_descriptor,
        uint32_t vertex_count, int seam_corrected, int reverse_order);
/* The nearest representable depth in the Glide reciprocal-Z path. */
#define R_NATIVE_GLIDE_NEAR_Z 1.0f
/* Submit an emitpoint_t array with its indexed mspriteframe_t.
 * near_winding, when present, is the side-clipped world-space vec5_t
 * array used to clip the polygon against the Glide near plane. */
int R_NativeFrameDrawSprite(uint32_t vertex_count, const void *vertices,
        const void *frame, const void *near_winding, int entity_frame);
/* Submit one Quake projected particle as a palette-colored depth-tested quad. */
int R_NativeFrameDrawParticle(int x, int y, int width, int aspect_shift,
        float reciprocal_z, uint8_t palette_index);

/* A rendered world is not presented until the client finishes its 2D pass.
 * The required order is OverlayReady, zero or more draw helpers, then Present.
 * Draw coordinates use vid.width/vid.height and scale to Glide's 640x480.
 * Indexed-image inputs are borrowed only for the duration of each call. */
int R_NativeFrameOverlayReady(void);
/* An open Glide context owns presentation even without a pending frame.
 * Zero permits the DOS software video driver to swap its buffers. */
int R_NativeFramePresent(void);
/* font_atlas is a 128x128 indexed image of 16x16 8x8 glyph cells. */
int R_NativeFrameDrawGlyph(int x, int y, int glyph,
        const uint8_t *font_atlas, int font_rowbytes,
        const uint8_t *palette_rgb);
/* transparent_index < 0 is opaque; translation is applied after keying. */
int R_NativeFrameDrawIndexed(int x, int y, int width, int height,
        const uint8_t *pixels, int source_rowbytes,
        const uint8_t *palette_rgb, int transparent_index,
        const uint8_t *translation);
int R_NativeFrameTileClear(int x, int y, int width, int height,
        const uint8_t *pixels, int tile_width, int tile_height,
        int source_rowbytes, const uint8_t *palette_rgb);
int R_NativeFrameFill(int x, int y, int width, int height,
        const uint8_t *palette_rgb, int color_index);
int R_NativeFrameDarkFade(uint8_t alpha);

#endif
