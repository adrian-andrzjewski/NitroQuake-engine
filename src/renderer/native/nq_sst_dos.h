/* SPDX-License-Identifier: GPL-2.0-or-later
 * Owned DJGPP/DPMI transport for the internal Voodoo1 control interface.
 */
#ifndef NQ_SST_DOS_H
#define NQ_SST_DOS_H

#include "nq_sst_identity.h"
#include "nq_sst_upload.h"

#include "nq_sst.h"

#define NQ_SST_DOS_MMIO_BYTES 4096U
#define NQ_SST_DOS_MMIO_PACKET_MAX_WORDS 60U
/* 60 keeps the largest one-triangle burst (45 words) and a steady fused
 * base+lightmap pair (about 56) inside the empty 63-slot FIFO with margin. */
#define NQ_SST_DOS_APERTURE_BYTES 0x1000000UL
#define NQ_SST_DOS_LFB_BASE 0x400000UL
#define NQ_SST_DOS_LFB_BYTES 0x400000UL
/* CPU download address window, not installed TMU memory capacity. */
#define NQ_SST_DOS_TMU0_BASE 0x800000UL
#define NQ_SST_DOS_TMU0_BYTES 0x200000UL

typedef enum {
    NQ_SST_DOS_OK, NQ_SST_DOS_INVALID, NQ_SST_DOS_BUSY,
    NQ_SST_DOS_PCI_ERROR, NQ_SST_DOS_NO_CARD, NQ_SST_DOS_BAD_BAR,
    NQ_SST_DOS_MAPPING_ERROR, NQ_SST_DOS_SELECTOR_ERROR,
    NQ_SST_DOS_UNSUPPORTED_CARD
} nq_sst_dos_result_t;

typedef enum {
    NQ_SST_DOS_EMPTY, NQ_SST_DOS_OPENING, NQ_SST_DOS_OPEN,
    NQ_SST_DOS_CLOSED, NQ_SST_DOS_FAULT, NQ_SST_DOS_PARKED
} nq_sst_dos_state_t;

typedef enum {
    NQ_SST_DOS_REQUIRE_UNMAP, NQ_SST_DOS_PROCESS_MAPPING
} nq_sst_dos_mapping_t;

typedef enum {
    NQ_SST_DOS_CONTROL_APERTURE, NQ_SST_DOS_GRAPHICS_APERTURE
} nq_sst_dos_aperture_t;

typedef struct {
    uint32_t physical, bar, bar_size, boards_found;
    uint32_t command_status, revision_class;
    uint16_t bdf;
} nq_sst_dos_pci_t;

typedef struct {
    uint32_t spans_effected, offset, words;
} nq_sst_dos_upload_fault_t;

typedef struct {
    uint32_t offset, value;
} nq_sst_dos_mmio_write_t;

/* PCI BIOS discovery of the first 121a:0001, its assigned BAR and board
 * count. BAR sizing uses the standard all-ones write/readback/restore
 * sequence and BAR0 is restored before return on every path that sized it;
 * no mapping, selector, delay, MMIO or device setup. The post-open
 * config-write whitelist (control/clock registers only) is unchanged.
 * Output changes only on success. A result is an observation, not a lease:
 * Open repeats discovery and validates any retained process mapping before use.
 * Raw revision/class and command/status do not establish TMU capabilities.
 * An SST-2 board (121a:0002) as the first 121a device is rejected as
 * NQ_SST_DOS_UNSUPPORTED_CARD before any BAR access or config write: the
 * owned driver is SST-1-only and never sizes, maps or resets an SST-2.
 * In a mixed-generation rig the first 121a device decides, so an SST-2
 * enumerated first falls back cleanly even if an SST-1 is also present.
 */
nq_sst_dos_result_t NQ_SST_DOS_Probe(nq_sst_dos_pci_t *output);

/* Zero-initialize. Single exclusive board owner; no reentrant calls. Selects
 * the first 121a device, which must be an SST-1 (121a:0001); an SST-2 first
 * device fails Open with NQ_SST_DOS_UNSUPPORTED_CARD. Control callbacks
 * always address one page.
 * GRAPHICS_APERTURE explicitly maps the complete 16 MiB board aperture.
 * No nearptr enable, CPU probe, MTRR or raw PCI port IO is used.
 * (BAR sizing happens inside Probe only, with restore.)
 */
typedef struct {
    nq_sst_io_t io;
    /* Set only before the first Open. REQUIRE_UNMAP is the safe default.
     * PROCESS_MAPPING explicitly retains one mapping until DPMI process exit,
     * for DPMI 0.9 hosts without the optional 0801h release service. Keep this
     * context alive and reuse it; never allocate/discard one per restart.
     */
    nq_sst_dos_mapping_t mapping_policy;
    /* Set before first Open; a parked mapping cannot change its extent.
     * Control callbacks remain limited to 4 KiB in both profiles.
     */
    nq_sst_dos_aperture_t aperture;
    uint32_t mapped_bytes;
    int mapping_reused;
    uint32_t physical, linear;
    uint16_t bdf, saved_command;
    int selector, mapped, command_changed;
    nq_sst_dos_state_t state;
    nq_sst_dos_result_t last_error, cleanup_error;
    uint32_t test_upload_fail_after_spans, test_upload_spans;
    nq_sst_dos_upload_fault_t test_upload_fault;
    int test_upload_fault_triggered;
} nq_sst_dos_t;

/* Bounded, aligned LFB read, relative to its 4 MiB aperture. Requires an open
 * GRAPHICS_APERTURE transport; does not synchronize GPU work or set LFB mode.
 * Output is unchanged on invalid access. No raw pointer/nearptr is exposed.
 */
nq_sst_dos_result_t NQ_SST_DOS_ReadLFB32(nq_sst_dos_t *dos, uint32_t offset, uint32_t *value);
nq_sst_dos_result_t NQ_SST_DOS_WriteLFB32(nq_sst_dos_t *dos, uint32_t offset, uint32_t value);
/* Explicit process-wide DJGPP nearptr opt-in for the engine's short LFB
 * borrows. Other transport APIs never enable nearptr. Recompute on every
 * borrow: no malloc/sbrk, callbacks, device submission or swap while held.
 * Output covers the 4 MiB LFB aperture only while the transport stays OPEN.
 * The existing process-wide nearptr capability is never disabled here. */
nq_sst_dos_result_t NQ_SST_DOS_LFBPointer(nq_sst_dos_t *dos, void **output);
void NQ_SST_DOS_IdentityIO(nq_sst_dos_t *dos, nq_sst_identity_io_t *io);
void NQ_SST_DOS_UploadIO(nq_sst_dos_t *dos, nq_sst_upload_io_t *io);

/* Explicit diagnostic hook. When armed, the upload callback reports failure
 * only after the requested number of real, successful TMU spans has been
 * issued. This tests quarantine after effects; it does not simulate a bus
 * fault during a DWORD store. Disabled by default. */
int NQ_SST_DOS_TestArmUploadFailureAfterSpans(nq_sst_dos_t *dos,
                                              uint32_t after_spans);
int NQ_SST_DOS_TestUploadFailureInfo(const nq_sst_dos_t *dos,
                                     nq_sst_dos_upload_fault_t *output);

/* Issue consecutive DWORD writes within TMU0's download address window.
 * Offset is relative to TMU0_BASE and encodes device download coordinates,
 * NOT a linear VRAM address. Requires an open GRAPHICS_APERTURE transport.
 * Validate the entire span before reading words or issuing any MMIO. Nonempty
 * input must be a DWORD-aligned readable host buffer, with representable
 * exclusive end; its storage/contents must remain valid for the whole call.
 * Zero words is a no-op (source ignored); aligned offset may equal TMU0_BYTES.
 * INVALID leaves device/context/source unchanged. OK means writes issued,
 * not GPU completion. Caller owns TMU initialization, format/LOD/address
 * setup, exclusion, FIFO synchronization and draining; none is provided here.
 * Uses DJGPP's scratch FS selector once per nonempty span (not preserved).
 * Do not call on an uninitialized TMU. No texture capability is established.
 */
nq_sst_dos_result_t NQ_SST_DOS_WriteTMU0Span32(nq_sst_dos_t *dos, uint32_t offset,
                                           const uint32_t *words, uint32_t count);

/* Submit a bounded scatter packet to the SST-1 MMIO register page. Requires
 * an OPEN GRAPHICS_APERTURE transport. Validate every aligned register offset
 * and the complete caller-owned packet before the first MMIO store. A nonempty
 * packet contains at most NQ_SST_DOS_MMIO_PACKET_MAX_WORDS DWORD entries and
 * must remain aligned, readable and unchanged for the call. Zero entries are
 * a no-op and ignore the source pointer. Uses DJGPP's scratch FS selector once
 * per packet (not preserved), then performs only far DWORD stores. This does
 * not reserve PCI FIFO credits, drain the device, or report a bus fault after
 * validation; the caller owns FIFO accounting, ordering and quarantine.
 */
nq_sst_dos_result_t NQ_SST_DOS_WriteMMIOPacket32(nq_sst_dos_t *dos,
    const nq_sst_dos_mmio_write_t *writes, uint32_t count);

nq_sst_dos_result_t NQ_SST_DOS_Open(nq_sst_dos_t *dos);
/* Shut down any owned control device BEFORE closing its transport. Callbacks
 * reject access after close begins. Failed releases retain resources/FAULT
 * for a retry; never discard that context or mistake it for successful cleanup.
 * PROCESS_MAPPING closes to PARKED with mapped=1 and no live selector; Open
 * reuses that mapping only for the same BDF/BAR/extent. It is NOT an unmap success.
 */
nq_sst_dos_result_t NQ_SST_DOS_Close(nq_sst_dos_t *dos);


#endif
