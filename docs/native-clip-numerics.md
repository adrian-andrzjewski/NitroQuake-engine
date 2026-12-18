# Native clip intersection cancellation

NC1, 2026-11-20. Scope: the existing CPU triangle clip/project helper, independent
of TMU startup. Baseline engine `3f769939d88ed13880dcbfabdf71ce709872f038`.
This does not select Quake's final camera/depth policy or accept a hardware renderer.

## Defect and bounded correction

[`NQ_SST_ClipProject`](../src/renderer/native/nq_sst_clip.c) accepts finite camera
coordinates through `1048576`, near distance down to `1/1048576` and scale through
4096. Repeated clipping can place an intersection very near one endpoint of an
edge spanning much larger coordinates. Always evaluating `a + t*(b-a)` from the
lexicographically first endpoint then subtracts almost the complete edge when
`t` is near one. Later perspective division magnifies the residual.

A valid visible counterexample uses full 640x480 bounds, center `(320,240)`,
scales `(2048,1)`, near `1/1048576`, far 4096, and:

| Vertex | X | Y | Z |
| --- | ---: | ---: | ---: |
| A | -13890 | 0.0002 | 0.004 |
| B | 2736 | -343 | 12659 |
| C | 872731 | -0.014 | -9.3 |

The old helper rejects this triangle. The original discovered input, retained in
the host regression, produces projected X `-3.5899410022466327e-6` at a mathematically
clipped left edge. That exceeds the existing `1e-7` roundoff allowance and returns
`NQ_SST_INVALID`/zero count, discarding visible geometry.

Keep canonical endpoint ordering, then choose the endpoint with smaller absolute
plane distance as interpolation origin. Opposite signed distances imply
`t = |da|/(|da|+|db|) <= 1/2`, so a result close to an endpoint is computed from
that endpoint. The same choice applies to position and original-vertex weights.
Canonical ordering still resolves equal-distance ties consistently for reversed
shared edges. The existing exact intersected-plane snap remains unchanged.

This adds only bounded comparisons/swaps on clipped intersections. Wholly visible
triangles still bypass the intersection path. No heap, wider public domain,
unconditional viewport clamp, relaxed rejection tolerance, device write or
control-word change is added to the production helper. Invalid calls retain the
documented zero-count contract; other output fields remain undefined on failure.

## Independent expectations

Treat the reduced decimal inputs above as exact rationals. Their plane `n.P = d`
has:

```
n = (842757901/250000, 561194319041/50, 60822188847/200)
d = -5420300990807/125000
```

For a screen ray `r=((x-320)/2048,240-y,1)`, reciprocal depth is `n.r/d`.
At the bottom-left/right corners this gives, respectively:

```
21547428967834309505 / 346899263411648
21547428959406730495 / 346899263411648
```

The far edge has reciprocal depth exactly `1/4096`. Its unquantized Y is about
240.0271; nearest 1/16-pixel projection gives 240. The expected four quantized
corners are `(0,240)`, `(640,240)`, `(0,480)`, `(640,480)`. Solve the original
triangle's X/Z barycentric equations at these exact plane intersections to derive
the independent weight constants in the tests. X/Y reflection and permutation
only remap the expected corner and original-vertex indices.

[`tools/tests/native/clip.c`](../tools/tests/native/clip.c) checks both the original
discovered and reduced examples: four reflections, six permutations and PC53/64
nearest (96 calls). It checks unique corners, independent plane depth, rational
weights for the reduced input, shared-edge/permutation equality and canaries.
The existing 1000-triangle/23644-ray-sample oracle and invalid-input tests remain.
Both ordinary host compilation and forced `-mfpmath=387` are used; changing an
x87 control word alone would not prove arithmetic used x87 on a hosted compiler.

The [standalone DOS diagnostic](../tools/native-diagnostic.c) adds only a CPU check
inside the existing coarse camera x87 scope: 48 reduced/reflected/permuted calls,
PC53/64 nearest, expected corners/depth/weights, guards, invalid finite projection
rejection and control-word preservation. It prints
`CAMERA_CLIP_EXTREME=PASS CASES=48 PC=53,64 RC=NEAREST` once per camera lifetime.
The four GPU camera scenes, captures and diagnostic protocol 24 remain unchanged.
Historical qualified images remain valid for their existing camera acceptance;
the new marker is separately required for this correction's exact image.

## Validation and remaining limits

NC1 acceptance passed in the isolated engine worktree:

- The final host fixture fails against the old source at the new clipping
  assertion and passes with the correction. All nineteen host suites pass.
  The separate forced-x87 build passes all 96 new cases; its disassembly contains
  x87 arithmetic. An independent exact-fraction recomputation confirms the
  expected reduced-case depths and all twelve weight constants.
- The strict eight-object native library has 6603 instructions. The fixed DOS
  diagnostic has 45580 relocated instructions, 645 startup rows and 9207 provider
  instructions, zero exemptions. Its image SHA-256 is
  `2eb121c0190eca76573c7e36400c4ec63a75e88ad78a41748be7f8930c4df55d`.
- A separately qualified old-clip/new-diagnostic image
  (`1057669717ac5744cbbae9b6e00d70c11cd4c35700a96435b02133eb6161406b`)
  fails under actual DOSBox-X x87 execution: `CAMERA_CLIP_EXTREME=FAIL CASES=0`,
  guest `CTRL.STA=FAIL`, final `RESULT=FAIL`, and launcher failure. Both x87
  restoration markers pass. All other ten project objects are byte-identical
  between this control and the fixed image, isolating the arithmetic change.
- Fixed-image camera, explicit no-card and CPU BSP/engine-bridge runs pass in the
  canonical ENV2 environment. All five camera lifetimes report 48 new cases
  each (240 DOS CPU checks). The existing twenty GPU scenes pass; color SHA-256
  `c3c7adb058c71bd5f6bbf0c18ef6098b65b217ee449816a4c3d3103b08944733`
  and depth SHA-256
  `4a2114e5168ce55357742416e0f58f2eb6e4c8d3e5f9fe704528322fd5ccf2eb`
  remain unchanged.
- Neither public software source selection nor its 25 actual `DumpFlags`
  settings changes. The independent scope check compares 181/175 selected
  inputs and seventeen build/header inputs after newline normalization; it is
  not a raw-byte equality or new software-build/performance claim.

Private engine-worktree evidence is in `out/clip-numerics/`; its `acceptance.json`
SHA-256 is `1eafdba3ae9a81da88e0cdce772f65854a8a5f2c00da2e97c4b275d0f1c3057a`.
Workspace evidence is `out/parallel-20261120/clip-control/`,
`clip-fixed/{camera,no-card,bsp}/` and `clip-software-scope/report-v2.json`.
The latter's SHA-256 is
`0e3fa4c8cd886fe87f6f5a9dd8b566198d7cb2fbd3388c8638b122ae21844aa8`.
These receipts bind specific images, sources and private runs, not arbitrary
future rebuilds or physical hardware.

The supported clip arithmetic contract remains PC53 or PC64 with round-to-nearest.
Other incoming environments are normalized/restored by the existing diagnostic
scope; direct PC24 or directed-rounding clip calls are not accepted. Finite fuzzing
and sampled oracles do not prove every possible floating-point input. No exact
physical x87, framebuffer scanout, performance, TMU or textured-Quake acceptance
follows from this CPU correction.
