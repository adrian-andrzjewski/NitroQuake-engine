/* SPDX-License-Identifier: GPL-2.0-or-later
 * Native frame fog policy: cvar-owned table generation and enable boundary.
 */
#ifndef R_NATIVE_FOG_H
#define R_NATIVE_FOG_H

/* Calibration triangle spans 1/W from LEFT at x=0 to RIGHT at x=640. The
 * offline fitter parses these names, so keep them literal. */
#define R_NATIVE_FOG_CAL_OOW_LEFT (1.0f / 16.0f)
#define R_NATIVE_FOG_CAL_OOW_RIGHT (1.0f / 16384.0f)

void R_NativeFogRegisterCvars(void);
/* Debug-only: install a linear fog ramp with white fog color and draw a
 * full-screen W-varying triangle when r_native_fog_calibrate is set. */
void R_NativeFogCalibrationDraw(void);
/* Install color/table and enable table fog for the following 3D draws. When
 * r_fog is zero this disables fog instead. Table entries are derived from a
 * logarithmic distance model (four entries per octave of W); the absolute
 * index anchor is provisional until calibrated against captures. */
void R_NativeFogBegin(void);
/* Disable table fog before 2D overlay drawing. Idempotent. */
void R_NativeFogEnd(void);
/* Sky is drawn at the far plane and must not take the scene's fog color.
 * Begin pauses fog for a sky run; End restores it before non-sky geometry.
 * Both are idempotent and no-ops when fog is inactive. */
void R_NativeFogSkyBegin(void);
void R_NativeFogSkyEnd(void);

#endif
