/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned gamma, bounded presentation and direct RGB565 LFB borrow services.
 * Numeric LFB mode facts: SST-1 rev1.61 section 5.20. No vendor ABI/code.
 */
#include "r_native_sst_backend.h"
#include "r_native_sst_device.h"
#include "r_native_sst_raster.h"
#include "r_native_sst_services.h"
#include <float.h>
#include <math.h>

static struct { int active, access; uint32_t saved_mode; void *pointer; } lfb;

void RNB_ServicesBegin(void)
{
    lfb.active = 0;
    RNB_DeviceContext()->lfb_locked = 0;
}

void RNB_Gamma(float gamma)
{
    rnb_device_t *owned = RNB_DeviceContext();
    uint32_t curve[33], i;
    nq_sst_result_t result;
    if (!RNB_DeviceRequireMode()) return;
    if (!(gamma > 0.0f && gamma <= FLT_MAX)) { RNB_DeviceFail(NQ_SST_INVALID); return; }
    for (i = 0; i < 33; ++i) {
        uint32_t input = i == 32 ? 255U : i * 8U;
        uint32_t output = gamma == 1.0f ? input :
            (uint32_t)(255.0 * pow((double)input / 255.0, 1.0 / (double)gamma) + 0.5);
        if (output > 255U) output = 255U;
        curve[i] = output * 0x010101U;
    }
    RNB_RasterInvalidate();
    result = NQ_SST_SetCLUT(&owned->gpu, curve);
    if (result) RNB_DeviceFail(result);
}

void RNB_Swap(int interval)
{
    rnb_device_t *owned = RNB_DeviceContext();
    nq_sst_result_t result;
    if (!RNB_DeviceRequireMode()) return;
    if (interval != 0 && interval != 1) { RNB_DeviceFail(NQ_SST_UNSUPPORTED); return; }
    RNB_RasterInvalidate();
    result = NQ_SST_Present(&owned->gpu, interval, NQ_SST_DEFAULT_READ_BUDGET, 0);
    if (result) RNB_DeviceFail(result);
}

rnb_bool_t RNB_LfbLock(int access, int buffer, int format, int origin, int pipeline, rnb_lfb_t *output)
{
    rnb_device_t *owned = RNB_DeviceContext();
    nq_sst_io_t *io = &owned->transport.io;
    nq_sst_dos_result_t result;
    void *pointer;
    rnb_lfb_t out;
    uint32_t saved;
    if (!RNB_DeviceRequireMode()) return 0;
    if (!output || output->size != sizeof(*output) ||
        (access != RNB_LFB_READ_ONLY && access != RNB_LFB_WRITE_ONLY) ||
        buffer != RNB_BUFFER_BACKBUFFER || origin != RNB_ORIGIN_UPPER_LEFT || pipeline ||
        (format != RNB_LFBWRITEMODE_565 && !(access == RNB_LFB_READ_ONLY && format == RNB_LFBWRITEMODE_ANY)))
        return RNB_DeviceFail(NQ_SST_INVALID);
    result = NQ_SST_DOS_LFBPointer(&owned->transport, &pointer);
    if (result) return RNB_DeviceFail(0x100 + result);
    if (!RNB_Drain()) return 0;
    if (io->read32(io->context, 0x114, &saved)) return RNB_DeviceFail(NQ_SST_IO_ERROR);
    /* Retain restore ownership before a write which may fail after effect.
     * LFB RGB565, logical BACK for read/write, upper-left, pixel pipeline off. */
    lfb.active = owned->lfb_locked = 1;
    lfb.access = access; lfb.saved_mode = saved; lfb.pointer = pointer;
    if (io->write32(io->context, 0x114, 0x50U)) return RNB_DeviceFail(NQ_SST_IO_ERROR);
    if (!RNB_Drain()) return 0;
    out.size = sizeof(out); out.strideInBytes = 2048U; out.lfbPtr = pointer;
    *output = out;
    return 1;
}

rnb_bool_t RNB_LfbUnlock(int access, int buffer)
{
    rnb_device_t *owned = RNB_DeviceContext();
    nq_sst_io_t *io = &owned->transport.io;
    void *pointer = 0;
    int stable;
    if (!lfb.active || access != lfb.access || buffer != RNB_BUFFER_BACKBUFFER)
        return RNB_DeviceFail(NQ_SST_INVALID);
    if (owned->transport.state != NQ_SST_DOS_OPEN) return RNB_DeviceFail(NQ_SST_STATE_ERROR);
    /* Release is admitted after any sticky submission error. Detect a broken
     * no-allocation borrow without treating its pixels as a successful read. */
    stable = NQ_SST_DOS_LFBPointer(&owned->transport, &pointer) == NQ_SST_DOS_OK && pointer == lfb.pointer;
    if (!stable) RNB_DeviceFail(NQ_SST_STATE_ERROR);
    if (!RNB_Drain()) return 0;
    if (io->write32(io->context, 0x114, lfb.saved_mode)) return RNB_DeviceFail(NQ_SST_IO_ERROR);
    if (!RNB_Drain()) return 0;
    lfb.active = owned->lfb_locked = 0;
    lfb.pointer = 0;
    return stable;
}

int RNB_ServicesRelease(void)
{
    if (lfb.active) (void)RNB_LfbUnlock(lfb.access, RNB_BUFFER_BACKBUFFER);
    return !lfb.active;
}
