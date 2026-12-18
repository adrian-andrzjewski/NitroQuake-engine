# Native engine ownership and software build recovery

Date: 2026-11-20. Roadmap item **I1c** fixes the B3 source-discovery regression.
It changes build ownership, not renderer behavior or device capabilities.

## Defect and correction

B3 added `src/renderer/r_native_bsp.c` outside the isolated device directory.
The software builder recursively discovers C files and previously excluded
only `src/renderer/native/`. The new bridge therefore entered its inventory:
84 retained C files instead of 83. The existing source-count guard rejected the
build before compilation. Increasing the count or compiling this bridge with
software flags would be wrong: its reference types require freestanding flags.

The B3/B4 host/object and native diagnostic results were valid within their
stated scopes, but their assertions that software source selection was unchanged
were not verified by an actual shipping builder invocation. I1c supersedes that
assertion; it does not relabel old receipts or rewrite the defective commits.

Schema 3 of [native-build.json](../tools/native-build.json) adds required
`engineSources`/`engineHeaders` ownership beside the existing device-library
and DOS groups. The engine namespace is the direct `renderer/r_native_*`
files, kept outside the device library. All groups have explicit paths, unique
object names and per-file origin records. Unowned engine code, malformed or
missing groups and cross-group collisions reject before native tool discovery.
The library compiles only its library group; the diagnostic consumes the engine
group rather than a separate hardcoded list.

The software builder reads this owned source group and excludes it before
counting, sorting or compiling. Canonical lowercase paths, existing files and
no duplicates are required. It does not change compiler flags, expected counts,
the public profiles, the standalone/textual-include boundary or software symbol
bindings. `-DumpFlags` remains read-only. Effective selected source names already
participate in the build fingerprint; a changed ownership choice cannot reuse
an old selection's fingerprint.

The renderer inventory now classifies `r_native_*` as `native-engine` and rejects
its selection or textual inclusion by software. The bridge qualification also
resolves both public profiles and both corresponding benchmark profiles before
compiling: it cannot pass while software discovery is broken. Its host C oracle
and strict target object remain unchanged.

## Acceptance record

The retained baseline worktree `../out/i1c-baseline` at engine `b114497` reproduces
the original `-Configuration i486-release -DumpFlags` failure. The private receipt
is workspace `out/i1c-source-ownership/baseline-failure.json`.
The corrected inventory reports 83 retained/82 standalone C files in each
software profile and 84/83 with the benchmark harness, with no device, DOS or
engine-bridge source selected. The original golden counts and flag arrays are
retained. Six renderer-inventory and 16 native-ownership controls pass.

The corrected brush receipt is `out/native-brush-hkzuwxy9/report.json`, SHA-256
`b09d15d3dea94b063c3b4fe82d3802484e0fb837b38ddf11a02edffcf9c3a299`.
It includes the four actual profile resolutions, 71 host checks and the same
195-instruction target object, SHA-256
`cae8440d659cff4d321fe81bcb9071e543a1dce2c2e4fab63be869da78f6616d`.

**I1c complete.** The full `test-build-dos.py` suite passes with the pinned host
GCC on PATH. Both fresh software images pass complete source-bound i486 audits:
166444 relocated instructions for i486-release and 177103 for C-reference,
plus 645 startup rows and 9207 external provider instructions each, all with
zero exemptions. Neither selected source set contains a native-owned source.
All 18 native host suites pass; the eight-object/34-export library passes
6164 source instructions. Its objects and archive are byte-identical to the
previous library qualification.

| Fresh artifact (engine-relative) | SHA-256 |
| --- | --- |
| `out/local-i1c-release-v2-20261120/quake.exe` | `7844c2d0e2931a7c7626d0735e9ee503e7cb49e6e1125dd114727a0854ac3416` |
| Adjacent `build-manifest.json` | `e4dd6ffc019134e9872534aa6aebc04ecdc8c2ab81fd08d3c4b2d6245951fe12` |
| `out/local-i1c-creference-20261120/quake.exe` | `7a9e3959d25a08e256864e7b3f2b91d4648a70d00f35e4665417ca7cc38bf29c` |
| Adjacent `build-manifest.json` | `9241c847fe7bcdae10f8f674b2110a53c3194ac76e78400ea9134c3c843a84d1` |
| `out/i1c-native/build/NQCTRL.EXE` | `56a6d676f9ef4d90406482a0ef6d758e93eb82da62c7c0c7076d230850c18754` |
| Adjacent `native-diagnostic-manifest.json` | `067df0e4ca547d98a1c808e198843bcf70186e98e67cc4bcb852a538f709d11c` |

The fresh v23 native image passes 45069 relocated instructions plus the same
startup/provider counts, with zero exemptions. All eleven project objects are
byte-identical to B4; executable build-time header identity is recorded rather
than normalized away. Current manifest inputs and compiler-traced includes
are rechecked. No production `src/` file was modified.

Workspace `out/i1c-source-ownership/` retains both software smoke runs, five
bridge lifetimes (355 engine checks), five exact B2 topology payloads, twenty
untextured native GPU camera scenes with unchanged color/depth hashes, and the
expected no-card rejection before device/bridge work. The aggregate acceptance
revalidates the direct proof chains, output streams, source ownership and exact
object/archive comparisons. Its `acceptance.json` SHA-256 is
`42e0780d0701451cd7633b1d8ad1e2e9e36c969cbcd310509fef98a61e6811f2`.

Runs use the pinned DOSBox-X normal 486/387, 33445 cycles, 32 MiB, software
Voodoo1 hardware emulation, `glide=false` and SDL dummy audio/video. Software
smoke proves startup/render/capture/exit, not exact parity or demo performance.
Native stages contain no game assets/software executable or Glide OVL; they
exercise the owned PCI BIOS/DPMI/MMIO API, not the vendor Glide ABI. No physical
hardware, scanout, performance, native texture sampling or Quake game-renderer
acceptance follows from this correction. Source-layout and local document
target checks also pass; private assets/evidence remain untracked.

## I1d: restore synthetic unsafe-build gates

**I1d complete (2026-11-20).** I1c's schema-v3 integration missed the isolated
fixtures in `test-native-build.py`: their manifest replaced library/DOS groups
but retained production `engineSources`/`engineHeaders`. The fixture tree does
not contain that engine bridge, so both intended unsafe-build tests stopped
at ownership validation instead of exercising ISA/link rejection. The test
failed; it did not falsely report those cases as accepted. I1c's recorded
`test-build-dos.py` run did not include this separate compiler-dependent gate.

The defect reproduces at the pre-fix source in retained
`out/native-build-rejection-8jehh8cy/`: the first case reports
`Missing/escaping native input: src/renderer/r_native_bsp.c`. Production
builders, ownership requirements and instruction/dependency policy are sound
and unchanged. The correction explicitly supplies empty engine groups for the
synthetic single-source tree rather than weakening production preflight.

Each fixture now independently passes the complete ownership contract, then
must reach real target compilation. A new valid control must build/audit/link
one declared export and receive a success manifest. The CPUID case must reject
that named instruction; the unresolved-call case must reach source proofs and
the archive link, then identify `_nq_missing_fixture`. Neither rejected case
may receive a success manifest. None of the three fixtures is executed.

All three compiled controls pass, with sixteen ownership and five admitted-input
tests. Their private receipt is `out/native-build-rejection-_08mdkq_/report.json`,
SHA-256 `f0c507ec80e7de8614720179888eee08828473683d4ac5021cf1d5ba933580ec`.
It records source/config/object identity, intended and actual rejection,
positive manifest identity and the runner/builder hashes. No production `src/`,
build flags, owned ABI, shipping source set or native device behavior changes.
DV1's library and camera/no-card results remain separate; I1d claims no new
full-image build, emulator execution or complete `run-tests.ps1` run.
