/* SPDX-License-Identifier: GPL-2.0-or-later
 * Engine-internal SST backend contract, derived from the first-party frame
 * adapter's inputs. These records are not a vendor ABI. No SDK declaration,
 * layout, header or implementation is imported or re-exported.
 */
#ifndef R_NATIVE_SST_BACKEND_H
#define R_NATIVE_SST_BACKEND_H
#include <stdint.h>

#define RNB_MAX_TMU 2
#define RNB_MAX_TEXTURES 1024U
#define RNB_RAW_HANDLE_BASE 0x80000000U
#define RNB_NO_TEXTURE 0xffffffffU
typedef uint32_t rnb_id_t;
typedef int rnb_bool_t;
typedef int rnb_enum_t;
typedef struct { float sow, tow, oow; } rnb_uv_t;
typedef struct {
    float x, y, r, g, b, a, ooz, oow;
    rnb_uv_t tmuvtx[RNB_MAX_TMU];
} rnb_vertex_t;
typedef struct { uint32_t data[256]; } rnb_palette_t;
typedef struct {
    int smallLod, largeLod, aspectRatio, format;
    void *data;
} rnb_texture_info_t;
typedef struct {
    int valid, tmu, format, lod_min, lod_max, aspect_ratio;
} rnb_managed_texture_info_t;
typedef struct {
    int nTexelfx;
    struct { int tmuRev, tmuRam; } tmuConfig[RNB_MAX_TMU];
} rnb_board_profile_t;
typedef struct {
    int num_sst;
    struct {
        int type;
        struct { rnb_board_profile_t VoodooConfig; } sstBoard;
    } SSTs[1];
} rnb_hardware_t;
typedef struct { uint32_t size, strideInBytes; void *lfbPtr; } rnb_lfb_t;

enum { RNB_FALSE = 0, RNB_TRUE = 1, RNB_TMU0 = 0, RNB_TMU1 = 1 };
/* Aspect index increases from 8:1 through 1:1 to 1:8. LOD is log2(256/side). */
enum { RNB_ASPECT_8x1, RNB_ASPECT_4x1, RNB_ASPECT_2x1, RNB_ASPECT_1x1,
       RNB_ASPECT_1x2, RNB_ASPECT_1x4, RNB_ASPECT_1x8 };
enum { RNB_LOD_256, RNB_LOD_128, RNB_LOD_64, RNB_LOD_32, RNB_LOD_16,
       RNB_LOD_8, RNB_LOD_4, RNB_LOD_2, RNB_LOD_1 };
/* Device texture-format numbers, not a copied API format table. */
enum { RNB_TEXFMT_INTENSITY_8 = 3, RNB_TEXFMT_P_8 = 5,
       RNB_TEXFMT_RGB_565 = 10, RNB_TEXFMT_ARGB_1555 = 11, RNB_TEXFMT_AP_88 = 14 };
enum { RNB_CMP_EQUAL = 2, RNB_CMP_GEQUAL = 6, RNB_CMP_GREATER = 4, RNB_CMP_ALWAYS = 7 };
enum { RNB_BLEND_ZERO, RNB_BLEND_SRC_ALPHA, RNB_BLEND_DST_COLOR,
       RNB_BLEND_ONE = 4, RNB_BLEND_ONE_MINUS_SRC_ALPHA = 5 };
enum { RNB_COMBINE_FUNCTION_ZERO, RNB_COMBINE_FUNCTION_LOCAL, RNB_COMBINE_FUNCTION_SCALE_OTHER };
enum { RNB_COMBINE_FACTOR_NONE, RNB_COMBINE_FACTOR_ONE, RNB_COMBINE_FACTOR_LOCAL };
enum { RNB_COMBINE_LOCAL_NONE, RNB_COMBINE_LOCAL_ITERATED };
enum { RNB_COMBINE_OTHER_NONE, RNB_COMBINE_OTHER_TEXTURE };
enum { RNB_TEXTURECOMBINE_DECAL, RNB_TEXTURECOMBINE_OTHER };
enum { RNB_MIPMAP_DISABLE, RNB_MIPMAP_NEAREST, RNB_MIPMAP_NEAREST_DITHER };
#define RNB_FOG_ENTRIES 64
enum { RNB_FOG_DISABLE, RNB_FOG_TABLE };
enum { RNB_TEXTURECLAMP_WRAP, RNB_TEXTURECLAMP_CLAMP };
enum { RNB_TEXTUREFILTER_POINT_SAMPLED, RNB_TEXTUREFILTER_BILINEAR };
enum { RNB_CHROMAKEY_DISABLE, RNB_CHROMAKEY_ENABLE };
enum { RNB_LFB_READ_ONLY, RNB_LFB_WRITE_ONLY };
enum { RNB_BUFFER_BACKBUFFER = 1, RNB_LFBWRITEMODE_565 = 0, RNB_LFBWRITEMODE_ANY = 1 };
enum { RNB_COLORFORMAT_ARGB, RNB_ORIGIN_UPPER_LEFT, RNB_CULL_DISABLE,
       RNB_DEPTHBUFFER_ZBUFFER = 1, RNB_SSTTYPE_VOODOO = 0,
       RNB_RESOLUTION_640x480 = 0, RNB_REFRESH_60Hz = 0,
       RNB_TEXTABLE_PALETTE = 0, RNB_HINT_STWHINT = 0,
       RNB_HINT_ALLOW_MIPMAP_DITHER = 3,
       RNB_STWHINT_ST_DIFF_TMU1 = 1, RNB_MIPMAPLEVELMASK_BOTH = 3 };

/* One context, persistent process-lifetime mapping, no implicit software draw.
 * Mutating failures are sticky until cleanup; the frame adapter must inspect
 * LastError before accepting/presenting a frame and before releasing ownership.
 * A failed cleanup retains the resources needed by its next retry.
 */
int RNB_LastError(void);
int RNB_PaletteSupported(void);
/* Post-startup TMU identity observation for diagnostics. Observed returns
 * 0/0/0 until a window has opened and observation succeeded. */
int RNB_TMUObserved(void);
uint32_t RNB_ObservedTMUCount(void);
uint32_t RNB_ObservedTMUMiB(void);
int RNB_ObservedTMURev(void);
uint32_t RNB_BoardsFound(void);
/* 1 when the last board query found an unsupported SST-2 (121a:0002) first
 * device and reported clean unavailable; 0 otherwise. */
int RNB_UnsupportedCardSeen(void);
/* Cleanup fence remains admitted after sticky submission errors. */
rnb_bool_t RNB_Drain(void);
/* Same logical reset as TextureReset, with an explicit cleanup result. */
rnb_bool_t RNB_TextureResetChecked(void);
rnb_bool_t RNB_QueryBoards(rnb_hardware_t *hardware);
void RNB_Init(void);
rnb_bool_t RNB_QueryHardware(rnb_hardware_t *hardware);
void RNB_Select(int board);
rnb_bool_t RNB_OpenWindow(uint32_t window, int resolution, int refresh,
    int format, int origin, int colors, int auxiliary);
void RNB_CloseWindow(void);
void RNB_Shutdown(void);
uint32_t RNB_ScreenWidth(void);
uint32_t RNB_ScreenHeight(void);
uint32_t RNB_Status(void);
rnb_bool_t RNB_IsBusy(void);
void RNB_Gamma(float gamma);
/* Fog state applies to subsequent 3D draws. The table is 64 blend factors in
 * [0,1] indexed by the hardware's normalized W; the color is RGB24. */
void RNB_FogMode(int mode);
void RNB_FogColor(uint32_t rgb);
void RNB_FogTable(const float table[RNB_FOG_ENTRIES]);
void RNB_Clear(uint32_t rgb, uint32_t alpha, uint32_t depth);
void RNB_Swap(int interval);
void RNB_DrawTriangle(const rnb_vertex_t *a, const rnb_vertex_t *b, const rnb_vertex_t *c);
/* Submit a base pass and its dependent second pass (one-TMU lightmap
 * multiply) as one bounded register burst when both fit. switch_pass runs
 * between the two builds and must only change recorded sampler/combine
 * state, never emit device IO. FIFO order, per-pass shadow dedup and trace
 * records match two separate RNB_DrawTriangle calls; an oversized pair
 * falls back to two independent bursts. */
void RNB_DrawTrianglePaired(const rnb_vertex_t *a, const rnb_vertex_t *b,
        const rnb_vertex_t *c, void (*switch_pass)(void *), void *context,
        const rnb_vertex_t *a2, const rnb_vertex_t *b2, const rnb_vertex_t *c2);
void RNB_AlphaBlend(int source_rgb, int destination_rgb, int source_alpha, int destination_alpha);
void RNB_AlphaCombine(int function, int factor, int local, int other, int invert);
void RNB_ColorCombine(int function, int factor, int local, int other, int invert);
void RNB_AlphaControlsLighting(int enabled);
void RNB_AlphaTest(int comparison);
void RNB_AlphaReference(uint32_t reference);
void RNB_Chromakey(int enabled);
void RNB_ChromakeyValue(uint32_t rgb);
void RNB_ConstantColor(uint32_t argb);
void RNB_Cull(int mode);
void RNB_DepthComparison(int comparison);
void RNB_DepthMode(int mode);
void RNB_DepthWrite(int enabled);
void RNB_Hint(int hint, uint32_t value);

uint32_t RNB_TextureMinimum(int unit);
uint32_t RNB_TextureMaximum(int unit);
uint32_t RNB_TextureBytes(uint32_t lod_mask, const rnb_texture_info_t *info);
void RNB_TextureSource(int unit, uint32_t address, uint32_t lod_mask,
    const rnb_texture_info_t *info);
void RNB_TextureUpload(int unit, uint32_t address, uint32_t lod_mask,
    const rnb_texture_info_t *info);
void RNB_TextureUploadLevel(int unit, uint32_t address, int lod, int largest_lod,
    int aspect, int format, uint32_t lod_mask, const void *pixels);
void RNB_TextureClamp(int unit, int s, int t);
void RNB_TextureFilter(int unit, int minimum, int maximum);
void RNB_TextureLodBias(int unit, float bias);
void RNB_TextureMipMode(int unit, int mode, int blend);
void RNB_TextureCombine(int unit, int rgb_function, int rgb_factor,
    int alpha_function, int alpha_factor, int invert_rgb, int invert_alpha);
void RNB_TextureCombinePreset(int unit, int preset);
void RNB_PaletteUpload(int unit, int table, const void *palette);
void RNB_PaletteUploadPartial(int unit, int table, const void *palette, int first, int last);
rnb_id_t RNB_TextureAllocate(int unit, uint32_t lod_mask, int width, int height,
    int format, int mip_mode, int smallest_lod, int largest_lod, int aspect,
    int clamp_s, int clamp_t, int minimum_filter, int maximum_filter,
    float lod_bias, int lod_blend);
void RNB_ManagedTextureUpload(rnb_id_t id, const void *pixels, const void *ncc_table);
const rnb_managed_texture_info_t *RNB_TextureInfo(rnb_id_t id);
uint32_t RNB_TextureManagedCount(void);
/* Byte address of a managed reservation; callers must not infer it from
 * RNB_TextureAvailable, whose free-list accounting is not a cursor. */
rnb_bool_t RNB_TextureAddress(rnb_id_t id, uint32_t *address);
/* Frees a managed reservation for reuse. The caller must have drained GPU
 * work referencing the texture first; the id is invalidated. */
rnb_bool_t RNB_TextureFree(rnb_id_t id);
uint32_t RNB_TextureAvailable(int unit);
void RNB_TextureReset(void);
void RNB_ManagedTextureSource(rnb_id_t id);
rnb_bool_t RNB_LfbLock(int access, int buffer, int format, int origin, int pipeline, rnb_lfb_t *lock);
rnb_bool_t RNB_LfbUnlock(int access, int buffer);

#endif
