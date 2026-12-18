/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned frame-provider discovery and device lifetime. No external Glide calls.
 * The operating bank is the declared 1-TMU/2 MiB profile until post-startup
 * TMU identity observation succeeds; detected capacity below the 2 MiB TMU0
 * download window then sizes the bank, larger capacities stay clamped to it.
 */
#include "r_native_sst_device.h"
#include "r_native_sst_backend.h"
#include "r_native_sst_resources.h"
#include "r_native_sst_raster.h"
#include "r_native_sst_services.h"
#include "native/nq_sst_identity.h"

static rnb_device_t context = {
    .transport = { .mapping_policy = NQ_SST_DOS_PROCESS_MAPPING,
                   .aperture = NQ_SST_DOS_GRAPHICS_APERTURE }
};

rnb_device_t *RNB_DeviceContext(void) { return &context; }
int RNB_LastError(void) { return context.error; }
int RNB_PaletteSupported(void) { return 0; }
int RNB_TMUObserved(void) { return context.tmu_observed; }
uint32_t RNB_ObservedTMUCount(void) { return context.observed_tmu_count; }
uint32_t RNB_ObservedTMUMiB(void) { return context.observed_tmu_mib; }
int RNB_ObservedTMURev(void) { return (int)context.observed_tmu_rev; }
uint32_t RNB_BoardsFound(void) { return context.boards_found; }
int RNB_UnsupportedCardSeen(void) { return context.unsupported_card_seen; }

int RNB_DeviceWriteRasterPacket(const nq_sst_dos_mmio_write_t *writes, uint32_t count)
{
    return NQ_SST_DOS_WriteMMIOPacket32(&context.transport, writes, count) == NQ_SST_DOS_OK;
}

rnb_bool_t RNB_Drain(void)
{
    nq_sst_result_t result;
    RNB_RasterInvalidate();
    if (!context.gpu.owns_control && !context.tmu.owns_tmu) return 1;
    if (context.transport.state != NQ_SST_DOS_OPEN)
        return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    /* Cleanup must observe real device status after submission quarantine;
     * the public status query intentionally returns busy for sticky errors. */
    result = NQ_SST_Drain(&context.transport.io, NQ_SST_DEFAULT_READ_BUDGET, 0);
    return result == NQ_SST_OK ? 1 : RNB_DeviceFail(result);
}

int RNB_DeviceFail(int error)
{
    RNB_RasterInvalidate();
    if (!context.error) context.error = error ? error : NQ_SST_STATE_ERROR;
    context.gpu.depth_ready = 0;
    context.gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    if (context.gpu.owns_control) context.gpu.state = NQ_SST_FAULT;
    return 0;
}

int RNB_DeviceRequireMode(void)
{
    if (context.error) return 0;
    if (context.lfb_locked) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    if (!context.initialized || !context.window_open ||
        context.transport.state != NQ_SST_DOS_OPEN ||
        context.gpu.state != NQ_SST_MODE_READY || !NQ_SST_TMU_Ready(&context.tmu))
        return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    return 1;
}

static void profile(rnb_hardware_t *hardware)
{
    rnb_hardware_t observed = {0};
    observed.num_sst = 1;
    observed.SSTs[0].type = RNB_SSTTYPE_VOODOO;
    /* The owned backend operates TMU0 only, even when observation sees a
     * second TMU; the detected count stays available via RNB_ObservedTMUCount
     * instead of routing the frontend into unsupported TMU1 paths. */
    observed.SSTs[0].sstBoard.VoodooConfig.nTexelfx = 1;
    /* Revision/capacity come from post-startup observation when available.
     * Before any window opens (or when observation is UNOBSERVED) the
     * declared fallback is rev -1 / 2 MiB, never inferred from PCI. */
    observed.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRev =
        context.tmu_observed ? (int)context.observed_tmu_rev : -1;
    observed.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam =
        context.bank_bytes ? (int)(context.bank_bytes >> 20) : 2;
    *hardware = observed;
}

rnb_bool_t RNB_QueryBoards(rnb_hardware_t *hardware)
{
    nq_sst_dos_pci_t observed;
    nq_sst_dos_result_t result;
    context.unsupported_card_seen = 0;
    if (context.error) return 0;
    if (!hardware) return RNB_DeviceFail(NQ_SST_INVALID);
    result = NQ_SST_DOS_Probe(&observed);
    if (result == NQ_SST_DOS_NO_CARD) return 0;
    /* SST-2 first board: explicitly unsupported, but clean unavailable
     * like no card (no sticky error) so the engine falls back to software. */
    if (result == NQ_SST_DOS_UNSUPPORTED_CARD) {
        context.unsupported_card_seen = 1;
        return 0;
    }
    if (result != NQ_SST_DOS_OK) return RNB_DeviceFail(0x100 + result);
    if ((observed.revision_class & 0xffU) != 2U)
        return RNB_DeviceFail(NQ_SST_UNSUPPORTED);
    context.boards_found = observed.boards_found;
    profile(hardware);
    return 1;
}

void RNB_Init(void)
{
    nq_sst_dos_result_t result;
    if (context.error || context.initialized) return;
    /* Retain ownership even when Open fails after an effect/failed release. */
    context.initialized = 1;
    result = NQ_SST_DOS_Open(&context.transport);
    if (result != NQ_SST_DOS_OK) RNB_DeviceFail(0x100 + result);
}

rnb_bool_t RNB_QueryHardware(rnb_hardware_t *hardware)
{
    nq_sst_tmu_config_t config;
    nq_sst_result_t result;
    if (context.error) return 0;
    if (!hardware) return RNB_DeviceFail(NQ_SST_INVALID);
    if (!context.initialized || context.transport.state != NQ_SST_DOS_OPEN)
        return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    result = NQ_SST_TMU_ConfigDefault(&config);
    if (result == NQ_SST_OK)
        result = NQ_SST_TMU_ValidateProfile(&context.transport.io, &config);
    if (result != NQ_SST_OK) return RNB_DeviceFail(result);
    profile(hardware);
    return 1;
}

void RNB_Select(int board)
{
    if (context.error) return;
    if (!context.initialized || board != 0) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    context.selected = 1;
}

/* Best-effort post-startup identity observation. Any failure leaves the
 * declared profile in force; observation never faults a working startup. */
static void observe_tmu(void)
{
    nq_sst_identity_io_t io;
    nq_sst_identity_result_t out;
    context.bank_bytes = 0x200000U;
    context.tmu_observed = 0;
    context.observed_tmu_count = 0;
    context.observed_tmu_mib = 0;
    context.observed_tmu_rev = 0;
    NQ_SST_DOS_IdentityIO(&context.transport, &io);
    if (NQ_SST_ObserveTMU(&io, &context.tmu, &out) != NQ_SST_OK) return;
    if (out.state == NQ_SST_ID_UNOBSERVED) return;
    context.tmu_observed = 1;
    context.observed_tmu_count = out.tmu_count;
    context.observed_tmu_mib = out.tmu_bytes;
    context.observed_tmu_rev = out.tmu_revision;
    if (out.tmu_bytes == 1U) context.bank_bytes = 0x100000U;
}

rnb_bool_t RNB_OpenWindow(uint32_t window, int resolution, int refresh,
    int format, int origin, int colors, int auxiliary)
{
    nq_sst_tmu_config_t config;
    nq_sst_result_t result;
    if (context.error) return 0;
    if (window || resolution != RNB_RESOLUTION_640x480 || refresh != RNB_REFRESH_60Hz ||
        format != RNB_COLORFORMAT_ARGB || origin != RNB_ORIGIN_UPPER_LEFT ||
        colors != 2 || auxiliary != 1) return RNB_DeviceFail(NQ_SST_UNSUPPORTED);
    if (!context.initialized || !context.selected || context.window_open ||
        context.transport.state != NQ_SST_DOS_OPEN || context.gpu.owns_control || context.tmu.owns_tmu)
        return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    context.gpu = (nq_sst_device_t){0};
    context.tmu = (nq_sst_tmu_t){0};
    context.bank_bytes = 0;
    context.observed_tmu_count = 0;
    context.observed_tmu_mib = 0;
    context.observed_tmu_rev = 0;
    context.tmu_observed = 0;
    result = NQ_SST_ControlInit(&context.gpu, &context.transport.io, NQ_SST_DEFAULT_READ_BUDGET);
    if (result == NQ_SST_OK) result = NQ_SST_TMU_ConfigDefault(&config);
    if (result == NQ_SST_OK)
        result = NQ_SST_TMU_Startup(&context.tmu, &context.gpu, &config, NQ_SST_DEFAULT_READ_BUDGET);
    if (result == NQ_SST_OK) result = NQ_SST_Mode640(&context.gpu);
    if (result == NQ_SST_OK) result = NQ_SST_SelectDrawBuffer(&context.gpu, NQ_SST_BUFFER_BACK);
    if (result == NQ_SST_OK) observe_tmu();
    if (result != NQ_SST_OK) return RNB_DeviceFail(result);
    if (!RNB_ResourcesBegin()) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    RNB_RasterBegin();
    RNB_ServicesBegin();
    context.window_open = 1;
    return 1;
}

void RNB_CloseWindow(void)
{
    nq_sst_result_t result;
    /* Cleanup is admitted after sticky errors, including partial startup.
     * Release lower layers only after their dependents have actually stopped. */
    if (!RNB_ServicesRelease()) return;
    if (context.tmu.owns_tmu) {
        result = NQ_SST_TMU_Shutdown(&context.tmu);
        if (result != NQ_SST_OK) { RNB_DeviceFail(result); return; }
    }
    if (context.gpu.owns_control) {
        result = NQ_SST_ControlShutdown(&context.gpu);
        if (result != NQ_SST_OK) { RNB_DeviceFail(result); return; }
    }
    context.window_open = 0;
    context.selected = 0;
    context.bank_bytes = 0;
    context.observed_tmu_count = 0;
    context.observed_tmu_mib = 0;
    context.observed_tmu_rev = 0;
    context.tmu_observed = 0;
    RNB_ResourcesRetire();
}

void RNB_Shutdown(void)
{
    nq_sst_dos_result_t result;
    RNB_CloseWindow();
    if (context.tmu.owns_tmu || context.gpu.owns_control) return;
    result = NQ_SST_DOS_Close(&context.transport);
    if (result != NQ_SST_DOS_OK) { RNB_DeviceFail(0x100 + result); return; }
    context.initialized = 0;
    context.error = 0;
    context.unsupported_card_seen = 0;
}

uint32_t RNB_ScreenWidth(void) { return RNB_DeviceRequireMode() ? 640U : 0U; }
uint32_t RNB_ScreenHeight(void) { return RNB_DeviceRequireMode() ? 480U : 0U; }

uint32_t RNB_Status(void)
{
    uint32_t status;
    /* Failure must not look idle to the frontend's bounded drain waiter. */
    if (!RNB_DeviceRequireMode()) return 0x380U;
    if (context.transport.io.read32(context.transport.io.context, 0, &status)) {
        RNB_DeviceFail(NQ_SST_IO_ERROR);
        return 0x380U;
    }
    return status;
}

rnb_bool_t RNB_IsBusy(void) { return (RNB_Status() & 0x380U) != 0U; }
