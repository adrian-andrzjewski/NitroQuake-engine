/* SPDX-License-Identifier: GPL-2.0-or-later
 * Host BIOS/DPMI model: no real ports, interrupts or device memory accessed.
 */
#include "nq_sst_dos.h"
#include <dpmi.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned calls, fail_at, fail_from, close_calls, waits, mmio_calls, map_calls;
static uint32_t bar, bar_mask, command, mmio[1024];
static int second_board;
static int mapping_live, selector_live, no_card, bad_signature, pci_fail_status;
static int write_error_after;
static unsigned long last_delay, mapped_bytes, mapped_address;
static int overflow_mapping;
static const uint32_t *tx_expected;
static uint32_t tx_offset, tx_count, tx_calls;
static const nq_sst_dos_mmio_write_t *mmio_packet_expected;
static uint32_t mmio_packet_count, mmio_packet_calls;
static unsigned selector_sets;
static unsigned short active_selector;
static unsigned pci_writes, fail_status_at, fail_after_read_at;
static uint32_t pci_id, pci_revision;
static uint16_t pci_version;

static int fail(void)
{
    ++calls;
    assert(calls < 500);
    return calls == fail_at || (fail_from && calls >= fail_from);
}

static void reset(void)
{
    calls = fail_at = fail_from = close_calls = waits = mmio_calls = 0;
    map_calls = 0;
    bar = 0xd0000008UL;
    bar_mask = 0xff000008UL; /* 16 MiB aperture behind the sizing write. */
    second_board = 0;
    command = 0xa5a50100UL; /* memory initially disabled; W1C status must survive. */
    mapping_live = selector_live = no_card = bad_signature = pci_fail_status = 0;
    write_error_after = 0;
    last_delay = mapped_bytes = 0;
    mapped_address = 0x12345000UL;
    overflow_mapping = 0;
    tx_expected = 0;
    tx_offset = tx_count = tx_calls = 0;
    mmio_packet_expected = 0;
    mmio_packet_count = mmio_packet_calls = 0;
    selector_sets = active_selector = 0;
    pci_writes = fail_status_at = fail_after_read_at = 0;
    pci_id = 0x0001121aUL; pci_revision = 0x03000002UL; pci_version = 0x0210;
    memset(mmio, 0, sizeof(mmio));
}

int __dpmi_int(int vector, __dpmi_regs *r)
{
    unsigned function = r->x.ax;
    if (fail()) return -1;
    r->x.flags = 0;
    if (vector == 0x15) {
        assert(function == 0x8600);
        ++waits;
        last_delay = ((uint32_t)r->x.cx << 16) | r->x.dx;
        if (pci_fail_status) r->x.flags = 1;
        return 0;
    }
    assert(vector == 0x1a);
    r->h.ah = 0;
    if (calls == fail_status_at) { r->x.flags = 1; r->h.ah = 0x81; return 0; }
    if (pci_fail_status) { r->x.flags = 1; r->h.ah = 0x81; return 0; }
    if (function == 0xb101) {
        r->d.edx = bad_signature ? 0 : 0x20494350UL;
        r->x.bx = pci_version;
    } else if (function == 0xb102) {
        assert(r->x.dx == 0x121a && r->x.si == 0);
        if (r->x.cx == 1) {
            if (no_card) { r->x.flags = no_card == 1; r->h.ah = 0x86; }
            else r->x.bx = 0x18;
        } else if (r->x.cx == 2) {
            if (second_board) r->x.bx = 0x19;
            else { r->x.flags = 1; r->h.ah = 0x86; }
        } else assert(0);
    } else if (function == 0xb10a) {
        assert(r->x.bx == 0x18);
        switch (r->x.di) {
        case 0: r->d.ecx = pci_id; break;
        case 4: r->d.ecx = command; break;
        case 8: r->d.ecx = pci_revision; break;
        case 0x10: r->d.ecx = bar; break;
        case 0x40: r->d.ecx = 0x80; break;
        default: assert(0);
        }
        if (calls == fail_after_read_at) return -1;
    } else if (function == 0xb10c) {
        ++pci_writes;
        assert(r->x.bx == 0x18 && r->x.di == 4);
        command = (command & 0xffff0000UL) | r->x.cx;
        if (write_error_after) { write_error_after = 0; return -1; }
    } else if (function == 0xb10d) {
        ++pci_writes;
        assert(r->x.bx == 0x18);
        assert(r->x.di == 0x40 || r->x.di == 0xc0 || r->x.di == 0xe0 || r->x.di == 0x10);
        if (r->x.di == 0x10)
            bar = r->d.ecx == 0xffffffffUL ? bar_mask : r->d.ecx;
    } else assert(0); /* Includes accidental READ-word used instead of WRITE. */
    return 0;
}

int __dpmi_physical_address_mapping(__dpmi_meminfo *m)
{
    if (fail()) return -1;
    assert(!mapping_live && m->address == 0xd0000000UL && (m->size == 4096 || m->size == 0x1000000UL));
    mapped_bytes = m->size;
    if (overflow_mapping) mapped_address = 0xfffff000UL;
    m->address = mapped_address;
    mapping_live = 1;
    ++map_calls;
    return 0;
}
int __dpmi_free_physical_address_mapping(__dpmi_meminfo *m)
{
    ++close_calls;
    if (fail()) return -1;
    assert(mapping_live && !selector_live && m->address == mapped_address && m->size == mapped_bytes);
    mapping_live = 0;
    return 0;
}
int __dpmi_allocate_ldt_descriptors(int count)
{
    if (fail()) return -1;
    assert(count == 1 && mapping_live && !selector_live);
    selector_live = 1;
    return 0x87;
}
int __dpmi_free_ldt_descriptor(int selector)
{
    ++close_calls;
    if (fail()) return -1;
    assert(selector_live && selector == 0x87);
    selector_live = 0;
    return 0;
}
int __dpmi_set_segment_base_address(int selector, unsigned long address)
{
    if (fail()) return -1;
    assert(selector_live && selector == 0x87 && address == mapped_address);
    return 0;
}
int __dpmi_set_segment_limit(int selector, unsigned long limit)
{
    if (fail()) return -1;
    assert(selector_live && selector == 0x87 && limit == mapped_bytes - 1);
    return 0;
}
unsigned long _farpeekl(unsigned short selector, unsigned long offset)
{
    assert(selector_live && mapping_live && selector == 0x87 && !(offset & 3) && offset < mapped_bytes);
    ++mmio_calls;
    return offset < 4096 ? mmio[offset / 4] : (offset ^ 0xabcdef00UL);
}
void _farpokel(unsigned short selector, unsigned long offset, unsigned long value)
{
    assert(selector_live && mapping_live && selector == 0x87 && !(offset & 3) && offset < mapped_bytes);
    ++mmio_calls;
    if (offset < 4096) {
        if (mmio_packet_expected) {
            assert(mmio_packet_calls < mmio_packet_count);
            assert(offset == mmio_packet_expected[mmio_packet_calls].offset &&
                   value == mmio_packet_expected[mmio_packet_calls].value);
            ++mmio_packet_calls;
        } else assert(!tx_expected);
        mmio[offset / 4] = (uint32_t)value;
    } else {
        /* Exact address/data/order oracle, independent numeric address map. */
        assert(tx_expected && tx_calls < tx_count);
        assert(offset == 0x800000UL + tx_offset + tx_calls * 4UL);
        assert(offset < 0xa00000UL && value == tx_expected[tx_calls]);
        ++tx_calls;
    }
}

void _farsetsel(unsigned short selector)
{
    assert(selector_live && mapping_live && selector == 0x87);
    assert((tx_expected && tx_count && !tx_calls) ||
           (mmio_packet_expected && mmio_packet_count && !mmio_packet_calls));
    active_selector = selector;
    ++selector_sets;
}

void _farnspokel(unsigned long offset, unsigned long value)
{
    assert(active_selector == 0x87);
    _farpokel(active_selector, offset, value);
}

static void clean(nq_sst_dos_t *d)
{
    assert(NQ_SST_DOS_Close(d) == NQ_SST_DOS_OK);
    assert(d->state == NQ_SST_DOS_CLOSED && !mapping_live && !selector_live);
    assert(command == 0xa5a50100UL);
    assert(NQ_SST_DOS_Close(d) == NQ_SST_DOS_OK);
}

static void reject_span(nq_sst_dos_t *d, uint32_t offset, const uint32_t *words, uint32_t count)
{
    nq_sst_dos_t before;
    unsigned io_before = mmio_calls, bios_before = calls, sets_before = selector_sets;
    if (d) before = *d;
    assert(NQ_SST_DOS_WriteTMU0Span32(d, offset, words, count) == NQ_SST_DOS_INVALID);
    assert(mmio_calls == io_before && calls == bios_before && selector_sets == sets_before);
    if (d) assert(!memcmp(d, &before, sizeof(before)));
}

static void accept_span(nq_sst_dos_t *d, uint32_t offset, const uint32_t *words, uint32_t count)
{
    nq_sst_dos_t before = *d;
    unsigned io_before = mmio_calls, bios_before = calls, sets_before = selector_sets;
    tx_expected = words;
    tx_offset = offset;
    tx_count = count;
    tx_calls = 0;
    assert(NQ_SST_DOS_WriteTMU0Span32(d, offset, words, count) == NQ_SST_DOS_OK);
    assert(tx_calls == count && mmio_calls == io_before + count && calls == bios_before);
    assert(selector_sets == sets_before + (count != 0));
    assert(!memcmp(d, &before, sizeof(before)));
    tx_expected = 0;
}

static void test_tmu0_spans(void)
{
    static uint32_t full[0x200000UL / 4];
    static const uint32_t words[] = {0, 0x01234567UL, 0xffffffffUL, 0x89abcdefUL};
    const uint32_t *poison = (const uint32_t *)(uintptr_t)4;
    nq_sst_dos_t d = {0}, saved;
    unsigned i, policy;
    /* No source dereference is possible for these invalid/empty spans. */
    reject_span(0, 0, poison, 1);
    reject_span(&d, 0, poison, 1);
    reset();
    assert(NQ_SST_DOS_Open(&d) == 0);
    reject_span(&d, 0, poison, 1); /* Control-only mapping. */
    reject_span(&d, 0, 0, 0);
    clean(&d);
    for (i = 0; i < sizeof(full) / sizeof(full[0]); ++i)
        full[i] = (uint32_t)i * 0x9e3779b9UL ^ ((uint32_t)i >> 3);
    for (policy = 0; policy < 2; ++policy) {
        reset(); d = (nq_sst_dos_t){0};
        d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE;
        d.mapping_policy = (nq_sst_dos_mapping_t)policy;
        assert(NQ_SST_DOS_Open(&d) == 0);
        accept_span(&d, 0, words, 4);
        accept_span(&d, 0x2010UL, words, 4);
        accept_span(&d, 0x1ffff0UL, words, 4);
        accept_span(&d, 0x1ffffcUL, words + 1, 1);
        accept_span(&d, 0, full, 0x80000UL);
        accept_span(&d, 0, 0, 0);
        accept_span(&d, 0x200000UL, poison, 0);
        accept_span(&d, 0, (const uint32_t *)(uintptr_t)1, 0);
        reject_span(&d, 1, poison, 0);
        reject_span(&d, 0x200004UL, poison, 0);
        reject_span(&d, 0, 0, 1);
        reject_span(&d, 0, (const uint32_t *)(uintptr_t)1, 1);
        reject_span(&d, 0, (const uint32_t *)(UINTPTR_MAX - 3U), 1);
        reject_span(&d, 0, (const uint32_t *)(UINTPTR_MAX - 7U), 2);
        reject_span(&d, 2, poison, 1);
        reject_span(&d, 0x200000UL, poison, 1);
        reject_span(&d, 0x1ffffcUL, poison, 2);
        reject_span(&d, 0x1ffff0UL, words, 5); /* No partial prefix writes. */
        reject_span(&d, 0xffffffffUL, poison, 1);
        reject_span(&d, 0, poison, 0x80001UL);
        reject_span(&d, 0, poison, 0x40000000UL); /* count * 4 would wrap. */
        reject_span(&d, 0, poison, 0xffffffffUL);
        assert(d.io.write32(&d, 0x800000UL, 0) && d.io.write32(&d, 4096, 0));
        saved = d;
        for (i = NQ_SST_DOS_EMPTY; i <= NQ_SST_DOS_PARKED; ++i) {
            if (i == NQ_SST_DOS_OPEN) continue;
            d.state = (nq_sst_dos_state_t)i;
            reject_span(&d, 0, poison, 1);
            reject_span(&d, 0, 0, 0);
        }
        d = saved; d.aperture = NQ_SST_DOS_CONTROL_APERTURE;
        reject_span(&d, 0, poison, 1);
        d = saved; d.mapped_bytes = 4096;
        reject_span(&d, 0, poison, 1);
        d = saved; d.mapped = 0;
        reject_span(&d, 0, poison, 1);
        d = saved; d.selector = 0;
        reject_span(&d, 0, poison, 1);
        d = saved; d.selector = -1;
        reject_span(&d, 0, poison, 1);
        d = saved;
        assert(NQ_SST_DOS_Close(&d) == 0);
        reject_span(&d, 0, poison, 1); /* Real CLOSED/PARKED lifetime. */
        if (policy) {
            assert(NQ_SST_DOS_Open(&d) == 0 && d.mapping_reused && map_calls == 1);
            accept_span(&d, 0x1ffffcUL, words + 2, 1);
            assert(NQ_SST_DOS_Close(&d) == 0);
            reject_span(&d, 0, 0, 0);
        }
    }
    printf("TMU0 span host model PASS: both mapping policies, full window/order/data, bounds, source wrap, lifecycle and no partial writes\n");
}

static void reject_mmio_packet(nq_sst_dos_t *d,
    const nq_sst_dos_mmio_write_t *writes, uint32_t count)
{
    nq_sst_dos_t before;
    unsigned io_before = mmio_calls, bios_before = calls, sets_before = selector_sets;
    if (d) before = *d;
    assert(NQ_SST_DOS_WriteMMIOPacket32(d, writes, count) == NQ_SST_DOS_INVALID);
    assert(mmio_calls == io_before && calls == bios_before && selector_sets == sets_before);
    assert(!mmio_packet_expected && !mmio_packet_calls);
    if (d) assert(!memcmp(d, &before, sizeof(before)));
}

static void accept_mmio_packet(nq_sst_dos_t *d,
    const nq_sst_dos_mmio_write_t *writes, uint32_t count)
{
    nq_sst_dos_t before = *d;
    unsigned io_before = mmio_calls, bios_before = calls, sets_before = selector_sets;
    mmio_packet_expected = writes;
    mmio_packet_count = count;
    mmio_packet_calls = 0;
    assert(NQ_SST_DOS_WriteMMIOPacket32(d, writes, count) == NQ_SST_DOS_OK);
    assert(mmio_packet_calls == count && mmio_calls == io_before + count && calls == bios_before);
    assert(selector_sets == sets_before + (count != 0));
    assert(!memcmp(d, &before, sizeof(before)));
    mmio_packet_expected = 0;
    mmio_packet_count = mmio_packet_calls = 0;
}

static void test_mmio_packets(void)
{
    static const nq_sst_dos_mmio_write_t valid[] = {
        {0x110, 0x01234567UL}, {0x008, 0x89abcdefUL}, {0xffc, 0xffffffffUL}
    };
    static const nq_sst_dos_mmio_write_t bad_middle[] = {
        {0x110, 0x11111111UL}, {0x112, 0x22222222UL}, {0x118, 0x33333333UL}
    };
    static const nq_sst_dos_mmio_write_t bad_end[] = {
        {0x110, 0x11111111UL}, {0x1000, 0x22222222UL}
    };
    const nq_sst_dos_mmio_write_t *poison =
        (const nq_sst_dos_mmio_write_t *)(uintptr_t)5;
    nq_sst_dos_t d = {0};
    unsigned before_io, before_sets;

    reject_mmio_packet(0, valid, 1);
    reject_mmio_packet(&d, poison, 1);
    reset();
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_OK); /* Control-only aperture. */
    reject_mmio_packet(&d, valid, 1);
    clean(&d);

    reset(); d = (nq_sst_dos_t){0}; d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_OK);
    reject_mmio_packet(&d, 0, 1);
    reject_mmio_packet(&d, poison, 1); /* Misaligned source rejected before access. */
    reject_mmio_packet(&d, bad_middle, 3); /* Whole list checked before the first store. */
    reject_mmio_packet(&d, bad_end, 2);
    reject_mmio_packet(&d, valid, NQ_SST_DOS_MMIO_PACKET_MAX_WORDS + 1U);

    before_io = mmio_calls; before_sets = selector_sets;
    assert(NQ_SST_DOS_WriteMMIOPacket32(&d, poison, 0) == NQ_SST_DOS_OK);
    assert(mmio_calls == before_io && selector_sets == before_sets);
    accept_mmio_packet(&d, valid, sizeof(valid) / sizeof(valid[0]));
    assert(mmio[0x110 / 4] == 0x01234567UL && mmio[0x008 / 4] == 0x89abcdefUL &&
           mmio[0xffc / 4] == 0xffffffffUL);
    clean(&d);
    printf("MMIO packet host model PASS: scatter order, single selector setup, empty packet and all-before-effect bounds\n");
}

static void test_probe(void)
{
    nq_sst_dos_pci_t result, before;
    uint32_t i, mode, total;
    memset(&before, 0x7b, sizeof(before));
    reset();
    assert(NQ_SST_DOS_Probe(0) == NQ_SST_DOS_INVALID && calls == 0);
    result = before;
    assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_OK);
    total = calls;
    assert(total == 10U && result.bdf == 0x18 && result.bar == 0xd0000008UL &&
           result.physical == 0xd0000000UL && result.bar_size == 0x1000000UL &&
           result.boards_found == 1U && result.command_status == command &&
           result.revision_class == 0x03000002UL);
    assert(pci_writes == 2U && bar == 0xd0000008UL && !map_calls && !mapping_live &&
           !selector_live && !mmio_calls && !waits && !close_calls &&
           command == 0xa5a50100UL);
    for (mode = 0; mode < 3U; ++mode) for (i = 1; i <= total; ++i) {
        unsigned expect_writes;
        uint32_t expect_bar = 0xd0000008UL;
        if (mode == 2U && (i == 1U || i == 2U || i == 5U || i == 7U || i == 10U)) continue;
        reset(); result = before;
        if (mode == 0U) fail_at = i;
        else if (mode == 1U) fail_status_at = i;
        else fail_after_read_at = i;
        assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_PCI_ERROR);
        expect_writes = i < 5U || i == 5U ? 0U : i == 7U ? 1U : 2U;
        if (i == 7U) expect_bar = bar_mask;
        assert(calls == (i == 6U ? 7U : i) && !memcmp(&result, &before, sizeof(result)));
        assert(pci_writes == expect_writes && bar == expect_bar && !map_calls &&
               !mapping_live && !selector_live && !mmio_calls && !waits &&
               !close_calls && command == 0xa5a50100UL);
    }
    for (i = 0; i < 10U; ++i) {
        static const uint32_t invalid[] = {0, 0xffffffffUL, 0xd0000001UL, 0xd0000004UL, 0xd0001008UL};
        static const unsigned invalid_writes[] = {0, 0, 0, 0, 2};
        nq_sst_dos_result_t expected = NQ_SST_DOS_PCI_ERROR;
        unsigned expect_writes = 0;
        uint32_t expect_bar = 0xd0000008UL;
        reset(); result = before;
        if (i < 5U) {
            bar = invalid[i]; expected = NQ_SST_DOS_BAD_BAR;
            expect_writes = invalid_writes[i]; expect_bar = invalid[i];
        }
        else if (i == 5U || i == 6U) { no_card = i - 4U; expected = NQ_SST_DOS_NO_CARD; }
        else if (i == 7U) bad_signature = 1;
        else if (i == 8U) pci_version = 0x0110;
        else { pci_id = 0x0002121aUL; expected = NQ_SST_DOS_UNSUPPORTED_CARD; }
        assert(NQ_SST_DOS_Probe(&result) == expected);
        assert(!memcmp(&result, &before, sizeof(result)) &&
               pci_writes == expect_writes && bar == expect_bar &&
               !map_calls && !mapping_live && !selector_live && !mmio_calls && !waits);
    }
    /* SST-2 first device: rejected after the ID read (3 BIOS calls), zero
     * config writes, BAR untouched, output unchanged. */
    reset(); pci_id = 0x0002121aUL; result = before;
    assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_UNSUPPORTED_CARD &&
           calls == 3U && pci_writes == 0U && bar == 0xd0000008UL &&
           !memcmp(&result, &before, sizeof(result)) && !map_calls && !mmio_calls);
    reset(); second_board = 1;
    assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_OK && result.boards_found == 2U &&
           result.bar_size == 0x1000000UL && calls == total && pci_writes == 2U &&
           bar == 0xd0000008UL);
    reset(); bar_mask = 0xfff00008UL; /* 1 MiB aperture. */
    assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_OK && result.bar_size == 0x100000UL &&
           result.boards_found == 1U && bar == 0xd0000008UL);
    reset(); bar_mask = 0xffffffffUL; /* Zero-sized resource. */
    result = before;
    assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_BAD_BAR &&
           !memcmp(&result, &before, sizeof(result)) && pci_writes == 2U &&
           bar == 0xd0000008UL);
    reset(); bar &= ~8U; command |= 2U;
    assert(NQ_SST_DOS_Probe(&result) == NQ_SST_DOS_OK && result.bar == bar &&
           result.bar_size == 0x1000000UL && result.boards_found == 1U &&
           result.command_status == 0xa5a50102UL && pci_writes == 2U && calls == total);
    printf("PCI discovery host PASS: BAR sizing with restore, board count, failure injection, unchanged output\n");
}

int main(void)
{
    nq_sst_dos_t d = {0};
    nq_sst_io_t stale;
    uint32_t value = 0;
    unsigned steps, i, profile, policy;
    reset();
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_OK);
    steps = calls;
    assert(command == 0xa5a50102UL && !mmio_calls);
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_BUSY);
    assert(d.io.read32(&d, 0, &value) == 0 && value == 0);
    assert(d.io.write32(&d, 4092, 0xabcdef01UL) == 0);
    assert(d.io.read32(&d, 4092, &value) == 0 && value == 0xabcdef01UL);
    assert(d.io.read32(&d, 4096, &value) && d.io.write32(&d, 1, 0));
    assert(d.io.pci_write32(&d, 4, 0) && d.io.pci_write32(&d, 0x10, 0));
    assert(d.io.pci_read32(&d, 0x40, &value) == 0 && value == 0x80);
    assert(d.io.pci_write32(&d, 0x40, 2) == 0);
    assert(d.io.delay_us(&d, 0) == 0 && !waits);
    assert(d.io.delay_us(&d, 300) == 0 && last_delay >= 1300);
    assert(d.io.delay_us(&d, 1000001) && waits == 1);
    pci_fail_status = 1;
    assert(d.io.delay_us(&d, 300));
    pci_fail_status = 0;
    stale = d.io;
    clean(&d);
    assert(stale.read32(&d, 0, &value) && stale.write32(&d, 0, 0));

    for (i = 1; i <= steps; ++i) {
        reset(); d = (nq_sst_dos_t){0}; fail_at = i;
        assert(NQ_SST_DOS_Open(&d) != NQ_SST_DOS_OK);
        assert(d.state == NQ_SST_DOS_CLOSED && !mapping_live && !selector_live);
        assert(command == 0xa5a50100UL);
        fail_at = 0;
        bar = 0xd0000008UL; /* A failed sizing restore leaves the mock BAR armed; re-arm it. */
        assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_OK);
        clean(&d);
    }
    for (i = 1; i <= 4; ++i) {
        reset(); d = (nq_sst_dos_t){0};
        assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_OK);
        fail_at = calls + i;
        assert(NQ_SST_DOS_Close(&d) != NQ_SST_DOS_OK);
        assert(d.state == NQ_SST_DOS_FAULT);
        fail_at = 0;
        clean(&d);
    }
    reset(); d = (nq_sst_dos_t){0};
    assert(NQ_SST_DOS_Open(&d) == 0);
    fail_from = calls + 1;
    assert(NQ_SST_DOS_Close(&d) && d.state == NQ_SST_DOS_FAULT && mapping_live && selector_live);
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_BUSY);
    fail_from = 0; clean(&d);

    for (i = 0; i < 5; ++i) {
        static const uint32_t invalid[] = {0, 0xffffffffUL, 0xd0000001UL, 0xd0000004UL, 0xd0001008UL};
        reset(); d = (nq_sst_dos_t){0}; bar = invalid[i];
        assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_BAD_BAR && !mapping_live && !mmio_calls);
    }
    reset(); d = (nq_sst_dos_t){0}; no_card = 1;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_NO_CARD && !mmio_calls);
    reset(); d = (nq_sst_dos_t){0}; pci_id = 0x0002121aUL;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_UNSUPPORTED_CARD && !mmio_calls &&
           !pci_writes && !mapping_live && !selector_live);
    reset(); d = (nq_sst_dos_t){0}; bad_signature = 1;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_PCI_ERROR);
    reset(); d = (nq_sst_dos_t){0}; write_error_after = 1;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_PCI_ERROR);
    assert(d.state == NQ_SST_DOS_CLOSED && command == 0xa5a50100UL);
    reset(); d = (nq_sst_dos_t){0}; pci_fail_status = 1;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_PCI_ERROR);
    reset(); d = (nq_sst_dos_t){0};
    assert(NQ_SST_DOS_Open(&d) == 0);
    command |= 4; /* A separate owner bit must survive restoration. */
    assert(NQ_SST_DOS_Close(&d) == 0 && command == 0xa5a50104UL);
    reset(); d = (nq_sst_dos_t){0}; command |= 2;
    assert(NQ_SST_DOS_Open(&d) == 0 && !d.command_changed);
    assert(NQ_SST_DOS_Close(&d) == 0 && command == 0xa5a50102UL);
    reset(); d = (nq_sst_dos_t){0}; d.mapping_policy = NQ_SST_DOS_PROCESS_MAPPING;
    for (i = 0; i < 5; ++i) {
        assert(NQ_SST_DOS_Open(&d) == 0 && d.mapping_reused == (i != 0));
        assert(NQ_SST_DOS_Close(&d) == 0 && d.state == NQ_SST_DOS_PARKED);
        assert(mapping_live && d.mapped && !selector_live && !d.selector && !d.command_changed);
    }
    assert(map_calls == 1 && command == 0xa5a50100UL);
    assert(d.io.read32(&d, 0, &value));
    bar = 0xe0000008UL;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_BAD_BAR && d.state == NQ_SST_DOS_PARKED);
    assert(map_calls == 1 && d.physical == 0xd0000000UL);
    bar = 0xd0000008UL;
    assert(NQ_SST_DOS_Open(&d) == 0 && d.mapping_reused);
    fail_at = calls + 1;
    assert(NQ_SST_DOS_Close(&d) && d.state == NQ_SST_DOS_FAULT);
    fail_at = 0;
    assert(NQ_SST_DOS_Close(&d) == 0 && d.state == NQ_SST_DOS_PARKED);
    assert(map_calls == 1 && !selector_live && mapping_live);
    for (i = 1; i <= steps; ++i) {
        reset(); d = (nq_sst_dos_t){0}; d.mapping_policy = NQ_SST_DOS_PROCESS_MAPPING;
        fail_at = i;
        assert(NQ_SST_DOS_Open(&d) != 0 && !selector_live && command == 0xa5a50100UL);
        assert(d.state == (mapping_live ? NQ_SST_DOS_PARKED : NQ_SST_DOS_CLOSED));
        fail_at = 0;
        bar = 0xd0000008UL; /* Re-arm after a failed sizing restore (see above). */
        assert(NQ_SST_DOS_Open(&d) == 0);
        assert(NQ_SST_DOS_Close(&d) == 0 && d.state == NQ_SST_DOS_PARKED);
        assert(map_calls == 1 && d.io.read32(&d, 0, &value));
    }
    /* The default cannot expose LFB memory through either access API. */
    reset(); d = (nq_sst_dos_t){0};
    assert(NQ_SST_DOS_Open(&d) == 0);
    value = 0x76543210UL;
    assert(NQ_SST_DOS_ReadLFB32(&d, 0, &value) == NQ_SST_DOS_INVALID && value == 0x76543210UL);
    clean(&d);
    for (policy = 0; policy < 2; ++policy) {
        reset(); d = (nq_sst_dos_t){0};
        d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE;
        d.mapping_policy = (nq_sst_dos_mapping_t)policy;
        assert(NQ_SST_DOS_Open(&d) == 0 && mapped_bytes == 0x1000000UL);
        assert(NQ_SST_DOS_ReadLFB32(&d, 0, &value) == 0 && value == (0x400000UL ^ 0xabcdef00UL));
        assert(NQ_SST_DOS_ReadLFB32(&d, 0x3ffffcUL, &value) == 0 && value == (0x7ffffcUL ^ 0xabcdef00UL));
        i = mmio_calls; value = 0x76543210UL;
        assert(NQ_SST_DOS_ReadLFB32(&d, 0x400000UL, &value) == NQ_SST_DOS_INVALID);
        assert(NQ_SST_DOS_ReadLFB32(&d, 0xffffffffUL, &value) == NQ_SST_DOS_INVALID);
        assert(NQ_SST_DOS_ReadLFB32(&d, 2, &value) == NQ_SST_DOS_INVALID);
        assert(NQ_SST_DOS_ReadLFB32(&d, 0, 0) == NQ_SST_DOS_INVALID);
        assert(d.io.read32(&d, 0x400000UL, &value) && d.io.write32(&d, 4096, 0));
        assert(value == 0x76543210UL && mmio_calls == i);
        assert(NQ_SST_DOS_Close(&d) == 0);
        assert(NQ_SST_DOS_ReadLFB32(&d, 0, &value) == NQ_SST_DOS_INVALID);
        if (policy) {
            d.aperture = NQ_SST_DOS_CONTROL_APERTURE;
            assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_INVALID && d.state == NQ_SST_DOS_PARKED);
            d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE;
            assert(NQ_SST_DOS_Open(&d) == 0 && d.mapping_reused && map_calls == 1);
            assert(NQ_SST_DOS_Close(&d) == 0);
        }
    }
    for (profile = 0; profile < 2; ++profile) {
        for (policy = 0; policy < 2; ++policy) {
            for (i = 1; i <= steps; ++i) {
                reset(); d = (nq_sst_dos_t){0};
                d.aperture = (nq_sst_dos_aperture_t)profile;
                d.mapping_policy = (nq_sst_dos_mapping_t)policy;
                fail_at = i;
                assert(NQ_SST_DOS_Open(&d) != 0 && !selector_live && command == 0xa5a50100UL);
                fail_at = 0;
                bar = 0xd0000008UL; /* Re-arm after a failed sizing restore (see above). */
                assert(NQ_SST_DOS_Open(&d) == 0);
                assert(NQ_SST_DOS_Close(&d) == 0);
            }
        }
    }
    reset(); d = (nq_sst_dos_t){0}; d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE; overflow_mapping = 1;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_MAPPING_ERROR && !mapping_live && !selector_live);
    reset(); d = (nq_sst_dos_t){0}; d.aperture = NQ_SST_DOS_GRAPHICS_APERTURE;
    d.mapping_policy = NQ_SST_DOS_PROCESS_MAPPING; overflow_mapping = 1;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_MAPPING_ERROR && d.state == NQ_SST_DOS_PARKED);
    i = calls;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_MAPPING_ERROR && calls == i && !selector_live);
    reset(); d = (nq_sst_dos_t){0}; d.aperture = (nq_sst_dos_aperture_t)2;
    assert(NQ_SST_DOS_Open(&d) == NQ_SST_DOS_INVALID && !calls);
    assert(NQ_SST_DOS_ReadLFB32(0, 0, &value) == NQ_SST_DOS_INVALID);
    assert(NQ_SST_DOS_Open(0) == NQ_SST_DOS_INVALID && NQ_SST_DOS_Close(0) == NQ_SST_DOS_INVALID);
    printf("DOS transport host model PASS: %u open failure sites, release failures/retries, bounds, PCI WORD restore and BIOS delay\n", steps);
    test_tmu0_spans();
    test_mmio_packets();
    test_probe();
    return 0;
}
