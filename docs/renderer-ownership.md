# Renderer ownership before engine integration

The read-only [inventory tool](../tools/renderer-ownership.py) records current
source ownership and lexical integration sites. It changes no engine, assembly
binding or build selection. Run from the engine checkout:

```powershell
python tools/test-renderer-ownership.py
python tools/renderer-ownership.py
```

The default creates a new ignored `out/renderer-ownership-*/inventory.json`.
`--output <new-json-file>` selects a new report; an existing file is not
overwritten. Public profile resolution uses the supported builder's
`-DumpFlags` inspection, not a second implementation of selector arithmetic.
No compiler, game data, device or emulator is needed.

## Accepted inventory scope

I1a is complete for the current lexical/build inventory. Evidence:
`out/renderer-ownership-jn5q6wim/inventory.json`. Six synthetic controls pass:
comments/literals, conditional aliases, assembly decoration/labels and `_vid`
base references, included C ownership, native/software separation, ambiguous
sources and C/assembly object-name collisions. The report hashes all 470
scanned `.c`, `.h`, `.s` and `.inc` files; it records 188 C/assembly units,
4997 renderer identifier occurrences, 897 buffer/base/stride occurrences and
402 occurrences in preprocessor/assembly alias directives. These are reference
counts, not counts of calls, writes or distinct aliases.

Every selected source basename resolves to one path. The two software profiles
retain 83 C inputs (82 standalone plus included `net_comx.c`), with 98 selected
assembly files for `i486-release` or 92 for `c-reference`. Both sets have unique
object stems and contain no native-device unit. The report includes complete
selected path arrays and the separate textual include. It does not invent a
hardware-enabled engine profile.

| Current domain | C/assembly units | Meaning for later extraction |
| --- | ---: | --- |
| Native device | 6 | Five isolated library units plus DOS transport; no current software link |
| Software renderer with shared candidates | 84 | Raster/edge/cache units and mixed view, visibility, lighting and particle work; directory location alone is insufficient to classify a file as reusable |
| Software Draw | 1 | `client/draw.c` owns indexed buffer drawing; replacement must cover every Draw operation |
| Software video | 12 | VGA/VESA configuration, buffers, palettes and presentation |
| Mixed client | 30 | Screen/UI/view/particle callers and their maintained assembly paths |
| Other engine review | 54 | Host, assets, cache, math and other engine units; these remain candidates for a per-function review |
| BENCH486 fixture | 1 | Isolated harness, not selected by either public shipping profile |

References include declarations, definitions, calls, macro bodies, labels and
unselected conditional branches. `followedByParen` is only a lexical property;
it does not distinguish a call from a declaration. `aliasDirective` identifies
references within `#define`/`.set`/`.equ`/`.equiv`, including macro bodies that
call a renderer function. Assembly `_vid+offset` sites are retained as base
references. Comments and literals are masked with source line/column positions
preserved. The tool does not preprocess, expand macros/includes, resolve
function pointers, follow local pointer aliases or prove all framebuffer
writes. Its buffer vocabulary is explicit in the script. Manual/compiler
review is required before changing ownership; I1a does not close the parent
Phase 1 source-set/seam task.

## Source-backed integration contracts

P1p0 independently characterizes the current C particle traversal using
`python tools/test-particle-order.py --host-compiler <Windows-GCC>`.
The actual function, types and ramps are compiled with host draw/clock stubs;
six configurations cover profiling absent/inactive/active and the optional
zero-XY gib shortcut. Explicit state/event observations check all eight types,
draw-before-advance, exact free-list order, deferred ramp death, zero-delta and
empty/all-expired behavior, with no RNG calls. The profiling flag is fixed
within each host image; no runtime-flag-mutation, target ABI or GPU acceptance.
Receipt: `out/particle-order-uy88us3k/result.json`. The test is in the
compiler-dependent host runner. No production or public-profile code changes
in this item. Workspace `docs/3dfx/particle-presentation.md` records P1p0 and
the separate C-only extraction item P1p1. The parent engine seam remains open.

| Site | Current behavior / required boundary |
| --- | --- |
| [Host startup](../src/core/host.c#L1126) | `R_InitTextures` runs even for dedicated servers. Palette/colormap load precedes `VID_Init`, `Draw_Init`, `SCR_Init` and `R_Init`. Shared model defaults must remain available without probing a device. |
| [Host clear](../src/core/host.c#L534) | Cache flush and `Mod_ClearAll` precede the low-hunk rewind. Hardware resource release and map generation need an explicit boundary before invalidation. |
| [Model loading](../src/assets/model.c#L562) | `R_InitSky` is called while loading BSP texture data. Hardware sky preparation must not depend on software sky storage. Alias model temporary hunk data is copied to cache before a rewind; do not keep temporary pointers. |
| [Common file IO](../src/core/common.c) | `Draw_BeginDisc`/`Draw_EndDisc` are loading callbacks, not just ordinary menu drawing. |
| [Screen](../src/client/screen.c#L891) | Screenshots read indexed `vid.buffer`/stride directly. A native capture requires an actual backend readback path; VGA memory cannot represent the active Voodoo image. |
| [View](../src/client/view.c#L1146) | LCD stereo mutates buffer/stride/aspect and renders twice. It needs an explicit unsupported/qualified hardware policy; do not execute that software buffer path against a native backend. |
| [Demo controls](../src/client/cl_demo.c#L434) | A BENCH486 timedemo option clears `vid.buffer`. Benchmark code must not mistake an absent hardware CPU framebuffer for storage. |
| [Client map change](../src/client/cl_parse.c#L383) | Software warp-stack invalidation precedes `R_NewMap`; it is not the future hardware generation/release contract. |
| [Memory allocator](../src/memory/zone.c#L590) | `R_FreeTextures` is only a declaration here, not an existing release callback. Do not assume the allocator already notifies a hardware texture owner. |
| [Public assembly bindings](../src/renderer/r_publicbindingsasm.s) | Tail jumps own selected public symbols, including a register-passed BSP entry. Renaming a C function alone cannot redirect these callers safely. |
| [Menu macros](../src/client/menu.c#L164) and screen/view assembly | Draw/render calls appear in conditional macro bodies and `.inc` files as well as C functions. Both paths must participate in future seams. |

No executable behavior, layouts, particle update/RNG ordering, x87 policy,
game timing or software output changed. Device capability, TMU initialization,
future engine source sets and software parity/performance acceptance remain
separate work. Hardware engine integration still needs the missing TMU
contract and qualified textured behavior.

## P1p1: independent C particle presentation seam

`src/renderer/r_particle_walk.inc` now owns the interleaved C list walk; the
software wrapper retains projection, factors and frame bracketing. Its macro
expands to the original direct draw call, with no ABI/layout or runtime dispatch
change. Unbound presentation rejects at preprocessing. The complete original
`r_part.c` reconstructs modulo trailing horizontal whitespace, and sixteen target COFF objects match the
engine `0b6cd3e` baseline across both public profiles and benchmark/profiling/
zero-XY variants. `tools/test-particle-extraction.py` uses committed hashes,
works without Git history and is registered in the compiler-dependent runner.
The six behavioral configurations still pass. Current receipts:
`out/particle-extraction-check-wq23e1rg/result.json` and
`out/particle-order-okwucfqy/result.json`.

Both public software images pass complete i486 proof: 166444 release or
177103 reference relocated instructions, 645 startup rows and 9207 provider
instructions each, zero exemptions. Qualified outputs are
`out/local-p1p1-i486-release-final/` and
`out/local-p1p1-c-reference-final/`. Both pass DOSBox-X software start-map,
capture and normal-exit checks; decoded inspection passes. The unchanged native
GPU/CLUT diagnostic and no-card control also pass independently, with all C2
capture hashes retained. Workspace `docs/3dfx/particle-presentation.md` records
exact image, source-tree and run identities and the local acceptance aggregate.

Source-layout, header-dependency and six ownership controls pass. Refreshed
inventory: `out/renderer-ownership-gq3dgrz8/inventory.json`. Both public source
sets are unchanged. All 40 distribution controls pass; the document checker
retains its unrelated mip0 ledger finding. Assembly traversal/presentation is
unmodified. This accepts the C-only seam, with no native particle, camera/depth
policy, game-state replay, new demo performance or physical acceptance. The
whole-engine particle/shared-frame parent and the TMU gate remain open.

## I1b: explicit native library and DOS input ownership

I1b is complete. [The native manifest](../tools/native-build.json) uses schema
version 2 with four required groups: five library `sources`, four library
`headers`, one `dosSources` unit and one `dosHeaders` interface. Both current
builders require version 2; use the matching manifest and build scripts.
Only library sources enter `NQSST1.A`; the standalone diagnostic links library
and DOS sources plus its explicitly named tool entry point. The diagnostic no
longer appends a hard-coded transport source/header to a separate input list.

Both builders call the same preflight before discovering compilers or creating
build output. Every recognized native code/header file must be owned exactly
once. Paths must be canonical, relative and inside the native directory;
source/header suffixes must match their group. Object stems are unique across
library/DOS inputs and the diagnostic entry point. All eleven files have
explicit per-file origin/license evidence, including the already implemented
DOS transport. Baseline i486 flags apply to both build products. Build reports
record all four groups and input identities; the diagnostic also hashes the
shared validation implementation in `build-native.py`.

```powershell
python tools/test-native-ownership.py
python tools/test-native-inputs.py
python tools/test-native-build.py
```

Thirteen ownership tests pass, including early rejection by both builders
without tool discovery/output creation. The five admitted-reference controls
and existing forbidden-CPU/unresolved-helper compiled rejection cases pass.
Both new ownership test tools are registered in the host test runner. These
focused passes do not claim a green full runner: its document check retains
the pre-existing unindexed `2026-10-25-mip0-fully-flat-blocks-promoted.md` finding.
All seven host suites pass. The native archive, all library objects and archive
link closure are byte-identical to the T2 baseline; the actual source-bound
audit still covers 4581 instructions, five objects and 18 exports with no
unresolved direct dependency or exemption. Local library evidence:
`out/native-core-t30rv9y4/`. The refreshed lexical inventory is
`out/renderer-ownership-6deg6c1_/inventory.json`; its source counts and both
public source sets are unchanged. Source-layout checks pass (188 production
units, 109 BENCH fixtures).

The rebuilt diagnostic is `out/native-diagnostic-og19_cne/build/NQCTRL.EXE`,
SHA-256 `aca85c6bcbfb7721d5d611a4b704408bf419332c792fa0be368e10197c3fbf92`.
All seven project objects are byte-identical to T3. The EXE has twelve changed
bytes, all within the MZ header's three DJASM build-time strings; every byte
from offset 512 onward matches T3. This comparison is separate from the full
new-image proof: 139 runtime objects, 30908 relocated instructions, 645 startup
rows and 9207 provider instructions pass with zero exemptions. The exact new
EXE hash is retained; no arbitrary normalization is used for qualification.

Workspace emulated evidence: `out/3dfx-ownership/camera/`, `texture-prep/` and
`absent/`. The same newly qualified executable passes 20 native untextured GPU
camera scenes, x87 restoration, 125 CPU preparation cases, three exact payload
oracles and the no-card control. Color/depth and payload hashes remain those
recorded for T3. Seventeen launcher and 40 distribution tests pass. No game
assets or game executable were staged in these diagnostic runs. Software
engine code/flags/source selection are unchanged; no fresh software binary or
new software timing claim is made. Full engine seams and texture hardware,
demo1/2/3 and physical qualification remain open.
