# DOS particle observer

This CPU diagnostic characterizes the existing particle traversal before its
assembly presentation boundary is extracted. It does not initialize a graphics
device, draw pixels, link a game executable or implement a native renderer.

`tools/test-particle-order.py` generates the fixture from the actual C function,
particle declarations, ramps and C-to-assembly adapter. The DOS observer links
the actual `renderer/asm486_particles.s`; no copied simulation loop is used.
Only the adapter's test entry-point name changes. Production sources, selectors
and exported interfaces are unchanged by this diagnostic.

## Build and run

Use the installed, pinned DJGPP toolchain and a Windows GCC for the source-bound
startup proof tools. No downloads, game assets, vendor SDK or Glide runtime are
needed. PowerShell 7 is required for complete executable qualification.

```powershell
python tools/test-particle-dos.py --host-compiler <Windows-GCC>/bin/gcc.exe --dosbox <DOSBox-X>/dosbox-x.exe --profile ../tools/dosbox-x-voodoo.conf
python tools/test-particle-dos.py --zero-xy --host-compiler <Windows-GCC>/bin/gcc.exe --dosbox <DOSBox-X>/dosbox-x.exe --profile ../tools/dosbox-x-voodoo.conf
```

An omitted `--output` creates a fresh child of `out/`; an explicit output must
not exist. Omitting both `--dosbox` and `--profile` performs build qualification
only. The game-side test runner includes both build variants, and the receipt
validator runs under `-HostOnly`. Emulator execution remains an explicit step.

Each image carries the pre-DPMI i486/x87 guard and passes the existing exact
source/object/relocation and complete linked executable ISA gates, including
startup and CWSDPMI. Manifests record source, tool, generated fixture, compiler,
executable and linked-proof hashes. The runner checks these bindings and the
provider before staging only `NQPART.EXE`, `CWSDPMI.EXE` and its batch file in a
private mount. Its profile requires normal-core 486/387, surface output and
native Voodoo emulation with host Glide forwarding disabled. The observer
itself never accesses Voodoo. Output, emulator logs, configuration and a
machine-readable verification receipt remain in `runtime/`.

## Acceptance scope

The subsequent [DQ1 tooling qualification](dos-observer-tooling.md) shares the
image-proof and private-launch mechanics with PVS, preserves this case protocol
and repeats both variants under DOSBox-X. It adds preflight-bound copy checks;
historical receipts below retain their original tooling identities.

Both C and assembly paths exercise all eight particle types, presentation before
stepping, interleaved list expiry, equality at the lifetime boundary, deferred
ramp death, zero-delta calls, free-list order, profiling counts/time and an empty
list. Every observation uses explicit expected values and list identities.
The DOS build statically requires 32-bit pointers and all maintained particle
offsets, including a 40-byte structure. Linking and exercising the real cdecl
adapter observes its mixed float/double and profile-counter arguments.

For each path, 24/53/64-bit x87 precision and all four rounding modes run two
four-call sequences with exactly representable inputs and zero gravity. Each
path separately repeats the gravity-800 case at PC=53, nearest rounding. This
is 52 sequences and 208 calls per image. The test checks the control word and
x87 stack top after every traversal and restores the incoming control word at
exit. Failure reporting owns restoration in a separate translation unit and
terminates via the audited C runtime; no ISA exception is introduced for it.

The C path retains its projection vectors for an already empty list; the
assembly path refreshes them. This existing difference is tested explicitly.
It is not normalized. DOS images have profiling compiled and active; the six
host configurations separately cover profiling absent, inactive and active,
each with the zero-XY setting off/on.

This bounded fixture does not replace the existing benchmark particle-update
parity suite, prove arbitrary floating-point equivalence, observe every ABI
register directly or measure performance. Passing in DOSBox-X establishes
emulated DOS execution only. Native particle rasterization, full-game
demo1/2/3 behavior and physical 486/Voodoo compatibility remain unaccepted.

The workspace architecture's [particle contract](../../docs/3dfx/particle-presentation.md)
records the dated evidence and remaining native presentation work.

## Assembly presentation binding

`renderer/r_particle_walk_asm.inc` contains the existing expiry/present/update
walk. Its software wrapper still owns the constants, projection setup,
frametime factors, stack frame, x87 restoration and return. The wrapper defines
`R_PARTICLE_PRESENT_ASM` as the direct `call C(D_DrawParticle)` instruction.
The template pushes the current particle and removes that argument afterward.
It introduces no indirect call, exported symbol, additional stack slot or
runtime backend choice. The include documents the exact frame/register/local
label requirements and rejects an omitted binding during preprocessing.

A future presentation owner must consume/copy the pre-step fields immediately
and satisfy the existing cdecl, x87, list and simulation ownership contracts.
This template is not a separately callable routine. Only one instance is
permitted per translation unit because it retains the existing local labels.
Moving the draw after the update, saving a particle pointer for later use, or
replacing the schedule with two passes would violate the observed contract.

```powershell
python tools/test-particle-asm-extraction.py
```

This gate reconstructs the original assembly modulo trailing horizontal
whitespace and compares sixteen exact target COFF objects to the committed
baseline. It pins compiler/source identities and has no automatic golden
rewrite. Both compiler profiles, benchmark on/off, profiling on/off and zero-XY
on/off are covered. The test explicitly enables the existing particle-update
feature in both compiler profiles to avoid accepting an empty reference object;
the public reference profile continues to omit that assembly source. Neither
public source set or selector changes. The DOS observer also links this
included walk rather than a separate copy.

Passing this gate proves the assembly extraction adds no component instructions.
It does not implement native particle presentation or establish whole-frame FPS.

## Post-extraction game validation

The fresh release-selector BENCH486 image from engine `c949595` passes the full
319622-instruction executable gate, startup/provider qualification and the
existing 40-frame C/assembly particle-update fixture with zero failures across
four rounding modes. All selectors come from the public release profile;
profiling stays off and no native device source is linked.

The benchmark runner exposed a pre-existing ownership-auditor gap on both the
old and new images: a direct-call walk stops at the stack dispatcher's function
argument. A narrow machine-code argument binding check now reports the actual
renderer entry as a separate inventory root. It never fabricates a direct call
edge or claims complete dispatcher pointer flow; existing closure checks remain
enforced. Thirty-seven ownership tests, including rejection controls, and all
117 rendering tests pass. The standard particle fixture then runs without
skipping its ownership, freshness, selector or ISA gates.

Fresh software demo1/2/3 replay passes for both baseline repetitions and each
candidate default/auto/software request: 15 invocations and 15235 matched
framebuffer/depth checksum records from frame zero, plus exact indexed pixels,
palettes and encoded PCX bytes for all 15 selected frame-9 captures. The initial
GUI control is retained as failed:
the unchanged baseline showed a menu overlay in one demo2 run. New controls use
an explicitly queried SDL dummy driver for host input isolation; the engine,
synthetic benchmark clock and zero-tolerance comparisons are unchanged.

The workspace [replay record](../../docs/3dfx/particle-software-replay.md) gives
the fixed protocol, image/proof identities, failed control, input fixture and
acceptance hashes. The separate ordinary-clock timing smoke also passes all
18 runs/nine matched pairs against its predefined 1% elapsed-time guard. Its
largest observed slowdown is +0.000077%, without a statistical or physical
speedup claim. The same SDL input isolation is used with stock 33445 CPU cycles;
synthetic clocks, per-frame checksums/captures and profiling are off. Common
BENCH486 event bookkeeping remains. The aggregate record rechecks both exact
images, current source, timing cases, fixture/tooling and ownership reports.
These are software BENCH486 checks under DOSBox-X, not serialized gameplay
state, native textured demos, shipping-binary FPS or physical compatibility.
