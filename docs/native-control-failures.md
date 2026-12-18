# Native control failure qualification

Date: 2026-11-20. DV1 extends the existing FBI/control fixture's fault model.
It does not initialize a TMU, add register writes or accept physical recovery.

## DV1: errors after callback effects

The original fixture injected callback errors before performing the modeled
operation. It could not test the equally important case where a command took
effect, or a DAC read advanced internal state, before an error was reported.
The callback interface promises success/error status, not rollback on error.

[device.c](../tools/tests/native/device.c) now supports a separate one-shot
post-effect fault. Every read, register/PCI write and delay exit participates;
existing pre-effect and persistent-failure injection remains intact. The
post-effect counter must record exactly one injected event in each case.

The actual production control routines are exercised across TI, AT&T and ICS
models, failing each callback in the successful path in turn:

| Path | Post-effect faults exercised | Required observation |
| --- | ---: | --- |
| Control initialization | 1156 | Original IO error retained; successful automatic cleanup releases control. A failed first PCI read owns nothing and issues no reset. |
| Mode setup | 815 | Partial timing/CLUT/clear/display changes still reach the existing stopped/pass-through model through automatic cleanup. |
| Explicit shutdown from a live mode | 27 | Reported cleanup failure leaves FAULT/ownership even when the final hardware-model write took effect. Init/mode/fill refuse further work without IO until explicit shutdown retry succeeds. |

Each stopped case is checked before reentry, including DAC indexed-mode exit
and pixel-mask restoration for TI/AT&T. A subsequent full supported lifetime
must pass while retaining the modeled board/PLL/DAC state. Only per-lifetime
CLUT/draw observation counters reset; board state is not reset to hide failures.
The fixture's finite callback bound remains enforced.

All 1998 new post-effect cases pass without changing production code. The
existing 1156 startup pre-effect cases, 815 mode cases, fill-failure controls,
timeouts and persistent-error cases also pass. All eighteen native host suites
and strict source-bound i486 library/archive qualification pass, with eight
objects/34 exports, zero exemptions and no unresolved direct dependencies.
Every library object and the archive match the I1c baseline byte for byte.
No production `src/`, ABI, flag, source manifest or software profile changed;
therefore no fresh software executable or full-image build is claimed here.

Fresh camera and absent-card runs use the still-qualified I1c v23 diagnostic,
`out/i1c-native/build/NQCTRL.EXE` (SHA-256
`56a6d676f9ef4d90406482a0ef6d758e93eb82da62c7c0c7076d230850c18754`).
Its native camera again produces twenty untextured GPU scenes with exact prior
color/depth captures. No-card exits before initialization. These are normal
device regressions, not IO-fault injection on an emulator or original board.
The configured normal 486/387, 33445-cycle, 32 MiB, software Voodoo1,
`glide=false`, SDL dummy video/audio profile is unchanged.

| Private receipt | SHA-256 |
| --- | --- |
| Engine `out/native-core-gbghl3ro/native-core-report.json` | `e6ac93238629560d1c8f4c0434170e8e3743094ca735416f98e4f4ad065391d0` |
| Adjacent `dos/native-build-manifest.json` | `e65e3bc7a60125879f90a3a7dd0c3f069ed91cd953ef5ac0c6d38a8bf9a8e023` |
| Workspace `out/device-dv1/camera/verification.json` | `992f9040f76b2047fda92a0c909332048c0a5f3d55558bd0c9963eb89e7bd4fc` |
| Workspace `out/device-dv1/no-card/verification.json` | `5f71210b198d02262786f5bcac098ee32a6278dd2fb972c961346f8c38fd01ea` |

These observations describe the admitted FBI-only control model. They do not
establish real DAC lock/DRAM/reset timing, arbitrary old-mode restoration or a
safe TMU stop/reentry procedure. Existing hardware gates remain open.

## Checklist

- [x] DV1: complete post-effect callback matrix, native-library qualification
  and unchanged native diagnostic regressions; commit the bounded evidence.
- [x] DV2: test simultaneous operational and cleanup failures with distinct
  error causes, retained ownership and bounded retry. This is separate from
  the single-error matrix and from a future reviewed TMU failure model.
- [x] DV3: execute the same control/error model in a qualified 32-bit DOS
  observer, with an actual guest assertion negative and full matrix output.

## DV2: combined timeout and cleanup errors

The new matrix produces an actual bounded wait timeout in initialization or
mode setup. TI/AT&T time out after entering indexed DAC mode; ICS times out
after its PLL-delay path. The model returns sixteen final busy samples and
then becomes idle, allowing cleanup to run. This is synthetic asynchronous
progress, not a selected physical timing or delay requirement.

Every callback on that successful cleanup trace is then failed separately,
before and after its modeled effect. The original operational result must
remain TIMEOUT while `cleanup_error` records IO_ERROR. FAULT, control ownership
and invalidated depth remain latched; init/mode/fill reject without IO. A second
explicit cleanup is also failed, then a successful retry must normalize DAC
and stopped-state observations without erasing the original error. Idempotent
close and a subsequent supported lifetime are checked without resetting the
modeled board. All 260 combined cases pass.

### Defect found and corrected

The matrix initially fails against engine `c0a2967`: after a failed cleanup
and final control disable, a retry whose init-write-enable callback fails
still attempts protected FBI init MMIO. The existing model rejects that
ungranted access (`m->config & 1U`). The failure is reproduced by compiling
that exact pre-fix device source against the new fixture; it is not resolved
by weakening the model's permission assertion.

[ControlShutdown](../src/renderer/native/nq_sst_device.c) now gates all three
protected FBI read/modify/write operations on successful enable completion.
An error can mean either pre-effect or post-effect failure, so permission is
not inferred. Independent PCI video-clock/control-stop requests still run;
the error keeps FAULT/ownership and requires a later explicit cleanup retry.
No same-process automatic software fallback or restoration of an arbitrary
old GPU/DAC state is introduced. This is the current FBI stop policy, not a
new TMU/clock recovery recipe.

The existing normal success/mode assertions produce 4487 byte-identical
callback-trace lines before and after the change across all three DAC models.
The temporary wrappers record IO requests without altering production code.
The private reproducer and trace scripts bind source, fixture, compiler and
output identities. These host observations do not measure performance.

All eighteen native host suites, strict native archive qualification, the
restored safe/CPUID/unresolved build controls, sixteen ownership/five input
controls, source-layout and resolved renderer-inventory checks pass. The
seven other library objects and ten other diagnostic objects are byte-identical
to DV1/I1c respectively. Only the device object changes. Software isolation
remains unchanged: the sole production edit is in the explicitly excluded
native device source; resolved software translation-unit sets remain 180/174.
No new software executable, gameplay parity or performance result is claimed.

The freshly built v23 native diagnostic passes 45063 relocated instructions,
645 startup rows and 9207 provider instructions with zero exemptions. Five
positive DOSBox-X modes each complete five control/mode lifetimes: control,
camera, depth-state, CLUT upload and BSP preparation. All exact capture/byte
oracles pass, including the original camera color/depth and B2 topology hashes.
Absent-card rejection precedes initialization. CLUT evidence remains forwarded
MMIO/unchanged LFB only, without display-gamma acceptance. Runs use the same
pinned normal 486/387, 33445-cycle, 32 MiB, software Voodoo1, `glide=false`,
SDL dummy IO profile. Native stages contain no software Quake executable,
assets or vendor Glide OVL; these are the owned PCI/DPMI/MMIO diagnostics.

| Private artifact | SHA-256 |
| --- | --- |
| Engine `out/device-dv2/regression.json` | `168dc5065deeb9e0515c66267ca1d17c93de67bff019d3ada8196a045c2c0598` |
| Engine `out/device-dv2/normal-trace.json` | `3c181fda22098d38e9b4a8a01d62a1c2fed054014c2c0e561decc27ea21a2024` |
| Engine `out/native-core-7arnnrpb/native-core-report.json` | `5b0a5fd090d32f98b8b1f8c04303d136945463b5dc1632bcc08bae19a587fc50` |
| Engine `out/device-dv2/build/NQCTRL.EXE` | `535e3bd8b45e31f42d36c893fc49cc21c2832ed6279c08d17f93a8b461fffc96` |
| Adjacent `native-diagnostic-manifest.json` | `b0d46520d6e66e4ca39b788958f6b173461cc4129ae36b0802da02ba2da0aab5` |
| Workspace `out/device-dv2/acceptance.json` | `d50d4c6f2dd82a9b4338dfffbe7826c060e299e1ae328b5b7a3dca15d81c3b2d` |

The aggregate rechecks current source/include identity, direct final-image
proofs, restricted production/object changes and all six runtime receipts.
IO errors are injected in the host model, not on the emulator or physical
hardware. Successful guest startup/stop cycles cannot prove actual fault
recovery, DRAM/PLL timing or a TMU stop. No ABI, register value, dependency,
asset, hardware game backend or native demo1/2/3 result is added. The reviewed
TMU numerical/phase/recovery and physical qualification gates remain open.

## DV3: execute the fault model under DOS/DPMI

[control-dos.c](../tools/tests/native/control-dos.c) includes the existing
device fixture unchanged, renames only its entry point and links the actual
core/device production objects. A compile-time check requires 32-bit pointers
and words; `NDEBUG` is forbidden. No PCI/DPMI/MMIO transport adapter is linked.
The same strict callbacks model the three DACs and inject the IO errors inside
the guest, including DV1's 1998 post-effect and DV2's 260 combined cases.
The older pre-effect, mode, cleanup and timeout assertions also execute.

The first guest invocation deliberately writes protected model state without
permission. It must terminate with nonzero DOS status, after an arming marker,
with DJGPP's assertion diagnostic identifying `device.c`, `write32` and
`m->config & 1U`. A returning/no-assert execution fails the batch. Only then
does a fresh invocation execute the complete positive matrix. Both the guest
status and all six ordered output lines are required; ten receipt tests reject
missing, duplicate, reordered, wrong-count/layout/scope and false-negative
results. The existing fixture's phrase `fixed-mode host PASS` is preserved
verbatim: the code now runs as a DOS model test, not physical error injection.

### Exact CRT dependencies, without verification exceptions

The first build stopped on a literal following DJGPP's `__dj_assert` call.
The installed `assert.h` declares it nonreturning (SHA-256
`8a2b70c6db14b5d206c2c3f74d25a33ee54e164a9018590a1324c5febeb0b633`).
The unchanged DJGPP 2.05 `assert.c` raises SIGABRT and then calls `exit(1)`.
Its COFF name `___dj_assert` now joins the explicit terminating C ABI set.
The local implementation is checked for termination as well as exact bytes;
a returning, encoded-return or escaping replacement is rejected. Ordinary
calls still cannot fall through into proposed data. All 48 code/data boundary
controls, 13 linked-image controls and 19 final-range rejections pass.

The next build correctly rejected three previously unproved CRT members:
`assert`, `freopen` and `setvbuf`. Their unchanged primary DJGPP sources were
compiled with original GCC 4.7.4 and the existing pinned response file.
Reassembly matches every allocated byte, flag and normalized relocation of
the installed members. Sources, original notices, listings, archive/compiler
hashes and commands are retained in the
[reproduction record](../tools/isa-runtime-reference/reproduction/control-observer.json).
The existing DJGPP license materials apply. No library replacement, opaque
binary, unknown-runtime allowance or instruction exemption is introduced.
The bundle now pins 240 objects/509 files and passes all 13 mutation controls.
The original compiler ran in an isolated 128 MiB Pentium emulator solely for
reproduction; these settings are not target requirements or acceptance.

### Reproduction and acceptance boundary

From the engine root, select a new output directory on every invocation:

```powershell
$tools = Join-Path $env:LOCALAPPDATA '486quake/tools'
$env:SDL_VIDEODRIVER = 'dummy'
$env:SDL_AUDIODRIVER = 'dummy'
python tools/test-native-control-dos.py --output out/control-observer/build `
  --host-compiler "$tools/host-tools/winlibs-gcc-12.2.0/mingw64/bin/gcc.exe" `
  --dosbox "$tools/dosbox-x-2026.08.31/dosbox-x.exe" `
  --profile ../tools/dosbox-x-voodoo.conf
```

Omitting both emulator arguments performs the complete build/ISA gate only.
The shared observer helper verifies inputs, headers, direct proofs, image and
provider identity before staging an isolated mount. No assets or vendor OVL
are present. The build gate and receipt controls are registered in the normal
test runner. The configured execution profile remains normal 486/387, 33445
cycles, 32 MiB, software Voodoo1, `glide=false`, SDL dummy video/audio.

The final observer passes 26976 relocated instructions, 645 startup rows and
9207 provider instructions with zero exemptions (three project/133 runtime
objects). Both negative and positive guest invocations pass their validators.
All eighteen native host suites and the strict eight-object/34-export library
also pass, with 6575 audited instructions and no exemptions. Ownership/input
controls, source layout and test-runner parsing pass.

A fresh native v23 diagnostic independently passes the updated proof chain:
45063 relocated instructions plus the same startup/provider counts, with zero
exemptions. All eleven project objects match DV2 byte for byte. Twenty camera
scenes across five lifetimes retain exact prior color/depth captures, and the
absent-card run exits before initialization. These are normal GPU regressions,
separate from the observer's callback fault injection. No software game or
fallback is staged in either case.

| Private artifact | SHA-256 |
| --- | --- |
| Engine `out/control-dv3-final/build/NQFCTL.EXE` | `b2c6acfcc81304447abff92c233b4aec5c485ba44feb202b411afaa26c1b32ba` |
| Adjacent `control-diagnostic-manifest.json` | `33fb6ae012ebf5b883d89bc86c251c6cbd8bdbc1812e8af959189d05098702af` |
| Adjacent `runtime/verification.json` | `4b1b86ff759abd7e90e914ff3d0bfbe6e997a0e7a5abe54a40ec0f9bf60161c1` |
| Engine `out/control-dv3-native/build/NQCTRL.EXE` | `e0cd22038e36f2e2152fdcc7d7689f98cdcf46e2d9bb32b2c58c0ba11916e131` |
| Adjacent `native-diagnostic-manifest.json` | `68bd2558b8680e6af9aa4ef230bea4dec4305f12eb784c59f2d2155fb7371ee1` |
| Engine `out/control-dv3-reproduction/reproduction.json` | `045d6b8e2ec1cd189c582e49dcb6a9e6f3f4e86319999e41b8f7238883b1ac2d` |
| Workspace `out/control-dv3/acceptance.json` | `9e413fef156dc9433c32598c0196a8fbcd3a0d681989834bba24febc4d65855f` |

The aggregate revalidates current inputs/includes, direct image proofs,
complete positive/negative logs, admitted CRT identity, unchanged production
sources/objects and the native GPU/no-card oracles. Earlier failed builds
remain private evidence of the two dependency gates; they receive no success
manifest or acceptance claim. Existing DV1/DV2 receipts retain their original
host-only fault-injection scope rather than being relabeled as DOS runs.

DV3 does not alter production `src/`, software selection, ABI or register
values. Its core/device objects match the DV2 diagnostic byte for byte.
Successful guest model execution tests 32-bit compilation, callbacks and
fault semantics; it does not generate hardware IO failures, render pixels,
implement vendor Glide, qualify an original DOS/486 system or prove physical
recovery/DRAM/PLL timing. CT2/CT3's numerical, phase and recovery gates remain
open. Native Quake and demo1/2/3 have not been implemented or accepted.

## 2026-11-21 cold-start reset-order follow-up

`NQ_SST_ControlInit` now asserts VIDEO reset before FBI/FIFO reset and releases
FIFO before FBI/GRX, matching the cold-start chronology in the inspected Glide
initializer and Linux `sstfb`. The host fixture records the `FBIINIT0/1` writes
and asserts that chronology. The three-DAC startup failure matrix now covers
1,213 injected callback failures; the DOS observer prints the same startup
count and passes its strict i486 proof. The post-effect matrix now totals 2,055
cases: startup 1,213, mode 815, and shutdown 27.

The corrected executable also passes five Voodoo-present DOSBox-X control
lifetimes and the no-card control. These are emulator and callback-model results;
no real board reset timing, DAC lock, memory timing or physical recovery was
measured. Clock-change ordering remains a separate hardware qualification item.
