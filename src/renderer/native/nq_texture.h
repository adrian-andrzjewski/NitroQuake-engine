/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned CPU texture preparation. No device access or vendor ABI.
 */
#ifndef NQ_TEXTURE_H
#define NQ_TEXTURE_H
#include <stdint.h>

#define NQ_TEX_MAX_LEVELS 9U
#define NQ_TEX_MAX_DIMENSION 256U
typedef enum { NQ_TEX_OK, NQ_TEX_INVALID, NQ_TEX_CAPACITY, NQ_TEX_OVERLAP } nq_tex_result_t;
typedef enum { NQ_TEX_INDEX8, NQ_TEX_RGB565, NQ_TEX_ARGB1555, NQ_TEX_I8 } nq_tex_format_t;
typedef struct { uint32_t width, height, offset, bytes; } nq_tex_level_t;
typedef struct {
    nq_tex_format_t format;
    uint32_t count, bytes;
    nq_tex_level_t levels[NQ_TEX_MAX_LEVELS];
} nq_tex_plan_t;

/* Canonical HOST payload, tightly packed rows and consecutive mip levels.
 * Explicit level count must be available: no mip generation/resampling.
 * Power-of-two dimensions 1..256, aspect <=8:1; each dimension halves to a
 * minimum of 1. Reject incompatible resources rather than distort their UVs.
 * count/bytes are zero on failure; other output fields are undefined then.
 * bytes/offsets are NOT TMU allocation sizes, addresses, bank layout or LOD
 * register values. Physical upload/padding is a separately qualified layer.
 */
nq_tex_result_t NQ_TexturePlan(uint32_t width, uint32_t height, uint32_t levels,
    nq_tex_format_t format, nq_tex_plan_t *output);

typedef struct { uint8_t rgb[256][3]; } nq_tex_palette_t;
typedef struct { uint8_t index[256]; } nq_tex_translation_t;
typedef struct {
    nq_tex_format_t format;
    int transparent_index;
    uint16_t texel[256];
} nq_tex_table_t;
typedef struct {
    const uint8_t *pixels;
    uint32_t stride, capacity;
} nq_tex_source_t;

/* Prepare once per base palette/translation/coverage choice, then reuse.
 * INDEX8 preserves/remaps indices without needing a palette. RGB565/ARGB1555
 * need a 256-entry RGB palette and truncate low channel bits. Translation is
 * optional (identity). I8 preserves raw intensity bytes and accepts neither
 * a palette nor a translation. transparent_index is -1 (opaque), or 0..255 for ARGB1555
 * only; coverage uses the ORIGINAL index before translation. Masked texels
 * become transparent black. No lighting, gamma or transient palette shift.
 * Output must not overlap read inputs. A failed call leaves it unchanged.
 */
nq_tex_result_t NQ_TextureBuildTable(nq_tex_format_t format,
    const nq_tex_palette_t *palette, const nq_tex_translation_t *translation,
    int transparent_index, nq_tex_table_t *output);

/* Build a fullbright overlay table. ARGB1555 stores translated opaque colors
 * for 224..255 and transparent black elsewhere. INDEX8 stores original source
 * indices 224..255 and zero elsewhere for a P8 palette/chromakey path. In both
 * formats classification precedes translation; transparent_index is omitted. */
nq_tex_result_t NQ_TextureBuildFullbrightTable(
    nq_tex_format_t format,
    const nq_tex_palette_t *palette, const nq_tex_translation_t *translation,
    int transparent_index, nq_tex_table_t *output);

/* Convert exactly the supplied levels to the plan's canonical host payload.
 * Each source is indexed, with stride >= level width and capacity through the
 * last read byte. Plan/table must match; all levels, spans, capacities and
 * overlap with pixels/metadata are checked before writing any output byte.
 * Caller provides at least plan.count source descriptors and valid objects
 * backing all declared spans. Output must be disjoint from every read span.
 * Padding bytes in the input and bytes after plan.bytes in output are untouched.
 * No allocation, generated mips, resampling, GPU upload or format detection.
 */
nq_tex_result_t NQ_TextureConvert(const nq_tex_plan_t *plan,
    const nq_tex_source_t *sources, const nq_tex_table_t *table,
    uint8_t *output, uint32_t capacity);
#endif
