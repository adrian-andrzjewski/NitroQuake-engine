/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual engine owning types; only the fixture's backing storage is synthetic.
 * Included after quakedef.h/r_local.h, never linked into the game.
 */
static model_t world;
client_state_t cl;
refdef_t r_refdef;
drawsurf_t r_drawsurf;
dlight_t cl_dlights[MAX_DLIGHTS];
lightstyle_t cl_lightstyle[MAX_LIGHTSTYLES];
cvar_t r_fullbright;
int r_framecount, r_dlight_contributed;
