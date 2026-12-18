# Native renderer CPU lightmap reuse contract

Date: 2026-11-20. Source baseline: engine `a6512772`. This is a historical
LM1 checkpoint, not a status description of the current native renderer.
**LM1: existing CPU-stage contract and host characterization complete.**
No production renderer, light accumulation, assembly selection, game behavior or
native integration was changed at this checkpoint. The later GPU path and its
remaining validation are summarized below.

## Map-weighted transfer addendum (2026-12-04)

The native frame path now builds an 8-bit intensity approximation of Quake's
indexed colormap. It has an unweighted 256-index fallback and a map-weighted fit
over the 224 shaded palette indices in the world's mip-0 textures. The fit is
used to pack the CPU lightmap samples before Glide upload; it remains an
approximation of Quake's index-dependent color transform, not a pixel-parity
claim.

The shared arithmetic now lives in
[`r_native_lightmap_layout.c`](../src/renderer/r_native_lightmap_layout.c),
called from [`r_native_frame.c`](../src/renderer/r_native_frame.c). The helper
preserves the prior 8-step 32-bit binary division and transfer rounding. It
accepts at most 256 source indices and 64 grades. At this extraction checkpoint
it rejected weighted fits above 1024; the current shared limit is documented in
the 2026-12-06 update below.
`test-native-lightmap-transfer.py` compares it against an independent 64-bit
rational oracle for weighted and unweighted fits, zero/clamped magnitudes,
invalid inputs, and output guards (70 checks).

Validation on 2026-12-04 passed the strict `native-3dfx` build and its complete
executable ISA gate. The new executable and the pre-extraction executable were
then run with the same DOSBox-X Voodoo1/approximate-486 profile, E1M1 startup
view, 640x480 mode, and frame-59 RGB565 LFB capture. Both captured frames had
SHA-256 `5d924df51e011a81fed99661a3a0d896d05e9c93a87ad51e5e245cc21e1d6d16`;
both reported 762 BSP triangles/lightmap passes and zero texture or lightmap
fallbacks. This establishes byte-identical output for this controlled scene,
not correctness against an independent expected image or physical hardware.

This extraction makes the transfer math independently testable; it does not
validate the approximation against every Quake palette/colormap. Software and
Glide have different color and sampling pipelines, so pixel equality is not an
acceptance requirement. The configured host provides DOSBox-X emulation only;
physical-board behavior is outside the available validation scope. Track the
remaining emulation evidence in
[`docs/3dfx/evidence-progress-2026-12-04.md`](../../docs/3dfx/evidence-progress-2026-12-04.md).

## World-grade weight-budget update (2026-12-05)

The world fit still uses mip-0 histogram counts from all decoded map textures
and excludes emissive/transparent indices 224-255. To keep rare shaded indices
represented while increasing precision over the previous roughly 512-weight
sampling, `frame_world_grade_prepare` now counts the present shaded indices,
sets `weight_budget = 1024 - weighted_sources`, and derives its integer scale
with ceiling division of total shaded texels by that budget. Every present
index receives at least one weight; the resulting total is bounded by 1024,
which preserves the transfer helper's i486-safe 32-bit accumulation limit.
The fit math and 8-step rounding are unchanged.

The focused C fixture still runs 70 scalar-transfer checks. Its source contract
also verifies the 224-index and 1024-weight policy is wired into the production
world-fit path. The Python lightmap analyzer now mirrors the same normalization;
its rare-singleton fixture covers all 224 indices and verifies a total weight
of 670 under the 1024 limit. These host checks validate helper/analyzer
contracts; they do not replace the target executable capture.

The strict `native-3dfx` i486 build and complete executable ISA gate passed on
2026-12-05. DOSBox-X Ultimate 2026.10.01 then captured frame 29 through
`grLfbLock` at 640x480 with the Pentium 200 MMX approximate profile and the
standard 4 MiB single-TMU Voodoo1 emulation. Start, E1M1, E1M5, E2M1, and E4M1
retained matched camera/refdef state between the prior fit and candidate, as
well as against the software PCX viewport. RGB SSE fell by 2.054% on E1M1,
0.772% on E1M5, 0.922% on E2M1, and 2.541% on E4M1; Start increased 0.027%, a
near-flat result. All five candidates reported zero BSP texture, lightmap, and
unsupported-face fallbacks. This is mixed software-reference evidence from
DOSBox-X, not pixel parity, physical-board qualification, or a new lightmap
score. Full receipts and exact metrics are in the outer-repository
[`weight-budget validation report`](../../docs/3dfx/glide-world-lightmap-weight-budget-validation-2026-12-05.md).

## Shared transfer bound update (2026-12-06)

The current map-weighted fit and its shared transfer helper use
`R_NATIVE_LIGHTMAP_TRANSFER_WEIGHT_LIMIT = 8192`. The fit still reserves one
weight for each present shaded palette index, then scales the remaining texture
histogram into the available budget. Raising the cap retains more frequency
detail on large maps without changing the transfer formula or the 8-step
rounding.

The 32-bit bound remains safe on i486. The largest RGB accumulator is
`8192 * 255 * 255 * 3 = 1,598,054,400`; twice that maximum remainder is
`3,196,108,800`, below `UINT32_MAX`. The C fixture validates the upper bound
and rejects a weight total one above it without modifying the output. The
native lightmap transfer fixture passes 70 oracle checks, and the outer Python
fit analyzer passes 15 tests.

The current 8192 build passed the strict i486 executable gate and captured
frame 29 at 640x480 on Start, E1M1, E1M5, E2M1 and E4M1 using DOSBox-X SST-1
emulation. Those five captures report zero BSP lightmap fallbacks, texture
fallbacks, and unsupported faces. Camera, viewport and FOV telemetry is
recorded for each map.

An isolated 1024-bound build from the same source snapshot also passed the
strict i486 executable gate. Initial DOSBox-X attempts exited before an LFB
frame on Start and E1M1, while E2M1 and E4M1 completed. Follow-up controls show
that this was not a stable map-start difference: Start later passed with both
LFB and view-state capture enabled, producing the same raw RGB565 hash as the
LFB-only capture
(`10db5df7901ce0c811c0ed82a83a1de84e215d4d9a0d3673f8d729e7b5b6803f`). It submitted 420 faces / 2,891
triangles with zero lightmap, texture, or unsupported-face fallbacks. E1M1
passed at mode 20 with LFB capture alone (236 faces / 762 triangles, zero such
fallbacks), but its mode-20 view-state capture attempts still exited with code
`0xFFFFFFFF` before frame telemetry or an LFB file was written. E1M1 also
passed with view telemetry at the default 320x200 logical mode; that run does
not qualify a 640x480 logical-mode capture.

Receipts: [1024 Start with view telemetry](../../out/lightmap-weight-limit-1024-start-capture-view-retry-20261206/verification.json),
[1024 E1M1 LFB only](../../out/lightmap-weight-limit-1024-e1m1-mode20-lfb-only-20261206/verification.json),
and [1024 E1M1 mode-20 view capture failure](../../out/lightmap-weight-limit-1024-e1m1-capture-view-retry-20261206/verification.json).

The 8192-bound E2M1 capture-view replay also had failed process attempts before
a later identical mode-20 replay passed at frame 29. See the [passing replay](../../out/lightmap-weight-limit-8192-mode20-recheck-20261206-r2/verification.json)
and an [earlier failed replay](../../out/lightmap-weight-limit-8192-e2m1-retest-20261206/verification.json).
These failures therefore
do not establish a map-specific renderer defect or a reliability difference
between the 1024 and 8192 fits. The 1024 E1M1 mode-20 capture-view path remains
unresolved; its process exit is not evidence that the scene itself rendered
incorrectly. Preserve the successful LFB receipts and investigate this
intermittent DOSBox-X/capture path separately before drawing a stability
conclusion.

Software-reference measurements move in opposite directions between the two
successful control maps: 1024 is closer on E2M1, and 8192 is closer on E4M1.
These are descriptive RGB-distance measurements only. The software renderer
and Glide use different color, sampling, and rasterization pipelines, so they
are not expected to match and software closeness is not an acceptance criterion
for the 3dfx renderer. Use those metrics only as context when evaluating a
lightmap transfer change. DOSBox-X is the available validation target and does
not establish behavior on a physical Voodoo board.

The current 8192-bound build and capture matrix are documented in the outer
[`8192 validation report`](../../docs/3dfx/native-lightmap-weight-limit-8192-validation-2026-12-06.md).
The earlier 1024-bound software-distance experiment remains in the historical
[`weight-budget report`](../../docs/3dfx/glide-world-lightmap-weight-budget-validation-2026-12-05.md).

## Existing owners and data flow

| Source / owner | Verified contract | Integration consequence |
| --- | --- | --- |
| [model.c](../src/assets/model.c): `CalcSurfaceExtents`, `Mod_LoadFaces` | Surface extents are quantized to 16 texture units. Ordinary non-special surfaces reject extents above 256. Face style IDs are copied into four byte slots; `lightofs == -1` gives null samples, otherwise samples point into model lightdata. | Ordinary lit grids have `(extent >> 4) + 1` samples on each axis, up to 17 by 17. The 18 by 18 scratch capacity is not a claim that ordinary loader input reaches 18 by 18. Samples are borrowed map storage; the CPU stage does not own or allocate them. |
| [model.h](../src/model.h): `msurface_t`, `mplane_t`, `mtexinfo_t`; [bspfile.h](../src/bspfile.h) | `samples` is a byte pointer. Up to four style planes are contiguous, each with `smax * tmax` bytes, row-major with S varying first. `styles[]` holds IDs, not intensities; 255 terminates and ID zero is valid. Plane and texture axes determine dynamic-light projection. | Keep assembly-visible engine layouts unchanged. The loader does not establish a GPU lightmap atlas, border or RGB layout. Resolve the active weights separately from sample addresses. |
| [r_light.c](../src/renderer/r_light.c): `R_AnimateLight_C` | At `i = (int)(cl.time * 10)`, an empty style gives 256; a valid nonempty map gives `(map[positive_mod(i,length)] - 'a') * 22`. Cached indices handle short forward/backward steps, length changes and jumps. `'m'` produces 264, not 256. | Preserve current time ownership and weights; do not substitute a nominal constant for an animated `'m'`. The host test uses exact binary times and valid ASCII maps, with no time-overflow or malformed-protocol claim. |
| [d_surf.c](../src/renderer/d_surf.c): `D_CacheSurface` | Copies `d_lightstylevalue[surface->styles[n]]` into `r_drawsurf.lightadj[n]`, subject to the cache decision. | `R_BuildLightMap` consumes the prepared `drawsurf_t` weights; changing the animation table alone does not update those weights. This global scratch owner is not a reentrant per-surface service. |
| [r_surf.c](../src/renderer/r_surf.c): `R_BuildLightMap`, raw/fused helpers | Produces samples in global `unsigned blocklights[18*18]`. Inputs and draw descriptors are borrowed. Common no-dlight paths fuse accumulation and normalization or use a persistent 256-entry table. | A native backend cannot obtain independent raw energy simply by taking the public dispatcher's output. Reuse needs an explicit boundary before software normalization and separately owned output, with software bindings preserved. |
| [r_main.c](../src/renderer/r_main.c): lighting globals | The global lightstyle table has 256 entries; animation iterates the 64 declared lightstyles. Dynamic lights are client-owned, selected for a surface by a 32-bit bitset and frame mark. | A backend must preserve marking and weight preparation. This test does not qualify traversal, marking, all 256 style IDs, entity transforms or cache decisions. |

Sky and turbulent surfaces receive `SURF_DRAWSKY` / `SURF_DRAWTURB` and
`SURF_DRAWTILED` flags in the loader. Turbulent extents are subsequently replaced
with large wrapping extents. This contract and fixture concern ordinary lit
surface grids; they do not feed those special extents into the bounded scratch
buffer. The raw lightmap functions themselves perform no capacity validation.

## Raw accumulation and software normalization

For a valid active sample with prepared nonnegative weights, the raw accumulator
is:

```text
L(s,t) = ambientlight * 256
       + sum(samples[plane * size + t * smax + s] * lightadj[plane])
       + current-frame dynamic contributions
```

`R_BuildLightMapStyles_C` implements only the ambient plus contiguous static
plane terms. `R_BuildLightMapFusedNoDlights_C` combines those terms and immediately
normalizes. Neither selects style IDs or owns the storage. Missing samples or a
first-slot sentinel means ambient-only static accumulation, while dynamic lights
can still add when the dispatcher takes the current-frame path.

With `VID_CBITS == 6`, software normalization is:

```text
blocklights[i] = max(64, arithmetic_shift_right(65280 - L(i), 2))
```

This is an **inverted, fractional lighting-table coordinate**, not a directly
usable GPU intensity. The following surface block drawers interpolate it and
index the software palette colormap along with texture texels. The dispatcher
comment saying “8.8 format” must not be read as a promise of unmodified raw
light energy. At `L == 0` the normalized value is 16320; at 65020 it is 65;
65021 and brighter clamp to 64. Fullbright/no world lightdata is a distinct
early exit writing zero, bypassing that clamp.

The host oracle uses wide Python integers and floor division for bounded
inputs; the extracted C uses its original signed subtraction and signed right
shift. The tested Windows GCC provides arithmetic negative shifts. This does
not establish language-wide behavior for arbitrary compilers, overflow,
unsigned-to-signed out-of-range conversion, negative ambient settings or invalid
weights. Future public interfaces need their own bounded contract rather than
inheriting unchecked scratch-buffer assumptions.

## Dispatcher and invalidation gates

| Condition | Current behavior |
| --- | --- |
| Nonzero `r_fullbright.value` or null `cl.worldmodel->lightdata` | Zero the active output span and return before static/dynamic processing. The previous `r_dlight_contributed` value and the single-style cache are not reset here. |
| Samples, first style present, unmarked frame, one active plane | Use a 256-entry normalized table keyed by both `lightadj[0]` and `65280 - ambient*256`. Changed sample contents/addresses need no table-key change because sample bytes index it on every call. |
| Samples, unmarked frame, two to four active planes | Fused static accumulation plus normalization. |
| Current frame mark, with or without selected/intersecting lights | Accumulate raw static/ambient terms; reset `r_dlight_contributed`; run the selected dynamic routine; normalize. A matching frame mark does not itself prove a contribution. |
| No current frame mark | Do not run the dynamic routine even if surface bits are present. Do not reset the prior contribution flag. |

Outside this dispatcher, `D_CacheSurface` also probes whether a marked light
would affect a discrete sample to avoid rebuilding a clean cached surface for
a phantom mark. That cache/probe traversal is source context, not an execution
claim from this fixture. A future native cache needs deliberate invalidation
for changed lightstyles, actual dynamic samples, ambient/fullbright settings,
map lifetime and resource ownership. It cannot reuse the software cache's sticky
flag alone as a complete GPU dirty key.

## Current dynamic-light sampling and reference distinction

The current C `R_AddDynamicLights` walks the unsigned surface bitset in ascending
set-bit order, including bit 31. For each light it subtracts absolute signed
distance to the surface plane from the radius, skips a radius below the light's
minimum and projects the origin through the plane and texture axes. Subtracting
`texturemins` produces local S/T coordinates.

For each row, T distance is the absolute value of truncating `localT - 16*t`.
S is truncated **once per row**, then decremented by 16 for each sample. The
approximate integer distance is `max(absS,absT) + (min(absS,absT) >> 1)`. A sample
qualifies when that distance is strictly below
`(ceil((radius - minlight) * 256) + 255) >> 8`; its raw contribution is
`trunc(radius * 256) - distance * 256`. The contribution flag records a qualifying
sample, not a surface frame mark. Bitset selection, plane attenuation, strict
thresholds and integer quantization are part of the current stage.

The older `R_AddDynamicLights_C` reference truncates `localS - 16*s` separately
at every column and uses the original floating predicate. These are not
universally interchangeable. For `localS = 0.75`, `localT = 0`, radius 32 and
minimum zero on a three-sample row, the current routine adds `[8192,4096,0]`.
The older expression's truncations at `0.75,-15.25,-31.25` instead imply
`[8192,4352,256]`. This latter vector is a source-derived arithmetic example,
**not execution of the legacy function** or a general equivalence assertion.
The host fixture executes the actual current function for both +0.75 and -0.75
S, retains `MAX_DLIGHTS == 32`, and includes unsigned bit-31 controls. It does
not alter or execute the old signed-bit-shift loop, or change production policy.

The selectable assembly implementations in
[asm486_lighting.s](../src/renderer/asm486_lighting.s) and
[asm486_surface_cache.s](../src/renderer/asm486_surface_cache.s) own dispatch,
projection/sample work, style accumulation and normalization under their build
selectors. The assembly projection uses explicit x87 conversion control, and
its sample interface carries quantized S and both integer/floating T. Source
inspection is not equivalence evidence. The existing
[BENCH486 harness](../src/tests/bench486/bench486_harness.c) and
[lightstyle controls](../src/tests/bench486/bench486_lightcontrol.h) contain
separate C/assembly comparisons. LM1 neither executes nor replaces those DOS
gates. The new host build disables all ASM, BENCH, PROFILE and QUAKE2 selectors.

## Reproducible host acceptance

Run [test-native-lightmap-contract.py](../tools/test-native-lightmap-contract.py)
with the same host-GCC discovery as other source-extracted tests:

```powershell
python tools/test-native-lightmap-contract.py
# If GCC is not discovered from PATH or WinGet:
python tools/test-native-lightmap-contract.py --host-compiler C:/path/to/mingw64/bin/gcc.exe
```

The compiler-dependent host gate is registered in
[run-tests.ps1](../tools/run-tests.ps1), and therefore skipped by `-HostOnly`
along with other compiler-dependent tests. It extracts six actual C functions,
their original leaf types/constants and relevant persistent globals. Only
`model_t`, `cl` and `r_refdef` owners are minimal modeled aggregates; guarded
host backing surrounds the actual-sized blocklights array. No engine function
is stubbed or replaced. Host pointer layouts are not DJGPP ABI evidence.

Acceptance requires:

- 221 dispatcher cases: one to four style planes, first-slot termination,
  zero weights, null samples, static/current frame branches, LUT key changes,
  fullbright/no world lightdata, dynamic thresholds, plane distance, negative
  texture minima/translations, empty/no-intersection/multiple lights and bit 31.
- 85 raw/helper/fused/normalize checks with independently computed integer
  expectations, sizes covering short loops/tails and the 17 by 17 ordinary
  maximum; values around the inverse/clamp boundary and on either side of zero
  in the signed intermediate. Raw-plus-normalize and fused results both match
  the independent oracle.
- 12 animation steps using an absolute-time oracle, including negative times,
  rewinds, long jumps, same-length edits, changed lengths and empty maps.
- Two current dynamic fractional witnesses and two drawsurf weight-ownership
  checks. All output checks include active-span/tail guards; dispatcher cases
  additionally verify sample bytes, planes, texinfo, surfaces, drawsurf and
  dynamic-light inputs remain unchanged. Total: **322 oracle/guard checks**.
- Four generated-only mutants fail with exit status 1 and the specific
  `lightmap oracle mismatch` invariant: lost normalization inversion, incorrect
  plane stride, inclusive dynamic threshold and missing ambient cache key.
  A compiler failure, timeout, crash or unrelated failure cannot pass a mutant.

Inputs are valid bounded model data and exact binary fractional geometry; this
is not malformed-BSP validation. There is no fixture for signed overflow,
out-of-bounds sample planes, excessive extents or unrepresentable float-to-int
conversions. It makes no safety guarantee for those unchecked production inputs.

Each local receipt is generated into ignored `out/native-lightmap-contract-*`.
Each report binds all twelve source/header inputs, each extracted function, the
Python runner, compiler, generated C and executable by SHA-256 and records
command flags and per-mutant results. The unmodified C declaration `all_lit` is
only used inside an ASM branch; its existing host unused-variable warning is
retained in compile logs with `-Wno-error=unused-variable`. The host uses `-O2`
and `-fno-inline` to avoid expanding the large test driver; no target optimization
or throughput claim follows.

## Recorded host result

The final local run at this baseline passed all 322 checks and rejected all four
mutants at their expected case names with exit status 1. Receipt:
`out/native-lightmap-contract-94f051c9/report.json`.

| Bound item | SHA-256 |
| --- | --- |
| `src/renderer/r_surf.c` | `7da83b8e7c7ecea3fd833a874bfaba3d52b8208f8809f9d5cb03bc406f046a95` |
| `src/renderer/r_light.c` | `e1f6f20fb2e5fe405edd797e5dfd45d7e6bfdb8b8ae7dc59d70ffb30f6942b58` |
| Python runner | `06c8abf8ccb47b7a5300b69e9b94baee5640f520daf245f9c0b2fbe0860f7289` |
| Generated current C fixture | `32f18686ce75881ed2877f035023dae1151eeba82576de1a875155ad5bcd6111` |
| Host GCC executable | `abdc94dc3c2ec31cccf720a086ee20276d4c840972e454921352143b49ee72f4` |

The compiler was Windows MinGW GCC 12.2.0; it was supplied explicitly from the
local tool cache because it was not discoverable in this shell's PATH. Runner
PowerShell syntax passed. The documentation structure checker reported no
finding for this document; its 26 existing worktree findings comprise 25 missing
sibling-workspace links and the pre-existing unindexed October 25 ledger file.
Those unrelated findings are not represented as a passing whole-documents gate.

Canonical integration repeats all 322 checks and four specific mutant
rejections. Its receipt is `out/native-lightmap-contract-_bmrsc_6/report.json`,
SHA-256 `5dd73b42281412cd82f3685fe3c03bcfbca09e16b46cd099b396274a062c57e9`.
The source files have different raw newline identities in the canonical checkout:
`r_surf.c` is `7dc49f13aa4a2df2311aa8d968746d431ce1f76ab52430648c87f75ce5efd3cb`
and `r_light.c` is `845ea7b1e04763627952369a5ba9fa03c1f647de0abe76d4ef3c8615af9bdc7b`.
The runner and generated current fixture match the table above. The receipt
binds all actual canonical inputs; the isolated result is not relabeled as a
canonical run. The updated host runner parses successfully and retains I2's
separate actual-target-header gate.

## Future reuse limits and next work

- [x] LM1: characterize actual existing CPU inputs, accumulation, animation,
  normalization, dispatch/cache gates and quantization; register the host gate.
- [x] LM2: execute the existing C stage with actual DOS engine types, 3864 checks
  across twelve x87 settings, negative-oracle control and complete i486 proof.
- [x] LM3: select the existing fused/normalize/dynamic-sample ASM leaves through
  C orchestration; repeat the 3864-check DOS matrix and strict image proofs.
  [Scope, flag semantics and acceptance](native-lightmap-dos.md#lm3-selected-assembly-leaves).
- [x] LM4: direct C/ASM call contract: 888 calls and 108 exact negative-control
  invocations per image across twelve x87 settings, with complete i486 proofs.
  [Checked registers/stack/DF/CW/TOP and limits](native-lightmap-abi.md).
- [ ] Design an explicit raw-energy output adapter with bounded per-surface
  inputs and ownership, preserving current software and selected assembly
  bindings. Reusing global `r_drawsurf`/`blocklights` directly is insufficient.
- [ ] Choose and validate a GPU intensity/texture representation, saturation,
  borders/UVs and palette/colormap fidelity. This document deliberately defines
  none of those policies and does not claim software color reproduction from
  a linear intensity alone.
- [ ] Implement independent native invalidation/resource/upload ownership and
  verify target CPU arithmetic, x87 behavior, ABI and selected C/ASM boundaries.
- [ ] Validate rendering in DOSBox-X with explicit native-path evidence, then
  separately on physical DOS/3dfx hardware when available; compare demo1,
  demo2 and demo3 images, gameplay/frame timing and measured CPU/GPU costs.

No DOS executable, DOSBox-X session, GPU submission, hardware image, performance
result or physical-hardware acceptance is produced by LM1. No such evidence is
inferred from a Windows-host C pass.

The subsequent [LM2 DOS C observer](native-lightmap-dos.md) executes those six
current C functions with actual target engine types and all twelve x87 settings.
Its evidence is separate from LM1's modeled-host record. LM3 subsequently
qualifies three selected ASM leaves. Other ASM paths, the raw adapter, GPU
intensity/upload and complete lighting integration remain open.

The separate [native fullbright texel path](native-fullbright.md) restores the
stock 224–255 palette range with an unlit texture-mask pass. That behavior does
not close the raw-energy lightmap adapter or validate the full lightmap color
pipeline described here.
