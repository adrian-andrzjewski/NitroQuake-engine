# Bounded brush-face topology preparation

Date: 2026-11-20. Roadmap prerequisite **B1**. This is CPU topology preparation
for a future native world renderer, not world/PVS integration or GPU acceptance.

## Engine input and interface

The inspected [model structures](../src/model.h) store each brush edge as two
unsigned-short vertex indices followed by `cachededgeoffset`. A surface selects
`firstedge`/`numedges` in the model's signed `surfedges` table. The
[`CalcSurfaceExtents` orientation](../src/assets/model.c) reads endpoint zero
for a nonnegative reference and endpoint one for a negative reference. The
loader uses a signed-short disk face-edge count. No model or assembly-visible
structure changes are needed for this prerequisite.

The owned [interface](../src/renderer/native/nq_bsp.h) exposes one operation,
`NQ_BSP_FaceTriangles`, over a borrowed table descriptor. Its explicit edge
record stride permits a caller to pass the existing `medge_t` storage without
copying endpoints, reinterpreting an incompatible struct, reading cache fields
or duplicating every edge in another map allocation. Endpoints are native
`uint16_t` values, not disk byte order; the signed references are native
`int32_t`. This is not a BSP parser or a BSP2/wide-index adapter.

The current native and diagnostic translation units share freestanding flags.
On this DJGPP toolchain the freestanding `int32_t` is GCC's signed `int`, whereas
the hosted C library header selects signed `long`. Both are 32 bits but are not
interchangeable C types. A future hosted engine adapter must preserve compatible
header/translation-unit type definitions before borrowing the engine's `int *`
surfedges. Width checks or pointer casts alone do not establish that contract.
No engine build flags or unrelated native types are changed for B1/B2.

The caller supplies one planar convex face with 3..32767 edges and 3..65536
addressable vertices. On success the result contains `count-2` index triples
`(v0, vi, vi+1)`, retaining the original global indices and winding. Each triple
is six bytes on the qualified host/target interface. The caller determines
plane-side flags, material, visibility, actual coordinates and attributes;
this helper does not reverse indices or change camera/depth policy.

## Validation, memory and failure behavior

Before touching scratch or output, the operation checks the descriptor, counts,
face range, arithmetic overflow, aligned/nonwrapping spans, capacity and every
writable/input overlap. The complete borrowed edge extent is
`edge_count*edge_stride`, including the final cached offset and padding, even
though reads consume only each record's first four endpoint bytes. Source
arrays can overlap one another because both are read-only. The descriptor and
source spans cannot overlap any writable span; triangle output, written count
and workspace are mutually disjoint.

Topology preflight rejects `INT32_MIN`, an out-of-range signed edge reference,
either endpoint outside the supplied vertex count, a zero-length edge,
discontinuous edges, failure to close, or a repeated vertex index. A closed
walk revisiting an earlier vertex is rejected. These checks do **not** prove
geometric convexity, planarity or absence of crossing edges with distinct
indices. Legitimate collinear vertices are retained; distinct indices at the
same position remain a later geometry/degeneracy concern.

The reusable caller-owned bitset workspace is at most 8192 bytes, allocated once
per map-preparation worker. It is not a per-face allocation, stack object or
render-time callback. Only `ceil(vertex_count/32)` words are cleared. Work is
bounded by that clear and two linear face walks; there is no quadratic duplicate
search, heap call, floating-point/x87 operation, GPU IO or hidden global state.
Triangle storage is caller-owned and requires six bytes per emitted triangle.
Capacity is a logical limit, not a complete backing-span declaration. Checked
output overlap covers the required `count-2` prefix; the caller must keep scratch
and the written count outside any additional output backing/tail it expects to
preserve. A logical capacity of `UINT32_MAX` remains valid when that prefix fits.

Every failure leaves triangle output and the written count unchanged. Capacity
beyond the successful prefix is untouched. Workspace contents are unspecified
after valid-storage topology processing, including failure, and require no
initialization before reuse. Full-span/overlap/capacity failures do not modify
scratch. Inputs must remain stable and backed by valid declared storage; this
API cannot prove that a caller's pointer actually owns its claimed allocation.

## Qualification

`tools/tests/native/bsp.c` supplies actual-shaped `medge_t` records with nonzero
cache sentinels and independently constructed oriented rings. It checks mixed
signed references, rotated and reversed boundaries, positive edge zero, a
32767-edge face, compact records, vertex index 65535, original winding and
index triples. An independent directed-boundary cancellation oracle checks
that internal fan diagonals cancel to precisely the supplied perimeter. The
collinear-midpoint fixture retains its original indices. Inputs, caches, output
tails and unused workspace words have preservation checks.

The fixture accepts 2044 cases and checks 80 atomic failures, including bad
counts/references, truncated logical tables, discontinuous/open/repeated rings,
misalignment, arithmetic/address wrapping, short capacity and overlapping
descriptor/source/scratch/count/output spans. The final-record cache aliases
are checked separately for all three writable spans. A giant-stride single
record tests the complete extent before any endpoint is read.

The frozen-input final run passes all 18 host suites and source-bound strict
i486 qualification: eight project objects, 34 exports, 6581 instructions,
zero instruction exemptions and no unresolved direct dependencies. All seven
preexisting object hashes exactly match the prior qualified library at
`out/native-core-qgs1fkxl/dos/native-build-manifest.json` in the canonical
engine checkout. No public software source/profile or preexisting native
production file changed. Five input, 13 native-ownership and six renderer-
ownership controls also pass. Source-layout validation passes with 191 production
units, 109 BENCH fixtures and 402 mapped files. All 20 library input identities
and 18 fixture source hashes were rechecked against the completed receipts.

Local evidence in the isolated engine worktree:

| Artifact | SHA-256 |
| --- | --- |
| `out/native-core-uuuev0s4/native-core-report.json` | `16a440f657a74fbef147fc4b08f51bf0381ec42bcfb67db637f9380d53c3e5a8` |
| `out/native-core-uuuev0s4/dos/native-build-manifest.json` | `06d79d61266a2ff7f96ab64d3028cbaf4f1676c0427c1c528b91de5c543c316e` |
| Qualified library | `1a2bbd7eb9a14df19e2bc7e99e2f0532e65bea9dbe8faca06a71427628d3caa3` |
| New `nq_bsp.obj` | `b666851011fd3ba30f603c2a0ec9591d7b943e13a1d44b88ac518a08fcbb6dcf` |

Reproduce with `python tools/test-native-core.py --host-compiler <host-gcc>`
and the three `test-native-inputs.py`, `test-native-ownership.py` and
`test-renderer-ownership.py` tools. The earlier `out/native-core-hlebd8hk/` run
is superseded by the full-record span correction and is not final acceptance
evidence. Complete-image linking and runtime regressions belong to integration;
this record accepts B1's host/library prerequisite only.

All three local source links in this document resolve. The relocated-worktree
document checker reports the existing unindexed ledger plus 25 preexisting
links to missing sibling workspace paths; none is in this document. Integration
must repeat that check in the canonical repository layout.

## Canonical integration

The canonical checkout repeats all 18 host suites in
`out/native-core-a0d89qsg/native-core-report.json`, SHA-256
`2555e465f97f87a8521a262384cf9f8b35f94dc29f7b999a90bd45ed5efd8a2d`.
Its library manifest SHA-256 is
`5b6a3a3d682746928c6fcb206df6b68a108dfac23c14d6eeb4fe529e116d895a`.
The library and all seven previous object identities remain exactly the same
as the isolated qualification above. Ten old input files and fourteen fixtures
had different LF/CRLF checkout bytes; normalized content agrees, but the
canonical rerun supplies the actual integrated raw-hash binding instead of
equating those receipts.

The updated complete diagnostic at `out/parallel-bsp-b1/build/NQCTRL.EXE`, SHA-256
`8d34179a1222250b06e64e18c330787a3f04b0e5d936ae2cb1b2c6e3d61bcc9a`,
passes 42124 relocated instructions, 645 startup rows and 9207 provider
instructions with zero exemptions. All 23 recorded build inputs match the
integrated checkout. This unchanged v21 protocol links B1 without calling it.

Fresh headless pinned DOSBox-X runs pass 20 untextured GPU camera scenes in
five native control lifetimes and the no-card control, with the earlier exact
color/depth hashes and x87 results. No software fallback or game assets were
staged. The before/after source inventories retain both software profile arrays
and every preexisting production source hash. No shipping software image or
new performance/physical result is claimed.

Workspace aggregate `out/3dfx-parallel-20261120/b1-acceptance.json`, SHA-256
`4d6f26aeef42e6b3c2ba4a52b970193ccd2dc742a4b0c0b425db578c5788a708`,
binds the canonical host/library/image receipts, verifies unchanged old objects
and source sets, and revalidates both emulator outputs with the integrated
proof-checking launcher. **B1 is not executed under DOS by these runs.**

## B2 DOS producer and numeric contract

The v22 diagnostic adds `--bsp-prep`, `MODE=BSP_PREP`, `RENDERING=NONE` and the
`cpu-bsp-topology-preparation` manifest capability. It reuses the existing five
PCI/DPMI/control initialization, drain, shutdown and parked-mapping lifetimes.
The BSP helper path calls no mode setup, TMU operation, GPU raster or LFB read.
Control initialization/shutdown still performs its normal device MMIO; the
helper-only marker does not assert an entirely IO-free DOS process.

Each lifetime writes `NQBS0.BIN` through `NQBS4.BIN`. The payload is byte-identical
across lifetimes and contains no process pointers or map assets:

1. Eight ASCII bytes `NQBS0001`.
2. Nine little-endian uint32 words: record count 68, accepted 35, rejected 33,
   emitted triangles 33754, topology size 24, native edge size 8, triangle size 6,
   scratch size 8192 and pointer size 4. The producer also checks native uint16/
   uint32 widths and the cache field's offset four before writing anything.
3. For each record, eight uint32 words: ID, requested face count, rotation,
   reverse flag, record stride, actual result, observed global written count and
   captured triangle count. Packed uint16 index triples follow immediately.

Accepted IDs 0..31 cross edge counts `3,4,5,8,17,33,65,127`, rotations zero and
`count/2`, and forward/reverse order. Boundary index `j` maps to
`(65535 - 40503*j) modulo 65536`; opposite endpoint storage and signed references
alternate by edge/rotation. The independent host oracle can construct that
logical ring directly, without decoding production edge records. ID32 is a
compact-stride-four quad, ID33 uses forward edge zero in a five-ring, and ID34
is the 32767-edge maximum at rotation 17009 in reverse order.

IDs 35..54 contain one short-capacity and 19 invalid-input cases: face/table
bounds, signed reference extremes, out-of-range edges/endpoints, discontinuity,
zero-length/open/repeated rings, null pointers, invalid strides and wrapping
complete records. IDs 55..67 cover thirteen aliases involving descriptor, source
tables, workspace, count and output, including the final record's cache for
all three writable spans. Alias buffers have valid backing for their complete
declared extents. The actual count destination is byte-snapshotted to avoid
type-punning an aliased descriptor or source field.

The target checks input/cache/descriptor preservation, output prefix/tail
canaries and the actual count destination before recording a case. Every
rejection captures five untouched `0xa7a7` triples and global count
`0xabcdef12`. A successful record captures all actual output triples. Total
payload is 205734 bytes; the independently specified expected SHA-256 is
`915717c4c15c6abb8a42c04ec4621b952fc56516bc9054e170ae702fe2935c38`.
That is an oracle identity, not a claim of a completed DOS capture.

For each lifetime, twelve control-word settings combine PC0/2/3 with RC0..3.
Each setting exercises six calls: accepted face, invalid signed reference,
short capacity and final-cache aliases for output/count/workspace. The control
word is sampled immediately after every helper call and must equal the selected
word. The wrapper checks the complete numeric stream under its incoming word
and restores that word on exit. This is 60 settings and 360 additional calls,
plus 340 stream calls across five lifetimes. It checks control-word preservation,
not arbitrary x87 register/exception-state preservation or a game render scope.

Original diagnostic modes retain their previous branches and payloads; their
protocol version becomes 22. No checkpoint file or additional game/runtime
dependency is introduced. Target qualification and actual DOS evidence are
recorded separately below. B2's canonical acceptance includes real captures,
an independent host oracle, no-card control and native regressions; it does
not accept world integration.

### B2 isolated producer qualification

The frozen producer passes complete target qualification in the isolated
`parallel-3dfx-bsp-dos` engine worktree: ten exact project objects, 140 exact
runtime inputs, 43002 relocated instructions, 645 startup rows and 9207 provider
instructions, all with zero exemptions. All 23 raw source/build input hashes
match that worktree's completed manifest. This qualifies the new diagnostic
image, not execution of the BSP fixtures under DOS.
The five input and 13 native-ownership controls pass. The relocated-worktree
document check retains 26 existing sibling-link/ledger findings and none in
this document; canonical integration must repeat it in its normal layout.

| Isolated producer artifact | SHA-256 |
| --- | --- |
| `out/native-diagnostic-1c419a20/build/NQCTRL.EXE` | `9b8732c981da89262eafb3b05a45baf80da9004a954e7df458243270fc2446e1` |
| `out/native-diagnostic-1c419a20/build/native-diagnostic-manifest.json` | `5e30a1320a6a2a5724b5c3b5e1fa3cbddf3d70cd6442bd77d7585efa81efc9b6` |
| Linked proof | `16ef88533a73e751002826bc8d1a6baee143fd3a89f3b5608f259ba5bc6c284e` |

A separate private host preview extracts the actual new case producer and
calls all 68 cases. Its payload matches the independently specified 205734-byte
stream and SHA-256 above. That preview supplies the target metadata constants
explicitly; it does not execute the 32-bit layout check, DOS control lifecycle
or target x87 wrapper, and is not DOS acceptance evidence.

A normalized-text comparison against engine `341bdc2` confirms every previous
diagnostic function and the old main body are unchanged after removing only
the added BSP branch/argument, usage entry and version increment. The builder's
mode/capability arrays append the two BSP labels only. This is a source-scope
check, not runtime or performance equivalence; integrated native regressions
remain required. LF/CRLF differences between worktrees need their own canonical
raw-hash binding, as in B1, rather than equating distinct manifests.

### B2 canonical DOS acceptance

The canonical v22 image at `out/parallel-bsp-b2/build/NQCTRL.EXE`, SHA-256
`0c356b8d923b645adbc30411c7ce3b441cad5f1b7a56f95ded5ceb0385cfc7ed`,
passes the complete 43002-instruction relocated audit, 645 startup rows and
9207 provider instructions with zero exemptions. Manifest SHA-256:
`138848d0d58cff90f97a6e8b5cce2d664622b7dea904d7467aa17a84e759da85`.
All 23 raw inputs match this checkout. All eight existing native library object
hashes match the B1 image exactly; the header changes are comments only.

Fresh headless pinned DOSBox-X execution passes all five BSP lifetimes. Each
205734-byte captured stream matches the independent host oracle exactly, SHA-256
`915717c4c15c6abb8a42c04ec4621b952fc56516bc9054e170ae702fe2935c38`.
The 340 stream calls include 175 accepted faces, 165 rejected calls and 168770
captured triangles. Another 360 individually sampled calls cover all 60 x87
control-word settings. These are 700 actual target helper calls, with checked
native layouts, input/cache preservation, aliases, count/output snapshots and
unchanged tails. This is CPU execution under DOSBox-X, not hardware rendering.

The same exact image passes 20 native untextured GPU camera scenes with the
previous color/depth hashes, the legacy 10240-request arena mode with all five
unchanged `d9858066...` captures, and the BSP no-card control before any lifetime
or helper work. Forty launcher and 40 distribution-policy tests pass. No game
content, software fallback or vendor Glide runtime is staged.

Workspace aggregate `out/3dfx-parallel-20261120/b2-acceptance.json`, SHA-256
`5d5c10a529bbc62e31ecdd55827b6c8db35a6adb53c521dd32299f4a6d71b806`,
binds all four run receipts to the current image/launcher and reruns independent
validation. It also verifies the unchanged eight objects and earlier camera/
arena payloads. The detailed host protocol is in workspace
`docs/3dfx/bsp-dos-qualification.md`; local outputs are not public dependencies.
B2 is complete within this CPU diagnostic scope. No physical hardware, full
x87 register/status preservation, BSP map cache, textured scene or game is accepted.

## Remaining scope

No engine caller or software profile is changed. B1 does not construct a whole
map cache, allocate from the hunk, manage generations, gather PVS/entities,
subdivide turbulent surfaces, interpolate UV/lightmap attributes, upload a
texture or submit a triangle to a device. Those remain separate roadmap items.
An eventual engine adapter must validate signed surface counts before forming
this view, bound whole-map storage and release metadata before model/hunk reuse.

B2 now supplies direct DOS execution beyond B1's host/library qualification.
The original v21 link-only regression did not establish that result. Native
textures still require the reviewed TMU startup/recovery contract, and physical
compatibility still requires documented original-board testing. No physical
hardware is available for this work.
