# Engine brush topology borrowing boundary

Date: 2026-11-20. **B3** is the checked engine-to-topology adapter following
[B1/B2](native-bsp-topology.md) and [I2](native-engine-header-contract.md).
It is not map caching, visibility, geometry validation or a world renderer.

## Ownership and interface

[R_NativeBSP_FaceView](../src/renderer/r_native_bsp.c) is an engine-layer module
outside the device library. Its [header](../src/renderer/r_native_bsp.h) uses
the actual engine model/surface/edge types and preserves the qualified
freestanding reference-type contract. No structures, assembly offsets,
software source selection, runtime dispatch or native-library export change.
The result holds the generic topology descriptor plus the face's first/count;
it borrows the original tables without allocation, endpoint copies or casts
between incompatible reference types. Compile-time checks verify type/record
compatibility rather than just matching integer widths. B3 changed no engine
structure layout, assembly offsets, software source selection or runtime
dispatch. B5 adds two helpers to the experimental native-library manifest;
neither enters a public software profile.

The surface index is global within `model.surfaces`, and must lie inside
`firstmodelsurface .. firstmodelsurface+nummodelsurfaces`. This supports inline
brush models sharing the world's arrays without accidentally selecting a
surface from another submodel. The adapter checks signed positive table counts,
the 16-bit vertex domain, subtraction-based submodel/face bounds, byte-size
overflow, alignment and complete nonwrapping table spans before indexing.

The output cannot overlap the model or any declared surface, vertex, edge or
surfedge table, including the final cache/padding bytes. Every rejection leaves
all inputs and output unchanged. Other engine allocations are not inspected;
the caller keeps output disjoint from those too. Input arrays may overlap one
another because the operation only reads them. Declared backing and stability
remain caller obligations: these checks cannot prove allocation ownership or
repair a corrupt loader.

The consumer then calls `NQ_BSP_FaceTriangles`, which separately validates the
oriented references, closure, uniqueness and triangle-output/workspace spans.
A successfully formed view is not accepted topology, planar/convex geometry or
visibility. It chooses no plane-side reversal, special-surface or material
policy. No positions or attributes are transformed. Borrowed views expire at
model/hunk reuse; no persistent cache or generation hook is added. Work is
constant per view, with no floating-point operation, heap, IO or large scratch.

## Qualification and remaining scope

**Build-selection correction:** B3's host/object test did not run the shipping
builder. Recursive discovery selected the new engine C module and the existing
83-file guard rejected the software build. The software-selection assertion in
the original B3/B4 record below is superseded by
[I1c's explicit ownership and actual build qualification](native-engine-source-ownership.md).
The original CPU/native diagnostic receipts retain their original scope.

`python tools/test-native-brush.py --host-compiler <host-gcc>` compiles the actual
module, actual engine headers, production topology helper and an independent
[consumer fixture](../tools/tests/native/brush.c). The normal compiler-dependent
host runner registers it. The 71 checks cover mixed signed edges, rotations and
reversal, independent fan indices/tails, global/submodel selection, maximum
face/vertex counts, invalid signed counts/ranges, wrapping/misaligned/null
tables, output aliases including final records, input/cache preservation and
separate downstream topology rejection. No copied engine layouts are used.

The same runner compiles the production adapter with the configured strict
i486/freestanding flags, reassembles source-bound code/data boundaries and runs
the existing object audit. It requires one declared export and no unresolved
runtime dependencies. The local report binds source, runner, fixture, both
compilers, actual compiler-traced headers, flags, object and proof/audit hashes.
This is object qualification, not linking or execution of a DOS image.

The canonical B3 receipt is `out/native-brush-rs78jgls/report.json`, SHA-256
`266a84830fc024d184036677dc1f365821edae74df165aa09a55a375fb34afb4`.
All 71 checks pass. The target adapter has 195 audited i386 instructions and
zero exemptions, one export and no unresolved dependencies; its object SHA-256
is `cae8440d659cff4d321fe81bcb9071e543a1dce2c2e4fab63be869da78f6616d`.
The report hashes all 40 compiler-traced host/target headers. Six renderer-
ownership, 13 native-ownership controls, all seven I2 cases, source layout and
runner parsing pass. The document checker retains only the pre-existing
unindexed October 25 ledger finding. Software profiles/build arrays and every
pre-existing production source remain unchanged; B3 is not linked into either
public software product. No new shipping-image/runtime/performance claim is
made from that source-selection boundary.

- [x] B3: checked engine view, actual host consumer, strict object and controls.
- [x] B4: actual DOS consumer and complete-image/native regression acceptance.

B4 must consume this actual adapter under DOS, qualify its entire
linked image and retain native GPU/no-card regressions. Neither item accepts
TMU initialization, textures, PVS/entity collection, persistent map resources,
game camera policy, physical compatibility or demo performance.

## B5 textured-face preparation bridge (2026-11-21)

**B5 is a qualified CPU producer increment, not a native world renderer.** It
connects an actual Quake `model_t` face to the existing clip/project and
perspective-textured-triangle vertex contract. It does not connect that
producer to `R_RenderView_`, select visible surfaces, upload a texture or issue
a GPU triangle.

`NQ_BSP_WorkspaceInit` prepares the reusable 12,292-byte topology workspace
once. `NQ_BSP_FaceVisit` validates the complete signed-surfedge ring, then
synchronously visits its oriented fan without allocating an output array. It
tracks only the bitset words touched by that face and clears those words on
success or rejection. The caller must keep this workspace initialized and
exclusive to the active visit.

`R_NativeBSP_VisitTexturedFace` uses the actual Quake surface, vertex, edge,
surfedge, texinfo and texture-pointer tables. It rejects special sky/sprite/
turbulent/tiled/background surfaces; accepts only listed power-of-two textures
up to 256x256 and aspect ratio 8:1; subtracts Quake `texturemins`; normalizes
texture vectors to SST's 0..255 repeat domain; transforms into camera space;
clips/projects; and synchronously reports signed S/W and T/W, reciprocal W and
linearly mapped Z through a caller sink. Animated textures must be resolved by
the caller and passed explicitly. The camera axes, projection/depth policy and
x87 precision/rounding mode are caller inputs.

The visitor owns no engine pointers after return. Its model data must stay live
for the full call; its callback cannot retain borrowed pointers or trigger a
map/hunk reload. A later callback failure can follow earlier accepted triangles,
so the producer cannot roll back GPU writes. No lightmaps, fullbrights, alpha,
surface visibility or entity sorting are handled. The 486 cost of transforming,
clipping and converting every face has not been benchmarked.

The host fixture checks 78 actual-engine cases, including fixed camera/screen,
UV/W/depth values, a resolved animation texture, near-plane clipping, fully
clipped geometry, unsupported materials, malformed topology and non-mutating
rejections. The checked-in DOS diagnostic includes this same fixture and runs it
once per BSP lifetime at x87 precision-control 3 (64-bit) and round-to-nearest,
then restores the incoming control word. The separate topology sweep retains
its twelve PC/RC control-word combinations. These are control-word checks, not a
complete x87 register/status preservation claim.

The protocol-v26 executable passes full linked i486 proofs and five
DOSBox-X/Voodoo1-emulation BSP lifetimes. Each lifetime reports
`BSP_ENGINE=PASS CHECKS=78`; its `NQBS0002` stream independently records the
12,292-byte workspace layout and still passes the host byte oracle. This
validates the CPU face producer inside the DOS diagnostic. The stream does not
serialize textured vertices, and the run performs no GPU texture writes or
triangle submission. No live Quake map or game frame was rendered. The exact
build and run receipts are in [the B5 workspace qualification](../../docs/3dfx/brush-bridge-dos-qualification.md#b5-textured-face-preparation-2026-11-21).

## B6 engine mip-texture preparation (2026-11-21)

[`R_NativeTexturePrepare`](../src/renderer/r_native_texture.c) is a checked
CPU bridge from an actual loaded Quake `texture_t` allocation to the owned
canonical mip payload. It requires the exact backing extent and the loader's
four contiguous indexed mip offsets. Dimensions must satisfy the engine's
16-pixel alignment and the native converter's power-of-two, 256-pixel maximum,
and 8:1 aspect limit. Opaque textures become RGB565; names beginning with
`{` use palette index 255 for ARGB1555 coverage. The caller supplies the base
palette, workspace and output storage. Animated-frame selection remains with
the caller.

The conversion does not apply player translation, lightmaps, fullbright,
palette shifts or gamma. It creates host bytes only: the output is not a TMU
layout/address, no upload or residency occurs, and no texture cache hook or
map-lifetime owner was added. The texture must be the complete stable
allocation produced by the Quake loader; the explicit byte count lets the
bridge reject a truncated or mismatched allocation before reading mip data.

The [shared actual-engine fixture](../tools/tests/native/engine-texture.c)
adds 23 checks to the existing 78 face-preparation checks. Independent expected
RGB565/ARGB1555 values cover all mip starts/ends, transparency, malformed
offsets, short storage/output, unsupported shape and overlap rejection with an
unchanged output buffer. Host validation compiles the real `model.h`, runs all
101 checks and audits both engine bridge objects against i486 with no
exemptions. The version-27 DOS diagnostic repeats both fixtures in five
DOSBox-X lifetimes; the existing topology captures remain byte-identical.

This is input conversion evidence, not GPU texture sampling or live map
coverage. The DOS diagnostic reports `nativeRendering=not-implemented`, and
there is still no normal engine frame hook, texture allocation/residency,
lightmap processing, PVS traversal or GPU textured face. See the [B6 workspace
qualification](../../docs/3dfx/brush-bridge-dos-qualification.md#b6-engine-mip-texture-preparation-2026-11-21).

## B4 DOS execution

Protocol 23 `NQCTRL.EXE --bsp-prep` includes the same B3 consumer fixture
verbatim, with its host `main` excluded. Each of five normal PCI/DPMI/control
lifetimes calls the actual engine bridge 71 times and checks its views,
rejections, readonly inputs and topology consumers. `BSP_ENGINE=PASS CHECKS=71`
is required once inside each lifetime. Failures use the existing nonzero exit
and control/mapping cleanup path. Other diagnostic branches and numeric streams
are unchanged apart from the protocol version. No-card exits before these calls.

The builder explicitly links `r_native_bsp.c` as an engine bridge, without
changing the device-library manifest or either public software source set.
Actual compiler include tracing binds the engine header chain and included
fixture, rather than maintaining copied model layouts or assuming their types.
The manifest records 36 project/build input hashes and 35 compiler-traced
include identities. Trace collection adds no code to the executable.

The canonical image at `out/brush-b4/build/NQCTRL.EXE` is SHA-256
`09b5279faa71f9e5ebab2928e72f607efa2589b7283ddaa5984edf7c1c40e2a8`;
its manifest SHA-256 is
`4007e61d98652de3d7477ec2506e845688e2804602389a28c98ca1d95c149929`.
Eleven project and 140 runtime objects pass complete qualification: 45069
relocated instructions, 645 startup rows and 9207 provider instructions, with
zero exemptions. All nine previous library/transport objects match B2 exactly;
the bridge object matches B3's hash above. All recorded input bytes match the
reviewed checkout. No new compiler flag is applied to the software products.

Fresh headless DOSBox-X runs pass all 355 bridge checks, the unchanged B2
700-helper-call/60-control-word qualification and five exact independent
205734-byte topology streams. The bridge fixture adds 65 topology-consumer
calls, beyond those original 700. Bridge memory checks are target assertions;
the host does not claim to inspect unrecorded DOS memory. B2's captured bytes
remain independently checked by the host oracle.

The same exact image passes 20 untextured native GPU camera scenes with unchanged
color/depth captures and a BSP no-card control with no bridge/capture work.
There are no game assets, software fallback or host Glide wrappers in these
staged runs. Forty-eight launcher/40 distribution tests and the 13 ownership
controls pass. Historical v22 BSP receipts still validate and explicitly record
zero engine-bridge checks; v23 requires the additional checks and rejects
missing, duplicated, displaced or inconsistent markers.

Workspace `out/3dfx-brush-b4/acceptance.json`, SHA-256
`7b4458d0c4b15ce21b4d2ac932c563de7f350846c6c11d606308688ff659b10f`,
binds every raw input, image, manifest, old object and fresh runtime receipt.
It revalidates all three runs and checks unchanged earlier diagnostic code and
launcher bodies except the added version admission/BSP checks. This accepts
CPU engine-bridge execution and existing native GPU regression under emulation;
it does not accept a textured renderer, physical board, scanout or performance.

## B7 Glide Z-depth implementation (2026-11-21)

The previous bridge mapped depth linearly with camera-space distance. Glide 2.4
uses Z input linear in `1/z`, and permits any linear function of `1/z` in either
direction. Its public `GrVertex.ooz` comment and original `test05.c` use
`65535/Z`. The `test05.c` sample clears to `GR_ZDEPTHVALUE_FARTHEST` and selects
strict `GR_CMP_GREATER`. The engine bridge now normalizes reciprocal depth over
its selected near/far interval:

```text
depth = round(65535 * (1/z - 1/far) / (1/near - 1/far))
```

This affine mapping places the near plane at `0xffff` and the far plane at zero.
The producer precomputes scale and offset once per face, then uses multiply/add
per vertex. It accepts only depth roundoff smaller than half a code at either
clip endpoint and clamps that roundoff to the endpoint value. The first DOS x87
run exposed a negative sub-code at the exact far endpoint because the clipped
reciprocal was stored to double precision while the bound remained in extended
precision; the bounded endpoint clamp fixed it, and the exact near/far checks now
pass on the emulated 486/387. The producer does not set depth state; its caller
must clear to zero and choose a greater-depth comparison. `GEQUAL` passes exact
far-plane fragments, while strict `GREATER` matches the vendor sample's tie
policy but rejects a value equal to the clear. That scene policy remains for the
future frame consumer.

The host bridge fixture reports 102 checks (79 face preparation, 23 mip
conversion). Protocol v32 runs the same 79 face and 23 texture checks in each of
five DOSBox-X 486/387 lifetimes, alongside twelve x87 control-word environments.
The strict image proof covers 57,515 relocated instructions, 645 startup rows
and 9,207 DPMI-provider instructions with zero above-i486 instructions or
exemptions. The five topology captures remain unchanged. These results validate
the CPU producer, not a GPU-submitted world face, integrated Quake frame,
physical board, scanout or performance.

Primary source locations: [Glide Reference Manual 2.4, `grBufferClear`, p. 19](https://www.bitsavers.org/components/3dfx/Glide_Reference_Manual_2.4_199707.pdf);
[Glide 2.4 `GrVertex.ooz`](https://sources.debian.org/src/glide/2002.04.10ds1-12/glide2x/h3/glide/src/glide.h/#L2338);
[Glide 2.4 `test05.c`, depth mode and reciprocal values](https://sources.debian.org/src/glide/2002.04.10ds1-12/glide2x/h3/glide/tests/test05.c/#L334).

Reproduction: host report `quake/out/native-brush-0xw9w1fq/report.json`, SHA-256
`347e417ac4e526d1c3c7fcf2b63ab0989061744006d57091a2e9190c4dfe54eb`; protocol-v32
image `quake/out/native-bsp-v32c-20261121/NQCTRL.EXE`, SHA-256
`9a221bb719810bf2519d198c369753e461888e26c322ffc94936c71c9e8331b9`; emulator
receipt `out/native-bsp-v32c-20261121/verification.json`, SHA-256
`6209a9e9369aecd42087884e5bb7ddf53a58907355168caa773184cfce39ae91`. The
no-card control passes in `out/native-bsp-v32c-nocard-20261121`.
