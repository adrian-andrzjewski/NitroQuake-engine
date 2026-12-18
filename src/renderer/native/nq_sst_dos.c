/* SPDX-License-Identifier: GPL-2.0-or-later
 * First-party PCI BIOS/DPMI transport; uses public DJGPP platform services.
 * Bounded control/LFB/TMU0 transport; no nearptr or device setup implied.
 */
#include "nq_sst_dos.h"
#include "nq_sst_identity.h"
#include "nq_sst_upload.h"
#include <dpmi.h>
#include <sys/farptr.h>

static int pci_read_bdf(uint16_t bdf, uint32_t offset, uint32_t *value)
{
    __dpmi_regs r = {0};
    r.x.ax = 0xb10a;
    r.x.bx = bdf;
    r.x.di = (uint16_t)offset;
    if (__dpmi_int(0x1a, &r) || (r.x.flags & 1U) || r.h.ah)
        return -1;
    *value = r.d.ecx;
    return 0;
}

static int pci_read(nq_sst_dos_t *d, uint32_t offset, uint32_t *value)
{
    return pci_read_bdf(d->bdf, offset, value);
}

static int pci_write_bdf(uint16_t bdf, uint32_t offset, uint32_t value)
{
    __dpmi_regs r = {0};
    r.x.ax = 0xb10d;
    r.x.bx = bdf;
    r.x.di = (uint16_t)offset;
    r.d.ecx = value;
    if (__dpmi_int(0x1a, &r) || (r.x.flags & 1U) || r.h.ah)
        return -1;
    return 0;
}

nq_sst_dos_result_t NQ_SST_DOS_Probe(nq_sst_dos_pci_t *output)
{
    __dpmi_regs r = {0};
    nq_sst_dos_pci_t observed = {0};
    uint32_t id, mask, align;
    if (!output) return NQ_SST_DOS_INVALID;
    r.x.ax = 0xb101;
    if (__dpmi_int(0x1a, &r) || (r.x.flags & 1U) || r.h.ah ||
        r.d.edx != 0x20494350UL || r.h.bh < 2U)
        return NQ_SST_DOS_PCI_ERROR;
    r = (__dpmi_regs){0};
    r.x.ax = 0xb102;
    r.x.cx = 1;
    r.x.dx = 0x121a;
    if (__dpmi_int(0x1a, &r)) return NQ_SST_DOS_PCI_ERROR;
    if ((r.x.flags & 1U) || r.h.ah)
        return r.h.ah == 0x86U ? NQ_SST_DOS_NO_CARD : NQ_SST_DOS_PCI_ERROR;
    observed.bdf = r.x.bx;
    if (pci_read_bdf(observed.bdf, 0, &id)) return NQ_SST_DOS_PCI_ERROR;
    /* SST-2 (121a:0002) is explicitly unsupported (NB-14 decision): reject
     * before any BAR read, sizing write or mapping, never operate it as
     * SST-1. Any other non-0001 121a device remains a PCI error. */
    if (id == 0x0002121aUL) return NQ_SST_DOS_UNSUPPORTED_CARD;
    if (id != 0x0001121aUL ||
        pci_read_bdf(observed.bdf, 0x10, &observed.bar))
        return NQ_SST_DOS_PCI_ERROR;
    observed.physical = observed.bar & 0xfffffff0UL;
    /* Assigned 32-bit memory aperture; bit 3 may be prefetchable. An
     * unassigned BAR (0) is a bad BAR here, never silently operated. */
    if (!observed.bar || (observed.bar & 7U) || observed.physical < 0x100000UL)
        return NQ_SST_DOS_BAD_BAR;
    /* Standard BAR sizing: all-ones write, mask readback, restore. The
     * restore is attempted on every path after a successful sizing write,
     * including a failed readback; a failed restore is reported, never
     * silently left armed. This is the only BAR write in the transport. */
    if (pci_write_bdf(observed.bdf, 0x10, 0xffffffffUL))
        return NQ_SST_DOS_PCI_ERROR;
    if (pci_read_bdf(observed.bdf, 0x10, &mask)) {
        (void)pci_write_bdf(observed.bdf, 0x10, observed.bar);
        return NQ_SST_DOS_PCI_ERROR;
    }
    if (pci_write_bdf(observed.bdf, 0x10, observed.bar))
        return NQ_SST_DOS_PCI_ERROR;
    observed.bar_size = ~(mask & 0xfffffff0UL) + 1U;
    if (!observed.bar_size || (observed.bar_size & (observed.bar_size - 1U)) ||
        observed.bar_size < 0x100000UL)
        return NQ_SST_DOS_BAD_BAR;
    /* Alignment follows the sized aperture, capped at the 16 MiB graphics
     * aperture this transport maps. */
    align = observed.bar_size < NQ_SST_DOS_APERTURE_BYTES ?
        observed.bar_size : NQ_SST_DOS_APERTURE_BYTES;
    if (observed.physical & (align - 1U)) return NQ_SST_DOS_BAD_BAR;
    if (pci_read_bdf(observed.bdf, 4, &observed.command_status) ||
        pci_read_bdf(observed.bdf, 8, &observed.revision_class))
        return NQ_SST_DOS_PCI_ERROR;
    /* Board count only: the transport still operates the first board. A
     * second 121a device is recorded for the engine log, never selected. */
    r = (__dpmi_regs){0};
    r.x.ax = 0xb102;
    r.x.cx = 2;
    r.x.dx = 0x121a;
    if (__dpmi_int(0x1a, &r)) return NQ_SST_DOS_PCI_ERROR;
    if ((r.x.flags & 1U) || r.h.ah) {
        if (r.h.ah != 0x86U) return NQ_SST_DOS_PCI_ERROR;
        observed.boards_found = 1;
    } else {
        observed.boards_found = 2;
    }
    *output = observed;
    return NQ_SST_DOS_OK;
}

static int command_write(nq_sst_dos_t *d, uint16_t value)
{
    __dpmi_regs r = {0};
    r.x.ax = 0xb10c; /* WORD: do not write W1C bits in the PCI status half. */
    r.x.bx = d->bdf;
    r.x.di = 4;
    r.x.cx = value;
    return __dpmi_int(0x1a, &r) || (r.x.flags & 1U) || r.h.ah ? -1 : 0;
}

static int io_read(void *context, uint32_t offset, uint32_t *value)
{
    nq_sst_dos_t *d = context;
    if (!d || d->state != NQ_SST_DOS_OPEN || !value || (offset & 3U) ||
        offset > NQ_SST_DOS_MMIO_BYTES - 4U)
        return -1;
    *value = _farpeekl(d->selector, offset);
    return 0;
}

static int io_write(void *context, uint32_t offset, uint32_t value)
{
    nq_sst_dos_t *d = context;
    if (!d || d->state != NQ_SST_DOS_OPEN || (offset & 3U) ||
        offset > NQ_SST_DOS_MMIO_BYTES - 4U)
        return -1;
    _farpokel(d->selector, offset, value);
    return 0;
}

nq_sst_dos_result_t NQ_SST_DOS_WriteMMIOPacket32(nq_sst_dos_t *d,
    const nq_sst_dos_mmio_write_t *writes, uint32_t count)
{
    uintptr_t source = (uintptr_t)writes;
    uint32_t i;
    if (!d || d->state != NQ_SST_DOS_OPEN ||
        d->aperture != NQ_SST_DOS_GRAPHICS_APERTURE || !d->mapped || d->selector <= 0 ||
        d->mapped_bytes != NQ_SST_DOS_APERTURE_BYTES ||
        count > NQ_SST_DOS_MMIO_PACKET_MAX_WORDS)
        return NQ_SST_DOS_INVALID;
    if (!count) return NQ_SST_DOS_OK;
    if (!writes || (source & 3U) ||
        (uintptr_t)count > (UINTPTR_MAX - source) / sizeof(*writes))
        return NQ_SST_DOS_INVALID;
    /* Reject the whole scatter list before changing the selector or touching
     * the aperture, so malformed packets cannot leave partial register state.
     */
    for (i = 0; i < count; ++i)
        if ((writes[i].offset & 3U) || writes[i].offset > NQ_SST_DOS_MMIO_BYTES - 4U)
            return NQ_SST_DOS_INVALID;
    _farsetsel(d->selector);
    for (i = 0; i < count; ++i)
        _farnspokel(writes[i].offset, writes[i].value);
    return NQ_SST_DOS_OK;
}

nq_sst_dos_result_t NQ_SST_DOS_ReadLFB32(nq_sst_dos_t *d, uint32_t offset, uint32_t *value)
{
    if (!d || d->state != NQ_SST_DOS_OPEN || !value ||
        d->mapped_bytes != NQ_SST_DOS_APERTURE_BYTES ||
        (offset & 3U) || offset > NQ_SST_DOS_LFB_BYTES - 4U)
        return NQ_SST_DOS_INVALID;
    *value = _farpeekl(d->selector, NQ_SST_DOS_LFB_BASE + offset);
    return NQ_SST_DOS_OK;
}

nq_sst_dos_result_t NQ_SST_DOS_WriteLFB32(nq_sst_dos_t *d, uint32_t offset, uint32_t value)
{
    if (!d || d->state != NQ_SST_DOS_OPEN ||
        d->mapped_bytes != NQ_SST_DOS_APERTURE_BYTES ||
        (offset & 3U) || offset > NQ_SST_DOS_LFB_BYTES - 4U)
        return NQ_SST_DOS_INVALID;
    _farpokel(d->selector, NQ_SST_DOS_LFB_BASE + offset, value);
    return NQ_SST_DOS_OK;
}

nq_sst_dos_result_t NQ_SST_DOS_WriteTMU0Span32(nq_sst_dos_t *d, uint32_t offset,
                                           const uint32_t *words, uint32_t count)
{
    uint32_t i;
    uintptr_t source = (uintptr_t)words;
    if (!d || d->state != NQ_SST_DOS_OPEN ||
        d->aperture != NQ_SST_DOS_GRAPHICS_APERTURE || !d->mapped || d->selector <= 0 ||
        d->mapped_bytes != NQ_SST_DOS_APERTURE_BYTES ||
        (offset & 3U) || offset > NQ_SST_DOS_TMU0_BYTES ||
        count > (NQ_SST_DOS_TMU0_BYTES - offset) / 4U)
        return NQ_SST_DOS_INVALID;
    if (!count) return NQ_SST_DOS_OK;
    /* Count is already bounded by the download window, so this multiplication
     * fits the 32-bit DOS uintptr_t. Reject before either source or MMIO access.
     */
    if (!words || (source & 3U) || (uintptr_t)count * 4U > UINTPTR_MAX - source)
        return NQ_SST_DOS_INVALID;
    offset += NQ_SST_DOS_TMU0_BASE;
    /* DJGPP's scratch FS selector is constant throughout this leaf loop.
     * No callbacks or other farptr operations may intervene within the span.
     */
    _farsetsel(d->selector);
    for (i = 0; i < count; ++i, offset += 4U)
        _farnspokel(offset, words[i]);
    return NQ_SST_DOS_OK;
}

static int config_read(void *context, uint32_t offset, uint32_t *value)
{
    nq_sst_dos_t *d = context;
    if (!d || d->state != NQ_SST_DOS_OPEN || !value || (offset & 3U) || offset > 252U)
        return -1;
    return pci_read(d, offset, value);
}

static int config_write(void *context, uint32_t offset, uint32_t value)
{
    nq_sst_dos_t *d = context;
    __dpmi_regs r = {0};
    /* Only the Voodoo1 control/clock registers used by this library. In
     * particular no BAR, PCI command/status or later-chip register writes.
     */
    if (!d || d->state != NQ_SST_DOS_OPEN ||
        (offset != 0x40U && offset != 0xc0U && offset != 0xe0U))
        return -1;
    r.x.ax = 0xb10d;
    r.x.bx = d->bdf;
    r.x.di = (uint16_t)offset;
    r.d.ecx = value;
    return __dpmi_int(0x1a, &r) || (r.x.flags & 1U) || r.h.ah ? -1 : 0;
}

static int delay_us(void *context, uint32_t microseconds)
{
    nq_sst_dos_t *d = context;
    __dpmi_regs r = {0};
    uint32_t wait;
    if (!d || d->state != NQ_SST_DOS_OPEN || microseconds > 1000000U)
        return -1;
    if (!microseconds) return 0;
    /* AT BIOS wait has approximately 977 us granularity. Add one full
     * quantum so RTC phase/truncation cannot under-delay a settling request.
     * This is a startup/control operation, not a frame-loop timing service.
     */
    wait = microseconds + 1000U;
    r.h.ah = 0x86;
    r.x.cx = (uint16_t)(wait >> 16);
    r.x.dx = (uint16_t)wait;
    return __dpmi_int(0x15, &r) || (r.x.flags & 1U) ? -1 : 0;
}

nq_sst_dos_result_t NQ_SST_DOS_Close(nq_sst_dos_t *d)
{
    __dpmi_meminfo mapping = {0};
    uint32_t command;
    if (!d) return NQ_SST_DOS_INVALID;
    if (d->state == NQ_SST_DOS_EMPTY || d->state == NQ_SST_DOS_CLOSED)
        return NQ_SST_DOS_OK;
    d->state = NQ_SST_DOS_FAULT; /* Invalidate every callback before release. */
    d->cleanup_error = NQ_SST_DOS_OK;
    if (d->selector) {
        if (__dpmi_free_ldt_descriptor(d->selector))
            d->cleanup_error = NQ_SST_DOS_SELECTOR_ERROR;
        else d->selector = 0;
    }
    if (d->mapped && !d->selector && d->mapping_policy == NQ_SST_DOS_REQUIRE_UNMAP) {
        mapping.address = d->linear;
        mapping.size = d->mapped_bytes;
        if (__dpmi_free_physical_address_mapping(&mapping))
            d->cleanup_error = NQ_SST_DOS_MAPPING_ERROR;
        else d->mapped = 0;
    }
    if (d->command_changed) {
        if (pci_read(d, 4, &command) || command_write(d,
                (uint16_t)((command & ~2U) | (d->saved_command & 2U)))) {
            if (d->cleanup_error == NQ_SST_DOS_OK)
                d->cleanup_error = NQ_SST_DOS_PCI_ERROR;
        } else d->command_changed = 0;
    }
    if (!d->selector && !d->command_changed && d->cleanup_error == NQ_SST_DOS_OK)
        d->state = d->mapped ? NQ_SST_DOS_PARKED : NQ_SST_DOS_CLOSED;
    return d->cleanup_error;
}

nq_sst_dos_result_t NQ_SST_DOS_Open(nq_sst_dos_t *d)
{
    __dpmi_meminfo mapping = {0};
    nq_sst_dos_pci_t observed;
    nq_sst_dos_result_t error;
    uint32_t bytes;
    nq_sst_dos_aperture_t aperture;
    int selector, parked;
    nq_sst_dos_mapping_t policy;
    if (!d) return NQ_SST_DOS_INVALID;
    parked = d->state == NQ_SST_DOS_PARKED;
    if ((!parked && d->state != NQ_SST_DOS_EMPTY && d->state != NQ_SST_DOS_CLOSED) ||
        d->selector || (!parked && d->mapped) || (parked && !d->mapped) || d->command_changed)
        return NQ_SST_DOS_BUSY;
    policy = d->mapping_policy;
    if ((policy != NQ_SST_DOS_REQUIRE_UNMAP && policy != NQ_SST_DOS_PROCESS_MAPPING) ||
        (parked && (policy != NQ_SST_DOS_PROCESS_MAPPING || !d->mapped)))
        return NQ_SST_DOS_INVALID;
    aperture = d->aperture;
    if (aperture != NQ_SST_DOS_CONTROL_APERTURE && aperture != NQ_SST_DOS_GRAPHICS_APERTURE)
        return NQ_SST_DOS_INVALID;
    bytes = aperture == NQ_SST_DOS_GRAPHICS_APERTURE ? NQ_SST_DOS_APERTURE_BYTES : NQ_SST_DOS_MMIO_BYTES;
    if (parked && d->mapped_bytes != bytes) return NQ_SST_DOS_INVALID;
    if (parked && d->linear > 0xffffffffUL - (bytes - 1U))
        return NQ_SST_DOS_MAPPING_ERROR;
    if (!parked) *d = (nq_sst_dos_t){0};
    d->mapping_policy = policy;
    d->aperture = aperture;
    d->mapping_reused = parked;
    d->last_error = d->cleanup_error = NQ_SST_DOS_OK;
    d->state = NQ_SST_DOS_OPENING;
    error = NQ_SST_DOS_Probe(&observed);
    if (error != NQ_SST_DOS_OK) goto failed;
    if (parked && (d->bdf != observed.bdf || d->physical != observed.physical)) {
        error = NQ_SST_DOS_BAD_BAR; goto failed;
    }
    d->bdf = observed.bdf;
    d->physical = observed.physical;
    d->saved_command = (uint16_t)observed.command_status;
    if (!(observed.command_status & 2U)) {
        d->command_changed = 1; /* Retain ownership even if a write reports error. */
        if (command_write(d, d->saved_command | 2U)) {
            error = NQ_SST_DOS_PCI_ERROR; goto failed;
        }
    }
    if (!parked) {
        error = NQ_SST_DOS_MAPPING_ERROR;
        d->mapped_bytes = bytes;
        mapping.address = d->physical;
        mapping.size = d->mapped_bytes;
        if (__dpmi_physical_address_mapping(&mapping)) goto failed;
        d->linear = (uint32_t)mapping.address;
        d->mapped = 1;
        if (mapping.address > 0xffffffffUL - (d->mapped_bytes - 1U)) goto failed;
    }
    error = NQ_SST_DOS_SELECTOR_ERROR;
    selector = __dpmi_allocate_ldt_descriptors(1);
    if (selector <= 0) goto failed;
    d->selector = selector;
    if (__dpmi_set_segment_base_address(selector, d->linear) ||
        __dpmi_set_segment_limit(selector, d->mapped_bytes - 1U))
        goto failed;
    d->io.context = d;
    d->io.read32 = io_read;
    d->io.write32 = io_write;
    d->io.pci_read32 = config_read;
    d->io.pci_write32 = config_write;
    d->io.delay_us = delay_us;
    d->test_upload_fail_after_spans = 0;
    d->test_upload_spans = 0;
    d->test_upload_fault = (nq_sst_dos_upload_fault_t){0};
    d->test_upload_fault_triggered = 0;
    d->state = NQ_SST_DOS_OPEN;
    return NQ_SST_DOS_OK;
failed:
    d->last_error = error;
    NQ_SST_DOS_Close(d);
    return error;
}

static int identity_mmio_read(void *context, uint32_t offset, uint32_t *value)
{
    return io_read(context, offset, value);
}

static int identity_mmio_write(void *context, uint32_t offset, uint32_t value)
{
    return io_write(context, offset, value);
}

static int identity_lfb_read(void *context, uint32_t offset, uint32_t *value)
{
    return NQ_SST_DOS_ReadLFB32((nq_sst_dos_t *)context, offset, value)
        ? -1 : 0;
}

static int identity_lfb_write(void *context, uint32_t offset, uint32_t value)
{
    return NQ_SST_DOS_WriteLFB32((nq_sst_dos_t *)context, offset, value)
        ? -1 : 0;
}

static int identity_tmu_write(void *context, uint32_t offset, uint32_t value)
{
    return NQ_SST_DOS_WriteTMU0Span32((nq_sst_dos_t *)context, offset, &value, 1U)
        ? -1 : 0;
}

static int identity_delay(void *context, uint32_t microseconds)
{
    return delay_us(context, microseconds);
}

static int identity_drain(void *context)
{
    return NQ_SST_Drain(&((nq_sst_dos_t *)context)->io, 64U, 0) == NQ_SST_OK ? 0 : -1;
}

static int upload_span(void *context, uint32_t offset, const uint32_t *words, uint32_t count)
{
    nq_sst_dos_t *dos = (nq_sst_dos_t *)context;
    if (NQ_SST_DOS_WriteTMU0Span32(dos, offset, words, count) != NQ_SST_DOS_OK)
        return -1;
    if (dos->test_upload_fail_after_spans) {
        ++dos->test_upload_spans;
        if (dos->test_upload_spans == dos->test_upload_fail_after_spans) {
            dos->test_upload_fault.spans_effected = dos->test_upload_spans;
            dos->test_upload_fault.offset = offset;
            dos->test_upload_fault.words = count;
            dos->test_upload_fault_triggered = 1;
            dos->test_upload_fail_after_spans = 0;
            return -1;
        }
    }
    return 0;
}

void NQ_SST_DOS_UploadIO(nq_sst_dos_t *dos, nq_sst_upload_io_t *io)
{
    io->context = dos;
    io->mmio_read = identity_mmio_read;
    io->mmio_write = identity_mmio_write;
    io->tmu_span = upload_span;
    io->drain = identity_drain;
}

int NQ_SST_DOS_TestArmUploadFailureAfterSpans(nq_sst_dos_t *dos,
                                              uint32_t after_spans)
{
    if (!dos || dos->state != NQ_SST_DOS_OPEN || !after_spans ||
        dos->test_upload_fail_after_spans || dos->test_upload_fault_triggered)
        return 0;
    dos->test_upload_fail_after_spans = after_spans;
    dos->test_upload_spans = 0;
    dos->test_upload_fault = (nq_sst_dos_upload_fault_t){0};
    return 1;
}

int NQ_SST_DOS_TestUploadFailureInfo(const nq_sst_dos_t *dos,
                                     nq_sst_dos_upload_fault_t *output)
{
    if (!dos || !output || !dos->test_upload_fault_triggered) return 0;
    *output = dos->test_upload_fault;
    return 1;
}

void NQ_SST_DOS_IdentityIO(nq_sst_dos_t *dos, nq_sst_identity_io_t *io)
{
    io->context = dos;
    io->mmio_read = identity_mmio_read;
    io->mmio_write = identity_mmio_write;
    io->lfb_read = identity_lfb_read;
    io->lfb_write = identity_lfb_write;
    io->tmu_write = identity_tmu_write;
    io->delay_us = identity_delay;
    io->drain = identity_drain;
}
