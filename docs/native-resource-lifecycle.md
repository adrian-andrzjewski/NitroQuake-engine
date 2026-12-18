# Native renderer resource lifetime contract

Date: 2026-11-21. Source baseline for the ownership review: engine `62a1d11e`.
Status addendum: 2026-11-22. **The opt-in Glide game target now opens SST-1 at
640x480, traverses and submits 390 BSP faces / 1,215 textured triangles, swaps
frames, and exits cleanly in two DOSBox-X runs, including a guarded i486 build.
The earlier r12 no-submission failure recorded below was corrected. This closes
the first-frame emulator gate only. Map replacement/recovery, full game-pass
coverage, linked Glide-object proof mapping, P0.1 hardware gates, and
physical-board acceptance remain open.**

## Implemented coordinator and current limits

[`r_native_lifecycle.c`](../src/renderer/r_native_lifecycle.c) and its header
provide a first-party session/map/frame owner for the separately built native
engine. It records monotonic session, map and frame generations; owns device and
transport teardown state; releases frame borrows synchronously; and blocks map
resource reuse unless outstanding GPU work drains successfully. Generation
exhaustion permanently rejects new identities for that owner; callback failures
retain state for bounded cleanup retry.

Normal frame close does not wait for the GPU. The owned device API sends command
values through synchronous register/FIFO writes and retains no CPU pointer, so
the planned native frame close can drop borrows at frame end. The coordinator
drains only before retiring a live map or shutting down with outstanding work.
If that drain fails, it still detaches CPU-side
references, does not reset the texture arena, and keeps device and transport
ownership until a later drain attempt proves quiescence. Device shutdown and
transport release are ordered and retryable.

With `NQ_NATIVE_3DFX_ENGINE`, engine call sites abort borrowed frame state
before end-game/error/disconnect work, release map state at the start of
`Host_ClearMemory`, release client view state before `CL_ClearState` replaces
arrays, publish a map after successful `R_NewMap`, and shut down after the host
reentry/screen guard but before configuration IO. The wrappers are no-ops while
unattached. `R_RenderViewDispatch` now asks the coordinator to dispatch a
complete native view before software stack preflight. Success returns without
calling the software render callback; `NOT_ATTACHED` follows the existing
software path; all other results fail through `Sys_Error` instead of silently
falling back after an uncertain native failure. The callback runs inside the
coordinator's begin/end frame; dispatch marks possible GPU work before entering
the callback so a partial callback failure still forces a shutdown drain. The
callback may not call the software renderer. Startup may leave the owner unattached only
after its transaction has fully rolled back.

Current opt-in status (2026-11-22): the native game target defines this macro,
starts the Glide device path and attaches the textured BSP callback. Two clean
DOSBox-X runs reach world validation, texture upload, 390-face / 1,215-triangle
submission, and presentation, then complete the scripted quit. The callback
does not retain map pointers past its draw call. Software and dedicated targets
still omit these hooks. This does not qualify map replacement, failed loads,
frame abort/reentry, full game rendering, or physical hardware.

[`test-native-lifecycle.py`](../tools/test-native-lifecycle.py) executes
callback ordering, frame-borrow release, no-wait frame closure, failed-drain
quarantine, retained mappings, retry, reentry and generation exhaustion. It
also checks source ordering at the seven engine call sites. The Windows host
run used Zig 0.17.1 targeting `x86_64-unknown-windows-gnu`; it is not an
i486/DOSBox-X execution or hardware test. The strict diagnostic build provides
the separate i486 source-bound object acceptance.

**2026-12-02 abort/reentry regression:** the same fixture now directly opens a
frame, marks possible GPU work, aborts it, and repeats the sequence through
`R_NativeLifeReleaseClientView`. It checks that both paths stop submissions
before releasing frame borrows, do not drain on frame abort, reject cleanup
reentry, and permit a subsequent successful dispatch. The fixture then verifies
that map retirement drains before releasing map references/resetting the arena,
and that shutdown releases the device before the transport. Run it with
`rtk py -3 tools/test-native-lifecycle.py` from the engine repository. This
executes the coordinator only; live renderer/DOSBox-X abort and recovery remain
open under P1.1.

**2026-12-02 nonlocal error-exit regression:** the fixture also calls
`R_NativeEngineAbortFrame` from inside the engine-owned render callback, then
uses `longjmp` to model `Host_Error` abandoning `R_NativeLifeDispatchFrame`.
After the jump it checks that the active frame was stopped and released, map
retirement drained the pre-marked GPU work, a newly published map dispatched a
frame successfully, and shutdown released the device before the transport.
`rtk py -3 tools/test-native-lifecycle.py` passes on the current checkout; the
coordinator source hash is
`e030c8c92068b846d450a5ab42d05d3265e32af4ca7ed320f1dba974b6842e08`. This is a
host fixture, not execution of Quake's `Host_Error`, DOS `longjmp`, Glide, or
DOSBox-X. Live nonlocal-error recovery remains open and the evidence score is
unchanged.

## Existing ownership and invalidation boundaries

The reviewed functions below are the integration sites, not a claim that a
lexical inventory is a complete runtime call graph. Public software selectors
also own assembly versions of memory, model, video and surface-cache work.
Changing a C oracle alone would not change those products.

| Current source / function | Verified behavior | Native resource consequence |
| --- | --- | --- |
| [host.c](../src/core/host.c): `Host_Init` | `R_InitTextures` runs even for a dedicated server. Client palette, video and Draw initialization are conditional. `host_hunklevel` is recorded after initialization. | Session owner/tables must be initialized deliberately outside reclaimable map/temp storage; dedicated mode must not require a device or palette. Do not infer a hardware release hook from `R_InitTextures`. |
| [host.c](../src/core/host.c): `Host_ClearMemory` | Calls `PF_ClearCheckClientLeafCache`, `D_FlushCaches`, `Mod_ClearAll`, then conditional `Hunk_FreeToLowMark(host_hunklevel)`, then zeros client/server state. | This is the coarse map-resource retirement boundary. Release native references before surface owners/model state are invalidated and before low memory is reclaimed. |
| [sv_main.c](../src/server/sv_main.c): `SV_SpawnServer`; [cl_main.c](../src/client/cl_main.c): `CL_ClearState` | Server spawn calls `Host_ClearMemory` before loading the next world. Client clear calls it only when no local server is active; then resets client arrays and efrag links. | Do not reset shared map/brush ownership twice during local-server signon. Client frame/entity presentation state still needs retirement when `sv.active` bypasses the map clear. |
| [d_surf.c](../src/renderer/d_surf.c): `D_FlushCaches` | Dereferences each non-null surface-cache `owner` to clear its slot, then resets the surface cache list. | These CPU owners can point inside map storage. Rewind-before-flush is unsafe. Software surface-cache invalidation is distinct from native VRAM retirement. |
| [model.c](../src/assets/model.c): `Mod_ClearAll` | Marks every known slot `NL_UNREFERENCED`; clears sprite `cache.data`, but does not evict alias cache payloads. | Map lifetime is not identical to cache lifetime. Do not reinterpret this function as `Cache_Flush`, or assume all model payloads disappeared. |
| [model.c](../src/assets/model.c): `Mod_FindName` | At the slot limit, may reuse an unreferenced model slot and free its alias cache. | A `model_t *`, slot number or same address is not permanent asset identity. Record a separate load identity for native side tables; never add assembly-visible fields casually. |
| [model.c](../src/assets/model.c): `Mod_LoadBrushModel` | Loads brush arrays in low hunk; copies a model structure for inline `*n` models, which share underlying arrays while selecting different surface ranges. | One map geometry owner, with borrowed submodel ranges; avoid duplicate/free-per-inline-model ownership. Surface/texture pointers expire at map release. |
| [model.c](../src/assets/model.c): `Mod_LoadAliasModel`, `Mod_LoadSpriteModel`, `Mod_Extradata` | Alias loader builds low-hunk scratch, copies its relocatable payload to cache, then rewinds scratch. Sprite payload is low-hunk backed despite residing in `cache.data`. `Mod_Extradata` obtains cache data on demand. | Do not infer allocator/lifetime solely from a field named `cache`. Do not retain alias scratch or a cache payload pointer across allocations. |
| [zone.c](../src/memory/zone.c): `Cache_Move`, `Cache_FreeLow`, `Cache_FreeHigh`, `Cache_Alloc`, `Cache_Free`, `Cache_Flush` | Hunk growth can move or evict cache blocks. A move changes `cache_user_t.data`; free nulls it. Allocation may evict LRU blocks; the `flush` command frees the cache. | Reacquire payloads through the owning cache API at each bounded CPU use. Native converted content cannot be keyed by payload address; it must own its bytes or a reloadable identity. |
| [zone.c](../src/memory/zone.c): `Hunk_FreeToLowMark`; [cmd.c](../src/core/cmd.c): `Cmd_Exec_f`; alias loader | Low-hunk rewind zeros reclaimed bytes. It also releases short-lived command and alias-loader scratch, not only complete maps. | A global texture-reset hook in this allocator primitive would over-invalidate live resources and run during ordinary loading. Use the coarse map boundary instead. |
| [zone.c](../src/memory/zone.c): `Hunk_HighMark`, `Hunk_TempAlloc`, `Hunk_HighAllocName`, `Hunk_FreeToHighMark` | Active temporary high memory is discarded by high-mark queries and subsequent temporary/high allocations. | High/temp memory is a borrow, not durable upload-queue or resource-table backing. Even querying a high mark can invalidate a previous temporary file buffer. |
| [vid_vga.c](../src/video/vid_vga.c): `VGA_FreeAndAllocVidbuffer`; [vid_ext.c](../src/video/vid_ext.c): mode lifecycle | Video buffer replacement flushes software surface owners, rewinds the previous video high-hunk allocation, then allocates new Z/cache/frame buffers. VESA release drops mappings independently. | A mode change is a separate target-resource lifetime, not a map change. Native owner/tables may not live in the video high hunk or borrow `vid.buffer`, Z or cache memory across replacement. |
| [common.c](../src/core/common.c): `COM_LoadFile`; [draw.c](../src/client/draw.c): `Draw_CachePic`; [wad.c](../src/assets/wad.c) | File loading may use low/temp/cache/caller-stack storage and calls disk-icon Draw functions around file IO. Menu pictures are demand cached; WAD pointers are hunk-backed startup data. | Loading can reenter UI rendering and allocate/evict cache memory. Do not carry borrowed cache/temp pointers across loading or queue them for later upload. Keep session UI resources separate from map resources. |
| [cl_parse.c](../src/client/cl_parse.c): `CL_ParseServerInfo` | Clears client state, loads model/sound precaches, establishes the world, then calls `R_NewMap`. Earlier failures can return before that final call. | New-map preparation is staged and only published on success. `R_NewMap` alone is too late to retire old resources before a hunk rewind and is not guaranteed to run after a failed load. |
| [host.c](../src/core/host.c): `Host_Error`, `Host_EndGame`, `Host_Shutdown`; [cl_main.c](../src/client/cl_main.c): `CL_Disconnect` | Error/end-game paths disconnect then `longjmp`; disconnect does not free the map hunk. Shutdown has a reentry latch and calls video shutdown only for clients. Error/disconnect may occur during partial loading. | Abort frame borrows before screen/loading operations or nonlocal exit; cleanup must be bounded, allocation-free and idempotent. Disconnect is not permission to reset/reuse a live texture bank. |
| [sys_dos.c](../src/platform/dos/sys_dos.c): `Sys_Error`, `Sys_Quit`; [vid_dos.c](../src/video/vid_dos.c): `VID_Shutdown` | Fatal DOS error calls `Host_Shutdown` then exits 1; normal quit calls shutdown then exits 0. Current video shutdown sets BIOS text mode and releases extra video resources. | Device cleanup must precede destruction of its own mappings/transport and remain safe after partial init. Do not introduce error recursion or change exit status/order in software products. |

Assembly implementations reviewed alongside the C sites include
[`zone_hunkmarkfreeasm.s`](../src/memory/zone_hunkmarkfreeasm.s),
[`zone_hunknamedallocasm.s`](../src/memory/zone_hunknamedallocasm.s),
[`zone_hunktempallocasm.s`](../src/memory/zone_hunktempallocasm.s),
[`zone_cachetryallocasm.s`](../src/memory/zone_cachetryallocasm.s),
[`zone_cachefreelowasm.s`](../src/memory/zone_cachefreelowasm.s),
[`zone_cachefreehighasm.s`](../src/memory/zone_cachefreehighasm.s),
[`d_driverasm.s`](../src/renderer/d_driverasm.s),
[`asm486_surface_cache.s`](../src/renderer/asm486_surface_cache.s) and
[`vid_updateasm.s`](../src/video/vid_updateasm.s).
The new host characterization does not execute those assembly paths.
`R_FreeTextures` in `zone.c` is only a declaration, not an installed callback.

## Proposed lifetime and operation contract

Use an owned, stable session resource coordinator, selected once by the future
hardware product. Software-only products retain direct bindings with no native
device call or per-frame dispatch. Dedicated-server paths remain device-free.
Keep bookkeeping outside `model_t`, surfaces, alias payloads and video buffers;
do not alter assembly-visible layouts.

Distinguish three lifetimes rather than making every invalidation a map reset:

1. **Session/device:** transport ownership, qualified capability, palette/UI
   conversions and persistent arena owner/table. Ends at device shutdown.
2. **Map/asset:** BSP-derived metadata, lightmaps and converted model/skin
   identities. Brush submodels borrow one map owner. Model-slot reuse/reload
   changes its side-table load identity even if the address/name is reused.
3. **Frame borrow:** visible/entity lists, cache/temporary payload pointers,
   projected geometry and upload source spans. Ends before a callback/allocation
   that can invalidate it, and before normal/aborted frame return.

Use the existing [`nq_sst_arena` owner/generation contract](../src/renderer/native/nq_sst_arena.h)
for logical reservations; it is not a GPU fence. Never copy, move, zero or
reinitialize a live owner/table, and never retain handles after its lifetime
ends. Reset increments its generation without wrapping; failure at the maximum
generation is a terminal resource-lifetime condition, not permission to zero it.
Maintain separate map/load/frame identities in the coordinator; they must not
be inferred from a model address, `needload`, raw hunk mark or an arena index.
Map/load identity exhaustion must similarly fail without reuse.

The first implementation should use whole-map retirement and bounded uploads;
individual eviction/compaction is a later dependency. A record published to
rendering must own every CPU byte it retains or identify a checked, current
reload source. Finish CPU conversion/upload synchronously before releasing a
borrow. The existing DOS span writer is CPU/MMIO, not DMA, but it also supplies
no GPU-completion proof. Do not add deferred raw cache/temp/stack pointers.

### Contract and implementation boundaries

| Boundary | Placement and required operation |
| --- | --- |
| Full map clear | Implemented at the start of `Host_ClearMemory`, before existing cache/model/hunk work: `R_NativeEngineReleaseMap`. The callback contract stops submissions, retires frame borrows and CPU aliases, drains before arena reuse, and quarantines on failure. Existing software invalidation order follows the hook. |
| Client-state replacement | Implemented at entry to `CL_ClearState`: `R_NativeEngineReleaseClientView` discards frame/entity borrows before array resets. It does not reclaim a shared local-server BSP or reset the texture arena. If `!sv.active`, the existing subsequent `Host_ClearMemory` performs full map retirement. |
| Disconnect / recoverable engine error | Implemented before `CL_Disconnect` work and before `Host_Error` loading/screen work and `Host_EndGame` logging. The `Host_Error` hook follows its existing `inerror` latch. `AbortFrame` drops CPU borrows without raising another `Host_Error`, allocating, drawing or retaining a stack callback. Repeated calls are safe; this is not a map rewind. |
| New map publish | Implemented after successful `R_NewMap` work: `R_NativeEnginePublishMap` advances the map identity. Native staging, pre-publish failure cleanup and a renderer-owned map table remain unimplemented; old teardown must still occur before earlier hunk release. |
| Model cache use / slot replacement | Reacquire `Mod_Extradata`/cache data within one bounded use; use offsets relative to that newly acquired payload. Copy any durable conversion result into owned memory. Retire a native load identity before a slot is reused/reloaded; do not add global renderer callbacks inside generic cache eviction just to preserve borrowed pointers. |
| Video mode / target replacement | Retire target-specific frame/readback state and establish GPU quiescence before replacing native targets/mappings. Rebuild mode resources transactionally. Preserve map conversions only when their own device/format/palette identity remains valid; a video hunk mark is not their owner. |
| Shutdown | Implemented after `Host_Shutdown` latches reentry and disables screen updates, before configuration/file IO: stop native submissions and discard borrows. The coordinator releases/restores the native device before transport. Partial startup uses explicit ownership flags. The opt-in product attaches a callback but has not accepted a game frame; client-view release can stop submissions, and the rearm contract remains open. Software/dedicated builds omit these hooks. |

`R_NativeEngineDispatchFrame` is the selector called by
`R_RenderViewDispatch`. It returns `NOT_ATTACHED` only for a healthy inactive
owner; after a clean shutdown it returns `STATE`, and failed owners return
`QUARANTINED`. An attached owner invokes its required render callback inside
BeginFrame/EndFrame. Dispatch marks possible GPU work before the callback, so
callback failure quarantines the owner, stops submissions and releases frame
borrows; shutdown drains before releasing the transport. Manual frame users
must mark work before device writes. Do not call lifecycle frame APIs around
the software callback.
The coordinator copies the operations table on attach; its callback context
must remain valid until device shutdown and transport release both succeed.

### Failure, reset and reentry

`ReleaseMap` must distinguish CPU-reference retirement from permission to reuse
GPU addresses. After a drain/IO failure, mark the native coordinator failed,
reject all submissions/old identities and quarantine its reservations. Do not
call `NQ_SST_ArenaReset`, overwrite live texture addresses, or claim a bank is
free. Complete CPU detachment without dereferencing reclaimed map storage.
That is safe only while no queued upload/DMA/CPU callback references those
bytes; the initial design forbids such deferred borrows.

Return a recorded error to the coarse owner without allocating, drawing or
throwing from the cleanup itself. The owner may then follow the engine's error
path after cleanup; it must not silently continue native rendering. Retain
transport/mapping ownership until bounded control shutdown succeeds, using the
existing parked-mapping failure convention where needed. No new mid-game
software fallback is promised: the architecture's qualified startup fallback
requires its own separate transactional initialization tests.

Enter a releasing/shutting-down state before calling device/engine services,
so nested cleanup cannot drain/reset the same owner again. Record the first
failure, keep subsequent cleanup safe, and do not infer GPU idleness from an
empty CPU submission queue or successful PCI detection. Reinitializing a failed
device is a new qualified ownership lifetime after successful cleanup, not a
generation wrap or a software memset of unknown hardware state.

## Characterization and acceptance limits

Run [`test-native-resource-lifecycle.py`](../tools/test-native-resource-lifecycle.py)
with `--host-compiler <Windows-MinGW-gcc.exe>`, or place a supported Windows GCC
on the process `PATH` for the existing compiler autodetection. It is registered in
[`run-tests.ps1`](../tools/run-tests.ps1)'s compiler-dependent host gates.

The test extracts the actual C definitions of `Host_ClearMemory`, `Mod_ClearAll`,
`D_FlushCaches` and `CL_ClearState` from the checked source, recording complete
source hashes and the test/compiler identities. A generated host harness uses
explicitly modeled layouts and backing storage; it is not the DOS ABI.
Nine cases verify ordered surface-owner detachment before a modeled hunk wipe,
repeat/zero-mark clear, alias/sprite distinctions, empty model/cache lists and
remote versus active-local-server client clearing. Three generated mutants
(rewind before owner clearing, clearing alias payloads, and clearing a live local
server) must fail their specific independent invariant, not merely exit badly.
Production sources are never modified or replaced by the test.

Initial receipt: isolated worktree `out/native-resource-lifecycle-tqbjno3m/report.json`,
SHA-256 `f08b76daf95bad7b559f749d809c9cd45be3ebb1a9b1b68f3ef1d5ca2e56f336`.
The worktree was `D:/Project/NitroQuake/out/parallel-3dfx-lifecycle`.
All nine cases pass and all three fault controls fail as expected. The receipt
is local evidence, not a build dependency or public test payload.
The same invocation without an explicit compiler also passes with that GCC on
the process `PATH`. Source layout checks pass (190 production units, 109 BENCH
fixtures, 402 mapped files); the runner parses and all 35 local document links
resolve. In this isolated worktree the full document checker also reports
missing sibling-workspace links; the new document has no such dependency.

This L1 characterization checks existing C behavior, not the L2 coordinator.
It does not execute
`Cache_Move`, the alias loader, file-loading reentry, DOS assembly, a GPU drain,
TMU initialization, real map changes, native gameplay or physical hardware.
Those source-reviewed relationships and future failure policies remain separate
from executable acceptance. No production source changed, so no fresh software
image, ISA, exact replay or performance result follows from this item.

Canonical integration repeats all nine cases and three rejected mutants in
`out/native-resource-lifecycle-39uqj7m4/report.json`, SHA-256
`94baff6dbfdadd97d791e147498368c007fad55be550eed4d9c88be580f1d8ec`.
Its four production-source hashes and runner hash match the integrated checkout.
The PowerShell host runner parses. The canonical document check reports only
the existing unindexed `2026-10-25-mip0-fully-flat-blocks-promoted.md` ledger;
none of the relocated worktree's sibling-link findings occurs here.

L2 verification on 2026-11-21:

- `rtk python tools/test-native-lifecycle.py` passes the callback/state fixture
  and seven source-order checks. It used Zig 0.17.1 targeting
  `x86_64-unknown-windows-gnu`; the coordinator source SHA-256 is
  `d1e6338ed88a85259e09a878f53753821fa03ef756d82e66b787b12d5e74b627`.
- The three hook-bearing translation units pass DJGPP `-fsyntax-only` with
  `NQ_NATIVE_3DFX_ENGINE` enabled. This checks C syntax/declarations, not a full
  game link or a selected hardware product.
- `out/native-lifecycle-nq1/NQCTRL.EXE` includes the coordinator engine source
  and passes the complete i486 executable proof: 157 exact object proofs,
  57,003 relocated instructions, zero above-i486 instructions and no
  exemptions. Executable SHA-256 is
  `2ef4ddb5e5dbf2eac9bb97832b31eaee8656f39022040114abe8e897db205da1`.
- The same image passes five DOSBox-X camera lifetimes with unchanged color and
  depth hashes. The camera diagnostic does not invoke the coordinator, so no
  DOS execution of its callbacks is claimed.

L2a native frame-selector follow-up on 2026-11-21:

- The host fixture covers safe unattached selection, one successful native
  callback, nested-dispatch rejection, frame-borrow release, callback failure
  quarantine, retry rejection and shutdown drain/release ordering. Source checks
  require selection before software stack preflight and fallback only for
  `NOT_ATTACHED`.
- Pinned DJGPP i486 objects for `r_main.c` and `r_native_lifecycle.c` pass
  compiler-derived code/data proofs (67 and 2 byte-identical ranges). The
  source-bound object audit covers 2,339 instructions, with zero above-i486,
  unknown or exempted instructions.
- Recompiling `r_main.c` with the exact public i486 release flags and without
  `NQ_NATIVE_3DFX_ENGINE` produces the pinned software object SHA-256
  `F07E3D4BC88810519C9A4A717CDE74A2204FFF867E3C17581C5CC974FFFF298F`.
- No product defines the macro or attaches a renderer callback. This evidence
  is host-fixture and object-level only; it does not claim a DOSBox-X native
  frame, Quake scene, presentation, or physical-hardware behavior.

L2b dispatch failure-safety follow-up on 2026-11-21:

- `R_NativeLifeDispatchFrame` now marks possible GPU work before entering the
  render callback. The host fixture deliberately omits an explicit mark from
  a failing callback and still observes a drain during shutdown. That protects
  against an entered callback that may have issued MMIO before it returns an
  error.
- `rtk python tools/test-native-lifecycle.py` passes. The lifecycle source SHA-256
  is `7bffbc6fcfdf954008b2b9c3f6962d94799709c16d6f2e5ec15c898229ab18c3`.
- A pinned DJGPP GCC 12.2.0 i486 object built with
  `-std=gnu89 -O2 -fomit-frame-pointer -march=i486 -mtune=i486 -mfpmath=387`
  passes the i486 object audit: 1,099 instructions, zero above-target,
  unknown or exempted instructions. Report:
  `out/native-lifecycle-premark-20261121/isa-audit.json`.
- At this 2026-11-21 L2b snapshot, no product attached the callback. This is
  host and object-level evidence only; no DOSBox-X game frame, presentation or
  physical behavior was claimed. The later opt-in attachment and its r12 failure
  are recorded in L2c below.

Historical L2c first-frame failure (early 2026-11-22 snapshot; corrected by the
later Glide frame integration and repeat capture):

- The opt-in game target now starts the device path and attaches
  `R_NativeFrameStart` with a render callback. `R_NativeFrameStart` sets the
  backend's `accepting` flag after control initialization, mode setup and
  workspace creation.
- Two r12 DOSBox-X runs enter the callback after `map start`; it reads
  `accepting == 0` and returns before world validation, depth clear, BSP
  traversal, triangle submission or presentation. The result is a software
  lifecycle failure, not a Voodoo status or depth result.
- The source path is `Host_Map_f -> SV_SpawnServer -> Host_ClearMemory`, where
  `R_NativeEngineReleaseMap` calls `stop_submissions` before map memory is
  cleared, even when no native map was published yet. Device startup had set
  `accepting = 1` earlier, so this initial release closes the owner. A successful
  server BSP load and `sv.active` are not the client renderer's world commit.
- On successful client signon, `CL_ParseServerInfo` clears client state, loads
  the model precache, assigns `cl.worldmodel`, then calls `R_NewMap`. That
  renderer setup calls `R_NativeEnginePublishMap`, which advances the map
  generation and sets `LIFE_MAP_LIVE`, but no backend operation reopens
  `accepting`. The first callback therefore rejects the newly published world.
  The safe commit point must follow successful client model/world setup and
  publication, with the required world tables validated.
- A missing server BSP returns before client signon; a missing client model
  returns before `cl.worldmodel` assignment and `R_NewMap`. Both failures must
  leave submissions closed and must not publish a client map. A subsequent
  successful signon needs an explicit, validated rearm event.
- `R_NativeEngineReleaseClientView` also routes an open frame through
  `R_NativeLifeAbortFrame`, which invokes the same stop callback. The future
  contract must define when a valid, still-live map may resume after client-view
  reset or recoverable abort. Failed map loading, callback failure, quarantine,
  and shutdown must remain closed until their respective owners prove recovery.
- Architecture invariant: close submissions before retiring map/view borrows;
  drain before reusing device-visible addresses; reopen only at an explicit
  boundary after the current world and map generation are valid. A publication
  flag alone is insufficient because the coordinator does not validate
  `cl.worldmodel` or the renderer's surface ownership.
- Required acceptance after implementation is permitted: initial map, map
  replacement, failed load before `R_NewMap`, client-state replacement,
  recoverable frame abort, callback failure/quarantine, and orderly shutdown.
  Record that the callback reaches world validation, depth clear, triangle
  submission and present. This worktree has no such accepted frame or pixel
  receipt. Also record `accepting`, map generation/live state and world identity
  at signon commit, and prove stop -> drain -> release ordering when replacing a
  map or shutting down.

| Action | Status / required acceptance |
| --- | --- |
| L1: source-backed ownership/release contract and existing C guard | Complete within the bounds above; parent native lifecycle implementation stays open |
| L2/L2a/L2b: coordinator, hooks, selector and first frame adapter | Coordinator, seven lifecycle seams, guarded native-only selector, callback failure protection, and an opt-in Glide textured BSP callback are implemented. Host fixtures, strict object proofs, and two DOSBox-X frame/present/quit runs pass. Open: map replacement, partial-load recovery, texture pressure, callback abort/reentry, P0.1 hardware gates, broader game rendering, and physical qualification |
| Coordinator fault/reentry tests | Complete for drain failure, identity exhaustion, no-wait frame close, retained device/transport, retry, reentry and callback order; partial-load staging and physical address quarantine remain open |
| Qualify C/assembly/public software images and map/demo replay | Open after production changes; existing host characterization cannot substitute for DOS or software parity |
| Qualify actual TMU resource reuse and physical-board recovery | Open; depends on a qualified initializer/upload path, completion evidence and documented hardware testing |

### L2d native view-readiness guard (2026-11-23)

- `R_RenderViewDispatch` now calls `R_NativeFrameCanDispatchView` before
  `R_NativeEngineDispatchFrame`. For an active native renderer, the helper
  requires completed client signon, `cl.worldmodel` identity with entity zero,
  and valid world tables. It deliberately does not require an old
  `r_viewleaf`: `frame_render` calls `R_SetupFrame` to calculate the current
  leaf before scene traversal. Inactive native support still permits the
  existing software path.
- `R_TimeRefresh_f` directly invokes `R_RenderView`, bypassing the normal
  console/sign-on gate in `V_RenderView`; it now checks the same readiness
  helper before its 128-view loop. Other callers remain covered by the
  `R_RenderViewDispatch` preflight.
- Source review distinguishes the failure modes: lifecycle dispatch marks a
  frame and possible GPU work before the callback, but `frame_render` treats a
  missing or structurally invalid world as a successful cleared frame. Those
  cases do not quarantine by themselves. The risk was entering native drawing
  with incomplete client state and then reaching post-dispatch view-leaf use.
  The new guard prevents lifecycle entry for those states, so there is no
  callback result to quarantine.
- `rtk python tools/test-native-view-readiness.py` passes with 36 checks. The
  host fixture compiles the production world-table validator, readiness helper,
  and `R_TimeRefresh_f`, and inserts the exact dispatch guard extracted from
  `R_RenderViewDispatch`. It verifies pre-signon, invalid-table, and world/entity
  mismatch rejection before BeginFrame/GPU-work marking/callback; a source check
  confirms the lifecycle marks GPU-active before callback and quarantines a
  failing callback. It accepts a valid first-view state with
  `r_viewleaf == NULL` and retains the inactive software-path control. The
  lifecycle dispatcher, `R_SetupFrame`, rendering,
  Glide, DOS execution, and physical hardware are not executed by this fixture.
  Runtime first-view/timerefresh behavior, pixels, and physical qualification
  remain open.
