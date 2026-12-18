/* SPDX-License-Identifier: GPL-2.0-or-later
 * Actual services/core against a modeled register bank and independent curves.
 */
#include "renderer/r_native_sst_device.h"
#include "renderer/r_native_sst_services.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
static rnb_device_t device;
static uint32_t registers[256], framebuffer[1024*480/2], curve[33];
static uint32_t operations, fault, late, visible, curve_writes, pointers, invalidations;
static int after_effect, pointer_failure, pointer_changed, force_pending;
static int step(void)
{
    ++operations;
    if (fault && operations > fault) ++late;
    return operations == fault;
}
static int read32(void *context, uint32_t offset, uint32_t *value)
{
    int fail = step(); (void)context;
    if (fail && !after_effect) return -1;
    *value = offset ? registers[offset/4] : 63U | (visible << 10) | (force_pending ? 1U << 28 : 0U);
    return fail ? -1 : 0;
}
static int write32(void *context, uint32_t offset, uint32_t value)
{
    int fail = step(); (void)context;
    if (fail && !after_effect) return -1;
    registers[offset/4] = value;
    if (offset == 0x228) { assert(value >> 24 <= 32); curve[value >> 24] = value & 0xffffff; ++curve_writes; }
    if (offset == 0x128) visible ^= 1U;
    return fail ? -1 : 0;
}
rnb_device_t *RNB_DeviceContext(void) { return &device; }
int RNB_DeviceFail(int error)
{
    if (!device.error) device.error = error;
    device.gpu.state = NQ_SST_FAULT; device.gpu.depth_ready = 0;
    device.gpu.depth_encoding = NQ_SST_DEPTH_ENCODING_UNSET;
    return 0;
}
int RNB_DeviceRequireMode(void)
{
    if (device.error) return 0;
    return device.lfb_locked ? RNB_DeviceFail(NQ_SST_STATE_ERROR) : 1;
}
void RNB_RasterInvalidate(void) { ++invalidations; }
int RNB_Drain(void)
{
    nq_sst_result_t result = NQ_SST_Drain(&device.transport.io, 16, 0);
    return result ? RNB_DeviceFail(result) : 1;
}
nq_sst_dos_result_t NQ_SST_DOS_LFBPointer(nq_sst_dos_t *d, void **output)
{
    assert(d == &device.transport); ++pointers;
    if (pointer_failure) return NQ_SST_DOS_SELECTOR_ERROR;
    *output = framebuffer + (pointer_changed ? 1 : 0); return NQ_SST_DOS_OK;
}
#include "../../../src/renderer/r_native_sst_services.c"
static void reset(void)
{
    memset(&device,0,sizeof(device)); memset(registers,0,sizeof(registers)); memset(curve,0,sizeof(curve));
    operations = fault = late = visible = curve_writes = pointers = invalidations = 0;
    after_effect = pointer_failure = pointer_changed = force_pending = 0;
    device.gpu.io.read32 = read32; device.gpu.io.write32 = write32;
    device.transport.io = device.gpu.io;
    device.transport.state = NQ_SST_DOS_OPEN;
    device.gpu.read_budget = 16; device.gpu.owns_control = device.gpu.depth_ready = 1;
    device.gpu.state = NQ_SST_MODE_READY; device.gpu.draw_buffer = NQ_SST_BUFFER_BACK;
    registers[0x114/4] = 0x18540;
    RNB_ServicesBegin();
}
static uint32_t root_round(uint32_t input)
{
    uint32_t r = 0, square = input * 255;
    while ((r+1)*(r+1) <= square) ++r;
    return 4*square >= 4*r*r+4*r+1 ? r+1 : r;
}
int main(void)
{
    uint32_t i, n, a, end;
    rnb_lfb_t out, before;
    for (n = 0; n < 3; ++n) {
        reset(); RNB_Gamma(n == 0 ? 1.0f : n == 1 ? 0.5f : 2.0f);
        assert(!device.error && curve_writes == 33 && invalidations == 1);
        for (i = 0; i < 33; ++i) {
            uint32_t x = i == 32 ? 255 : i*8;
            uint32_t y = !n ? x : n == 1 ? (2*x*x+255)/(2*255) : root_round(x);
            assert(curve[i] == y*0x010101U);
        }
    }
    reset(); RNB_Gamma(1); end = operations;
    for (a = 0; a < 2; ++a) for (i = 1; i <= end; ++i) {
        reset(); fault = i; after_effect = a; RNB_Gamma(1);
        assert(device.error && operations == i); RNB_Gamma(1); RNB_Swap(0); assert(!late);
    }
    reset(); RNB_Swap(1); assert(!device.error && visible == 1 && registers[0x128/4] == 1);
    RNB_Swap(0); assert(!device.error && visible == 0 && registers[0x128/4] == 0);
    reset(); RNB_Swap(0); end = operations;
    for (a = 0; a < 2; ++a) for (i = 1; i <= end; ++i) {
        reset(); fault = i; after_effect = a; RNB_Swap(0);
        assert(device.error && operations == i); RNB_Swap(0); assert(!late);
    }
    reset(); force_pending = 1; RNB_Swap(0); assert(device.error);
    reset(); out = (rnb_lfb_t){sizeof(out),7,(void*)1}; before = out;
    assert(RNB_LfbLock(0,1,1,RNB_ORIGIN_UPPER_LEFT,0,&out) && device.lfb_locked && out.strideInBytes == 2048 && out.lfbPtr == framebuffer);
    assert(registers[0x114/4] == 0x50); ((volatile uint32_t*)out.lfbPtr)[0] = 0x12345678;
    assert(framebuffer[0] == 0x12345678);
    assert(RNB_LfbUnlock(0,1) && !device.lfb_locked && registers[0x114/4] == 0x18540);
    reset(); out = before; assert(RNB_LfbLock(1,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out)); end = operations;
    for (a = 0; a < 2; ++a) for (i = 1; i <= end; ++i) {
        reset(); out = before; fault = i; after_effect = a;
        assert(!RNB_LfbLock(1,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out) && !memcmp(&out,&before,sizeof(out)) && device.error);
        { uint32_t at = operations; RNB_Gamma(1); RNB_Swap(0); assert(operations == at && !late); }
        fault = 0; assert(RNB_ServicesRelease() && !device.lfb_locked && device.error);
    }
    reset(); out = before; assert(RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out));
    operations = 0; assert(RNB_LfbUnlock(0,1)); end = operations;
    for (a = 0; a < 2; ++a) for (i = 1; i <= end; ++i) {
        reset(); out = before; assert(RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out));
        operations = 0; fault = i; after_effect = a;
        assert(!RNB_LfbUnlock(0,1) && device.lfb_locked && device.error);
        fault = 0; assert(RNB_ServicesRelease() && !device.lfb_locked && registers[0x114/4] == 0x18540);
    }
    reset(); out = before; pointer_failure = 1;
    assert(!RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out) && !operations && !memcmp(&out,&before,sizeof(out)));
    reset(); out = before; assert(RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out));
    RNB_Swap(0); assert(device.error == NQ_SST_STATE_ERROR && device.lfb_locked);
    assert(RNB_LfbUnlock(0,1) && !device.lfb_locked && device.error == NQ_SST_STATE_ERROR);
    reset(); out = before; assert(RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out)); pointer_changed = 1;
    assert(!RNB_LfbUnlock(0,1) && !device.lfb_locked && device.error);
    reset(); out = before; assert(RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out));
    assert(!RNB_LfbUnlock(1,1) && device.lfb_locked); assert(RNB_ServicesRelease());
    for (i = 0; i < 6; ++i) {
        reset();
        if (i == 0) RNB_Gamma(NAN);
        if (i == 1) RNB_Gamma(INFINITY);
        if (i == 2) RNB_Gamma(0);
        if (i == 3) RNB_Gamma(-1);
        if (i == 4) RNB_Swap(2);
        if (i == 5) { out = before; out.size = 0; assert(!RNB_LfbLock(0,1,0,RNB_ORIGIN_UPPER_LEFT,0,&out)); }
        assert(device.error && !operations && !pointers);
    }
    puts("Owned services host PASS: independent gamma curves, present identity, direct LFB locks, every before/after-effect IO fault, retained restore retries and sticky quarantine");
    return 0;
}
