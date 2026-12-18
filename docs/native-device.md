# Native Voodoo device development

The `NQ_SST_*` device primitives and owned provider are integrated with the
Quake frame renderer by the `native-3dfx` / `owned-sst1` development build. The
complete game link uses the project-owned backend and does not link the
external `libglide2x.a`; the software renderer remains the shipping default.
DOSBox-X low-level SST-1 emulation is the active renderer acceptance
environment. It does not establish physical-silicon qualification, which is
unavailable and outside the current plan. Current integration and outstanding
release gaps are tracked in the [DOSBox-X scorecard](../../docs/3dfx/dosbox-only-scope-and-score-2026-12-06.md)
and [owned-backend validation report](../../docs/3dfx/owned-full-game-integration-validation-2026-12-10.md).

## Raster MMIO packet transport

The owned rasterizer reserves FIFO credits through its existing device path,
then submits each bounded register packet through
`NQ_SST_DOS_WriteMMIOPacket32`. The DOS transport validates the open graphics
aperture, mapping, packet length, source alignment and every 4 KiB register
offset before the first store. A valid packet uses one DJGPP scratch-selector
setup followed by far DWORD writes. The packet API does not reserve or drain
the SST-1 FIFO and cannot report a bus fault after validation; FIFO accounting,
ordering and failure quarantine remain with the raster/device caller.

The host transport fixture checks scatter ordering, one selector setup,
empty-packet behavior, bounds and invalid-later-entry rejection without partial
MMIO writes. The provider fixture keeps its per-register fault injection by
adapting packets into individual mocked writes. A current-head DOSBox-X phase
profile shows lower diagnostic register-write time after batching, while LFB
image comparison and uninstrumented performance acceptance remain open; see
the [packet-batch report](../../docs/3dfx/current-head-native-raster-packet-batch-e1m1-dosbox-x-2026-12-13.md).

## CT2d: raw identity observations

The asset-free diagnostic accepts `NQCTRL.EXE --identity` (protocol v24).
It uses the existing 4 KiB PCI/DPMI transport and five open/close lifetimes;
duplicate or mixed diagnostic modes return DOS status 2 before opening it.
Each observation retains PCI class/revision at config offset 8, init-enable at
`0x40`, status and, only when DAC/checksum remapping is off, FBI-init3.
The memory-type field is reported as a numeric code, including unknown codes;
it is not converted into installed capacity, timing or a board profile.

No control initialization, MMIO/configuration writes, DAC access, clocks,
texture upload or rendering occur in the identity reader. The transport may
enable/restore PCI memory decoding and retains its explicit process-lifetime
mapping policy. The caller must exclusively own the board. The reader makes
at most four callbacks, or three when remapped; these bounds cannot stop a
BIOS/PCI transaction that never returns. Failure leaves its output unchanged.

TMU count/revision/bytes, DAC part and DRAM grade remain `UNOBSERVED`; the board
profile remains `UNQUALIFIED`. No subsystem/class lookup is allowed to turn
these observations into an exact retail model or a safe startup profile.
The [workspace reference review](../../docs/3dfx/dos-tmu-reference-review.md)
explains the register, address-unit and destructive-probe corrections.

Acceptance, 2026-11-20:

- [x] Shared diagnostic-reader fixture checks the exact bounded read routes,
  both remap states, seven errors after callback-output modification, invalid
  inputs and unchanged failed output, with no write/delay callbacks supplied.
- [x] All nineteen native host fixtures pass; the unchanged eight-object
  library passes its 6575-instruction i486 proof. Ownership and input tests pass.
- [x] Complete v24 diagnostic proof passes: 45202 relocated instructions,
  645 startup rows and 9207 provider instructions, zero exemptions. Qualified
  image `out/ct2d-native/build/NQCTRL.EXE`, SHA-256
  `4790115fac81de849c0e4aae7d18702c38abf6c9c9f6e3af0a0b9da47950ec20`.
- [x] DOSBox-X: five observations, no-card rejection and three mixed/duplicate
  mode controls pass. Existing twenty camera scenes retain their color/depth
  hashes. This is emulation, not physical hardware or native Quake acceptance.

The header lives with diagnostic fixtures and is compiled into the actual
diagnostic; it adds no production export, native library source or engine hook.
CT2d completes observation tooling only; CT2/O1-O6 and TMU initialization remain
open. Workspace launch instructions and exact private receipts are recorded in
the [DOSBox-X guide](../../docs/3dfx/dosbox-x-voodoo.md#raw-identity-observations).

## F1: spatial screen fade

`NQ_SST_FadeRect` covers an exclusive nonempty rectangle within 640x480 using
two untextured triangles and screen-coordinate stipple. It replaces pixels
where `(x & 3) != ((y & 1) << 1)` with the caller's RGB24 mapping of palette
index zero. Pattern phase is absolute, not relative to the rectangle. Depth
testing/writing, texturing, fog, blending and dithering are disabled; successful
calls preserve auxiliary depth and depth readiness. Both draw targets use the
same bounded synchronous 21-write protocol, retaining ownership on failure.
All vertices are validated inside the rectangle; its convex triangles need
no scissor. The initial 23-write version unnecessarily enabled clipping; the
F2 full-screen test exposed DOSBox-X's exclusive right-endpoint clipping bug.

The host fixture checks the 32 mask cells against the software predicate,
504 rectangles, both sorted command signs, state transitions and all IO fault
positions. DOS GPU pixels are separate F2 acceptance. See the workspace
`docs/3dfx/screen-fade.md` for current evidence and integration limits.
All eleven host suites, 13 ownership controls and five input-integrity tests
pass. The updated 25-export library has 5376 audited i486 instructions, no exemptions
and no unresolved direct calls. Receipt:
`out/native-core-tb1twy2d/native-core-report.json`.

## F2: native DOS fade verification

The v15 `--fade` diagnostic passes 40 cases in five mode/control lifetimes,
alternating front/back and all four x87 rounding modes. It checks full-screen
and odd-origin replacement, nonblack index-zero color, repeated application,
single replaced/retained cells, stale Gouraud/W state and transitions to
ordinary depth-tested triangles, fastfill and depth clear. Three complete
frames cover front, back and the final composite; remaining cases check the
64x64 test region and all screen-border pairs. Selected color, auxiliary
depth and untouched other color are compared exactly.

The final three 614400-byte planes match the separate host oracle; decoded
color/depth inspection passes. Closed `NQFSTEP.TXT` stage checkpoints survive
timeouts; ordered per-case markers and clean completion are also required.
All five control-word scopes preserve active and restored words after render
and invalid-input rejection. The same image passes absent-card, existing
Gouraud and camera controls with unchanged captures.

`out/native-diagnostic-ztvcpjyo/build/NQCTRL.EXE`, SHA-256
`08a6c37b656a79528823ea460290095e8cccf8c628e6b58424fc1fd94fd1bcf5`,
has 34771 audited relocated instructions, 645 source-bound startup rows and
9207 provider instructions, zero exemptions. Workspace evidence is under
`out/3dfx-screen-fade/final-*`, with hashes and exact readback scope recorded
in its fade document. This is DOSBox-X built-in DOS/CWSDPMI evidence only:
no physical MS-DOS, menu, audio, texture or Quake gameplay acceptance.

## A1: solid-alpha rectangle submission

For the independent solid-alpha prerequisite, `NQ_SST_BlendRect` adds bounded
RGB24/alpha overlays on the selected buffer. Alpha zero validates then emits
no IO; 255 is opaque; intermediate values select SST1 RGB source-alpha and
one-minus-source-alpha. The common rectangle path keeps the fade's 21 writes
and uses 20 for nonzero blends, without scissor, texture, fog, dither, stipple
or depth/auxiliary writes. Depth readiness and fault ownership retain the
existing contract. This does not select the engine palette/gamma policy.
Workspace `docs/3dfx/overlay-blending.md` records A1/A2 acceptance and the
distinction between emulator arithmetic and physical blending precision.
All twelve host suites pass, including 512 alpha/buffer and 504 rectangle
cases, validated no-ops/endpoints, all 34 IO failure positions and transitions
to/from existing drawing. The unchanged fade protocol fixture passes. The
six-object/26-export library has 5469 audited i486 instructions, zero
exemptions and no unresolved direct calls. Receipt:
`out/native-core-xm157zkr/native-core-report.json`. DOS pixels remain A2.

## A2: DOS solid-alpha verification

The A2 v16 `--blend` diagnostic now passes five cases in each of five lifetimes:
5120 alpha tiles cover all values, repetition and both color orders, followed
by composites with odd origins, single pixels and post-blend opaque drawing.
Selected/other color and auxiliary depth are checked exactly, with the full
final frame and explicit region/perimeter checks on prior composites. All
three 614400-byte exports match the independent emulator-arithmetic oracle.
Decoded color/depth inspection passes. Five x87 control-word scopes preserve
active/restored values after rendering and alpha-256 rejection.

`out/native-diagnostic-yrl8ykug/build/NQCTRL.EXE`, SHA-256
`627ec94a4e906c67209d2fc7e73b174ad7f5171b6cf56155718536815dde6a7f`,
passes complete i486 proof: 36167 relocated instructions, 645 startup rows,
9207 provider instructions, zero exemptions. The same image passes absent-card,
fade and Gouraud regressions with unchanged prior capture hashes. Workspace
`out/3dfx-overlay-blend/acceptance.json` binds image, source and run identities;
its overlay document records exact hashes and scopes. This is built-in
DOS/CWSDPMI under DOSBox-X only, not physical precision, effect integration,
Glide ABI, texturing or Quake gameplay acceptance.

## C1: complete CLUT upload

`NQ_SST_SetCLUT` supplies the separate C1 complete-table upload contract:
33 RGB24 entries are validated/snapshotted before IO, then submitted with
bounded drains. It requires MODE_READY, preserves raster state/draw target
and depth readiness on success, and retains FAULT/ownership after partial
failure. It chooses no curve or retrace/frame-atomic policy and does not
alter the existing Mode640 identity-CLUT initialization order.
Workspace `docs/3dfx/clut-upload.md` records qualification and the critical
limit: CLUT correction occurs during refresh, and the pinned emulator's
tagged CLUT handler is inactive. Raw framebuffer equality is not gamma evidence.

All thirteen host suites pass, including 514 complete tables, source mutation
after snapshot, all 33 invalid-entry positions, 47 injected IO failures and
pre/post-submit timeouts. The six-object/27-export library has 5521 audited
i486 instructions, zero exemptions and no unresolved direct calls. Receipt:
`out/native-core-wsycmcae/native-core-report.json`. This accepts submission
behavior only; C2 and displayed-gamma acceptance are separate.

## C2: native DOS CLUT submission verification

Protocol v17 adds `--clut-upload`. Five mode/control lifetimes alternate
front/back targets. Each submits four complete tables through the production
API: identity, inverse, separate red/blue and identity restoration. Tracing
forwards actual DOS MMIO, rejects unrelated register/PCI/delay operations,
checks all 660 packed CLUT words and restores the original callbacks on every
return. All 64x64 selected color and depth pixels remain unchanged after each
upload. The final RGB/depth planes and canonical-LF word trace match separate
host oracles. Five x87 scopes cover all four rounding modes at 53-bit precision,
including zero-IO invalid-input rejection and control-word restoration.

`out/native-diagnostic-00clyqqj/build/NQCTRL.EXE`, SHA-256
`cf1aa780aabea3a46ccc217b29876cebe900dc3f5d5e379dcf2d47c3e75a2dc5`,
passes complete i486 proof: 37138 relocated instructions, 645 startup rows,
9207 provider instructions, zero exemptions. The same image passes no-card
and existing alpha-blend controls with all three A2 capture hashes unchanged.
All 23 workspace launcher and 40 distribution controls pass. Workspace
`docs/3dfx/clut-upload.md` records exact run/capture identities and the local
`out/3dfx-clut-upload/acceptance.json` source/image/run binding.

This is DOSBox-X built-in DOS/CWSDPMI evidence only. Its tagged CLUT handler
is inactive, and stored LFB pixels precede CLUT scanout. The report therefore
requires `displayGammaValidated=false` and rejects a claimed gamma pass.
No physical DAC, scanout, curve policy, audio, texturing, Glide ABI or Quake
gameplay acceptance follows from this submission check.

## T8: nonwrapping texture base preparation

`NQ_SST_TextureBase16` encodes only an eight-byte-aligned, nonnegative virtual
base after the existing canonical-plan and single 1/2 MiB bank placement checks.
It rejects negative virtual bases, so it never selects the disputed wrapping
mask. Its word is below `0x40000`; both candidate field widths retain every bit.
The DWORD output must be aligned/disjoint from the host plan and remains
unchanged on failure. This is CPU resource preparation, not MMIO, allocation,
readiness, detection or sampled-texture acceptance. Existing signed placement
results retain their original contract. No software engine code changes.

All fourteen host suites pass: the new fixture covers 266 layouts/324 wider
rejections, 12912 independent mip/mask address reconstructions, all 245761
aligned starts for a 256-square LOD0 image in 2 MiB, negative/limit/alias and
unchanged-output controls. Thirteen ownership and five input tests pass.
The six-object/28-export library has 5576 audited i486 instructions, no
exemptions or unresolved direct calls. Receipt:
`out/native-core-nmfggh6p/native-core-report.json`. Workspace
`docs/3dfx/texture-storage-contract.md` records references and boundaries;
T9 is the separate DOS execution item. TMU initialization and physical
sampling remain unqualified.

## T9: DOS base-word verification

Protocol v18 adds `--base-prep`: five lifetimes exercise 1330 admitted
layout/format/partial-chain cases, 1620 wider rejections and 18620 placement
checks, plus six preflight controls per lifetime. The final 3724 ASCII/LF
records exactly match the independent host virtual-texel-sum oracle. The
245660-byte `NQBASE.TXT` has SHA-256
`1aadc79635b25dd7d05bbfb5aee256e462c9f30a806d7724f6fbf9270f623891`.
Closed checkpoints, ordered control lifetimes, normal completion and exact
captures are all required; a single status marker is insufficient.

`out/native-diagnostic-j_0ckw9g/build/NQCTRL.EXE`, SHA-256
`c1b251f111baa823384d9d4e7a4194e0f6d8c57b6e69bd297c1138442253bc8a`,
passes complete i486 proof: 37874 relocated instructions, 645 startup rows,
9207 provider instructions and zero exemptions. The same image passes the
no-card control and native GPU/CLUT regression with all three C2 capture hashes
unchanged. All 24 workspace launcher tests pass. The local aggregate
`out/3dfx-base-prep/acceptance.json` binds source, fixtures, image and runs;
workspace `docs/3dfx/texture-storage-contract.md` records exact identities.

This accepts CPU preparation under DOSBox-X built-in DOS/CWSDPMI only.
No `texBaseAddr` or texture-memory write is issued, bank sizes are synthetic
inputs, and the report keeps rendering unimplemented. The separate regression
uses native untextured GPU commands with no game/software fallback. No TMU
startup, RAM detection, sampled texture, physical MS-DOS or Quake demo
acceptance is implied. The external TMU/board and scanout gates remain open.

## P0.2: admitted source and build inputs

`tools/native-reference/manifest.json` locks Linux revision
`4405c18c95d2d0f99f6c581ef0ee8591a1aa6ccd`, both device files and the full GPLv2
license/metadata. Git blob IDs, SHA-256 and byte counts were independently
matched against the upstream Git tree. Files are unchanged source references
under `tools/`, outside the engine's recursive `src/` compilation. There are no
local patches or copied kernel headers. Their GPLv2-only terms and original
copyright/contributor notices remain intact.

Primary source:
[sstfb.c](https://github.com/torvalds/linux/blob/4405c18c95d2d0f99f6c581ef0ee8591a1aa6ccd/drivers/video/fbdev/sstfb.c),
[sstfb.h](https://github.com/torvalds/linux/blob/4405c18c95d2d0f99f6c581ef0ee8591a1aa6ccd/include/video/sstfb.h),
[GPLv2](https://github.com/torvalds/linux/blob/4405c18c95d2d0f99f6c581ef0ee8591a1aa6ccd/LICENSES/preferred/GPL-2.0).
The header's legacy `GPL-2.0` SPDX means GPLv2 only. The kernel syscall exception
does not relicense a framebuffer driver port.

The manifest classifies all eleven direct includes. Linux aperture ownership,
module/framebuffer registration, sysfs, option parsing and ioctls are excluded.
PCI configuration, mapped MMIO, delays and fixed-width types need owned DOS
services; debug macros and implicit kernel `BIT` helpers need local equivalents.
`sstfb.h` itself includes no other file, but its Linux structs/ioctl macros are
excluded from the port. This is a bounded adaptation, not a Linux runtime.

Initial port scope: Voodoo1 register definitions, integer PLL calculation,
bounded status waits, DAC identification/programming, fixed 640x480 timing,
initialization and recovery. Preserve the TI/AT&T/ICS alternatives until board
evidence narrows them. Voodoo2 code is reference material for later qualification.
Owned interfaces belong in `src/renderer/native/`; no external SDK ABI is copied.
Register definitions/calculation derived from these files retain GPLv2-only
notices and record their changes. No MAME, wrapper or vendor material is admitted.

The pinned DJGPP family remains `tools/dos-toolchain.json`; DOS code targets
i486, 32-bit COFF/DPMI and little endian. No new target library, source generator,
NASM, make, Linux service or runtime CPU dispatch is required by this port scope.
Target CRT/libc/libm/libgcc and loader source retain the distribution duties in
[distribution requirements](distribution.md). The existing CPU-guard verifier
also needs a user-supplied native Windows GCC on the build host; it is not a DOS
runtime dependency. The local available WinLibs compiler reports 12.2.0,
`x86_64-w64-mingw32`, SHA-256
`abdc94dc3c2ec31cccf720a086ee20276d4c840972e454921352143b49ee72f4`.

## Required corrections before executable device code

- Replace the unbounded upstream idle loop with an explicit finite read budget
  and propagate failures through DAC access and initialization.
- Reject invalid/overflowing PLL inputs before shifts/multiplication. The
  upstream loop can evaluate a negative shift after an out-of-range request.
- Preserve VGA pass-through until initialization succeeds. Recover partial
  initialization even when no DAC is detected; upstream marks this unsafe.
- Do not read/write back all init registers indiscriminately: upstream warns
  that some reads return pin state instead of writable configuration.
- Do not copy destructive framebuffer-size probes into default detection.
  Qualify memory and front/back/depth allocation deliberately for a 3D renderer.
- Keep new C files outside software source sets; recursive discovery otherwise
  changes source counts and may link unqualified device code into software.

## Acceptance and evidence

- [x] P0.2: exact admitted source/license identities and all include dispositions.
- [x] P0.2: target compiler/runtime identities and excluded dependencies recorded.
- [x] P0.2: offline integrity check and five dependency acceptance tests pass.
- [x] P0.3a: owned device interface, checked PLL and bounded idle poll; host
  mock/oracle tests and strict source-bound i486 COFF proof.
- [x] P0.3b: bounded DAC/control initialization and recovery; three protocol
  models and 1,213 injected I/O failures/retries pass. Hardware remains untested.
- [x] P0.3c: baseline control-library source closure, export contract and exact
  archive payload qualified. DOS callbacks and full executables are outside
  this library's qualification and still require their own proofs.
- [x] P0.4: isolated control-library build with the current DOS toolchain;
  identical objects/archive reproduced from a Git-free source snapshot.
- [x] P0.6a: DOS transport implemented; host fault/resource tests and strict
  i486 object proof. Linked DOS runtime/device acceptance is still outstanding.
- [x] P0.6b: linked diagnostic, full startup/runtime/provider proof, and five
  native DOSBox-X transport cycles plus a protected-mode no-card control.
- [x] P0.6c: five native DOSBox-X ICS DAC/control initialization and shutdown
  cycles, with explicit identity/ownership checks and no-card validation.
- [x] P0.6d0: bounded NOP/whole-GPU/FIFO drain; host failure cases and five
  native DOSBox-X drain cycles pass. No rendered pixels are claimed.
- [x] P0.6d1a: explicit graphics mapping, checked LFB read transport and full
  DOS audit; emulated graphics/control mapping and absent-card cases pass.
- [x] P0.6d2a: sorted flat triangles and explicit depth clear/test; host vertex/
  failure tests and five native emulated color/depth cycles pass.
- [x] P0.6d2c1: per-vertex Z gradients and fractional-coordinate correction;
  host oracle/fault tests and five eight-case emulated readbacks pass.
- [x] P0.6d2d1: bounded double-buffer submission/completion and front/back
  pixel independence in DOSBox-X. Actual retrace timing remains open.
- [x] P0.6d2c2a: bounded W-buffer setup, range encoding and gradient/intersection
  readbacks in DOSBox-X. Camera policy and scene acceptance remain open.
- [x] P0.6d2c2b1: bounded camera clipping/projection library; independent host
  ray coverage, weights/shared-edge tests and strict i486 object proof pass.
- [x] P0.6d2c2b2: native DOS/GPU camera-scene readbacks and coarse x87 control-word
  restoration pass in DOSBox-X. Full game camera policy remains unaccepted.
- [x] P0.6d2b-T: bounded TMU0 DWORD span transport; host/fault and strict i486
  image qualification, with existing untextured DOSBox-X regression checks.
  No executed texture-write, initialization or sampling acceptance.
- [ ] P0.5/P0.6: physical 486DX/Voodoo1 setup and E1-E4 acceptance.

Run `python tools/check-native-inputs.py` and `python tools/test-native-inputs.py`.
P0.2 closes the source-input gate; it does not qualify an unbuilt port. The owner
reports no physical hardware is available. Physical initialization, recovery,
rendering, demo1/2/3 and performance acceptance remain unverified.

Validation: the offline lock check and all five dependency tests pass; existing
source-layout (182 production units) and header-dependency (83 production C
files) checks pass unchanged. The whole-document checker repeats its existing
unindexed `2026-10-25-mip0-fully-flat-blocks-promoted.md` ledger finding; no new
document finding was reported. No DOS/device code was executed for P0.2.

## P0.3a: checked core and isolated source ownership

`nq_sst_core.c` adapts the integer PLL and idle-poll operations; its per-file
origin/license is recorded in `tools/native-reference/port-origins.json`.
The owned `nq_sst.h` interface has no vendor ABI. Both operations have explicit
failure results. Clock requests reject overflow/negative-shift cases, enforce
common DAC limits, actual VCO limits and 0.5% maximum clock error, and preserve
output on failure. Polling requires five consecutive idle reads, bounds the
total read count and propagates I/O errors. These two operations issue no writes.
The status predicate is FBI-only, as in the admitted initialization driver;
it must not be used as a complete GPU/TMU frame fence. The budget bounds the
number of callback calls, assuming each call returns; it cannot recover a PCI
transaction that hangs the host bus.

`tools/native-build.json` declares an independent source set and i486/x87 flags,
with newer CPU extensions disabled. Software/benchmark discovery excludes the
native directory before source-count checks. The software product retains its
83 C/82 standalone/98 total assembly input counts and selects no native unit.
This is a prerequisite for adding device code, not renderer dispatch.

The host C tests compare every integer-kHz request against an independent
rational oracle for Glide's selected divider and minimum fractional-ratio
error rule. They check invalid requests and exercise polling
reset/timeout/transport failures. At a 25.175 MHz request both implementations
select M=125/N=7/P=3 (25.255 MHz calculated output); this verifies software
selection, not a physical DAC's clock output.
They run as a Windows host program with mock I/O. DJGPP then emits the actual
32-bit assembly/COFF, and existing byte/relocation and instruction tools verify
it without any exemption. Initial result: one object, 216 compiler instructions,
zero forbidden or unknown instructions. This is not a linked DOS image or
physical-board test. DAC initialization and the DOS transport remain separate.

```powershell
python tools/test-native-core.py --host-compiler <native-Windows-GCC>/bin/gcc.exe
```

The full engine runner includes this compiler-dependent check; no new native
compilation is added to `-HostOnly` (the existing DJASM host-helper check still
needs Windows GCC). Temporary reports/executables stay
under ignored `out/native-core-*`. Host instruction choices are not DOS evidence.

A software `i486-release` build with the isolated source sets passed the full
source-bound image/startup/provider audit: 166,288 relocated instructions,
645 startup rows and 9,207 provider instructions, zero exemptions. It is a
development build from the P0.3a working snapshot, not a published release or
native renderer. No native object entered its selected source set. Existing
source-layout and header-dependency checks also pass with the new independent
unit present (183 grouped units / 84 C files on disk; shipping input counts
remain 83 retained C). No gameplay, visual or physical-board test is claimed.

## P0.3b: bounded Voodoo1 control initialization

`NQ_SST_ControlInit` uses the owned callback interface and requires an exclusively
owned, identified Voodoo1 with a mapped/enabled register BAR. The caller supplies
a zero-initialized device. The library implements the admitted TI TVP3409,
AT&T ATT20C409 and ICS5342 identification/graphics-PLL protocols, a fixed 50 MHz
graphics clock and conservative PCI read/write waits. All DAC attempts and FBI
polls are bounded. Initialization always keeps VGA pass-through enabled.

`CONTROL_READY` means control initialization only. Video stays reset, textures
stay disabled and no framebuffer/texture memory is probed or written. There is
no video mode, GPU completion fence, TMU initialization or Quake rendering yet.
Voodoo2 and later cards are not admitted by this interface's caller contract.

Every transport error propagates. Partial initialization invokes cleanup, which
records its own failure independently of the original error. It attempts reset,
VGA pass-through, DRAM refresh, disabled video clock and closed init/FIFO writes.
If TI/AT&T indexed mode may have been entered, a bounded normalization restores
normal addressing and the saved pixel mask before the independent reset steps.
Cleanup does not treat a remapped DAC read as DRAM configuration if clearing the
remap failed. Persistent errors retain `FAULT` and ownership for an explicit
cleanup retry; callers must not report recovery or release the I/O context then.
Successful shutdown is idempotent. No arbitrary previous DAC/GPU state restore
or recovery from a hung physical PCI transaction is promised.

The host protocol model exercises all three DAC paths, unknown DAC, startup
timeout, indexed-mode timeout, reinitialization, repeated shutdown and a
persistent failed transport. All 1,213 one-shot I/O failure sites propagate the
original error, recover at the modeled interface and permit a subsequent retry.
The same runner qualifies both DJGPP COFF objects: 1,487 decoded instructions,
zero forbidden/unknown instructions and zero exemptions, with exact source and
relocation proofs. This checks the protocol implementation and compiler output;
it does not validate real DAC identification, clock settling or VGA recovery.

The 2026-11-21 cold-start follow-up now asserts VIDEO reset before FBI/FIFO
reset, then releases FIFO before FBI/GRX reset. A device-write trace assertion
guards that order. The updated three-DAC failure matrix, DOS 486 control observer,
five Voodoo-present DOSBox-X control lifetimes and a DOSBox-X no-card case pass.
These checks establish source/model consistency and bounded emulated control
behavior; they do not qualify physical reset timing, DAC lock or recovery.

## P0.3c: reproducible control-library qualification

`tools/build-native.py` builds only the declared native source set with the
existing pinned DJGPP compiler, assembler, linker, archiver and symbol tool.
It checks source origins and primary-reference integrity, records source/header,
configuration, qualifier and tool hashes, and proves the actual compiler
assembly/COFF before instruction classification. No source/object exemption or
CPU-fault probe is enabled. Output must be a new directory.

The original owned ABI exported four functions; P0.6d0 adds the fifth,
`NQ_SST_Drain`. `native-build.json` declares the current export contract;
P0.6d1b adds two mode/fill exports.
`NQSST1.A` contains only the two qualified objects; extracted payloads must be
byte-identical to them. The verifier uses actual extracted files because the
Windows archiver's stdout path translates LF bytes. It never normalizes binary
contents. Forcing every declared export through the actual archive index into
a relocatable link leaves zero unresolved direct dependencies; implicit runtime
or foreign-library calls are rejected.

Real COFF negative fixtures verify that CPUID and an unresolved helper call
cannot receive a success manifest. These fixtures are never executed. Native
behavior tests now use this same builder, avoiding a separate compilation/proof
path. Repeat builds refuse existing output rather than overwrite evidence.

```powershell
python tools/build-native.py --output out/native-control-qualification
python tools/test-native-build.py
```

This qualification covers the declared Voodoo1 control library, not arbitrary
caller-supplied I/O callbacks. A DOS transport must independently qualify PCI,
DPMI mapping, timing, cleanup and its linked runtime/startup. Video modes, TMU
and raster submission are later work. No physical compatibility is inferred.

## P0.4: toolchain and source-archive reproduction

The standalone builder uses the existing pinned DJGPP compiler/assembler and
target `ar`, `ld`, `nm` and disassembler, Python and the existing PowerShell
instruction audit. It builds two flat, uniquely named objects into `NQSST1.A`.
Its forced-export `ld -r` check produces `NQSST1.OBJ` as link evidence, not a
DOS executable. No makefile, NASM, generated C source, vendor SDK, network or
Git metadata is needed to build this library. Native Windows GCC is needed
only for the separately run host behavior tests.

The pinned archiver defaults to real timestamps. Initial reproduction yielded
identical COFF objects but different archive headers. Explicit `ar rcsD` now
zeros archive timestamps/owner metadata. Independent working-tree and Git-free
source-snapshot builds produced byte-identical original four-export objects and
`NQSST1.A`, SHA-256
`a35fa3b321e6d9f76fa2dbaa711dd867a33d922fb61493b82806cd87c6353cf3`.
Reports include input, tool, object, library and qualification-script hashes;
paths in reports are local evidence and are not expected to be byte-identical.
Reusing an existing output directory is rejected.

Validation retains two audited objects, 1,487 compiler instructions, no
above-i486 or unknown instructions, no exemptions and no unresolved direct
dependencies. Host PLL/protocol/failure tests and the two CPU/dependency
rejection tests pass. A source snapshot with no `.git` builds using the same
command as the working tree. This is reproducible library acceptance only.

## T4: CPU preparation of 16-bit TMU0 download rows

`nq_sst_texture.c/h` adds an owned layer between canonical texture payloads and
the bounded DOS span writer. `NQ_SST_DownloadPlan16` validates every used host
level and produces compact per-level word offsets, row lengths, row counts and
TMU0 download offsets. `NQ_SST_DownloadPack16` packs the whole chain into
caller-owned aligned DWORD storage once, with no per-row planning or heap.
All capacities, address arithmetic and output/input aliases are checked before
either output changes. Failure preserves both outputs; tails remain untouched.
Input bytes may be unaligned. A one-texel row uses only its two source bytes,
with a zero high half instead of reading the next row or past the final mip.

RGB565 and ARGB1555 use the same 16-bit transfer addressing. The eventual
caller must select matching format/aspect/LOD/base state, ordinary coordinate
downloads, unsplit levels and disabled word/byte swapping/direct writes.
Row destination is `download_offset + row * NQ_SST_DOWNLOAD_ROW_STRIDE`;
its source is `words + word_offset + row * row_words`. Submit each row
separately through the bounded TMU0 writer after initialization/synchronization.
Do not submit the compact whole-chain buffer as one contiguous device span:
row/LOD address gaps are meaningful. Packed sizes are not VRAM allocations;
the full 256-square chain is 43691 DWORDs, including the final narrow row.

Functional address/lane facts come from SST1 rev1.61 section 8. No vendor
implementation/header/table was copied; prior initializer exposure is disclosed
in `port-origins.json`. No device IO, memory timing, palette programming,
texBaseAddr calculation, physical allocation, sampling or capability is added.
INDEX8 is deliberately rejected pending its own palette/revision contract.

T4 host acceptance covers 590 shape/format/partial-chain combinations. An
independent address/texel oracle checks every packed word and encoded LOD/T/S
address, all narrow rows, source/tail preservation, all used metadata fields,
null/short/misaligned/wrapping spans and every output/input alias class.
All eight native host suites and 13 source-ownership controls pass. Source
layout passes with 189 production units. The six-source library has 20 exports,
4902 audited i486 instructions, zero exemptions and no unresolved direct calls.
Local receipts: `out/native-core-gk2nykf4/native-core-report.json` and
`dos/native-build-manifest.json`. This is CPU/target-library acceptance only;
executing these helpers in DOS is the next item. TMU init/upload/sampling and
physical-board acceptance remain open.

## T5: DOS download-row preparation qualification

The v12 diagnostic adds `--download-prep`, executing T4 on synthetic converted
payloads in 32-bit DOS. Seven shapes and two formats cover 14 cases/76 supplied
levels per control lifetime, repeated five times: 70 cases, 380 supplied mip
levels and 35 rejected calls. Shapes include both 8:1 orientations, narrow
one-texel rows, a partial chain and the smallest mip. Every DWORD and LOD/T/S
address is checked against separate target arithmetic; input padding, output
tails and unused descriptors are checked. Seven preflight controls preserve
both outputs, including a wrapping source pointer on the actual 32-bit target.

The final lifetime writes three synthetic DWORD payload/row-plan pairs:
`D565.RAW/TXT`, `D1555.RAW/TXT` and `DNARROW.RAW/TXT`. RAW is little-endian
DWORDs; TXT is explicit ASCII/CRLF with count/word total and per-level offsets,
row sizes/counts and encoded download offsets. The workspace launcher generates
all six expected files independently and compares every byte. Full-chain
payloads are 174764 bytes each; the 1x8 four-level payload is 60 bytes.

The exact image is `out/native-diagnostic-z8a4dfk5/build/NQCTRL.EXE`, SHA-256
`321d98f0838ccf0910ed0d6bc42e9a03e34e3f3c73cbe78e2f0c1a8a5f59089f`.
Eight project and 140 runtime objects pass complete source/relocation proofs:
31941 relocated instructions, 645 startup rows and 9207 provider instructions,
zero exemptions. The additional `fprintf` wrapper uses existing admitted
runtime source proof; no runtime allowance or binary dependency was added.

DOSBox-X preparation and absent-card runs pass. Existing camera color/depth
and all three T3 preparation payload hashes remain unchanged with this v12
image. Workspace evidence is under `out/3dfx-download-prep/`: `preparation/`,
`absent/`, `camera-regression/` and `texture-regression/`. The acceptance receipt
binds current diagnostic inputs, launcher and all four runs to that image.
All 18 launcher tests and 40 distribution tests pass. The document checker
retains only the pre-existing unindexed ledger finding.

This mode reports `RENDERING=NONE` and `DOWNLOAD_DEVICE_WRITES=DISABLED`.
It enters no display mode, calls no TMU span writer and accepts no physical
allocation, initialized TMU or sampled image. Native GPU camera regressions
are untextured and standalone; no software game fallback or game assets are
staged. Physical hardware, textured Quake and demo performance remain untested.
The next device milestone needs the reviewed TREX reset/clock/memory/recovery
contract and separately scoped sampling and physical timing evidence.

## T6: initial restricted storage accounting and placement (historical v13)

Protocol v28 supersedes the 2:1 limit described in this historical milestone.
The current owned API uses the SST-1 section 8 size table through 8:1; see the
[current storage contract](../../docs/3dfx/texture-storage-contract.md#protocol-v28-sst-1-table-through-81)
for host, DOSBox-X and narrow-tail sampling evidence. Physical footprints and
the pinned MAME discrepancy remain open.

`NQ_SST_StoragePlan16` validates a canonical 16-bit host plan and returns native
storage byte offsets/quanta, total size, first/last LOD and a separate prefix
for skipped larger virtual mips. Square and 2:1 shapes in either orientation
are accepted; wider shapes and indexed formats are rejected. The profile uses
two bytes per texel with a minimum four-texel storage quantum, computed without
importing a vendor table. Unused descriptors are zero; failures preserve output.
Input shape must describe the texture's original aspect: relabeling a narrow
tail of a wider texture does not qualify that original texture for this profile.

The restriction is deliberate. SST1 rev1.61 section 8 and pinned MAME revision
`d19b5702bdbd1e6c14ecd522e9236154468fc4ef`, `voodoo_render.cpp`, disagree on
some wider narrow-mip sizes. Section 5.53's base field and its wrapped example
also differ; MAME's default mask follows the wider interpretation. Neither
physical correctness nor register encoding is inferred from this comparison.
No emulator implementation/header or vendor table was copied. Provenance and
prior vendor initializer exposure remain explicit in `port-origins.json`.

`NQ_SST_PlaceTexture16` checks a caller-selected eight-byte-aligned [begin,end)
inside one caller-qualified 1 or 2 MiB bank. It does not allocate, reserve,
probe capacity or manage in-flight ownership. Its signed virtual base coordinate
plus the skipped prefix equals begin; that coordinate is not a register value.
No mask, base-register encoding, device IO or texture capability is chosen.
The full 256-square chain accounts for 174768 storage bytes, versus 174762
canonical payload bytes and 174764 download-buffer bytes. These quantities
must remain separate. A single 1x1 texture reserves eight bytes and can have a
negative virtual base even when placed at byte zero.

T6 passes 266 accepted layout/chain cases and 324 wider rejections, checked
with an independent 64-bit geometric-series prefix oracle. Both capacities
exercise zero/interior/exact-end placements, one-quantum failures, extreme
starts, malformed metadata, invalid capacity/alignment, aliases, wrapping
object spans and unchanged outputs. All nine native host suites, 13 ownership
tests and five input tests pass. The six-object library has 22 exports,
5092 audited i486 instructions, no exemptions and no unresolved direct calls.
Local receipt: `out/native-core-l5eau364/native-core-report.json`, with its
`dos/native-build-manifest.json` and source/ISA proofs. DOS storage execution
is T7; no physical storage/sampling acceptance or native renderer follows.

## T7: initial DOS storage-accounting qualification (historical v13)

Protocol v28 supersedes this square/2:1-only case set. Its updated DOS records
cover 590 layouts and 324 cases wider than 2:1; see the current storage-contract
link above. The earlier capture and counts below remain the accurate v13 record.

The v13 diagnostic adds `--storage-prep`. Five native control lifetimes execute
1330 accepted storage plans, reject 1620 wider cases and check 18620 placement
combinations for the agreed square/2:1 profile. The 1/2 MiB capacities are
synthetic test inputs, not detected board memory. A closed 32-bit geometric
prefix oracle is independent of the production level walk; every storage
extent, unused descriptor, accepted boundary and unchanged rejected placement
is checked. Six additional null/corruption/wrap/alias/capacity controls per
lifetime preserve metadata and outputs on the actual 32-bit target.

The final lifetime writes `NQSTORE.TXT`: explicit ASCII/CRLF records for all
266 accepted shape/format/chain cases, per-level extents, and zero/exact-end
placements in both banks. The workspace host regenerates every record using
unbounded integer sums and texel quanta. The 122028-byte capture matches
exactly, SHA-256
`43578c385667dafbca333e050758505a88973f04deaf77cec6abbf199f5e1a65`.
Signed virtual bases remain byte coordinates; no hardware register is encoded.

Exact image: `out/native-diagnostic-djue44yf/build/NQCTRL.EXE`, SHA-256
`5b3d63659e0027a78cffc954ca3392155b6d09b34dd5f6de3e8f90a80ec196f5`.
Eight project and 140 runtime objects pass complete source/relocation proofs:
32684 relocated instructions, 645 startup rows, 9207 provider instructions,
zero exemptions and no additional runtime admission. DOSBox-X storage/no-card,
broader T5 download preparation and untextured native camera regressions pass.
All six download captures and both camera hashes remain unchanged; no software
game executable/assets or vendor Glide runtime is staged.

Workspace receipts are under `out/3dfx-storage-prep/`: `preparation/`, `absent/`,
`download-regression/`, `camera-regression/` and `acceptance.json`. They bind
current source/launcher hashes and all four runs to the image above. All 19
launcher tests and 40 distribution tests pass. The document checker repeats
only the pre-existing unindexed ledger finding.

Storage preparation is CPU-only: no texture MMIO, allocation, sampling or
physical timing is tested. Wider mip sizes and base-register mask discrepancies
remain open; the next device milestone still needs a reviewed TREX startup/
recovery contract and separately scoped sampling/physical-board qualification.

## G1: bounded per-vertex color triangles

`NQ_SST_TriangleGouraud` and `NQ_SST_TriangleGouraudW` extend the common native
triangle path with per-vertex RGB24 and existing Z/reciprocal-W depth inputs.
Sorting preserves color/depth associations. All three signed 24-bit 12.12
channel gradients are checked before IO; their integer conversion truncates
toward zero. Every RGB gradient is submitted before any fresh RGB start, and
the final command follows coordinates, starts and depth state. Hardware
subpixel correction is enabled. No alpha, dither, fog, texture or perspective
correction of color is added.

The fixed Gouraud burst is 27 writes; existing uncolored calls retain their
18-write protocol and explicitly restore constant-color selection. Drains,
depth readiness, front/back target and fault/ownership handling are unchanged.
All invalid/degenerate input decisions precede IO. These are synchronous
diagnostic primitives, not the engine's future batched submission API.

Functional register inputs are SST1 rev1.61 sections 5.3/5.7/5.11/5.16 and 9.4.
No SDK, vendor/emulator code or table was copied. `port-origins.json` retains
the prior vendor initializer exposure disclosure without a clean-room claim.
No software product source selection, model layout or rendering behavior changes.

G1 acceptance: 5012 vertex/permutation cases against an independent exact
64-bit rational RGB-plane oracle, signed-gradient boundaries, parameter order,
invalid inputs, both draw targets, degenerate no-ops, all 41 I/O failures,
pre-submit/post-command timeouts and flat-state restoration. All ten native
host suites and 13 ownership controls pass. The six-object archive has
24 exports, 5304 audited i486 instructions, zero exemptions and no unresolved
direct calls. Receipt: `out/native-core-_t8tlnbw/native-core-report.json` and
its `dos/` library/source proofs. G2 must separately qualify DOS pixels and x87
scope. This does not accept model lighting, texture sampling or physical hardware.

## G2: native Gouraud color/depth diagnostics

The v14 diagnostic adds `--gouraud`. Six vertex permutations cover 16 cases
per lifetime: RGB gradient signs, Z/W depth, LEQUAL/GEQUAL and both draw orders
against a constant-color occluder. Five lifetimes alternate front/back targets,
covering 80 cases with exact 64x64 color/auxiliary-depth checks, including
subpixel starts and flat/iterated-color state transitions. Draws use GPU
commands only; LFB access is read-only. No software game or assets are staged.

The host independently regenerates the final W/GEQUAL capture using rational
pixel-center equations. RGB565 and depth captures are 8192 bytes each and
match exactly, with zero tolerance. `NQSHADE.RAW` SHA-256:
`61757cb0c4170eed7eef6b79a6a5065eb8cca43e2a88208ba62482c82560af6c`.
`NQSHDEP.RAW` SHA-256:
`a938b21e08206ea12816fabc8cd5fc6f915fede6ac5c95f322feb67e22899ea2`.
The decoded synthetic color/depth figure was inspected. All four x87 rounding
modes are exercised with 53-bit precision; render/rejection preserve the active
word and exit restores the incoming word. No engine frame policy is accepted.

Exact image: `out/native-diagnostic-a_vqcbdo/build/NQCTRL.EXE`, SHA-256
`005c5912607b1860cddfbaa6af97f9098da220b24ee3965b03172f4c3cd0be81`.
Eight project and 140 runtime objects pass complete source/relocation proofs:
33739 relocated instructions, 645 startup rows and 9207 provider instructions,
zero exemptions. Workspace `out/3dfx-gouraud/` records positive/no-card,
camera and Z-gradient regressions, all passing. Previous camera and gradient
hashes remain unchanged. All 20 launcher tests and 40 distribution tests pass;
the document checker retains only its pre-existing unindexed ledger finding.

This qualifies standalone untextured GPU Gouraud rasterization in DOSBox-X,
not vendor Glide ABI compatibility, physical boards or Quake model rendering.
TMU startup/sampling, engine lighting/resource integration, native demo1/2/3
and performance acceptance remain open. No above-i486 instruction, new runtime
allowance, software source-set change or unqualified texture capability is added.

## DOS transport development and physical acceptance

P0.5 is open: the repository owner reports no physical hardware is available.
It requires access to a pre-CPUID PCI 486DX-class system, a Voodoo1 board,
pass-through VGA/display and a recorded DOS/DPMI configuration. An external
tester can supply access and evidence; an emulator cannot close this gate.
The current implementation request authorizes DOSBox-X development while this
physical gate stays open. Host models and emulation can qualify their own
milestones; they do not complete physical E2-E4 or qualify a public native
hardware release. Engine/world acceptance still needs actual native rendering
evidence, not the existing software smoke.

### P0.6a: first-party DJGPP control transport

- [x] PCI BIOS discovery and exact Voodoo1 identity/BAR validation.
- [x] One-page DPMI mapping and bounded selector, with checked callback offsets.
- [x] Partial release, retained ownership/fault state and retry semantics.
- [x] Host fault model and strict target object proof, without exemptions.
- [ ] Linked DOS diagnostic, native control initialization and rendering tests.

`nq_sst_dos.c` and `nq_sst_dos.h` are first-party GPLv2-or-later code. They use
the existing DJGPP platform API, with no SDK imports, raw PCI mechanism probes,
nearptr enable, framebuffer-size writes or later-CPU cache controls. Only the
first `121a:0001` is selected. A 32-bit, 16 MiB-aligned memory BAR is required;
the prefetchable flag is masked. The default maps only the first 4096 bytes. P0.6d1a adds an explicit graphics
aperture profile; control callbacks stay bounded to the first page.

The transport enables PCI memory decoding only when necessary. It preserves
all unrelated command bits and uses a WORD write, avoiding PCI status W1C bits.
Close invalidates callbacks, releases the selector, restores the memory-enable
bit it owned and retains any failed resources for retry. The default policy
requires successful physical unmapping. The explicit process-lifetime policy
below retains/reuses its mapping without claiming that it was released.
The caller must successfully shut down an owned control device before close.
This interface does not discover another program's ownership of a DOS board.

Settling delays use the AT BIOS INT 15h wait service through DPMI. Requests are
bounded to one second and include 1000 us of margin for the approximately
977 us RTC quantum. Unsupported BIOS calls fail explicitly. The callback assumes
the BIOS returns; like a stalled PCI bus, a wedged BIOS is outside its recovery
contract. This service is for startup/control, not per-frame timing. Actual
minimum delay and DAC/clock behavior still require platform/hardware evidence.

```powershell
python tools/test-native-dos.py --host-compiler <Windows-GCC>/bin/gcc.exe
```

Acceptance: the host model passes ten injected open-failure sites, release
failures and retries, persistent faults, no-card/invalid-BAR cases, MMIO bounds,
post-close rejection, PCI WORD restoration and BIOS wait error propagation.
The current target object has 692 audited instructions, zero above-i486/unknown
instructions and zero exemptions. Its seven direct dependencies are explicitly
enumerated DJGPP DPMI calls; their final link/runtime proof is the next item.
The original object-only item did not claim a DOS launch; P0.6b adds that evidence.

### P0.6b: linked DOS transport diagnostic

`tools/build-native-diagnostic.py` builds `NQCTRL.EXE` from the first-party
transport and diagnostic only. It installs the existing pre-DPMI CPU guard and
uses the complete existing executable verifier, including CRT/libc code/data,
final relocated instructions, embedded loader/helpers and the exact external
CWSDPMI provider. No Quake/software renderer or vendor Glide is linked.

```powershell
python tools/build-native-diagnostic.py --host-compiler <Windows-GCC>/bin/gcc.exe
```

The first full build correctly rejected the previously unused
`__dpmi_free_ldt_descriptor` object. Its exact `d0001.S` and `dpmidefs.h` were
admitted from the already hash-pinned `djlsr205.zip`, preserving notices.
Preprocessing/annotated reassembly proves the installed object's sections and
relocations without replacing it. The runtime inventory now covers 236 objects;
all thirteen adversarial source/identity rejection cases pass.

The first DOS run then exposed an actual platform constraint: the pinned
CWSDPMI cannot release physical mappings with DPMI 0801h. This is a
[DPMI 1.0 service](https://www.delorie.com/djgpp/doc/dpmi/ch5.n.html), not a
mandatory DPMI 0.9 facility. Ignoring the error or declaring the mapping freed
would break ownership. `NQ_SST_DOS_PROCESS_MAPPING` is now an explicit alternative:
keep one mapping for this context's process lifetime, close the selector and
PCI ownership to `PARKED`, and reuse the mapping only for the same BDF/BAR.
Do not discard the parked context or allocate another one on each restart.
DPMI process termination owns final mapping reclamation. `REQUIRE_UNMAP` remains
the zero/default policy and still reports release errors as `FAULT`.

The diagnostic opts into process lifetime and reports `MAPPED=1` after close;
it never labels that state unmapped. Host tests verify one map across repeated
opens, rejected BAR changes, invalid callbacks while parked, and retained
selector-release failures/retries. This policy is not a graphics fallback.

From the workspace, use the qualified executable path printed by the builder:

```powershell
python tools/run-voodoo.py native-probe --executable <build>/NQCTRL.EXE
python tools/run-voodoo.py native-probe --disable-voodoo --executable <build>/NQCTRL.EXE
```

Acceptance: 19,618 relocated instructions, 645 startup rows and 9,207 external
provider instructions pass with zero exemptions. In the pinned low-level
DOSBox-X environment, five open/MMIO-status/BIOS-wait/close cycles pass with
four mapping reuses, no surviving selector or owned PCI command bit, and
`PARKED` mapping state. Status reads are `0ffff03f`. The same protected-mode
executable correctly reports `EXPECTED_NO_CARD` when Voodoo is disabled.
This executes native DOS hardware access, not a host mock or software Quake.
DAC/control initialization, mode/TMU setup, drawing and physical tests remain
separate unfinished items.

### P0.6c: native DAC/control initialization

The diagnostic now links the admitted core/device code as well as the DOS
transport. The builder verifies the pinned native inputs before compilation.
Its manifest advertises `probe` and `control` modes; the launcher rejects an
older probe-only binary when control initialization is requested.

```powershell
python tools/build-native-diagnostic.py --host-compiler <Windows-GCC>/bin/gcc.exe
```

From the workspace:

```powershell
python tools/run-voodoo.py native-control --executable <build>/NQCTRL.EXE
python tools/run-voodoo.py native-control --disable-voodoo --executable <build>/NQCTRL.EXE
```

Each of five rounds opens the transport, calls `NQ_SST_ControlInit`, records
DAC/state/cleanup, reads status, calls `NQ_SST_ControlShutdown` and closes the
transport. Failed initialization remains failure even when recovery succeeds.
Unresolved device ownership prevents transport closure. No software renderer,
Quake code or vendor Glide/OVL is linked.

Acceptance: all four project objects and 117 runtime inputs pass the complete
executable gate: 21,203 relocated instructions, 645 startup rows and 9,207
provider instructions, zero exemptions. In DOSBox-X, all five rounds identify
ICS (`DAC=3`), enter control-ready (`STATE=2 CLEANUP=0`) and shut down cleanly
(`STATE=3 OWNED=0`), with four mapping reuses. The protected-mode no-card control
and original probe mode also pass. Host models retain TI/AT&T/ICS coverage and
1,156 injected I/O failures/retries. Launcher tests reject unknown DACs,
incomplete shutdown and mismatched executable proofs.

This establishes emulated native control operations only. Video remains reset;
no framebuffer or texture is drawn. The owned API is not the vendor Glide ABI.
Physical DAC/clock timing, Voodoo2, accelerated Quake and demo performance remain
unqualified. Local evidence is under workspace `out/3dfx-p06c/`.

### P0.6d0: bounded whole-GPU drain

`NQ_SST_Drain` reserves one PCI FIFO slot, issues a NOP, then requires five
consecutive samples with FBI, TMU and whole-SST busy clear and the PCI FIFO
empty. Its total read budget is 6 through 1,000,000; failed reads count toward
that budget. A late free slot cannot trigger a NOP unless five samples remain.
Read/write errors propagate, with no unlimited waits. FIFO command writes must
already be enabled. This does not wait for retrace, pending swaps or scanout;
the original FBI-only initialization wait remains unchanged.

Host tests cover busy-bit/FIFO resets, no room, persistent TMU work, late room,
invalid callbacks/budgets and read/write failures. The two-object archive now
has five exports and 1,604 audited instructions, zero unresolved dependencies,
unknown/above-i486 instructions or exemptions. CPU/dependency rejection tests
also pass. The v3 diagnostic has 21,372 relocated instructions, 645 startup rows
and 9,207 provider instructions, again with no exemptions.

Five native DOSBox-X control rounds each complete the NOP and drain in six
status reads; the same executable passes the disabled-card negative control.
The workspace validator requires successful bounded `DRAIN` markers for v3
and rejects failed/missing results. Evidence: workspace `out/3dfx-p06d0/`.
This establishes synchronization in emulation only. Mode setup, GPU clears,
LFB readback, triangles, textures and depth remain separate acceptance items.

### P0.6d1a: explicit graphics aperture mapping

`NQ_SST_DOS_GRAPHICS_APERTURE` opts into one 16 MiB BAR mapping; the default
remains one 4 KiB control page. Selector limits and unmap sizes use the actual
extent. Parked reuse requires the same extent as well as BDF/BAR; changing the
profile while mapped is rejected. Overflowing linear spans are rejected and
cannot be reopened through the parked path. No VRAM sizing or destructive
probe is introduced.

`NQ_SST_DOS_ReadLFB32` offers aligned, checked DWORD reads within the separate
4 MiB LFB window. It rejects control-only, closed, null, misaligned and
out-of-range calls without IO or output modification. It exposes no raw
pointer. Callers must configure LFB mode and drain GPU work before reading;
this transport does not infer pixel layout, installed VRAM size or readiness.

Host tests exercise both profiles and mapping lifetimes, every open failure,
resource release/retry, first/last LFB DWORD, rejected access, profile changes
and linear-span overflow. The current DOS object has 737 audited instructions,
zero unknown/above-i486 instructions and zero exemptions. The v4 control
diagnostic selects the graphics profile and reports its extent in each round;
probe mode retains the one-page default. The full image passes 21,408 relocated
instructions, 645 startup rows and 9,207 provider instructions with no
exemptions. DOSBox-X passes five graphics/control cycles, five one-page probe
cycles and the disabled-card control (`out/3dfx-p06d1a/` in the workspace).
This item qualifies mapping only,
not LFB pixel values, mode timing or accelerated rendering.

### P0.6d2b-T: bounded TMU0 download transport

`NQ_SST_DOS_WriteTMU0Span32` writes a caller-supplied host DWORD span to the
TMU0 download window through the existing graphics mapping. Its byte offset
is relative to board offset `0x800000`, with a `0x200000`-byte window. These
are CPU download addresses encoding LOD/texel coordinates, **not linear texture
VRAM offsets or installed memory capacity**. No other TREX is addressed.
The existing control callbacks remain limited to 4096 bytes; no new mapping
profile, device-memory pointer or nearptr access is exposed.

The entire request is checked before source access, selector selection or
MMIO: open graphics transport, mapping/selector ownership, DWORD alignment,
destination extent, source alignment/null and representable exclusive end.
Destination subtraction precedes count multiplication, so oversized counts
cannot wrap into an accepted request. A zero count ignores the source and
permits an aligned offset at the end of the window; it still requires a live
graphics transport. Invalid calls leave context/source/device unchanged.
Readable host storage for a nonempty accepted span remains the caller's
responsibility; arbitrary unmapped pointers cannot be validated by this API.

DJGPP `_farsetsel` selects scratch FS once per nonempty span; `_farnspokel`
issues each DWORD in a leaf loop with no per-word function call or selector
reload. FS is not preserved, following the existing farptr API convention.
The caller must exclude reentry and other owners and provide initialized TMU
state, format/LOD/base configuration, FIFO synchronization and draining.
`OK` means CPU writes issued, not GPU completion or successful sampling.
This transport must not be used to write an uninitialized texture unit.

Numeric address facts were transcribed independently from
[SST1 rev1.61](https://ftpmirror.your.org/pub/misc/bitsavers/components/3dfx/Voodoo1_SST-1_Spec_r1.61_199912.pdf),
sections 4/8. The transfer loop uses documented
[DJGPP farptr services](https://www.delorie.com/djgpp/doc/ug/dpmi/farptr-intro.html.en).
No vendor source/header/table or binary was copied. Engineering has read
vendor initialization sources in separate reference research; no clean-room
claim is made. `port-origins.json` records both the functional inputs and
that exposure. No initializer, capability, diagnostic protocol or game source
set is changed by this transport item.

Host tests compile the actual transport against the BIOS/DPMI/farptr shim.
Both mapping policies check every address/value/order across a full 524288-DWORD
window, first/interior/last transfers, parked reuse, exactly one selector load
per nonempty span and none on rejected/empty calls. Negative cases cover
oversized/overflowing counts, partial-prefix prevention, source end wrapping,
misalignment/null, all non-open states, control-only/invalid mappings and stale
lifetimes. Aligned unreadable sentinel sources make premature access fatal in
the host fixture. Existing discovery/cleanup failure tests also pass.

The source-bound target transport object passes 802 audited instructions,
zero exemptions and exactly the existing seven DPMI runtime calls. Assembly
review confirms one FS selection outside the write loop. Local evidence:
`out/native-dos-syshc30a/transport-report.json` and its object/source proofs.
This is host/target-object qualification, not executed DOS texture writes,
GPU layout/sampling acceptance, throughput measurement or physical validation.

The complete unchanged-protocol v11 diagnostic was rebuilt with this transport:
`out/native-diagnostic-smz0j738/build/NQCTRL.EXE`, SHA-256
`aeb688852cf36809706e5a9dfa372dd1e9bfc6ea0b48666d9737750d04671213`.
Its seven project and 139 runtime objects pass complete source/relocation
proofs: 30973 relocated instructions, 645 startup rows and 9207 provider
instructions, zero exemptions. The diagnostic does not call the new writer;
the final-byte audit covers its linked code, not runtime texture behavior.

Workspace `out/3dfx-tmu-transport/camera/verification.json` and
`absent/verification.json` pass in the pinned DOSBox-X environment. Five
lifetimes preserve 20 native untextured camera color/depth cases and x87
restoration; the disabled-card case reports expected absence. No software
game executable/assets are staged or fallback accepted. These are regression
checks for the existing control/raster paths, not tests of TMU writes.
Five dependency tests, 13 native-ownership tests, 17 workspace launcher tests
and the source-layout check pass. The document checker repeats only the
pre-existing unindexed `2026-10-25-mip0-fully-flat-blocks-promoted.md` finding.

### P0.6d1b: fixed mode and GPU fill/readback

`NQ_SST_Mode640` adapts the admitted mode/DAC sequence for one conservative
640x480 approximately 60 Hz RGB565 mode. It requires `CONTROL_READY`, a budget
of at least six reads and the baseline 2 MiB FBI framebuffer. Video/FBI/FIFO
reset, fixed 25.175 MHz pixel-clock programming, known init values and refresh
are sequenced explicitly. The buffer offset is 150 pages; two color buffers
and the eventual auxiliary buffer fit the baseline. This is a layout contract,
not a destructive memory-size probe or evidence for other board sizes.

TI/AT&T and ICS retain independent pixel-clock/RGB565 protocols and indexed
DAC recovery. CLUT entries are loaded after leaving video reset, while blanked.
VGA pass-through remains until the initial GPU black clear completes; any setup
error attempts existing shutdown, preserving original and cleanup errors.
Successful shutdown returns pass-through and releases control ownership.

The two new owned exports are `NQ_SST_Mode640` and `NQ_SST_FillRect` (seven total).
The fill is a deliberately synchronous diagnostic primitive: drain, six-state/
command burst into an empty FIFO, then drain again. It fills an exclusive
rectangle in the front buffer using RGB24 converted by the GPU to RGB565,
without dithering or depth writes. Bounds reject before IO. Errors retain
fault/ownership for explicit shutdown. Per-rectangle drains are not the future
engine hot-path submission design.

The standalone v5 diagnostic adds `--display`. Five solid colors are checked
at nine DWORD positions each, then four clipped quadrants and a black border
are verified across every visible pixel in all five init/display/shutdown
cycles. The final frame is retained as `NQFRAME.RAW`, little-endian RGB565,
640x480 packed rows (614400 bytes). LFB reads use the hardware logical pitch,
2048 bytes, while the dump excludes offscreen padding. There are no CPU LFB
writes, software Quake fallback, game assets, textures or triangles in this test.
The workspace launcher independently checks every captured pixel.

Clock/mode sequencing is adapted from the pinned GPL Linux source. Independently
transcribed numeric register facts and LFB layout are cross-checked against
[SST1 specification revision 1.61](https://ftpmirror.your.org/pub/misc/bitsavers/components/3dfx/Voodoo1_SST-1_Spec_r1.61_199912.pdf),
sections 5, 7 and 9. The specification is a read-only reference, not a vendored
or relicensed SDK; no vendor source/header is imported.

Host acceptance includes all three DAC models, 755 setup failure/retry sites,
every IO failure in a subsequent fill, persistent failure/cleanup retry,
invalid-state/bounds/budget tests and unchanged original control failure tests.
The isolated library has 2214 audited instructions with no unresolved direct
calls or ISA exemptions. The complete v5 diagnostic audit covers 25394 relocated
instructions, 645 startup rows and 9207 provider instructions, zero exemptions.
Software source-layout/header tests still pass (185 units, 86 C files on disk;
shipping inputs continue to exclude the native directory).

The first full display run reached its 120-second host timeout during ongoing
readback, with no mismatch recorded. The exhaustive diagnostic logs every LFB
read in the pinned emulator; allow `--timeout 600` in the workspace launcher.
This host limit does not alter any device polling budget. A completed run
verifies five full patterns and 225 solid-color sample pairs, with capture hash
`72dd118f0bdbb6c4f020b2c238f11e8105ff5785d76d581d965827613df4fed4`.
The decoded capture was visually inspected: black border and red/green/blue/
white quadrants. This is GPU framebuffer readback, not a photograph or direct
scanout capture. DAC output, CLUT interpolation and physical display timing
remain unverified. Triangles, TMU, depth, presentation and Quake demos are open.

### P0.6d2a: flat triangles and constant-depth validation

The first-party `nq_sst_raster.c` implements owned flat triangle and auxiliary
depth-clear operations from functional SST1 register facts. No vendor/emulator
code, header, table or prose is incorporated. Its origin/license is recorded;
the library now contains three qualified objects and nine exports.

Vertices use bounded screen-space 12.4 integers. Sorting derives the area sign
from exactly the submitted ordering; incorrect signs can hang SST1. Screen
bounds prove signed products fit 32 bits. Degenerates perform no IO. The flat
color path disables texturing, alpha/fog, dithering and depth bias. Each
synchronous burst fits the empty PCI FIFO and is drained before and after.
This is a bounded diagnostic primitive, not an efficient frame submission API.

`NQ_SST_ClearDepth` changes auxiliary depth only. A mode-lifetime flag requires
a successful clear before any enabled depth test; reset/shutdown/failure
invalidates it. LEQUAL and GEQUAL use normal interpolated Z, constant across
these triangles; no second-silicon constant-compare feature is required.
Depth input is explicitly 0..65535. This does not select Quake near/far,
perspective interpolation, W-buffer precision or E4's final depth policy.

The host tests cover 5018 permutation/random vertex cases, all clear/triangle
IO failure sites, busy timeout, illegal state/input, missing clear, degenerate
submission, orientation and FIFO burst limits. Existing three-DAC and 1911
control/mode failure sites still pass. The library has 2579 audited
instructions, no unresolved direct calls and zero ISA exemptions.

The v6 standalone diagnostic tests two triangles sharing an edge, all six
vertex permutations, both depth directions, farther rejection, nearer
overwrite and equal-depth overwrite. In each of five independent mode
lifetimes it reads every RGB/depth value in a 64x64 top-left region for both
comparison modes. Final captures are separate 8192-byte tightly packed
little-endian 16-bit RGB565 and depth files (`NQTRI.RAW`, `NQDEPTH.RAW`).
The workspace checks both against independent image/depth oracles.

The complete final diagnostic passes 26171 relocated instructions, 645 startup
rows and 9207 provider instructions with no exemptions. Emulated acceptance,
including the no-card control, is retained under workspace
`out/3dfx-p06d2a/raster-accepted/` and `absent-accepted/`.
The source discovery dumps retain 83 C / 82 standalone C / 98 total assembly
inputs with no native source in either supported software configuration
(the C-reference profile selects 92 of the assembly inputs). The existing
audited software executable also passes the launcher regression smoke with
its unchanged capture hash; this is not a fresh game build or native demo run.

Color hash: `36af452a8d1ec0589a75d6471ca4f156dcf006406a21a8b160909bb1ed6e4222`.
Depth hash: `cc3293f86e4ccc7f7382957249afdbf8d5e047c87a460223a9039c7527657e7e`.
No software renderer or game data is linked/staged. Physical scanout, TMU,
variable-depth/perspective setup and Quake rendering remain unqualified.

### P0.6d2c1: per-vertex Z and subpixel setup

`NQ_SST_TriangleDepth` accepts three 16-bit vertex depths associated with the
owned 12.4 screen positions. Sorting keeps each depth with its vertex. Bounded
double/x87 arithmetic computes per-pixel signed 20.12 derivatives, truncating
toward zero; gradients outside the representable range fail before device IO.
No 64-bit target division helper or external library is introduced. The flat
entry retains its integer-only setup and shares packet/ordering code.

All derivatives, vertex A and startZ are sent afresh, with A and derivatives
preceding startZ. This matters because hardware subpixel correction can occur
as start parameters leave the FIFO. Correction is enabled for varying Z only;
flat draws continue with their original color/depth semantics. This is linear
screen-space Z, usable with a later reciprocal-depth projection; it does not
accept the proposed W-buffer scale or alter Quake near/far clipping.

Host tests cover 5006 permutation/random cases with an independent rational
oracle (within one 20.12 unit), positive/negative limits, null/invalid input,
parameter order and every one of 32 submission IO failures. Existing control,
mode and flat-triangle tests also pass. The three-object archive has ten
exports, 2762 audited instructions, no unresolved direct dependency and zero
ISA exemptions.

The v7 diagnostic compares two intersecting depth planes using both positive
and negative gradients, LEQUAL/GEQUAL and both submission orders. Fractional
quarter-pixel vertices exercise subpixel correction. All six vertex orders and
a coplanar redraw in a different color are included. It checks each color/depth
value in a 64x64 ROI across eight cases per mode lifetime; five lifetimes are
required. The final captures `NQGRAD.RAW`/`NQGDEP.RAW` are 8192-byte tightly packed
little-endian RGB565/depth planes. A host oracle independently verifies both.

The complete v7 diagnostic passes 26790 relocated instructions, 645 startup
rows and 9207 provider instructions with zero exemptions. DOSBox-X passes
five eight-case gradient lifetimes, the no-card control and the prior flat
raster regression; original flat color/depth capture hashes are unchanged.
Gradient capture hashes are
`6d8e46c56b1afd5fa9f2a842dbfa362149a44f65d4a36d9b28ecfb1c2aaa69fc`
(color) and `ccefd2524f919978e7a48558b5a63ed544ddd5ee0aa925409cf62eff7ceb6f84`
(depth). The decoded color capture was inspected. Evidence is under workspace
`out/3dfx-p06d2c1/`. These are emulated framebuffer results, not scanout or
physical-board acceptance. E4 still requires near/far, clipping, W/reciprocal
precision and scene-level acceptance.

### P0.6d2d1: bounded double-buffer presentation

Mode startup clears both color buffers to black before taking the display,
then selects front drawing for existing diagnostics. `SelectDrawBuffer`
chooses the logical front/back target without per-vertex dispatch changes;
GPU fills and flat/varying-depth triangles honor it. `SelectReadBuffer` drains
and installs a known RGB565/front, back or auxiliary LFB read selection.

`NQ_SST_Present` requires back drawing and accepts immediate or next-retrace
requests with interval zero. Its explicit total status-read budget is 12 through
1000000, including the initial drain and failed attempts. It refuses preexisting
pending swaps/invalid physical-buffer state, reserves FIFO space, submits swap
and NOP, then requires zero pending swaps, empty FIFO/idle GPU and the expected
physical buffer identity in five consecutive samples. Busy/identity changes
reset stability. Failure retains fault/ownership for shutdown; it never reports
a successful presentation because the FBI alone is idle.

The added host oracle covers both physical indices and command encodings,
delayed completion, stale identity, unstable samples, timeouts, unexpected
pending work, argument validation, all 18 presentation IO failure sites and
all read-selector failures. The expanded mode/recovery model passes 815
injected mode failures alongside the original 1156 control failures. The
three-object archive has 13 exports and 3058 audited instructions; closure
and zero-exemption i486 checks pass.

The v8 diagnostic verifies both startup buffers, draws fills and both triangle
paths into the back buffer, checks that front pixels are unchanged, swaps, and
checks new front/old back contents. Five lifetimes each issue two immediate
and two retrace-request commands. Captures `NQPRES.RAW`/`NQBACK.RAW` are
64x64 RGB565, tightly packed little-endian (8192 bytes each). They must contain
white and the previous blue frame respectively, not copies of the same buffer.

**Timing limitation:** all 20 emulated swaps complete in the minimum 12 status
reads. The pinned [DOSBox-X swap handler](https://github.com/joncampbell123/dosbox-x/blob/4f19017/src/hardware/voodoo_emu.cpp)
calls its buffer-swap helper immediately; it does not honor SST1's retrace
request/interval behavior. Pixel/identity and command-encoding acceptance pass;
physical retrace/scanout timing does not. The host model validates delayed
completion logic but cannot establish physical retrace correctness. P0.6d2d2
and physical acceptance remain open; no software wait is inserted to conceal
this emulator limitation.

The complete v8 diagnostic passes 27534 relocated instructions, 645 startup
rows and 9207 provider instructions with zero exemptions. Five mode lifetimes,
20 swaps, startup/front/back pixel checks and the no-card control pass in
DOSBox-X. Front/back capture hashes are
`7d2c7ac4888bfd75cd5f56e8d61f69595121183afc81556c876732fd3782c62f`
and `c6da96b5b68fa1fd8dfcde116fd2b05091dcb81b97749caf7ef4a69dac722afc`.
Previous flat and variable-depth diagnostic captures remain unchanged.
Evidence: workspace `out/3dfx-p06d2d/`. The validator reports request counts
and explicitly marks retrace timing unvalidated.

The final qualified image is `out/native-diagnostic-sq4l91zx/build/NQCTRL.EXE`
(SHA-256 `cd1b62e8e9e4d1971d4e2cdd454f5ff9a233989cda153e4c95e85fcff0d9ed1b`);
`out/3dfx-p06d2d/qualified-final/` in the workspace records its presentation run.
Four host suites pass in `out/native-core-1h_b9l45/`; all 14 workspace launcher
tests pass. Source layout (186 production units), header dependencies (87 C
files), pinned input and whitespace checks pass. The document checker retains
the previously recorded unindexed ledger finding. The existing qualified
software game smoke capture is unchanged; this is not a newly built software
executable or paired performance measurement.

### P0.6d2c2a: bounded W-buffer primitive and range experiment

`NQ_SST_TriangleW` accepts positive per-vertex 2.30 reciprocal depth up to
1.0, follows the existing vertex sort, and submits fresh W derivatives/start
after vertex A. It selects the native W depth source without changing the
existing Z entry points, clear format or software build. Derivatives truncate
toward zero; unrepresentable slopes and invalid inputs reject before IO.
Double/x87 setup shares the existing packet and error/ownership handling.
The caller must clear auxiliary depth when changing its encoding between Z
and W. The interface deliberately selects no camera scale or clip interval.

Five host suites pass, including 5008 W rational/permutation/boundary cases,
both draw-target/compare encodings and all 32 W submission IO failures.
The archive exposes 14 functions with no unresolved direct dependency;
source-bound COFF auditing covers 3139 instructions with zero exemptions.
The complete v9 DOS diagnostic passes 28083 relocated instructions, 645
startup rows and 9207 provider instructions, also with zero exemptions.

The `--wbuffer` mode checks reciprocal powers from 1 through 1/65536: 17
known encodings, with the far endpoint saturated. Each power also verifies
new red pixels over a black clear, so an untouched far-depth clear cannot
pass as a rendered endpoint. It then checks a fractional
vertex gradient intersecting constant W, both submission orders, LEQUAL and
GEQUAL, and a different-color coplanar redraw. Every color/depth pixel in the
64x64 ROI is checked for four cases in each of five lifetimes. A separate
exact-rational host oracle verifies final `NQWBUF.RAW`/`NQWDEP.RAW` captures
(8192 bytes each, tightly packed little-endian RGB565/depth). DOSBox-X passes
all cases and the no-card control. These are native FBI operations without
TMU initialization, host Glide forwarding or a Quake renderer.

Final image: `out/native-diagnostic-n2r2w7iz/build/NQCTRL.EXE`, SHA-256
`adeb7f189a91801d607e39c1af0475934978412e9c538976c51a870aafe8c6a4`.
Host evidence: `out/native-core-4i6gc7u7/`. Workspace evidence:
`out/3dfx-p06d2c2a/range-color-qualified/`; color hash
`22381ae69545509f39b029762a73a685b22d66f9b463019e0e09be053fb7beb5`,
depth hash `99019ba2dee7e8a9f351f8283374748b351d08176ccd12b16d1d2bf0163c9275`.
The decoded color readback was inspected. The 15 workspace launcher tests,
40 distribution tests, native input/rejection tests, source layout (186 units),
header dependencies (87 C files) and whitespace checks pass. The document
checker retains its existing single unindexed-ledger finding.
Flat Z, variable Z and presentation regression captures retain their hashes.
All 15 workspace launcher tests and native CPU/unresolved-helper rejection
tests pass. Generated captures/assets/executables remain private ignored files.

This range experiment leaves camera clipping and scene acceptance open. The
workspace depth-convention gate records the numeric limits and the separate
world-depth clamp versus alias near-clipping behavior. No physical board,
full textured scene, depth-equality lightmap pass, demo or performance
acceptance is implied.

### P0.6d2c2b1: bounded camera triangle preparation

`nq_sst_clip.c/h` adds the owned `NQ_SST_ClipProject` helper without engine
model/layout, device IO or software-renderer changes. Explicit projection
parameters define a viewport within 640x480, center/scales and near/far bounds;
there is no default camera policy. Six camera-space planes are clipped before
division. Output is a convex polygon of at most nine vertices, with nearest
1/16-pixel coordinates, reciprocal depth and original-triangle barycentric
weights. Attribute interpolation must use those camera-space weights before
forming perspective attributes; screen-space interpolation is not equivalent.

The caller owns 864 bytes of clipping scratch and the bounded output. No heap,
recursive traversal or large automatic array is introduced. Original outcodes
provide trivial rejection and skip all polygon copies for fully visible
triangles. Intersections use canonical endpoint order to keep opposite shared
edge traversals consistent. Finite/range checks and pre-cast projection guards
reject invalid input with output count zero. Existing degenerate-raster handling
is retained. A coarse caller scope must supply normal double precision and
nearest rounding; the helper does not change the x87 control word.

Six host suites pass, including 1000 triangles checked against an independent
ray/triangle oracle at 23644 nonambiguous samples. Tests cover reconstructed
positions/weights, up to eight output vertices, all six rejection planes,
shared-edge reversal, viewport origin, exact near/far endpoints, NaN/Inf,
invalid bounds, scratch canaries and null arguments. The four-object archive
has 15 exports, no unresolved direct dependency and 4092 source-bound audited
i486 instructions with zero exemptions. Evidence: `out/native-core-o05fqdha/`.
CPU/unresolved-helper rejection, pinned inputs, source layout (187 production
units), header dependencies (88 C files) and whitespace checks pass. Software
profiles retain 83 C inputs and their previous assembly selections (98 release,
92 C-reference); no native source entered those sets. The document checker
retains its single pre-existing unindexed-ledger finding.

This closes the CPU/library item only. It does not close E4, select camera
near/far or W scale, qualify textured scenes, or claim a DOS/GPU camera run.

### P0.6d2c2b2: native camera-scene readback

The v10 diagnostic adds `--camera`. It prepares three planar quads from
camera-space coordinates using the production clipper, fans the resulting
polygons, and submits their varying reciprocal depth through the native
W-buffer primitive. A far background, near-clipped foreground and far-clipped
intersecting plane exercise all view boundaries and depth occlusion. Six
fully rejected plane controls precede rendering. Two draw orders at two
coordinate scales run in each of five mode lifetimes: 20 scenes in total.
The explicit test intervals are `1..8` and `0.01..0.08`, with correspondingly
scaled W input. Neither is an accepted engine camera policy or a test of
`0.01..8192` fidelity.

Every color/depth pixel in the 64x64 ROI is checked in each case. The host
oracle independently uses analytic ray/plane equations and rational depth
quantization, without invoking the target clipper. Color, clear depth and
constant background depth must match exactly; only interpolated surface
depth has a one-unit tolerance. Final `NQCAM.RAW`/`NQCDEP.RAW` are 8192-byte,
tightly packed little-endian RGB565/depth planes. In the accepted final
capture, every value in both planes matches exactly (zero depth error).
The decoded color readback was inspected; it is framebuffer evidence, not
physical scanout or a screenshot of Quake.

A coarse diagnostic scope establishes 53-bit, nearest-rounding x87 arithmetic,
reads back the actual control word, and restores the incoming word on render
and forced early-return paths. Five incoming precision/rounding combinations
pass. Other control bits are preserved. There is no per-triangle control-word
switch, full x87 environment claim or engine-frame integration claim; the
future backend must implement its own coarse frame boundary.

The exact qualified image is `out/native-diagnostic-uqt9li6n/build/NQCTRL.EXE`,
SHA-256 `bd6265df5a18560eec7a2a6fd843079ae3c75252c4b8b8fa60634160efe6d76a`.
All six project plus 138 runtime objects pass source/section/relocation proofs.
The final image passes 29773 relocated instructions, 645 startup rows and 9207
provider instructions with zero ISA exemptions. DOSBox-X positive/no-card
cases pass. Camera color/depth capture hashes:

- `c3c7adb058c71bd5f6bbf0c18ef6098b65b217ee449816a4c3d3103b08944733`
- `4a2114e5168ce55357742416e0f58f2eb6e4c8d3e5f9fe704528322fd5ccf2eb`

Workspace evidence: `out/3dfx-camera/qualified-final/`, `absent-final/`,
`wbuffer-regression/`, `present-regression/` and `software-regression/`.
Original W/presentation capture hashes remain unchanged. The software smoke
uses the previously qualified game snapshot, not a fresh build; its PCX hash
remains `9e72031b340c33951011e70457d31dbe10840ece216a8b8204ca66832d502de4`.
All 16 launcher/oracle tests and 40 distribution tests pass. The document
checker retains its one pre-existing unindexed-ledger finding.

P0.6/E4 remains open. Textured close-wall/distant-scene comparison still needs
the missing TMU initialization contract and a qualified texture path; physical
depth/retrace, demo1/2/3 and game behavior/performance remain untested.

### T1: checked host mip payloads

`nq_texture.c/h` introduces an independent CPU preparation module in the
isolated native archive. `NQ_TexturePlan` validates power-of-two dimensions
1..256, aspect through 8:1, an explicit available mip count, and owned INDEX8,
RGB565/ARGB1555 formats. Rows and levels are tightly packed; dimensions halve
to at least one. It does not generate missing mips, resample, distort UVs,
query hardware capabilities or program any device. Failed plans have zero
count/bytes. The largest packed 16-bit square chain is 174762 bytes.

These offsets/sizes describe host payload only. They do not provide TMU
physical padding, allocation/bank constraints, base-address bias or texture
download addresses. Small native mip storage and upload transactions have
different requirements; callers must not use payload size as VRAM allocation
size. See SST1 rev1.61 sections 5.50/5.51/8 for functional constraints; no
document table, SDK header or source was incorporated.

The host suite exhaustively accepts 885 shape/format/level combinations and
rejects 2161803 others, with independent 64-bit byte arithmetic, overflow-size
inputs, canaries and null arguments. All seven host suites pass. The five-object
archive has 16 owned exports, no unresolved direct dependency, and 4193 audited
i486 instructions with zero exemptions. Evidence: `out/native-core-6npwnb79/`.
CPU/helper rejection tests, source layout (188 units), header dependencies
(89 C files) and whitespace checks pass. Software source sets are unchanged.
This is CPU/library acceptance, not DOS execution, texture upload or sampling.

### T2: indexed mip conversion and explicit coverage

`NQ_TextureBuildTable` prepares a reusable 256-entry lookup table for INDEX8,
RGB565 or ARGB1555. RGB formats use the caller's base RGB palette, with optional
index translation and channel-bit truncation. INDEX8 needs no palette and can
preserve/remap source indices. ARGB1555 alone accepts an explicit transparent
original index (0..255), or -1 for opaque. Thus world index 255 stays opaque
unless the resource explicitly selects a mask; index-255 cutouts and the sky's
index-0 mask are distinct. Translation cannot create holes by mapping a different
source index onto the mask index. Masked pixels become transparent black.
This does not accept filtered-edge fidelity, fullbright/lightmap conversion,
gamma, palette-shift handling or hardware palette support.

`NQ_TextureConvert` revalidates the canonical plan and matching table, then
preflights every indexed mip's stride, capacity and address arithmetic before
writing. Output overlap with any input pixel or plan/table/source descriptor
is rejected. All validation failures leave output bytes unchanged, including
a failure in the last mip. Rows pack tightly, 16-bit words are explicitly
little endian, input padding is read-only and output tail bytes are untouched.
Both helpers use caller-owned storage with no heap or per-pixel color arithmetic.
Byte stores target host RAM only, never texture MMIO.

All seven host suites pass. T2 converts 885 chains against an independent
channel-division/byte oracle, checks all 256 indices with identity/translated
tables and masks -1/0/127/255, and tests malformed layouts, late short mips,
zero/overflowing strides, pointer wrap, metadata/pixel overlap, null inputs
and unchanged output/input padding. The five-object archive now has 18 exports,
no unresolved direct dependency and 4581 source-bound audited i486 instructions
with zero exemptions. Evidence: `out/native-core-fj2hmbft/`. Pinned input,
CPU/helper rejection and whitespace checks pass; public software profiles
still use 83 C files, with 98 release or 92 C-reference assembly selections.
The document checker retains its one pre-existing unindexed-ledger finding.
DOS execution and TMU upload/sampling remain separate acceptance items.

### T3: DOS qualification of CPU texture preparation

The v11 diagnostic adds `--texture-prep`, using production `nq_texture` helpers
on synthetic CPU buffers. Five shapes (partial 16-square, complete 256-square,
both 8:1 orientations and 1-square) and five format/coverage settings run in
each of five control lifetimes: 125 cases and 800 supplied levels. A separate
division/byte oracle checks every output byte in DOS. Translated indices cover
mapping onto and away from mask indices; ARGB1555 coverage uses the original
index. Strided rows/gaps and output tails remain untouched. Each round also
rejects a short output, late short mip, overflowing pitch and pixel overlap,
with the entire destination unchanged.

The final round writes `NQIDX.RAW` (87381 bytes), `NQ565.RAW` (174762 bytes)
and `NQ1555.RAW` (174762 bytes). Each is a complete, tightly packed 256-square
nine-level host chain; 16-bit words are little endian. The workspace host
oracle independently regenerates all bytes and matches all three captures.
These buffers are not native memory layouts or texture downloads. The mode
reports `RENDERING=NONE` and `TEXTURE_DEVICE_UPLOAD=NOT_IMPLEMENTED`, enters no
display mode and makes no LFB/texture submission. Native control/DPMI cleanup
is still exercised. No software renderer or fallback is present.

The exact qualified image is `out/native-diagnostic-gy36h1bi/build/NQCTRL.EXE`,
SHA-256 `3c730a8352d23a14f63d6014c5c231dcd7e61eb3567bc484dd127fe463cc22e4`.
Seven project and 139 runtime objects pass source/section/relocation proofs.
The final image passes 30908 relocated instructions, 645 startup rows and 9207
provider instructions with zero exemptions. The newly linked `memcmp` member
initially failed closed as an unknown runtime object. Its unchanged DJGPP 2.05
source was reproduced with original GCC 4.7.4, annotated and assembled; every
allocated byte, section flag and normalized relocation matches the installed
object. Its original notice, pinned archive/source/listing/object identities
and reproduction recipe are retained in `tools/isa-runtime-reference/`.
The bundle pins 237 runtime objects and passes all 13 adversarial rejections;
no runtime exclusion or replacement was introduced. The isolated original
compiler ran in a 128 MiB Pentium DOSBox-X tool environment; that is build-tool
reproduction, not game RAM/CPU requirements or physical acceptance.

Workspace evidence is `out/3dfx-textures/` with `preparation/`, `absent/`,
`camera-regression/`, `present-regression/` and `software-regression/`.
All DOSBox-X positive/no-card checks pass. The new image also retains native
camera color/depth and presentation capture hashes. The software smoke uses
the previously qualified game snapshot, not a fresh engine build; its PCX hash
remains `9e72031b340c33951011e70457d31dbe10840ece216a8b8204ca66832d502de4`.
All seven host suites, 17 launcher tests and 40 distribution tests pass.
The document checker retains its one pre-existing unindexed-ledger finding.
The workspace texture-preparation record contains the three payload hashes.
No texture initialization/upload/sampling, full game backend, physical board,
demo1/2/3, visual parity or performance acceptance follows from these CPU cases.

### DY1: bounded constant-Z screen rectangles

`NQ_SST_RectDepth` accepts nonempty exclusive integer bounds within 640x480,
RGB888, raw Z16 and LEQUAL or GEQUAL. It requires an owned mode and a completed
depth clear; equality passes. Both RGB565 and depth update in the selected
front/back target, preserving the other color buffer. Two triangles partition
the rectangle in one 24-write burst, with fresh zero Z gradients and startZ
after each A coordinate. Setup uses integer arithmetic, caller stack and the
existing bounded drain/fault/ownership contract. It makes no LFB writes and
enables no texture, blend, stipple, fog or dither. Existing fade/blend bursts
remain unchanged. A failed submission can leave partial pixels and retains
control for explicit recovery/shutdown.

The new host suite verifies 1004 rectangles, both compare directions/targets,
all 38 IO failure positions, pre/post timeouts and no-IO preflight rejection.
All 15 native suites pass. The six-object library has 29 exports and 5710
audited i486 instructions, closed direct dependencies and zero exemptions:
`out/native-core-40e7cw90/native-core-report.json`. The separately linked v18
diagnostic passes 38008 relocated instructions, 645 startup rows and 9207
provider instructions, with zero exemptions, at
`out/native-diagnostic-fe119_77/build/`. That diagnostic predates the new mode;
it cannot qualify this operation's GPU pixels. DY2 below supplies the separate
actual-API color/depth readback qualification with a v19 diagnostic.

At the original DY1/DY2 stage, this was only a screen-space operation; it
supplied no projection, sizing, clipping, palette translation or camera/depth
policy. The 2026-12-16 engine binding follow-up below records current use.
Z/W interpretation changes still require a clear. TMU initialization and the
full world/engine gates stay open. Software source selections are unchanged.
Workspace design and GPU follow-up:
[depth rectangles](../../docs/3dfx/depth-rectangles.md).

### 2026-12-16: owned particle presenter binding

`R_NativeFrameDrawParticle` now routes integer-exact 640x480 particle bounds
through `RNB_DrawParticleRect` and `NQ_SST_RectDepth` in the owned SST-1
backend. The existing Quake C traversal still supplies screen position, square
size, palette and normalized reciprocal-Z. The binding uses raw Z16 with
`GEQUAL`, and invalidates the Glide-shaped triangle state cache around the
direct primitive. Scaled logical modes with fractional screen edges retain the
triangle route.

The strict owned i486 build and linked ISA gate pass at engine source tree
`086917AC7D09BB790505C72F341D4E00D7207112F9DE47490EE6272025FB7C6A`. Pinned
DOSBox-X 2026.10.01 max-cycles smoke runs submit 2/2 occlusion-fixture and
32/32 dense-fixture particle quads, with zero skips, and capture the 640x480
RGB565 LFB. The runner does not verify particle pixel/depth parity, and this
host-bound profile supplies no performance claim. Full receipts and limits:
[workspace integration record](../../docs/3dfx/depth-rectangles.md#engine-particle-binding--2026-12-16).

### DY2: native DOS/GPU rectangle qualification

The v19 diagnostic adds `--depth-rect`. Five mode/control lifetimes alternate
front/back targets; five cases each submit 27 actual `NQ_SST_RectDepth` calls.
All 675 scene rectangles pass native RGB565/depth/other-target readback over a
64-square ROI and whole-screen perimeter. Cases include LEQUAL/GEQUAL, both
overlap orders, equality, depth endpoints, odd origins, 1..4-wide particle-sized
shapes, vertical stretches, all one-pixel corners and right/bottom strips.
Prior varying Z/W/RGB, blend and stipple state is replaced; clears separate
W/Z interpretation. The final three complete 640x480 planes also match the
independent host integer membership/depth oracle byte for byte.

Twelve actual one-pixel GPU submissions per lifetime preserve 24/53/64-bit x87
precision in all four rounding modes. All five incoming control words restore.
Eight no-IO invalid/state calls in each environment leave device state unchanged:
480 rejections total. Interposed callbacks always restore before shutdown.
All LFB access is read-only. No Quake/software renderer or fallback is linked.

Qualified image: `out/native-diagnostic-g32_v8dp/build/NQCTRL.EXE`, SHA-256
`37ff31b6aa2e19806edf504ad8a2d0835116fc5d07f8c9e422dc31bfae41e19a`.
Eight project/140 runtime object proofs, 39042 relocated instructions, 645
startup rows and 9207 provider instructions pass with zero exemptions. The
DY1 library remains unchanged. V19 camera/CLUT/no-card controls pass; rebuilt
v18 fade/blend/CLUT/no-card controls use identical native library/DOS inputs
and retain their prior captures. The current collector revalidates those
historical captures and records both image/launcher identities.

Workspace commands, all capture hashes and aggregate receipt are in
[the DY2 record](../../docs/3dfx/depth-rectangles.md#dy2-native-device-acceptance).
All 25 launcher and 40 distribution tests pass, along with native input,
ownership, renderer ownership and source-layout checks. The doc checker retains
the pre-existing unindexed `2026-10-25-mip0-fully-flat-blocks-promoted.md` finding.
Public software source selections are unchanged and were not rebuilt here.
All device results use DOSBox-X's normal 486/387, Voodoo1 emulation and native
PCI/MMIO, with SDL dummy input/display isolation. They do not qualify visible
scanout, physical hardware, a game particle presenter, camera policy, TMU
initialization/texturing, demo1/2/3 or full-frame native game performance.

### DS1: auxiliary depth encoding ownership

The native device now binds its shared auxiliary plane to Z or W after the
first successful nondegenerate depth-enabled draw following a clear. All six
depth-enabled triangle/rectangle entry points enforce this state. Opposite
format draws return STATE_ERROR without IO or state changes until an explicit
successful clear. Color-only work, valid degenerates, target selection and
presentation preserve the binding. No clear endpoint or camera policy is chosen.
Submission faults invalidate readiness/encoding, retain FAULT and keep ownership
for shutdown. Color-fill failure now invalidates its stale depth-ready flag too.
Control/mode entry and shutdown reset both fields.

The host negative control compiles the same caller against `e691ec48` and the
candidate: the old image permits W after Z with 32 IO operations, whereas the
candidate rejects with zero IO. All 16 host suites pass; the new state suite
checks 144 pair/compare/target combinations, six draw APIs, explicit rebinding,
color/no-op/selection preservation, 386 IO faults and 20 pre/post timeouts.
Presentation and lifecycle tests also check the new state. Final host receipt:
`out/native-core-x3nxdslv/native-core-report.json`; six objects, 29 exports,
5816 audited i486 instructions, closed direct dependencies and zero exemptions.

The rebuilt v19 diagnostic is `out/native-diagnostic-230hr14x/build/NQCTRL.EXE`,
SHA-256 `1e3dcaa6a54279edecbff09be6fcc3407bdff29227861169a22874a225904e94`.
Eight project/140 runtime proofs, 39123 relocated instructions, 645 startup
rows and 9207 provider instructions pass with zero exemptions. The change adds
one enum field to the owned native structure, no exported function, new hardware
write or dependency. Software source selections and assembly-visible engine
layouts are unchanged. [DS1/DS2 contract and evidence](../../docs/3dfx/depth-encoding.md)
separate existing GPU regression from the deliberate format-transition diagnostic.
Fresh DOSBox-X Gouraud/camera/presentation/rectangle/no-card regressions all pass
with unchanged captures; the linked workspace record binds five runtime receipts
to current build/test/proof identities. Five native input, 13 ownership, six
renderer-ownership, source-layout and 25 launcher controls pass. The doc checker
retains its pre-existing unindexed ledger finding. The profile uses native
emulated Voodoo1 PCI/MMIO with `glide=false` and SDL dummy video/audio; no visible
scanout, physical hardware or game performance is qualified.
TMU, camera policy, full-game/native-particle and physical gates remain open.

### DS2: explicit DOS depth-state qualification

Protocol v20 adds `--depth-state`, testing both Z/W transition directions and
LEQUAL/GEQUAL with alternate front/back targets over five lifetimes. Opposite
format color-only draws preserve stored depth/binding. Interposed callbacks
then verify all incompatible depth-enabled APIs reject without MMIO/PCI/delay
IO or device-state changes, including after changing the selected color target.
An explicit clear preserves color, unbinds depth and permits the other format;
the former format must then reject. IO callbacks restore before readback/recovery.

All 20 cases/40 three-plane 64x64 snapshots pass. The final lifetime captures
all four cases/both phases: 24 files/196608 bytes, each checked exactly against
the independent host membership/depth oracle. These are ROI captures. There
are 240 no-IO rejected draws and 60 additional actual Z rectangle submissions
under all twelve x87 precision/rounding combinations; control words restore
and all five shutdowns leave depth unready/UNSET. No game/fallback is linked.

Qualified image: `out/native-diagnostic-wgl_ura8/build/NQCTRL.EXE`, SHA-256
`0a9e292ffced1450141e0801bc8ff53cc63d86d0270dbec92ba91f40a144e16a`.
Eight project/140 runtime proofs, 40353 relocated instructions, 645 startup
rows and 9207 provider instructions pass with zero exemptions. The native
library/DOS source inputs remain identical to DS1. V20 camera, presentation
and no-card controls pass with unchanged captures. All 26 launcher, 40
distribution, five input, 13 ownership and source-layout controls pass; the
16 native host suites/library qualification from DS1 remain current. The
document checker retains its pre-existing unindexed ledger finding.

[DS2 evidence, aggregate receipt and limits](../../docs/3dfx/depth-encoding.md#ds2-deliberate-dos-format-transitions)
bind current inputs, exact images/proofs, 24 captures and nine runtime receipts.
The normal 486/387 Voodoo1 emulation uses native PCI/MMIO, `glide=false` and
SDL dummy video/audio. This qualifies the explicit ownership contract only:
no physical hardware, visible scanout, engine camera policy, TMU/texturing,
native particles, complete game renderer, demo1/2/3 or performance claim.

### T10: bounded logical texture arena

`nq_sst_arena` adds caller-owned monotonic reservations over a caller-supplied
1/2 MiB SST-1 RGB565/ARGB1555 storage profile through 8:1. It uses existing
storage/base validation and
records nonnegative bases, ranges and prefix padding. O(1) resolve/reset use
stable owner/generation/index handles; old handles reject after reset and live
index reuse. Generation never wraps. Reinitialization, invalid/aliasing or
capacity failure leave metadata/table/output unchanged. There is no heap,
individual free/eviction, device access, capacity detection or engine hook.
Future GPU use/reset requires qualified capacity/TMU and an explicit drain and
CPU/hunk reference release. Handles must be discarded at owner destruction.

All 17 host suites pass. The arena suite checks 40000 requests, 39861 accepted,
139 capacity failures, 10983 resets, independent size/prefix/base arithmetic,
exact bank fit, live-index staleness, separate owners, generation exhaustion,
alignment/span/alias and unchanged failures. Receipt:
`out/native-core-232nyx1s/native-core-report.json`. The seven-object library
retains closed dependencies, 33 exports and 6230 audited i486 instructions,
zero exemptions. Native manifest/provenance includes both new owned files;
public software source selections remain unchanged.

The v20 diagnostic links but does not call the arena:
`out/native-diagnostic-tas4o242/build/NQCTRL.EXE`, SHA-256
`31ff252b6e53165cfc5c23f22467136c0adc56555bcccbc6bc44a8400a934ee4`.
Nine project/140 runtime proofs, 40767 relocated instructions, 645 startup rows
and 9207 provider instructions pass with zero exemptions.
[T10/T11 acceptance and limits](../../docs/3dfx/texture-arena.md) separate logical
CPU allocation from DOS execution, GPU resources and engine integration.
Fresh depth-state/camera/no-card regressions pass with unchanged captures;
the workspace aggregate revalidates current inputs, library/image/proof hashes
and all three host oracles. Input/ownership/source-layout, 26 launcher and
40 distribution checks pass. The doc checker retains its existing unindexed
ledger finding. Normal 486/387 Voodoo1 emulation uses `glide=false` and SDL
dummy video/audio; no full-game, physical or performance result is accepted.

### T11: DOS logical arena qualification (protocol v21 baseline)

The v21 `--arena-prep` mode executes production reservation/lookup/reset on
actual DOS structures: 28-byte owners, 12-byte handles and 12-byte records.
Five native control lifetimes each run 2048 requests on synthetic 1/2 MiB banks
and 4/64-slot tables: 7030 total accepted, 2445 unsupported, 765 capacity failures,
1050 resets and 6735 stale stream lookups. Failures preserve owner/table/output;
active records remain stable. Each complete request/reset stream is captured:
`NQAR0.TXT` through `NQAR4.TXT`, 230790 bytes each. All five match the independent
host integer oracle exactly. No pointers, texels or game assets are captured.

All twelve x87 precision/rounding settings execute six ownership/failure
controls per lifetime, including two live owners, reused live indices, duplicate
init, synthetic generation exhaustion, alias and null-plan rejection. All 60
environments and five incoming control words preserve/restore their state.
The common native control/DPMI lifecycle runs, but preparation enters no display
mode and makes no texture-device writes. Capacity detection, GPU resource and
fence acceptance remain explicitly false; a CPU reservation is not VRAM proof.

The v28 follow-up replaces the 16x4 RGB565 rejection with an accepted request
and adds a 64x8 four-mip reservation. Five 2048-request DOSBox-X streams now
include 4:1 and 8:1 chains and match the host oracle exactly. Updated counts,
capture hashes and remaining limits are in the
[arena evidence record](../../docs/3dfx/texture-arena.md#protocol-v28-wide-aspect-arena-requests).

Qualified image: `out/native-diagnostic-lnll9kut/build/NQCTRL.EXE`, SHA-256
`69970ccacd739035a0559ca5de64dc77bf9c61424b2f9ae86ff4008d5b0374b8`.
Nine project/140 runtime proofs, 41773 relocated instructions, 645 startup rows
and 9207 provider instructions pass with zero exemptions. Native library/DOS
inputs are unchanged from T10. A near-end host pointer fixture was corrected
to wrap with both target/host handle widths; all 17 native suites were rerun:
`out/native-core-qgs1fkxl/native-core-report.json`.

Fresh v21 depth-state/camera/no-card controls pass with unchanged GPU captures,
separately from allocator execution. All 27 launcher, 40 distribution, five input,
13 ownership and source-layout checks pass. The doc checker retains its existing
unindexed ledger finding. [Records, aggregate and remaining gates](../../docs/3dfx/texture-arena.md#t11-actual-dos-allocator-execution)
bind current inputs, qualified images/proofs and seven runtime receipts.
The 486/387 Voodoo1 emulation retains `glide=false` and SDL dummy video/audio.
TMU timing/capacity/upload/sampling, physical hardware, real GPU-use fences,
engine map/hunk integration, full-game/native-demo and performance gates stay open.

### T12: perspective-correct textured triangle primitive

Diagnostic protocol v25 adds the owned `NQ_SST_TexturedTriangle` operation.
Each input vertex supplies a 12.4 screen point, signed 14.18 S/W and T/W,
positive 2.30 reciprocal W, and 16-bit Z. The function sorts all six input
orders into the existing rasterizer's vertex order, derives signed Z/S/W/T/W
gradients, enables perspective sampling through explicit sampling state, and
submits a bounded 31-register burst. It emits the SST-1 subpixel-correction bit
and sends each start value after the coordinate and gradient setup. Texture
coordinates are virtual LOD0 `[0,255]` repeats; for 16x16, texel centers are
8+16n. The API does not clip, choose UVs/LOD/camera scale, determine texture
residency, or integrate a Quake frame. Enabled depth draws use the existing Z
encoding ownership rule; the diagnostic pixel case uses depth-off.

The independent host suite checks all vertex permutations against rational
gradient oracles, state and input rejection, depth-encoding compatibility,
degenerate triangles, and every injected I/O failure. The i486 object and
complete executable audits include the new code with zero exemptions.
`out/native-core-3gl_nntp/native-core-report.json` records the host suite's
pass and identifies its scope as host mocks plus source-bound i486 COFF.

The v25 `--texture-sample` mode runs five DOSBox-X Voodoo1 lifetimes. It adds a
constant-W triangle control and a varying-W triangle over an uploaded 16x16
RGB565 texture whose texels encode their linear indices. The varying-W vertices
encode the same recovered S/T `(88,120)` using S/W,T/W values `(88,120)`,
`(44,60)`, `(22,30)` and reciprocal W `1`, `0.5`, `0.25`. A rectangle control
and a constant-W triangle first sample the same texel; the varying-W triangle
then reads back index 117 (`0x0075`) at screen pixel `(22,6)` in every lifetime.
This distinguishes the perspective path from an affine interpolation of the
supplied S/W,T/W values. The diagnostic reads an 8x8 region, while its strict
launcher oracle accepts the named rectangle and triangle pixels. The exact
texture center follows the [SST-1 register/coordinate specification](../../docs/3dfx/texture-sampling-blocker.md#perspective-correct-textured-triangles).

The qualified protocol-v25 image is
`out/3dfx-textured-triangle-protocol25-20261121/NQCTRL.EXE`, SHA-256
`46c4d69fe1d157da02c53b6cab6b9257ca4774c72e0d9bfd9e53350fdc399ac2`.
All 155 object proofs and 140 runtime-source proofs pass; the complete image
contains 52,063 relocated instructions, 645 startup rows, and 9,207 DPMI
provider instructions, with zero above-i486 instructions and exemptions.
Five DOSBox-X lifetimes and four mapping reuses pass. The generated image
reports renderer `none`: neither the diagnostic nor the new archive API is
linked into an active Quake frame.

At protocol v25 this qualified the single center-coordinate,
constant-recovered-UV emulator case using varying W, plus the operation's
state/setup contract. It did not then capture a nonconstant-UV perspective
gradient or textured-depth occlusion. Protocol v29 added one LEQUAL
textured-depth overlap, documented below. GEQUAL textured occlusion on the GPU,
texture mip selection within a triangle, physical SST-1 output, and a native
Quake map/frame remain open. The TMU hardware initialization contract, full
scene/resource lifecycle, software fallback integration, and physical/486
performance gates remain open.

### T12 follow-up: depth-tested texture overlap (protocol v29)

The protocol-v29 `--texture-sample` mode clears auxiliary Z, draws a red
triangle at Z=2000, draws the indexed RGB565 texture at Z=1000, and submits a
blue Z=3000 triangle over the textured region with LEQUAL. Five DOSBox-X
lifetimes verify overlap, far-only and outside points in both the color and
depth planes. The overlap is the texture-index pair at Z=1000; the red-only
point retains Z=2000 and the untouched point retains clear depth 65535. This
validates the existing textured triangle's LEQUAL submission against the
emulator's color/depth output, not an engine camera policy or physical board.

The host fixture separately checks both LEQUAL/GEQUAL register encodings and
injects every IO callback failure with depth disabled and enabled. Failed
submissions quarantine the device and invalidate its depth-ready binding. It
does not emulate an IO fault after partial hardware effects.

The strict image has 156 exact object proofs, 140 runtime-source proofs,
55,206 relocated instructions, 645 startup rows and 9,207 provider
instructions, with zero above-i486 instructions and exemptions. The executable
SHA-256 is `b048a484213844f2ea6d80aca89be2a82aa3324de3b61e6a79b346ae99cb956c`.
The five-lifetime DOSBox-X sample receipt is
`out/native-tex-occlusion-v29-sample/verification.json`, SHA-256
`61fae4e20cbfb03e41a89dd1163afa81016b67f8145d794ae4b4184c14dd5add`. The
host suite report is `out/native-core-ewcltmzc/native-core-report.json`.

### T13 follow-up: after-effect textured-submit fault (protocol v30)

The v30 diagnostic forwards the textured triangle's actual start-register
write (`0x080`) and first post-start completion-status read to DOSBox-X. After
that status read succeeds, the wrapper reports an injected `IO_ERROR` to the
caller. The raster API quarantines the device as `FAULT`, invalidates depth
readiness/encoding, and rejects the next draw as `STATE_ERROR` without further
callbacks. The trace has 30 non-NOP triangle writes and one start write; the
injected drain read fails before a drain NOP is issued.

After explicit `NQ_SST_TMU_Shutdown` drains/stops the emulated link, a raw color
read at `(12,12)` still returns `f800f800`, the pixel submitted before the
ambiguous completion result. Five DOSBox-X lifetimes reproduce this sequence.
The host fixture also injects each submission callback failure before and
after its effects, with depth disabled and LEQUAL enabled. This models caller
quarantine after an ambiguous successful status read; it does not create a
physical bus fault or qualify recovery on a real board.

The strict v30 image has 156 exact object proofs, 140 runtime-source proofs,
55,573 relocated instructions, 645 startup rows and 9,207 provider
instructions, with no above-i486 instructions or exemptions. The executable,
manifest, host report, repeated DOSBox-X sample and no-card receipt hashes are
recorded in the [evidence progress snapshot](../../docs/3dfx/evidence-progress-2026-11-21.md#protocol-v30-after-effect-textured-submit-fault-increment).

### T14 follow-up: after-effect texture-upload fault quarantine (protocol v31)

`NQ_SST_UploadTexture` now takes the owned device and requires an installed
TMU link in a healthy control/mode state. Any reported I/O error immediately
sets `FAULT`, records `IO_ERROR`, clears depth readiness/encoding, and stops
without restore or further callbacks. The logical arena reservation stays
present, while retries and raster draws are rejected until complete shutdown
and reinitialization.

The protocol-v31 diagnostic forwards the first TMU span to DOSBox-X, then
returns an injected error from that callback. Five lifetimes verify one effected
span, no late upload or device callbacks, retry/draw rejection, false TMU
readiness, and successful TMU/control shutdown. The host fixture injects
failures before/after every callback effect. This verifies the software safety
contract under emulation; it does not emulate a physical bus fault or qualify
board reinitialization after partial texture writes.

Complete image proofs report 55,983 relocated instructions, 645 startup rows
and 9,207 provider instructions, with zero instructions above i486 and zero
exemptions. Exact hashes and the no-card result are recorded in the
[evidence progress snapshot](../../docs/3dfx/evidence-progress-2026-11-21.md#protocol-v31-after-effect-texture-upload-fault-increment).

### Remaining graphics and physical work

The [DOS particle observer](particle-observer.md) qualifies the actual C and
assembly traversal's pre-step presentation, list ownership, target layout and
x87 environment independently of graphics. It is preparation for shared engine
ownership, not native particle or device acceptance.

The independent [renderer ownership inventory](renderer-ownership.md) records
the current public source sets and mixed engine/assembly callers. Its lexical
and build inspection does not change an engine seam or accept a device feature.
I1b now gives library and DOS transport files one explicit schema-v2 manifest
and shared preflight. All eleven native files have origin records. The library
remains byte-identical; the rebuilt diagnostic's full proof and repeated
emulated camera/CPU preparation/no-card results are recorded in that guide.

The ordered diagnostic work, repeated on hardware when access is secured, is:

1. Record CPU, motherboard/PCI bridge, board/DAC/memory identity, DOS version,
   DPMI host, memory managers, display wiring and exact tested revisions.
2. Link and qualify the implemented DOS PCI discovery/configuration, BAR
   ownership/mapping, MMIO and delay callbacks in a standalone diagnostic.
   Preserve pre-CPUID startup and audit its complete linked image/runtime.
3. Run bounded identification/control initialization and repeated cleanup on
   that target, including no-card/failure handling and display/mapping release.
4. Implement and test the minimum mode/TMU/triangle/depth diagnostic needed for
   E3/E4. Record actual display and clipping/depth evidence before accepting
   device/world design and proceeding to engine seams.

The control device has a fully audited DOS diagnostic and repeated emulated
initialization/shutdown. Fixed-mode fills, flat Z/W and varying-depth triangles and
buffer presentation pass the stated emulated pixel checks. TMU initialization,
camera-depth/clip acceptance, physical presentation timing, accelerated Quake
and physical early-486 launch remain unqualified. The full E3/E4 gate is open.
No native demo1/demo2/demo3, game visual, audio or performance result is claimed.

### Engine BSP bridge fixture (2026-12-09)

`R_NativeBSP_SubmitBaseTextureFaceSST1` is a synchronous engine seam from the
checked opaque BSP face visitor to `NQ_SST_TexturedTriangle`. Its host fixture
passed 424 checks, including fake-MMIO submission of a two-triangle face and
rejection of a masked face before any device access. The caller must provide a
live mode-ready device, uploaded texture, matching sampling state, and cleared
depth buffer. Lightmaps, fullbrights, masked/turbulent/sky faces, texture
residency, and live Quake frame ownership are not covered. The current game
frame has no callsite for this bridge. The changed translation unit compiles
with the pinned DJGPP compiler and i486 target flags, but full engine linking and
DOSBox-X rendering or pixel acceptance remain open.

### Earlier 1 MiB engine Quake texture bridge fixture (2026-12-09, protocol v37)

`R_NativeSSTTextureUpload` joins the loader-owned Quake texture conversion path
to the owned SST1 16-bit packer, logical arena reservation, sampling setup and
TMU0 upload transaction. Outputs publish only after a successful upload. The
caller supplies all buffers and owns texture-cache identity, eviction, drained
arena reset, device/session lifetime and live frame integration. At this v37
checkpoint the bridge admitted only a 1 MiB arena/base profile and the
downstream upload and sampling APIs rejected base words above `0x1ffff`. That
limit is superseded by the v38 follow-up below. A host fixture
uploads a synthetic 64x64 `med3_0` texture with four mip levels through fake
MMIO: 2,720 packed DWORDs, 120 TMU span callbacks and three drains. A too-small
payload is rejected with unchanged outputs and no arena or device mutation. The
invalid-device, missing-callback and bank/profile mismatch cases are also rejected
before reservation or device writes. The complete fixture passes 424 checks.
The helper also passes the pinned DJGPP i486 compile. The separate owned-SST
library build audits 12 objects with zero above-i486 instructions and zero
exemptions. A protocol-v37 source-bound DOS diagnostic calls this helper before
the existing sampler fault-injection case. Its complete executable proof covers
63,146 relocated instructions with zero above-i486 instructions and zero
exemptions.

Pinned DOSBox-X 2026.08.31, standard 4 MiB single-TMU Voodoo1 emulation, and the
`voodoo1-486dx4-100-approx` profile pass all five diagnostic lifetimes. Each
round confirms atomic rejection of a short output buffer and the unsupported
2 MiB profile, uploads 2,720 DWORDs for a synthetic red `med3_0` 64x64 chain,
and reads back `f800f800` from the emulated LFB. The [verification receipt](../../out/current-head-engine-texture-upload-v37-486-20261209-reordered/verification.json)
and [raw diagnostic transcript](../../out/current-head-engine-texture-upload-v37-486-20261209-reordered/drive/NQCTRL.TXT)
record the run. The same pinned profile's [no-card control](../../out/current-head-engine-texture-upload-v37-no-card-486-20261209/verification.json)
also passes with zero device writes and no texture-sample work.

This is standalone emulator diagnostic evidence, not a live Quake frame or a
visual check of the actual medikit texture. The helper has no live-frame
callsite, cache/eviction policy, drained reset integration, or release
integration. These v37 results are retained as the earlier 1 MiB checkpoint;
P1.2 remained partial.

### 2 MiB high-address engine texture upload (2026-12-09, protocol v38)

The SST-1 rev. 1.61 `texBaseAddr` field stores eight-byte units in bits 18:0
([specification, p. 68](https://www.bitsavers.org/components/3dfx/Voodoo1_SST-1_Spec_r1.61_199912.pdf#page=68)).
The 2 MiB single-bank profile therefore reaches word address `0x3ffff`. The
owned upload transaction now accepts the caller-qualified 1 MiB and 2 MiB
profiles, checks its base against the selected bank, and passes high bases
through rectangle and triangle sampling. The bridge also requires the arena
capacity to match the supplied profile. Callers remain responsible for proving
that the base belongs to a live reservation in their qualified bank.

Host regressions cover the upper base-field boundary and a real high-address
reservation/upload. Ten 256x256 LOD-0 reservations place the following 64x64
four-level `med3_0` chain above 1 MiB. The bridge fixture passes 438 checks,
including `base_word > 0x1ffff`, high-base register programming, and the
perspective textured-triangle path. The full native-core suite also passes its
upload, rectangle-sampling, and triangle-sampling tests. Receipts:
[BSP bridge fixture](../out/native-bsp-uv-aspect-a5huxe0n/report.json) and
[native-core qualification](../out/native-core-dxghuien/native-core-report.json).

Protocol v38 exercises the same placement on DOSBox-X. Five lifetimes upload
2,720 DWORDs to `allocation.begin=1,310,720` with `base_word=143,360`, then
sample `f800f800` from the emulated LFB. The standalone i486 executable passes
its complete ISA gate: 63,209 relocated instructions, 645 startup rows and
9,207 DPMI-provider instructions, with zero above-i486 instructions or
exemptions. The run uses pinned DOSBox-X 2026.08.31, SHA-256
`f17f47dfd6da895747acfc70a533077d0b4c55b3a8b79551a04750e2a51b8d34`, with
the approximate 486DX4-100/387 profile and standard 4 MiB single-TMU
emulation. The [validation report](../../docs/3dfx/current-head-486-tmu-bank2m-upload-validation-2026-12-09.md),
[source-bound diagnostic build manifest](../out/goal-native-tmu-bank2m-proto38-20261209-r2/native-diagnostic-manifest.json),
[emulator receipt](../../out/current-head-pinned-486-tmu-bank2m-20261209-r2/verification.json),
[raw guest transcript](../../out/current-head-pinned-486-tmu-bank2m-20261209-r2/drive/NQCTRL.TXT),
and [no-card control](../../out/current-head-pinned-486-tmu-bank2m-20261209-r2-no-card/verification.json)
record the evidence. The no-card control reports expected absence without
device writes or texture-sample work.

This is standalone direct-MMIO diagnostic evidence, not a live renderer frame,
not the production Glide residency path, and not physical-board qualification.
The engine bridge still has no live-frame callsite, texture-cache identity,
eviction policy, drained reset integration, or release integration. P1.2
remains partial and the six-gate completion count remains 1/6.
