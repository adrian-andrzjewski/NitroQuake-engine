# Renderer startup and failure contracts

S0 and S1 document the DOS error contract and renderer request policy for
the software-only builds. The native Glide build also has a runtime handoff
for scene callback failures.

## Display ownership during Glide transitions

An open Glide context owns presentation from mode admission through
shutdown. A video update with no prepared native frame performs no swap.
During context setup and lifecycle cleanup, console messages still reach
the log and scrollback, and their synchronous redraw is deferred until
regular screen updates can proceed.

## Native Glide scene failure

If an attached Glide scene returns an error, the lifecycle quarantines the
device and clears the pending frame. At the view boundary, after the buffer
unlock and before any present, it drains submitted work and releases the
Glide context. Only after the device and transport are released does DOS
video reprogram the selected software VGA or VESA mode and invalidate the
viewport. The next update draws in software with the current map and
client state. An interrupted `timerefresh` restores the previous yaw and
exits without an FPS result.

A failure that leaves the coordinator owning the device or transport is
fatal. The synchronous Glide idle call requires a responsive device.

## Map availability during a running game

`map` and `changelevel` check the requested map name and open its BSP through
Quake's normal PAK and game-directory search before disconnecting or saving
transition state. A missing BSP leaves the current client, server, and renderer
resources in place. A rejected `changelevel` clears the QuakeC transition latch
so another level change can be requested. A successful lookup proceeds through
the existing map load and renderer teardown sequence.

The check establishes file availability. The normal BSP loader still owns
format validation.

## S0: DOS fatal process status

The DOS `Sys_Error` path previously printed an error and called shutdown, then
used `exit(0)`. A batch file checking `ERRORLEVEL` could therefore mistake a
failed engine or renderer startup for success. The path now returns status 1.
The error message, `Host_Shutdown`, registered system cleanup and ordinary
successful exit behavior are retained. This changes every DOS `Sys_Error`
termination, including non-renderer errors; it does not change successful
gameplay or make error recovery resumable.

```powershell
python tools/test-dos-fatal-exit.py --host-compiler <Windows-GCC>/bin/gcc.exe
```

The test compiles the actual `Sys_Error` and `Sys_AtExit` implementations into
separate host processes with controlled shutdown callbacks. Early and late
fatal calls must produce the formatted diagnostic, call host then system
shutdown in that order, and return 1. Normal termination returns 0. The
baseline failed both fatal-status checks; the changed implementation passes
all three cases. Host evidence is `out/dos-fatal-exit-5xtwjxqq/result.json`;
the failing baseline remains in `out/dos-fatal-exit-v_ubi2_o/`.

The test is registered alongside compiler-dependent native tests in the
standard test runner. This host test alone does not qualify real DOS cleanup,
a complete engine build, an active renderer or physical hardware.

S0 is complete. The existing `i486-release` profile produced
`out/local-native-s0-fatal-qualified/quake.exe`, SHA-256
`9f22b001459c1992a9d17f8b3d17768312e0c82f19ecac77ada37296e4e09b37`.
All 180 project and 235 runtime objects pass their source proofs; the final
image passes 166288 relocated instructions, 645 startup rows and 9207 provider
instructions with zero exemptions. Source counts remain 83 retained/82
standalone C and 98 assembly. Renderer stack budgets and source layout pass.
The Windows verification GCC must be on `PATH` for this supported builder.
An earlier partial output from a missing verification compiler is retained;
the successful run used a fresh output name and no skipped proof/exemption.

DOSBox-X evidence in workspace `out/3dfx-startup-s0/fatal/` checks a real
missing-`gfx.wad` startup without staging any game assets. The new executable
returns exactly 1; an earlier audited software snapshot returns 0 for the same
failure. A private, existing DJGPP `REDIR` helper preserves the child status
and captures stderr; no helper binary is added to the repository or product.
The new image's normal software smoke in `out/3dfx-startup-s0/software-smoke/`
returns successfully and retains PCX SHA-256
`9e72031b340c33951011e70457d31dbe10840ece216a8b8204ca66832d502de4`.
This is a freshly built software engine and emulated DOS behavior, not native
Glide rendering, physical hardware qualification or a performance result.
The working-tree build is not a prepared public executable release.

## S1: early request policy in the software executable

`Host_CheckRendererRequest` checks the effective arguments after
`Host_InitVCR` restores any recorded arguments, before `COM_Init`, asset/model
preparation and video initialization. Its private enum result is used once
during startup. Existing software calls, assembly bindings and per-frame paths
remain direct; no device callback, probe, allocation or runtime renderer switch
is introduced.

| Invocation | Behavior in this software product |
| --- | --- |
| No `-renderer` | Existing software startup; no new renderer message |
| `-renderer auto` | Software, with an explicit hardware-unavailable reason |
| `-renderer software` | Software, with an explicit requested-software message |
| `-renderer glide` | Fatal error with status 1: this executable has no hardware engine renderer |
| Dedicated + accepted request | Video stays disabled; the message reports dedicated operation |
| Missing/empty value, next option/console command, unknown value or duplicate request | Fatal error before filesystem/model/video preparation |
| `-renderer=...` | Usage error: supply a separate value argument |

Option and value comparison is case-insensitive. Duplicate requests are
rejected instead of choosing an implicit winner. Error messages use fixed text.
Accepted explicit choices are reported after `Con_Init`, so console/debug
logging is available. A forced hardware request never means "use software";
it fails even if a Voodoo card is present. `auto` does not inspect that card in
a software-only executable. The actual hardware product's initialization,
fallback and resource lifecycle are still separate, unimplemented work.

```powershell
python tools/test-renderer-startup.py --host-compiler <Windows-GCC>/bin/gcc.exe
```

Twenty actual-parser host cases pass, with source-checked VCR/asset/video order
and no per-frame call. The harness uses the real legacy string declarations
from `common.h`; the private enum avoids casting away const qualifiers. It
checks default/explicit/mixed-case inputs, duplicates, empty/missing values,
forced hardware and unsupported equals syntax. Current host evidence is
`out/renderer-startup-www9fe6f/result.json`.

S1 is complete for this software-product startup contract. Both public profiles
have fresh complete i486 image proofs, with 235 source-bound runtime objects
and zero ISA exemptions. Both retain 83 C inputs/82 standalone; selected
assembly counts remain 98 and 92. Each image also passes 645 startup rows and
9207 DPMI provider instructions.

| Profile / local output under `out/` | Relocated instructions | EXE SHA-256 |
| --- | ---: | --- |
| `i486-release`: `local-native-s1-release-qualified/` | 166444 | `b4a956d07c9c7792f13c7214dfd2161f383670a859aedeff822f1c23d22d6652` |
| `c-reference`: `local-native-s1-cref-qualified/` | 177103 | `6df0f947b3d6e286c25d4140dc247f5b76d94d2994886a07373e20ffafadb392` |

Workspace `out/3dfx-startup-s1/matrix-stepped/startup-contract.json` records
24 passing DOSBox-X startup status/message checks. For each new profile the
default, auto and software requests launch, explicit choices log their actual
mode, dedicated mode stays disabled, and seven forced/invalid requests return
exactly 1 before asset preparation. Two old-executable controls with a forced
Glide request return 0 and draw software, demonstrating the former ambiguity.
Private test drives use the existing DJGPP stderr/status helper and user-owned
assets; no binary, PAK or screenshot is committed.

The screenshot investigation is a separate, **unqualified visual/state gate**.
The original real-time captures differed at animated flames. A fixed
`host_framerate 0.05`, followed by `wait` before map load, gives identical
default/auto/software captures within each profile in the final run:

- Release: `ca77ca9b03f245ceee5f99265236d9ce08907a61cf97cca84fbe9bfc2df6b198`.
- C-reference: `dac66f66b95fbc1b8af2f0b43e2b0297d477d7de11042395bbcf5336b16331e3`.

However, two repetitions of the same old executable differ from each other
at the flames. `Host_FilterTime` runs before config commands, and `rand()` runs
before that real-time filter on every attempt. A fixed accepted-frame timestep
alone is not a deterministic RNG/state clock. The combined capture-oracle
`verification.json` therefore retains `pass=false`; it was not rewritten or
counted as full visual acceptance. `startup-contract.json` accepts only the
independently passing CLI checks and records the excluded visual gate.
Earlier `matrix/` and `matrix-fixed/` attempts remain as evidence. The separate
S1r protocol below now accepts deterministic rendered-output regression for
the selected release profile. S1t records a separate ordinary-clock benchmark
smoke check; general gameplay-state parity, frame-percentile and physical
timing acceptance remain open.

All 178 other release project objects match S0 byte-for-byte; `host_cmd.obj`
differs only in five bytes of its embedded build-time string. The functional
source edit is in startup policy, with no renderer/frame/assembly source
change. This supports the scoped startup acceptance, not a general gameplay,
pixel-parity or performance claim. Source-layout/header/ownership checks pass;
the document checker retains its pre-existing unindexed ledger finding.

Native TMU startup/upload/sampling, the actual hardware engine's lifecycle,
demo1/2/3 and physical compatibility remain unimplemented or unqualified.

## S1r: deterministic software replay protocol

The shipping real-time screenshots above are not an exact replay oracle. Use
the existing BENCH486 presentation clock for this separate regression check;
do not change shipping RNG, animation or timing code to make captures match.

1. Build the revision before S1 (`6d367d7f`) and the S1 revision (`010a9e79`)
   in separate checkouts/output directories. For both, load every selector in
   `tools/renderer-profiles/i486-asm-selectable-current.json` into the parameter
   map for `tools/build-dos-experimental.ps1`, adding `-Benchmark`,
   `-NoBootstrap` and a fresh `-LocalOutputDirectoryName`. Do not use the
   experimental builder's defaults as a substitute for the public selectors.
   Require the complete i486 project/runtime/linked/startup/provider proofs
   and record each executable and build-manifest hash before staging it.
2. Stage the same user-owned PAK files and proved `CWSDPMI.EXE` in a private
   DOS drive. Start every invocation with an empty `id1/config.cfg` and
   `con_notifytime -1` followed by `clear` in `id1/autoexec.cfg`. Clearing the
   console gives both revisions the same presentation fixture after their
   intentionally different startup messages; the CLI suite checks those
   messages independently. Derive a private correctness profile from the
   workspace's `tools/dosbox-x-voodoo.conf`, appending `[cpu]` with
   `cycles=fixed 200000`; retain the normal 486 interpreter, 387 FPU, 32 MiB,
   low-level Voodoo configuration and disabled host Glide. Keep the stock
   profile unchanged and use no user configuration overlays. The higher cycle
   budget reduces wall time spent hashing frames; it is not a 486 speed model
   or a performance profile. Both revisions must use the same derived profile.
   Preserve the exact emulator, profile, asset and provider identities.
3. For each of `demo1`, `demo2` and `demo3`, run the old executable twice,
   then the new default, `auto` and `software` requests. Use this command tail,
   omitting `-renderer software` for default or replacing its value for auto:

   ```text
    -timedemoexit -framechecksums -framecapture 9 -nosound -nocdaudio -parityclock -zchecksums -renderer software +timedemo demo1
   ```

   The longest tail occupies exactly 126 ASCII bytes, including the leading
   space after the executable. Frame 9 permits depth checksums and all request
   choices within the real DOS PSP limit. Compare the entire streams; the
   early capture does not replace later-frame checking. Invoke the executable
   directly, since wrapping this tail in `REDIR` exceeds that wrapper's limit.
   Require DOS status 0 and retain each run's `timedemo.txt`,
   `framechecksums.txt`, `framezchecksums.txt` and `frame.pcx` separately.
   With DOS long filenames disabled, the physical stream names are
   `FRAMECHE.TXT` and `FRAMEZCH.TXT` in the working directory; the capture
   is `id1/FRAME.PCX`, as in the existing benchmark runner.
4. Use the existing workspace `benchmarks/tools/compare-rendering.py` against
   the first baseline run of each demo. Require exact framebuffer and Z
   checksum equality with **zero ignored leading frames**. Require zero PCX
   channel/pixel/error tolerance and exact palette equality as well. Require
   completed checksum summaries, zero overflow and equal expected frame
   counts, including the captured first frame that timedemo excludes from its
   headline count. A mismatching baseline repetition invalidates the oracle.

`-parityclock` supplies 0.0625 seconds from the first host frame and requires
`-framechecksums -timedemoexit`. Timedemo also uses its existing RNG reset.
This is a software rendered-output regression check under emulation. It is
not a serialized gameplay-state comparison, an uninstrumented timing test,
a native textured-engine demo or physical hardware evidence. Keep any failed
earlier reports intact rather than treating this protocol as a new shipping
timing policy.

### Accepted S1r evidence

The 2026-11-19 run passes for the release-selector BENCH486 profile. Both
images have 181 project and 235 runtime objects, 84 retained/83 standalone C
inputs and 98 assembly inputs. Complete relocated-image, startup and provider
proofs pass with zero exemptions; neither image links the native device code.

| Image / workspace output | Relocated instructions | EXE SHA-256 |
| --- | ---: | --- |
| Before S1: `out/native-s1-parity-baseline/out/local-s1-parity-qualified/` | 319462 | `b4c71a7a948eceab6f6229b4a7d548f69bda09c038e2f704c2e35336add4b7d6` |
| S1: `quake/out/local-s1-parity-qualified/` | 319622 | `fcd9448f304a45d5103851686b00eb7a8a580487731a3c9f47fb260e61c9d816` |

Each also passes 645 startup rows and 9207 provider instructions. The emulator
EXE SHA-256 is `f17f47dfd6da895747acfc70a533077d0b4c55b3a8b79551a04750e2a51b8d34`;
the derived profile's raw-byte SHA-256 is
`122c4061690275003ae755338fbde76575c4620e8c3dc7179da0f3c9d225cd08`.

| Demo | Timedemo frames | Captured frames per run | Canonical runs |
| --- | ---: | ---: | --- |
| `demo1` | 969 | 970 | Two old controls + new default/auto/software |
| `demo2` | 985 | 986 | Two old controls + new default/auto/software |
| `demo3` | 1090 | 1091 | Two old controls + new default/auto/software |

All 15 DOS invocations return 0. The twelve comparisons against each demo's
first baseline run pass with zero ignored frames, zero checksum overflow,
exact framebuffer/Z streams, exact decoded indexed pixels/palettes and
byte-identical encoded PCX files. There are 15235 captured frames in total.
The inspected first capture contains the game world and HUD. This accepts
the post-startup rendered-output check, with the console normalization stated
above; it does not require intentionally different startup messages to match.

Canonical workspace evidence is under `out/3dfx-startup-s1/`:

- `parity-clock-baseline-fast/verification.json`: six controls and three exact
  baseline repetitions; SHA-256
  `ed48795933610bb2519ebac451bd62b967730804620954fc302f306a94889d64`.
- `parity-clock-fast/verification.json`: nine candidate modes and nine exact
  baseline comparisons; SHA-256
  `037298884fefdc95d6ebcca5136f996567ae407de0d0a1c822fffcdd0317dc14`.
- `parity-clock-fast/acceptance.json`: independent decoded-index, artifact,
  build/proof identity and unchanged-collector checks; SHA-256
  `d287cdf71f7c6d11decf32538c00cfaa9a785bc396cd3b610ebaddcd727d6e9d`.

The canonical collector remained unchanged throughout baseline/candidate
collection, recorded in `collector-receipt.json`. Six additional stock-profile
baseline payloads also match the canonical framebuffer/Z/PCX files. Their
earlier collector was edited while its loaded process ran, so its reported
collector-file hash is excluded from canonical execution provenance; the
acceptance record states that limitation and independently rechecks the
payload bytes. Earlier failed shipping-clock capture reports remain failed.

The 20 actual-parser host cases, 117 workspace rendering-comparison tests and
40 distribution safeguards pass. The documentation checker still reports
only the pre-existing unindexed `2026-10-25-mip0-fully-flat-blocks-promoted.md`
ledger file. These changes commit only documentation; PAKs, generated
executables, captures and test drives remain private.

This does not accept c-reference cross-revision replay, serialized gameplay
state, live input/audio/save behavior, physical 486 performance or native
textured rendering. Synthetic timedemo FPS is not a performance measurement.

## S1t: ordinary-clock timing smoke protocol

Reuse the two exact qualified S1r benchmark images, whose source inputs are
unchanged by the documentation commits. Retain their common BENCH486 hooks;
`PROFILE486` is off. This is a plain benchmark comparison, not a measurement
of the shipping executable with every test hook removed.

Use the unchanged workspace `tools/dosbox-x-voodoo.conf`: normal 486 core,
387 FPU, fixed 33445 cycles and 32 MiB. Use the same assets/provider and the
empty-config/notify-disable/console-clear fixture described above, with no
`host_framerate` override. Invoke each executable directly with:

```text
 -timedemoexit -nosound -nocdaudio -renderer software +timedemo demo1
```

Omit `-renderer software` for default, or replace its value with `auto`.
Neither synthetic-clock flag, per-frame checksum/capture flag, FPS-stat flag
nor frame-timing flag is present. Record each `timedemo.txt` and DOS status
separately; diagnostic streams/captures must not appear in this fresh drive.

For every demo, collect three matched pairs: default, auto and software. Both
executables receive identical arguments within a pair; the old product ignores
the renderer request. Default/software pairs run old then new; the auto pair
runs new then old. There are 18 launches and nine pairs, with one observation
of each request mode per demo. Do not discard a run or choose only the best.

The threshold fixed before collection is at most **1% additional elapsed
timedemo seconds** for each new/old pair and for the median paired slowdown
within each demo. Require status 0, the expected 969/985/1090 timedemo frames,
finite positive elapsed time/FPS and agreement between reported FPS and
frames/elapsed time. Preserve original reports even if a threshold fails.

This small ordinary-clock emulation check cannot establish statistical
significance, frame percentiles, physical-cache behavior, shipping-binary
performance or native board timing. It supplements S1r's correctness evidence;
it does not use that synthetic-clock run's FPS as performance data.

### Accepted S1t evidence

The 2026-11-19 ordinary-clock run passes its predefined smoke criterion. All
18 launches return 0, report the expected frame counts and produce finite,
consistent elapsed-time/FPS records. There are no per-frame diagnostic
streams/captures, and the collector's bytes remain unchanged throughout the
run. The images, provider and assets retain their S1r identities.

| Demo | Matched pairs | Median paired elapsed-time change | Largest paired slowdown |
| --- | ---: | ---: | ---: |
| `demo1` | 3 | -0.000062% | +0.000043% |
| `demo2` | 3 | +0.000220% | +0.803221% |
| `demo3` | 3 | -0.000027% | +0.000138% |

The demo2 software-request pair is retained: old `57.668321` seconds, new
`58.131525` seconds. It passes the 1% limit, but the smoke does not isolate
the cause of that variation. No sample was discarded, threshold relaxed or
synthetic-clock FPS substituted. These emulated measurements do not establish
a speedup or general performance neutrality.

Workspace `out/3dfx-startup-s1/ordinary-clock/verification.json` preserves all
18 raw-report hashes, nine pairs, status/frame checks, ordering, limitations,
binary/manifest/asset/provider identities and the link to S1r acceptance.
Its SHA-256 is
`c5ea96f0d069575707b1effc3c23c7701e98779678c3d699d82433b715204593`.
The stock profile's raw SHA-256 is
`029517e2b99d7b49acfbf93b7fb5fee81d7cb34e79bcad06f0f729f0bbec5166`;
the unchanged private collector's SHA-256 is
`6e48acbaa4f1a66bdad29b37741d9cb115fa267e3065afa280a00385911218f4`.
Private `drive/T00.TXT` through `T17.TXT` and their `.STA` files retain the
original results. The 18 timedemos account for 18264 headline frames.

The two benchmark object sets have the same 181 names; 179 are byte-identical.
`host_cmd.obj` differs only in five embedded build-time-string bytes;
`host.obj` contains the S1 startup change. This narrows the code difference
without attributing the observed timing difference to a particular mechanism.

S1t accepts only this release-selector BENCH486 timing smoke. One pair per
request mode per demo does not qualify frame-time percentiles, statistical
significance, the c-reference profile, shipping-binary performance or physical
486/SST1 behavior. The native TMU reset/memory contract and board-validation
gates remain open; complete hardware Quake and native demo performance are
still unavailable.
