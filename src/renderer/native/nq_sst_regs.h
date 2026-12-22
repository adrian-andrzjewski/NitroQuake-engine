/* SPDX-License-Identifier: GPL-2.0-only
 * Voodoo1 control subset adapted from Linux include/video/sstfb.h,
 * Copyright (c) 2000,2001 Ghozlane Toumi. Exact original and full license:
 * tools/native-reference/linux/sstfb.h and GPL-2.0. Linux structs/debug/ioctl
 * COLOR1/CLUT offsets additionally follow the SST1 register map, independently
 * transcribed numeric facts. No vendor code/header is imported. Linux
 * interfaces and later-card registers are intentionally not included here.
 */
#ifndef NQ_SST_REGS_H
#define NQ_SST_REGS_H

#define NQ_SST_PCI_INIT_ENABLE 0x40U
#define NQ_SST_INIT_WRITE 1U
#define NQ_SST_FIFO_WRITE 2U
#define NQ_SST_DAC_REMAP 4U
#define NQ_SST_PCI_VCLK_ENABLE 0xc0U
#define NQ_SST_PCI_VCLK_DISABLE 0xe0U
#define NQ_SST_FOGMODE 0x108U
#define NQ_SST_FBZMODE 0x110U
#define NQ_SST_LFBMODE 0x114U
#define NQ_SST_FOGCOLOR 0x12cU
#define NQ_SST_FOGTABLE 0x160U
#define NQ_SST_FOGTABLE_WORDS 32U
#define NQ_SST_FOGTABLE_ENTRIES (NQ_SST_FOGTABLE_WORDS * 2U)
#define NQ_SST_CLIP_LR 0x118U
#define NQ_SST_CLIP_Y 0x11cU
#define NQ_SST_FASTFILL 0x124U
#define NQ_SST_COLOR1 0x148U
#define NQ_SST_BACKPORCH 0x208U
#define NQ_SST_VIDEODIM 0x20cU
#define NQ_SST_HSYNC 0x220U
#define NQ_SST_VSYNC 0x224U
#define NQ_SST_CLUT 0x228U
#define NQ_SST_FBIINIT4 0x200U
#define NQ_SST_FBIINIT0 0x210U
#define NQ_SST_FBIINIT1 0x214U
#define NQ_SST_FBIINIT2 0x218U
#define NQ_SST_FBIINIT3 0x21cU
#define NQ_SST_DAC_DATA 0x22cU
#define NQ_SST_DAC_READ NQ_SST_FBIINIT2
#define NQ_SST_DAC_READ_CMD (1U << 11)
/* ATT/TI indexed PLL channels from the SST-1 DAC register map. These are
 * indexed DAC addresses, not MMIO offsets. */
#define NQ_SST_DAC_INDEX_CC 0x06U
#define NQ_SST_DAC_INDEX_AD0 0x4cU
#define NQ_SST_DAC_INDEX_AD1 0x4dU
#define NQ_SST_DAC_INDEX_AD2 0x4eU
#define NQ_SST_DAC_INDEX_BD0 0x6cU
#define NQ_SST_DAC_INDEX_BD1 0x6dU
#define NQ_SST_DAC_INDEX_BD2 0x6eU
#define NQ_SST_DAC_PLL_P_SHIFT 6U
#define NQ_SST_DAC_PLL_L_SHIFT 4U
#define NQ_SST_DAC_CC_BCLK_SELECT 0x0bU
#define NQ_SST_DAC_CC_ACLK_SELECT 0xb0U
#define NQ_SST_DISABLE_PASSTHROUGH 1U
#define NQ_SST_FBI_RESET 2U
#define NQ_SST_FIFO_RESET 4U
#define NQ_SST_VIDEO_RESET (1U << 8)
#define NQ_SST_VIDEO_BLANK (1U << 12)
#define NQ_SST_DRAM_REFRESH (1U << 22)
/* Conservative PCI access; fixed 50 MHz graphics clock; textures disabled.
 * Video remains reset. These are control defaults, not a rendering mode.
 */
#define NQ_SST_INIT1_DEFAULT (2U | (1U << 3) | (10U << 4) | NQ_SST_VIDEO_RESET | (2U << 20))
#define NQ_SST_INIT2_DEFAULT ((1U << 5) | (1U << 6) | (1U << 7) | (1U << 21) | NQ_SST_DRAM_REFRESH | (0x30U << 23))
#define NQ_SST_INIT3_DEFAULT (1U << 6)
#define NQ_SST_INIT4_DEFAULT 3U

/* TMU0-only init aliases: base 0x31c/0x320 plus chip selector 2<<10.
 * These are write-only TREX registers; selected reads return FBI data.
 * Numeric facts: SST1 specification rev1.61 sections 4/5 (M) and the pinned
 * Glide 2.x SST1 initializer (V). No vendor code or table is imported.
 */
#define NQ_SST_TREX0_INIT0 0xb1cU
#define NQ_SST_TREX0_INIT1 0xb20U

#define NQ_SST_TEX_REFRESH_EN (1U << 0)
#define NQ_SST_TEX_REFRESH_COUNT_SHIFT 1U
#define NQ_SST_TEX_REFRESH_COUNT_MASK (0x1ffU << NQ_SST_TEX_REFRESH_COUNT_SHIFT)
#define NQ_SST_TEX_PAGE_SIZE_SHIFT 10U
#define NQ_SST_TEX_PAGE_SIZE_MASK (3U << NQ_SST_TEX_PAGE_SIZE_SHIFT)
#define NQ_SST_TEX_SECOND_RAS_BIT_SHIFT 12U
#define NQ_SST_TEX_SECOND_RAS_EN (1U << 14)
#define NQ_SST_TEX_MEM_TYPE_SHIFT 15U
#define NQ_SST_TEX_DATA_SIZE_8BIT (1U << 18)
#define NQ_SST_TEX_EXTRA_CAS (1U << 19)
#define NQ_SST_TEX_MEM2 (1U << 20)

#define NQ_SST_TEX_SCANLINE_SLAVE (1U << 0)
#define NQ_SST_TEX_SCANLINE_EN (1U << 1)
#define NQ_SST_TEX_FT_FIFO_SIL_SHIFT 2U
#define NQ_SST_TEX_FT_FIFO_SIL_MASK (0x1fU << NQ_SST_TEX_FT_FIFO_SIL_SHIFT)
#define NQ_SST_TEX_TT_FIFO_SIL_SHIFT 7U
#define NQ_SST_TEX_TT_FIFO_SIL_MASK (0xfU << NQ_SST_TEX_TT_FIFO_SIL_SHIFT)
#define NQ_SST_TEX_TF_CLK_DEL_SHIFT 12U
#define NQ_SST_TEX_TF_CLK_DEL_MASK (0xfU << NQ_SST_TEX_TF_CLK_DEL_SHIFT)
#define NQ_SST_TEX_SEND_CONFIG (1U << 18)
#define NQ_SST_TEX_RESET_FIFO (1U << 19)
#define NQ_SST_TEX_RESET_GRX (1U << 20)
#define NQ_SST_TEX_PALETTE_DEL_SHIFT 21U
#define NQ_SST_TEX_PALETTE_DEL_MASK (3U << NQ_SST_TEX_PALETTE_DEL_SHIFT)
#define NQ_SST_TEX_SEND_CONFIG_SEL_SHIFT 23U
#define NQ_SST_TEX_SEND_CONFIG_SEL_MASK (7U << NQ_SST_TEX_SEND_CONFIG_SEL_SHIFT)

#define NQ_SST_FT_CLK_DEL_SHIFT 13U
#define NQ_SST_FT_CLK_DEL_MASK (0xfU << NQ_SST_FT_CLK_DEL_SHIFT)
#define NQ_SST_TF_FIFO_THRESH_SHIFT 17U
#define NQ_SST_TF_FIFO_THRESH_MASK (0x1fU << NQ_SST_TF_FIFO_THRESH_SHIFT)
#define NQ_SST_TEXTURE_DISABLE (1U << 6)

/* Disjoint FBIINIT3 ownership masks; together with the reserved bit they
 * cover all 32 bits. These are masks, not initialization words. */
#define NQ_SST_FBI3_LINK_OWNER (NQ_SST_TEXTURE_DISABLE | NQ_SST_FT_CLK_DEL_MASK | \
                                NQ_SST_TF_FIFO_THRESH_MASK)
#define NQ_SST_FBI3_MODE_OWNER 0xffc0003fU
#define NQ_SST_FBI3_RO_OBSERVATION 0x00001f00U
#define NQ_SST_FBI3_RESERVED (1U << 7)
#define NQ_SST_FBI_MEM_TYPE_SHIFT 8U

/* Vendor-referenced profile constants (V: pinned Glide 2.x SST1 initializer).
 * These are historically shipped values, not independently proven DRAM
 * timing. Physical refresh qualification remains an open hardware gate. */
#define NQ_SST_TMU_REFRESH_VENDOR 0x20U
#define NQ_SST_TMU_FT_BOOTSTRAP 0x8U
#define NQ_SST_TMU_FT_FINAL 0x5U
#define NQ_SST_TMU_TF_BOOTSTRAP 0xfU
#define NQ_SST_TMU_TF_FINAL 0x5U
#define NQ_SST_TMU_TF_FIFO_THRESH 0x8U
#define NQ_SST_TMU_PALETTE_BOOTSTRAP 3U
#define NQ_SST_TMU_BOOTSTRAP_KHZ 16000U
#define NQ_SST_TMU_FINAL_KHZ 50000U

#endif
