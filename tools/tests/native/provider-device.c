/* SPDX-License-Identifier: GPL-2.0-or-later
 * Provider ownership tests against modeled lower-layer result contracts.
 * Real control/TMU/transport behavior has separate fixtures and DOS runs.
 */
#include "renderer/r_native_sst_device.h"
#include "renderer/r_native_sst_backend.h"
#include "renderer/r_native_sst_resources.h"
#include "renderer/r_native_sst_raster.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "renderer/native/nq_sst_identity.h"

static unsigned calls, fail_at, fail_from, after_effect, no_card, unsupported_card, revision = 2;
static unsigned fake_identity_mib;
static char events[64];

static int step(char event)
{
    assert(calls < sizeof(events));
    events[calls++] = event;
    return calls == fail_at || (fail_from && calls >= fail_from);
}

static void reset(void)
{
    RNB_Shutdown();
    assert(!RNB_LastError());
    calls = fail_at = fail_from = after_effect = no_card = unsupported_card = fake_identity_mib = 0;
    revision = 2;
    memset(events, 0, sizeof(events));
}

static int read32(void *ctx, uint32_t offset, uint32_t *value)
{
    assert(ctx == &RNB_DeviceContext()->transport && offset == 0);
    if (step('S')) return -1;
    *value = 63U;
    return 0;
}

int RNB_ResourcesBegin(void) { return !step('R'); }
void RNB_RasterBegin(void) { }
void RNB_RasterInvalidate(void) { }
void RNB_ServicesBegin(void) { }
int RNB_ServicesRelease(void) { return 1; }
void RNB_ResourcesRetire(void) { }
nq_sst_result_t NQ_SST_Drain(const nq_sst_io_t *io, uint32_t budget, uint32_t *reads)
{
    (void)reads;
    assert(io == &RNB_DeviceContext()->transport.io && budget == NQ_SST_DEFAULT_READ_BUDGET);
    return step('F') ? NQ_SST_IO_ERROR : NQ_SST_OK;
}

nq_sst_dos_result_t NQ_SST_DOS_Probe(nq_sst_dos_pci_t *out)
{
    if (step('P')) return NQ_SST_DOS_PCI_ERROR;
    if (no_card) return NQ_SST_DOS_NO_CARD;
    if (unsupported_card) return NQ_SST_DOS_UNSUPPORTED_CARD;
    *out = (nq_sst_dos_pci_t){0};
    out->boards_found = 1;
    out->revision_class = revision;
    return NQ_SST_DOS_OK;
}
nq_sst_dos_result_t NQ_SST_DOS_Open(nq_sst_dos_t *d)
{
    int failed = step('O');
    assert(d->mapping_policy == NQ_SST_DOS_PROCESS_MAPPING &&
           d->aperture == NQ_SST_DOS_GRAPHICS_APERTURE && !d->selector);
    if (!failed || after_effect) {
        d->mapped = 1; d->selector = 7; d->command_changed = 1;
        d->state = NQ_SST_DOS_OPEN;
        d->io.context = d; d->io.read32 = read32;
    }
    if (failed) { d->state = NQ_SST_DOS_FAULT; return NQ_SST_DOS_MAPPING_ERROR; }
    return NQ_SST_DOS_OK;
}
nq_sst_dos_result_t NQ_SST_DOS_Close(nq_sst_dos_t *d)
{
    assert(!RNB_DeviceContext()->gpu.owns_control && !RNB_DeviceContext()->tmu.owns_tmu);
    if (step('x')) { d->state = NQ_SST_DOS_FAULT; return NQ_SST_DOS_SELECTOR_ERROR; }
    d->selector = d->command_changed = 0;
    d->state = d->mapped ? NQ_SST_DOS_PARKED : NQ_SST_DOS_CLOSED;
    return NQ_SST_DOS_OK;
}
nq_sst_dos_result_t NQ_SST_DOS_WriteMMIOPacket32(nq_sst_dos_t *d,
        const nq_sst_dos_mmio_write_t *writes, uint32_t count)
{
    assert(d == &RNB_DeviceContext()->transport);
    assert(writes || count == 0U);
    return NQ_SST_DOS_OK;
}
nq_sst_result_t NQ_SST_TMU_ConfigDefault(nq_sst_tmu_config_t *c)
{
    if (step('D')) return NQ_SST_UNSUPPORTED;
    *c = (nq_sst_tmu_config_t){0};
    return NQ_SST_OK;
}
nq_sst_result_t NQ_SST_TMU_ValidateProfile(const nq_sst_io_t *io, const nq_sst_tmu_config_t *c)
{
    (void)c;
    assert(io == &RNB_DeviceContext()->transport.io);
    return step('V') ? NQ_SST_UNSUPPORTED : NQ_SST_OK;
}
nq_sst_result_t NQ_SST_ControlInit(nq_sst_device_t *d, const nq_sst_io_t *io, uint32_t budget)
{
    int failed = step('C');
    assert(!d->owns_control && budget == NQ_SST_DEFAULT_READ_BUDGET);
    if (!failed || after_effect) {
        d->io = *io; d->read_budget = budget; d->owns_control = 1;
        d->state = NQ_SST_CONTROL_READY;
    }
    return failed ? NQ_SST_IO_ERROR : NQ_SST_OK;
}
nq_sst_result_t NQ_SST_TMU_Startup(nq_sst_tmu_t *t, nq_sst_device_t *d,
    const nq_sst_tmu_config_t *c, uint32_t budget)
{
    int failed = step('T');
    (void)c;
    assert(d->owns_control && !t->owns_tmu && budget == NQ_SST_DEFAULT_READ_BUDGET);
    if (!failed || after_effect) {
        t->device = d; t->owns_tmu = t->ready = 1; d->tmu_link_owned = 1;
    }
    return failed ? NQ_SST_IO_ERROR : NQ_SST_OK;
}
int NQ_SST_TMU_Ready(const nq_sst_tmu_t *t)
{
    return t->owns_tmu && t->ready && t->device->owns_control && t->device->tmu_link_owned;
}
nq_sst_result_t NQ_SST_Mode640(nq_sst_device_t *d)
{
    assert(d->owns_control && RNB_DeviceContext()->tmu.owns_tmu);
    if (step('M')) { d->state = NQ_SST_FAULT; return NQ_SST_IO_ERROR; }
    d->state = NQ_SST_MODE_READY;
    return NQ_SST_OK;
}
nq_sst_result_t NQ_SST_SelectDrawBuffer(nq_sst_device_t *d, nq_sst_buffer_t buffer)
{
    assert(d->state == NQ_SST_MODE_READY && buffer == NQ_SST_BUFFER_BACK);
    if (step('B')) return NQ_SST_IO_ERROR;
    d->draw_buffer = buffer;
    return NQ_SST_OK;
}
nq_sst_result_t NQ_SST_TMU_Shutdown(nq_sst_tmu_t *t)
{
    assert(t->owns_tmu && t->device->owns_control);
    if (step('t')) return NQ_SST_IO_ERROR;
    t->owns_tmu = t->ready = 0; t->device->tmu_link_owned = 0;
    return NQ_SST_OK;
}
nq_sst_result_t NQ_SST_ControlShutdown(nq_sst_device_t *d)
{
    assert(d->owns_control && !RNB_DeviceContext()->tmu.owns_tmu);
    if (step('c')) return NQ_SST_IO_ERROR;
    d->owns_control = 0; d->state = NQ_SST_CLOSED;
    return NQ_SST_OK;
}

static int identity_write(void *ctx, uint32_t offset, uint32_t value)
{
    (void)ctx; (void)offset; (void)value;
    return 0;
}
static int identity_delay(void *ctx, uint32_t microseconds)
{
    (void)ctx; (void)microseconds;
    return 0;
}
static int identity_drain(void *ctx)
{
    (void)ctx;
    return 0;
}
void NQ_SST_DOS_IdentityIO(nq_sst_dos_t *dos, nq_sst_identity_io_t *io)
{
    assert(dos == &RNB_DeviceContext()->transport && io);
    memset(io, 0, sizeof(*io));
    io->context = dos;
    io->mmio_read = read32;
    io->mmio_write = identity_write;
    io->lfb_read = read32;
    io->lfb_write = identity_write;
    io->tmu_write = identity_write;
    io->delay_us = identity_delay;
    io->drain = identity_drain;
}
nq_sst_result_t NQ_SST_ObserveTMU(const nq_sst_identity_io_t *io,
                                  const nq_sst_tmu_t *t,
                                  nq_sst_identity_result_t *out)
{
    assert(io && t && out);
    memset(out, 0, sizeof(*out));
    if (!fake_identity_mib) {
        out->state = NQ_SST_ID_UNOBSERVED;
        return NQ_SST_OK;
    }
    out->state = fake_identity_mib == 2U ? NQ_SST_ID_OBSERVED_SUPPORTED
                                         : NQ_SST_ID_OBSERVED_UNSUPPORTED;
    out->tmu_revision = 1;
    out->tmu_count = 1;
    out->tmu_bytes = fake_identity_mib;
    return NQ_SST_OK;
}

#include "frame-stop-fixture.h"

static int start(void)
{
    rnb_hardware_t hardware;
    if (!RNB_QueryBoards(&hardware)) return 0;
    assert(hardware.num_sst == 1 && hardware.SSTs[0].sstBoard.VoodooConfig.nTexelfx == 1 &&
           hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam == 2 &&
           hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRev == -1);
    RNB_Init();
    if (!RNB_QueryHardware(&hardware)) return 0;
    RNB_Select(0);
    return RNB_OpenWindow(0, RNB_RESOLUTION_640x480, RNB_REFRESH_60Hz,
                          RNB_COLORFORMAT_ARGB, RNB_ORIGIN_UPPER_LEFT, 2, 1);
}

static void stopped(void)
{
    rnb_device_t *d = RNB_DeviceContext();
    assert(!d->initialized && !d->window_open && !d->selected && !d->error &&
           !d->gpu.owns_control && !d->tmu.owns_tmu && !d->transport.selector &&
           !d->transport.command_changed);
}

static void quarantined(void)
{
    rnb_hardware_t hardware;
    unsigned first = calls;
    int error = RNB_LastError();
    assert(error);
    RNB_Init(); RNB_Select(0);
    assert(!RNB_QueryBoards(&hardware) && !RNB_QueryHardware(&hardware));
    assert(!RNB_OpenWindow(0, 0, 0, 0, 0, 2, 1));
    assert(!RNB_ScreenWidth() && !RNB_ScreenHeight() && RNB_IsBusy());
    assert(!RNB_DeviceRequireMode() && calls == first && RNB_LastError() == error);
}

int main(void)
{
    unsigned count, i, after, phase;
    rnb_device_t *d = RNB_DeviceContext();
    reset(); assert(start()); count = calls;
    assert(count == 10 && !memcmp(events, "PODVCDTMBR", count));
    assert(RNB_ScreenWidth() == 640 && RNB_ScreenHeight() == 480 && !RNB_IsBusy());
    RNB_Shutdown(); stopped();
    assert(!memcmp(events + count + 1U, "tcx", 3));
    for (after = 0; after < 2; ++after) for (i = 1; i <= count; ++i) {
        reset(); fail_at = i; after_effect = after;
        assert(!start() && calls == i);
        quarantined(); fail_at = 0;
        RNB_Shutdown(); stopped();
        assert(start()); RNB_Shutdown(); stopped();
    }
    for (phase = 1; phase <= 3; ++phase) {
        reset(); assert(start()); fail_at = calls + phase;
        RNB_Shutdown(); assert(RNB_LastError() && d->initialized);
        if (phase == 1) assert(d->tmu.owns_tmu && d->gpu.owns_control && d->transport.selector);
        if (phase == 2) assert(!d->tmu.owns_tmu && d->gpu.owns_control && d->transport.selector);
        if (phase == 3) assert(!d->tmu.owns_tmu && !d->gpu.owns_control && d->transport.selector);
        quarantined(); fail_at = 0; RNB_Shutdown(); stopped();
    }
    reset(); assert(start());
    fail_at = calls + 1; assert(RNB_Status() == 0x380 && RNB_LastError() == NQ_SST_IO_ERROR);
    quarantined(); fail_at = 0; RNB_Shutdown(); stopped();
    reset(); assert(start()); RNB_DeviceFail(NQ_SST_TIMEOUT);
    { unsigned before = calls;
      assert(RNB_Drain() && calls == before + 1U && RNB_LastError() == NQ_SST_TIMEOUT); }
    fail_at = calls + 1; RNB_Shutdown();
    assert(RNB_LastError() == NQ_SST_TIMEOUT && d->tmu.owns_tmu);
    fail_at = 0; RNB_Shutdown(); stopped();
    reset(); no_card = 1;
    { rnb_hardware_t hardware, before; rnb_device_t saved = *d;
      memset(&before, 0x39, sizeof(before)); hardware = before;
      assert(!RNB_QueryBoards(&hardware) && !RNB_LastError() && calls == 1);
      assert(!memcmp(&hardware, &before, sizeof(before)) && !memcmp(d, &saved, sizeof(saved))); }
    reset(); unsupported_card = 1;
    { rnb_hardware_t hardware, before;
      memset(&before, 0x39, sizeof(before)); hardware = before;
      assert(!RNB_QueryBoards(&hardware) && !RNB_LastError() && calls == 1 &&
             RNB_UnsupportedCardSeen());
      assert(!memcmp(&hardware, &before, sizeof(before)));
      RNB_Shutdown();
      assert(!RNB_UnsupportedCardSeen() && !RNB_LastError()); }
    reset(); revision = 1;
    { rnb_hardware_t hardware; assert(!RNB_QueryBoards(&hardware) && RNB_LastError() == NQ_SST_UNSUPPORTED); }
    quarantined(); RNB_Shutdown(); stopped();
    reset(); fake_identity_mib = 1; assert(start());
    { rnb_hardware_t hardware;
      assert(RNB_QueryHardware(&hardware));
      assert(hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam == 1 &&
             hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRev == 1 &&
             RNB_TMUObserved() && RNB_ObservedTMUCount() == 1 &&
             RNB_ObservedTMUMiB() == 1 && RNB_ObservedTMURev() == 1); }
    RNB_Shutdown(); stopped();
    reset(); fake_identity_mib = 4; assert(start());
    { rnb_hardware_t hardware;
      assert(RNB_QueryHardware(&hardware));
      assert(hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam == 2 &&
             hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRev == 1 &&
             RNB_TMUObserved() && RNB_ObservedTMUMiB() == 4); }
    RNB_Shutdown(); stopped();
    reset(); assert(start());
    { rnb_hardware_t hardware;
      assert(RNB_QueryHardware(&hardware));
      assert(!RNB_TMUObserved() &&
             hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRam == 2 &&
             hardware.SSTs[0].sstBoard.VoodooConfig.tmuConfig[0].tmuRev == -1); }
    RNB_Shutdown(); stopped();
    for (i = 0; i < 7; ++i) {
        rnb_hardware_t hardware;
        unsigned args[7] = {0, RNB_RESOLUTION_640x480, RNB_REFRESH_60Hz,
                            RNB_COLORFORMAT_ARGB, RNB_ORIGIN_UPPER_LEFT, 2, 1}, before;
        reset(); RNB_Init(); assert(RNB_QueryHardware(&hardware)); RNB_Select(0);
        ++args[i]; before = calls;
        assert(!RNB_OpenWindow(args[0], args[1], args[2], args[3], args[4], args[5], args[6]));
        assert(calls == before && RNB_LastError() == NQ_SST_UNSUPPORTED);
        RNB_Shutdown(); stopped();
    }
    for (phase = 1; phase <= 3; ++phase) {
        r_native_frame_owner_t owner = {1,1};
        unsigned invalidations;
        reset(); assert(start()); fail_from = calls + phase;
        invalidations = sampler_invalidations;
        assert(frame_stop_device(&owner) == -1 && owner.glide_initialized && owner.glide_open);
        assert(sampler_invalidations == invalidations && RNB_LastError());
        fail_from = 0;
        assert(!frame_stop_device(&owner) && !owner.glide_initialized && !owner.glide_open);
        assert(sampler_invalidations == invalidations + 1U); stopped();
    }
    { rnb_hardware_t hardware; r_native_frame_owner_t owner = {0,0};
      reset(); fail_at = 1;
      assert(!RNB_QueryBoards(&hardware) && RNB_LastError());
      fail_at = 0; assert(!frame_stop_device(&owner)); stopped(); }
    assert(!RNB_PaletteSupported());
    { unsigned before = calls; assert(RNB_Drain() && calls == before); }
    puts("Owned provider device host PASS: ordered startup, 20 startup faults, three retained cleanup failures/retries, actual frame cleanup retention, sticky-error cleanup drain, no-card and unsupported modes, SST-2 unsupported clean fallback, TMU identity observation");
    return 0;
}
