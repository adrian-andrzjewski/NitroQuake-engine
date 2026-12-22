/* SPDX-License-Identifier: GPL-2.0-or-later
 * NitroQuake-owned native device interface. Not a vendor Glide ABI.
 */
#ifndef NQ_SST_H
#define NQ_SST_H

#include <stdint.h>

typedef enum {
    NQ_SST_OK = 0,
    NQ_SST_INVALID,
    NQ_SST_CLOCK_RANGE,
    NQ_SST_IO_ERROR,
    NQ_SST_TIMEOUT,
    NQ_SST_NO_DAC,
    NQ_SST_STATE_ERROR,
    NQ_SST_UNSUPPORTED
} nq_sst_result_t;

typedef struct {
    uint32_t m, n, p, l, ib, actual_khz;
} nq_sst_pll_t;

/* All callbacks return zero on success. Offsets are byte offsets, aligned to
 * a DWORD. The caller owns the mapping/context for the lifetime of the device.
 * This table is for startup/control operations, not per-vertex submission.
 */
typedef struct {
    void *context;
    int (*read32)(void *context, uint32_t offset, uint32_t *value);
    int (*write32)(void *context, uint32_t offset, uint32_t value);
    int (*pci_read32)(void *context, uint32_t offset, uint32_t *value);
    int (*pci_write32)(void *context, uint32_t offset, uint32_t value);
    int (*delay_us)(void *context, uint32_t microseconds);
} nq_sst_io_t;

#define NQ_SST_DEFAULT_READ_BUDGET 4096U
#define NQ_SST_MAX_READ_BUDGET 1000000U

/* Common TI/AT&T/ICS limits. Output is unchanged on failure. No overclock
 * control is implied: device policy must select qualified clock requests.
 */
nq_sst_result_t NQ_SST_CalcPLL(uint32_t khz, nq_sst_pll_t *result);

/* Require five consecutive FBI-idle samples within this total read budget.
 * This is an initialization/control wait, not a whole-GPU frame fence.
 * reads_used is optional and includes an attempted read that reports I/O error.
 */
nq_sst_result_t NQ_SST_WaitIdle(const nq_sst_io_t *io, uint32_t read_budget,
                               uint32_t *reads_used);

/* Reserve one PCI FIFO slot, issue NOP, then require five whole-SST/FBI/TMU
 * idle samples with an empty PCI FIFO. Total reads are bounded (minimum 6).
 * FIFO command writes must already be enabled. This is not a vertical-retrace,
 * pending-swap or scanout fence. reads_used includes attempted failed reads.
 */
nq_sst_result_t NQ_SST_Drain(const nq_sst_io_t *io, uint32_t read_budget,
                            uint32_t *reads_used);

typedef enum {
    NQ_SST_DAC_NONE, NQ_SST_DAC_TI, NQ_SST_DAC_ATT, NQ_SST_DAC_ICS
} nq_sst_dac_t;

typedef enum {
    NQ_SST_EMPTY, NQ_SST_INITIALIZING, NQ_SST_CONTROL_READY,
    NQ_SST_CLOSED, NQ_SST_FAULT, NQ_SST_MODE_READY
} nq_sst_state_t;

typedef enum { NQ_SST_BUFFER_FRONT, NQ_SST_BUFFER_BACK, NQ_SST_BUFFER_DEPTH } nq_sst_buffer_t;

/* Software ownership of the shared auxiliary plane, not a camera policy.
 * A successful clear leaves it unbound; the first depth-enabled draw binds it.
 */
typedef enum {
    NQ_SST_DEPTH_ENCODING_UNSET, NQ_SST_DEPTH_ENCODING_Z, NQ_SST_DEPTH_ENCODING_W
} nq_sst_depth_encoding_t;

/* Initialize to {0}. Single owner, no reentrant control calls. The caller must
 * identify a Voodoo1 and enable/map its memory BAR before using these routines.
 * CONTROL_READY is not display/texture/renderer readiness. No VRAM is probed,
 * no display mode is installed, and VGA pass-through is kept enabled.
 */
typedef struct {
    nq_sst_io_t io;
    uint32_t read_budget, saved_init_enable, saved_dac_mode, saved_dac_mask;
    nq_sst_dac_t dac;
    nq_sst_state_t state;
    nq_sst_result_t last_error, cleanup_error;
    int owns_control, dac_indexed_maybe, depth_ready;
    nq_sst_buffer_t draw_buffer;
    nq_sst_depth_encoding_t depth_encoding;
    /* Owned FBIINIT3 link shadow installed by TMU startup. Mode changes must
     * preserve it; zero/clear means the untextured default remains in force. */
    uint32_t tmu_fbi3_full;
    int tmu_link_owned;
} nq_sst_device_t;

nq_sst_result_t NQ_SST_ControlInit(nq_sst_device_t *device, const nq_sst_io_t *io,
                                  uint32_t read_budget);
/* Idempotent after successful shutdown. A failure is retained in cleanup_error
 * and leaves FAULT/ownership set, so callers cannot mistake it for recovery.
 * Shutdown requests pass-through, reset, DRAM refresh and disabled video clock;
 * it does not promise restoration of arbitrary prior DAC/GPU state.
 */
nq_sst_result_t NQ_SST_ControlShutdown(nq_sst_device_t *device);
/* Graphics-clock service used by TMU bootstrap and final-clock transitions.
 * Requires an owned CONTROL_READY/MODE_READY device. The caller is responsible
 * for reset/link sequencing around the PLL write. The frequency must be one
 * accepted by NQ_SST_CalcPLL; no fallback or scan is performed.
 */
nq_sst_result_t NQ_SST_SetGraphicsClock(nq_sst_device_t *device, uint32_t khz);
/* Install/clear the owned FBIINIT3 word produced by TMU startup. Only the
 * link-owner bits may differ from the untextured baseline; reserved bit7 must
 * be zero. Mode setup writes this word instead of the untextured default. */
nq_sst_result_t NQ_SST_InstallTmuLink(nq_sst_device_t *device, uint32_t fbi3_full);

/* Fixed 640x480 ~60 Hz RGB565, two color buffers, 2 MiB FBI baseline required.
 * Requires CONTROL_READY. Installs known timing/CLUT and GPU-clears black
 * for both color buffers before taking the display. Without an owned TMU link,
 * failure attempts ControlShutdown and retains original/cleanup errors. With
 * an owned TMU link, failure retains control/link ownership in FAULT: the caller
 * must shut down TMU, then control, then transport. No depth clear or arbitrary
 * old-mode restore.
 */
nq_sst_result_t NQ_SST_Mode640(nq_sst_device_t *device);
/* Synchronous GPU fill of an exclusive rectangle within 640x480. RGB24 input,
 * RGB565 output without dithering. Leaves clip/LFB/FBZ/color state as installed.
 * Errors retain FAULT/ownership for shutdown. Not intended as a frame hot path.
 */
nq_sst_result_t NQ_SST_FillRect(nq_sst_device_t *device, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb);

/* Quake's screen fade: replace pixels where (x & 3) != ((y & 1) << 1).
 * Exclusive nonempty rectangle within 640x480, absolute screen pattern phase.
 * rgb is the caller's current RGB24 mapping of palette index zero. Preserves
 * the other pixels and all auxiliary depth; uses selected FRONT/BACK target.
 * Synchronous two-triangle GPU draw, no texture/blend/dither or CPU LFB writes.
 * Leaves installed raster state; subsequent primitives install their own state.
 */
nq_sst_result_t NQ_SST_FadeRect(nq_sst_device_t *device, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb);

/* Solid RGB24 overlay on the selected FRONT/BACK buffer. Same exclusive
 * rectangle bounds and synchronous ownership/error rules as FadeRect.
 * alpha 0..255: zero is a validated no-op, 255 is an opaque replacement;
 * 1..254 use SST1 RGB source-alpha/one-minus-source-alpha factors. Quantized
 * RGB565 feedback is used on repeated blends, not a retained RGB24 image.
 * Preserves auxiliary depth/readiness; no texture, fog, dither, stipple,
 * depth test/write or alpha-plane storage. Installs all relevant raster state.
 * Does not choose the engine's palette/gamma or screen-shift policy.
 */
nq_sst_result_t NQ_SST_BlendRect(nq_sst_device_t *device, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb, uint32_t alpha);

/* Upload all 33 RGB24 CLUT entries, indices 0..32, in MODE_READY. This is the
 * scanout correction table, not an indexed texture palette or RGB565 pixels.
 * The complete caller-owned array is validated/snapshotted before IO. No
 * palette/gamma curve, retrace synchronization or frame-atomic update is chosen.
 * Preserves depth readiness, draw target and raster state on success. Failure
 * retains FAULT/ownership and invalidates depth readiness. No display-output
 * acceptance follows from FIFO completion or unchanged LFB pixels.
 */
nq_sst_result_t NQ_SST_SetCLUT(nq_sst_device_t *device, const uint32_t rgb[33]);

/* Set the fog color constant (RGB24) in MODE_READY. Fog enable/mode is chosen
 * by the triangle state; this primitive only installs the color. Failure
 * retains FAULT/ownership and invalidates depth readiness.
 */
nq_sst_result_t NQ_SST_SetFogColor(nq_sst_device_t *device, uint32_t rgb);

/* Upload the 32-word SST-1 fog table in MODE_READY. Each word carries two
 * 16-bit entries (blend high byte, sub-bucket delta low byte), matching the
 * register layout the emulator expands. The complete caller-owned array is
 * snapshotted before IO. Preserves depth readiness, draw target and raster
 * state on success; failure retains FAULT/ownership and invalidates depth
 * readiness. No fog-quality or display-output acceptance is implied.
 */
nq_sst_result_t NQ_SST_SetFogTable(nq_sst_device_t *device,
    const uint32_t words[32]);

/* Screen-space 12.4 coordinates, 0..640*16 and 0..480*16. No clipping of
 * arbitrary offscreen input or perspective setup is implied by this primitive.
 */
typedef struct { int32_t x, y; } nq_sst_point_t;
/* SST-1 FBZMODE compare functions: EQUAL=2, LEQUAL=3, GREATER=4, GEQUAL=6.
 * EQUAL is currently admitted by the textured triangle/pass entry points. */
typedef enum {
    NQ_SST_DEPTH_OFF = 0,
    NQ_SST_DEPTH_LEQUAL = 1,
    NQ_SST_DEPTH_GEQUAL = 2,
    NQ_SST_DEPTH_GREATER = 3,
    NQ_SST_DEPTH_EQUAL = 4
} nq_sst_depth_t;

/* Synchronous full auxiliary-depth clear; RGB is preserved. Success unbinds
 * the shared auxiliary plane's Z/W encoding. First successful nondegenerate
 * depth-enabled draw binds it; incompatible depth-enabled draws reject with
 * STATE_ERROR and no IO until another clear. Color-only/degenerate draws and
 * buffer selection/presentation preserve that binding. No far-clear value,
 * camera scale, near/far interval or Z/W convention is chosen for the caller.
 * A submission fault invalidates both depth readiness and the binding.
 */
nq_sst_result_t NQ_SST_ClearDepth(nq_sst_device_t *device, uint32_t depth);
/* Owned flat-color/selected-buffer triangle primitive. Sorts vertices and derives
 * the command sign; degenerates emit no IO. Depth is constant 0..65535 and any
 * enabled test requires a successful ClearDepth in this mode lifetime.
 * Uses no late-silicon constant-depth-compare bit. Failure retains FAULT.
 */
nq_sst_result_t NQ_SST_TriangleFlat(nq_sst_device_t *device,
    const nq_sst_point_t vertices[3], uint32_t rgb, uint32_t depth, nq_sst_depth_t test);

/* Opaque, constant-Z rectangle for preprojected particle-sized spans or other
 * integer screen coverage. Exclusive nonempty bounds within 640x480. Requires
 * a depth clear in this mode lifetime and LEQUAL, GEQUAL, or strict GREATER
 * (equality passes for LEQUAL/GEQUAL and fails for GREATER).
 * Updates RGB565 and auxiliary Z where the test passes; preserves the other
 * color buffer. Z is an explicit 0..65535 value, not camera distance or W.
 * No projection, particle sizing, palette mapping or game depth policy chosen.
 * Two triangles share one bounded synchronous burst; no per-pixel CPU work,
 * texture, blend, stipple, fog, dither or CPU LFB write. All Z iterators reset.
 * Failure may leave partial pixels; retains FAULT/ownership and clears depth
 * readiness for explicit shutdown. Clear depth before switching Z/W encoding.
 */
nq_sst_result_t NQ_SST_RectDepth(nq_sst_device_t *device, uint32_t left, uint32_t top,
    uint32_t right, uint32_t bottom, uint32_t rgb, uint32_t depth, nq_sst_depth_t test);

/* Per-vertex 16-bit depth, associated with each input point through sorting.
 * Uses bounded double/x87 setup and hardware subpixel correction. Gradients
 * truncate toward zero to 20.12; out-of-range gradients reject before IO.
 * All start/gradient values are submitted afresh. This is a screen-space Z
 * interpolation contract, not a camera near/far or W-buffer policy.
 */
nq_sst_result_t NQ_SST_TriangleDepth(nq_sst_device_t *device,
    const nq_sst_point_t vertices[3], const uint32_t depth[3], uint32_t rgb, nq_sst_depth_t test);

/* Flat-color W-buffer primitive. Per-vertex reciprocal depth is positive
 * 2.30 fixed point, at most 1.0 (0x40000000); gradients truncate toward zero.
 * Uses the same checked setup, subpixel ordering and selected draw target.
 * Clear depth before switching between Z and W draws: their encodings differ.
 * No camera scale, clip interval or texture perspective contract is selected.
 */
nq_sst_result_t NQ_SST_TriangleW(nq_sst_device_t *device,
    const nq_sst_point_t vertices[3], const uint32_t reciprocal[3], uint32_t rgb, nq_sst_depth_t test);

/* Screen-linear per-vertex RGB24, associated through vertex/depth sorting.
 * Signed 24-bit 12.12 channel gradients truncate toward zero; unrepresentable
 * gradients reject before IO, including when depth testing is off. All RGB
 * starts/gradients are refreshed, with hardware subpixel correction. No alpha,
 * dithering, fog, texture or perspective correction of color is enabled.
 * Depth and ownership/failure rules match TriangleDepth/TriangleW above.
 */
nq_sst_result_t NQ_SST_TriangleGouraud(nq_sst_device_t *device,
    const nq_sst_point_t vertices[3], const uint32_t depth[3], const uint32_t rgb[3], nq_sst_depth_t test);
nq_sst_result_t NQ_SST_TriangleGouraudW(nq_sst_device_t *device,
    const nq_sst_point_t vertices[3], const uint32_t reciprocal[3], const uint32_t rgb[3], nq_sst_depth_t test);

/* FRONT/BACK select the logical GPU target. No in-flight primitive survives
 * these synchronous calls. DEPTH is valid only for SelectReadBuffer.
 */
nq_sst_result_t NQ_SST_SelectDrawBuffer(nq_sst_device_t *device, nq_sst_buffer_t buffer);
nq_sst_result_t NQ_SST_SelectReadBuffer(nq_sst_device_t *device, nq_sst_buffer_t buffer);
/* Synchronous double-buffer presentation; draw target must be BACK. vsync
 * accepts 0 (immediate) or 1 (next retrace, interval zero). Total status reads,
 * including initial drain, are bounded by 12..MAX_READ_BUDGET. Success requires
 * pending swaps zero, FIFO/GPU idle and the expected physical buffer visible
 * in five consecutive samples. A drain alone is not swap completion.
 * reads_used includes failed read attempts. Failure retains FAULT/ownership.
 */
nq_sst_result_t NQ_SST_Present(nq_sst_device_t *device, int vsync,
    uint32_t read_budget, uint32_t *reads_used);

#endif
