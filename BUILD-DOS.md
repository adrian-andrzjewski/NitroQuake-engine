# Building NitroQuake for MS-DOS

This standalone repository contains native C/assembly, the DJGPP build and
source-bound ISA verification. Quake game data is supplied separately by the
user. PowerShell 7, Python 3.9+ (standard
library), a complete non-shallow Git checkout, and the pinned compiler are
required by the supported numbered builder. DOSBox, Matplotlib and a benchmark
checkout are not build dependencies.

An exact release source archive can instead use its accompanying
`SOURCE-BUILD.json`. Extract into a new directory without `.git`, copy the JSON
into that root, then use the same build commands below. The builder validates
source hashes and the recorded optimization inventory. This mode cannot
override a Git checkout or shallow-clone failure. See
[source distribution](docs/distribution.md) for reproduction and modification
instructions; private Git history is not a required release payload.

## Build

Run from this repository's root on Windows:

```powershell
pwsh -NoProfile -File tools/bootstrap-dos.ps1
pwsh -NoProfile -File tools/build-dos.ps1 -Configuration i486-release
pwsh -NoProfile -File tools/build-dos.ps1 -Configuration c-reference -DumpFlags
```

The default bootstrap installs only DJGPP, with archive hashes pinned in
`tools/dos-toolchain.json`. `-ToolRoot` selects another installation cache;
`-NoBootstrap` requires that compiler to be installed already. The default cache
is `%LOCALAPPDATA%/486quake/tools`.

The builder prints the executable path and writes a build manifest, generated
identity, source inventory and ISA proofs beside it in `out/`. It supports two
named configurations: `i486-release` (the default) and `c-reference`. The
C-reference configuration can also be built for i386 with
`-Configuration c-reference -CpuTarget i386`. Use
`-LocalOutputDirectoryName <unique-name>` for an isolated build; it refuses an
existing directory. Inspect `-DumpFlags` rather than guessing an output path.

## Optional native 3dfx renderer

The opt-in `native-3dfx` configuration builds the complete i486 Quake engine
with the project-owned SST-1 backend. With no external inputs it selects
`owned-sst1` automatically; the explicit form is:

```powershell
rtk proxy pwsh -NoProfile -File tools/build-dos.ps1 `
  -Configuration native-3dfx -NativeBackend owned-sst1 -CpuTarget i486
```

The default output is `out/local-native3dfx-sst1/quake.exe`. No Glide headers,
initialization sources or library are required. The manifest records
`renderer=native-independent`, `nativeBackend=project-owned` and
`ownedSst1=true`. All linked code passes the direct i486 gate without Glide's
guarded CPUID proof. Full-game emulator and release qualification are still in
progress; a successful build alone does not qualify a release.

Select the native renderer with `quake.exe -renderer glide`. This existing
runtime name and the shared frontend's `Glide:` log prefix also apply to the
owned backend. The software renderer remains available for startup/error
fallback. The supported owned profile is one SST-1 TMU with 2 MiB texture RAM,
640x480 at 60 Hz, two RGB buffers and one auxiliary buffer.

For the external Glide development backend, supply a separately obtained and
built public DOS Glide 2.x source tree:

```powershell
pwsh -NoProfile -File tools/build-dos.ps1 `
  -Configuration native-3dfx -CpuTarget i486 `
  -NativeBackend glide-development `
  -GlideRoot D:\path\to\built-glide-source `
  -LocalOutputDirectoryName native-3dfx
```

The Glide tree must include its SST-1 initialization sources and headers,
`swlibs\newpci\pcilib\fxpci.h`, and `glide2x\sst1\lib\sst1\libglide2x.a`.
The builder binds the linked Glide objects to their source and runs the
guarded i486 ISA checks. The example writes
`out/local-native-3dfx/quake.exe`. Select Glide with `quake.exe -renderer glide`.
The game uses the software renderer when Glide startup fails. It also closes
the Glide window and selects software when the SST-1 driver's saved video
mode differs from 640×480. The
[texture oracle](docs/native-glide-texture-oracle.md) documents LFB validation.
This development selection links the externally supplied Glide implementation;
it is for local DOSBox-X development validation only. The repository's
distribution policy does not approve that custom-license dependency, and the
release packager rejects its native build manifest.
The build manifest identifies this path as `renderer=glide-development` and
`nativeBackend=external-glide-static`; the QEMU pass-through path is separately
marked `qemu-glide-hle`.
For a separate QEMU GlidePT API pass-through build, add the pinned QEMU source
and wrapper artifact paths:

```powershell
pwsh -NoProfile -File tools/build-dos.ps1 `
  -Configuration native-3dfx -NoBootstrap `
  -GlideRoot D:\path\to\built-glide-source `
  -QemuGlideSourceRoot D:\path\to\qemu-3dfx-arch `
  -QemuGlideWrapperDirectory out\qemu-glide-wrapper-4e6c782 `
  -LocalOutputDirectoryName qemu-hle
```

This build links the fork's pinned GlidePT wrapper object instead of SST-1
Glide. It is an API pass-through test, not low-level Voodoo emulation. See the
[workspace QEMU workflow](https://github.com/adrian-andrzjewski/NitroQuake/blob/main/docs/3dfx/qemu-3dfx-arch-workflow.md)
and [3dfx knowledge base](https://github.com/adrian-andrzjewski/NitroQuake/tree/main/docs/3dfx)
for emulator scope and the remaining validation gates. Physical-board
qualification is unavailable in this development environment.

### Standalone native device library

`tools/build-native.py` builds a separate native Voodoo1 control-library
diagnostic. It is not the Glide-backed Quake renderer. Run
`python tools/build-native.py --output out/native-control-qualification` with
the pinned toolchain already installed. The output directory must be new.
This builds `NQSST1.A`, not an accelerated Quake executable. See
[native device development](docs/native-device.md) for the diagnostic's
emulator qualification evidence and scope.

The supported builder owns flags, dependency selection, linking and blocking
source-bound ISA audits. Its `-DumpFlags` JSON is the integration API consumed
by external runners. `i486-asm-selectable-current.json` and
`i486-c-reference.json` define the two supported configurations. Other selector
profiles support benchmark comparisons. Per-routine selectors, experimental
assembly variants and dead-scratch probes are available through the benchmark
suite; the internal `tools/build-dos-experimental.ps1` backend is not a shipping
build interface.

Before adding, changing, or removing a selector, follow the
[selector change review](docs/SELECTOR-CHANGE-CHECKLIST.md). In particular,
record the parity, measurement, or historical-reproduction need; keep the
ordered selector table, profiles, golden flag schedules and source inventories
in sync; and verify that effective selector settings are represented in the
resolved inputs used for build identity. The selector matrix and profile tests
pin those contracts, while `test-build-fingerprints.ps1` verifies that a changed
profile suffix changes the artifact identity.

### Startup CPU compatibility

Every i486 build (release, C reference and instrumented builds) checks the CPU
at the DOS MZ entry, before the DJGPP loader, CWSDPMI and C runtime execute.
The minimum is an Intel 486DX-compatible integer instruction set and a usable
387-compatible x87 FPU. CPUID, Pentium instructions, MMX and SSE are not required.
A 486SX without a working FPU is unsupported.

The guard uses 8086-safe FLAGS tests before any 32-bit instruction, then tests
the 486 AC flag. It never executes CPUID, so early 486DX CPUs remain supported.
It checks the x87 disable/task-switch bits before the non-waiting
FNINIT/FNSTSW/FNSTCW presence test. The subsequent infinity comparison uses
8087/287-safe operations to reject an older FPU before any 387-only instruction
can run. Failures print the missing capability and minimum hardware using DOS
INT 21h, then return ERRORLEVEL 1. There is no prompt
or dependency on graphics, game data, an FPU emulator, or a DPMI provider for
these diagnostics. The guard restores registers, stack and FLAGS on success;
the engine and linked runtime COFF image are unchanged. It adds 512 bytes to
the DOS loader and a single bounded check at launch, with no frame-loop cost.

The algorithm follows Intel [AP-485, examples 1 and 2](https://bochs.sourceforge.io/techspec/intel-proc-identification-and-cpuid.pdf).
The pinned upstream loader is rebuilt with the maintained
`tools/dos-cpu-guard.asm` fragment. The source-bound startup audit covers the
guard and the complete loader; skipping an ISA audit still installs the guard.
The separate `-CpuTarget i386` C-reference diagnostic keeps its original loader
and is not a shipping hardware-compatibility target.

Run the optional CPU matrix against an audited i486 executable:

```powershell
python tools/test-cpu-guard-dos.py --executable <build-root>/quake.exe --dosbox <path>/dosbox-x.exe
```

It uses the normal interpreter core, including `486old` (pre-CPUID), and tests
8086, 80186, 286, 386, 486 with/without an FPU, and Pentium. The older 8087/287
FPU models are also rejected. Unsupported cases
are staged without CWSDPMI or game data; supported cases reach protected-mode
engine startup. This emulator evidence does not qualify physical 486 hardware
or every DOS memory manager. A V86 monitor must expose the FLAGS and x87 state
needed by the standard probes; disabled or hidden capabilities are rejected.
Add `--djasm <build-root>/cpu-guard-djasm/djasm-host.exe` to also verify register,
stack and FLAGS preservation with both stack alignments, and safe rejection
with either CR0.EM or CR0.TS set.

Validation on 2026-11-18 used DOSBox-X 2026.08.31: all 15 release CPU/state
cases and all 11 C-reference CPU cases passed. Loader binding/installation
passed 24 adversarial checks; linked ISA fixtures passed 13 checks. The ISA
classifier accepted 505 permitted encodings and rejected 544 forbidden ones.
Both i486 configurations passed complete source-bound ISA verification:
166,288 release / 176,947 C-reference relocated instructions, 645 startup rows
and 9,207 CWSDPMI provider instructions, with zero exemptions in each build.
An existing PROFILE486 demo1 binary, before and after guard installation,
completed 969 timedemo frames with identical per-frame checksum streams under
`-parityclock`, and final framebuffer checksum `1047377823`. The installer
also preserves the entire linked COFF image byte for byte; no engine routine
or frame-loop instruction changes. This is correctness evidence, not a new
physical-hardware performance measurement. The host suite passed 16 of 17
gates; its existing failure is the unindexed ledger file
`docs/ledger/2026-10-25-mip0-fully-flat-blocks-promoted.md`.

### DOS video startup

The game automatically selects available 320x200 VESA/VGA presentation.
`-stdvid` forces VGA discovery/selection. BIOS discovery and activation failures
are handled by the engine; a successful build alone is not hardware validation.

## Verification

Add the host MinGW-w64 `bin` directory to `PATH` before running the Windows
host suite. The DJASM helper build and the sysinfo and video fault harnesses
need a Windows-targeting `gcc.exe`.

```powershell
pwsh -NoProfile -File tools/run-tests.ps1 -HostOnly
pwsh -NoProfile -File tools/run-tests.ps1 -NoBootstrap -SkipReleaseGuard
python tools/test-bootstrap-dos.py
```

Host verification includes documentation, build configuration, optimization
history, source contracts and installer checks. The full game runner additionally
builds and exercises compiler-dependent ISA checks without launching an emulator.
Test debt predating this separation is recorded in
`docs/ledger/2026-11-08-commit-validation-and-test-debt.md`.
The release guard pins a particular accepted artifact, so use it for that
artifact's acceptance rather than assuming every newly built binary matches it.

Runtime smoke, server coverage, deterministic replays, C/assembly comparisons,
profiling, timing and graph generation belong to the separately versioned
workspace `benchmarks/` suite. Its README documents `-GameRoot` and
`NITROQUAKE_GAME_ROOT` for selecting this checkout. The game never imports it.
Keep successful compile/ISA results separate from gameplay, visual, sound and
physical 486 acceptance.

## 486 microbenchmark build

Native BENCH486 correctness fixtures and optional PROFILE486 instrumentation
remain with the game because they compile against private engine interfaces.
Build them with `tools/build-dos-experimental.ps1 -Benchmark` and optionally
`-Instrumentation`; ordinary release builds do not expose benchmark controls.
With a BENCH486 executable, `-fpsstats -timedemoexit` also exports ordered
`FRAMTIME.CSV` samples after playback. The native summary records the capture
schema and actual video dimensions. The external suite's frame-timeline runner
owns orchestration, host statistics and graph generation; normal game builds
contain no timing buffers or export code.
BENCH486 also provides `benchprofile N` for a bounded, fully signed-on local
server capture. `-gamebench` fixes simulation delta from the first host frame
while preserving the real DOS timer. PROFILE486 `-profilecoarse` and
`-profileparts` disable dense premise counters and select broad or component
scopes; default instrumentation retains the detailed counter inventory.
The external suite documents collection and interpretation in
`benchmarks/docs/ENGINE-PROFILING.md`.
The suite owns their orchestration, parsing, scenarios and reporting. Instrumented
profiles rank hotspots; matched uninstrumented runs establish timing evidence.

In PROFILE486 component mode the owned backend also exposes nested native
world scopes: `native-bsp-collect`, `native-face-scan`, `native-face-batch`,
and `native-brush-entities`. `native-face-scan` includes the nested face-batch
scope; compare its self time with the batch time and do not add inclusive parent
and child values. These scopes identify where to investigate, but profiling
overhead makes them unsuitable for performance acceptance.

For a diagnostic profile of the project-owned SST-1 path, build with
`tools/build-dos-experimental.ps1 -Native3dfxEngine -OwnedSst1 -Benchmark
-Instrumentation -NoBootstrap` and pass that build to the workspace runner with
`--allow-unqualified-development-build --benchprofile-frames 128`. This enables
PROFILE486 component scopes with `-profileparts` only in the instrumented
executable; it does not change the normal DOS release build. Run a fixed map
such as `e1m1` under the `voodoo1-486dx4-100-approx` DOSBox-X profile. The runner retains
`GAMEPROF.TXT`, `PROFILE.JSN`, and `QCPROF.CSV` with the run receipt. The profile
separates the native renderer and BSP dispatch from entity, viewmodel, particle,
and warp work. Treat these numbers as hotspot evidence only: instrumentation
changes timing, and performance claims still require matched, uninstrumented
emulator runs.

## Reprovisioning

`tools/bootstrap-dos.ps1 -Force` replaces the pinned compiler installation and
cached archive under the selected tool root. The benchmark suite bootstraps its
own pinned emulator using a separate manifest and the same installer code.

## Scope and limitations

Licensed PAK files and local output are not committed. Existing output archives,
accepted artifacts and worktrees retain their original locations; preserve
evidence before removing generated files. Protocol/save versions are independent
of product build identity. Historical optimization decisions stay in
`docs/ledger/` and `docs/history/ASM486-HANDOFF.md`; current rules are in
`docs/optimization/policy.md`.

## Product build identity and optimization history

The console background, startup banner, `version`, status, server greeting, and
DOS exit screen display `NitroQuake v0.999` and `Build <number>` on separate
lines. The build number is the total number of distinct accepted and rejected
optimization attempts in the complete inventory. The product build ID remains a
separate 12-character source-revision and 12-character configuration prefix in
the manifest; its SHA-256 fingerprint covers source files, resolved
target/compiler/linker settings, compatibility policy, and the optimization
inventory. Checkout and output paths are normalized out of that fingerprint.
Rebuilding identical inputs in another checkout or output directory keeps the
same build number and product build ID.

The manifest records the full source commit, full build fingerprint, source tree
fingerprint, product build ID, and accepted/rejected attempt inventory. The
standalone history inventory reports incomplete history or unclassified ledger
entries as errors. The supported numbered builder requires complete Git history
and fails rather than emitting a partial or missing count. Python 3.9+ remains a
build-tool prerequisite.

`tools/optimization-history.py` inventories `docs/ledger/` and the early
`docs/history/ASM486-HANDOFF.md` decisions. Git supplies reachable historical documents,
including deleted reports. Only HEAD ancestry participates; unrelated branches
do not contribute. Working-tree reports participate so an optimization can be
built before its report is committed. The reviewed legacy classifications in
`tools/optimization-history-legacy.json` resolve aggregate reports and duplicate
write-ups; they contain source references and decisions, never a numeric offset.
The retained early mip-0 specialization has a stable ledger record, so its
classification and build-number contribution survive publication history
rewrites. The later dword-packing optimization to its helper is a separate
attempt.

An attempt is a separately documented implemented candidate or independent
variant with an acceptance or rejection decision. Accepted C-to-assembly ports
count even when accepted on correctness alone. Distinct later investigations
and combined candidates count separately; repeated samples and verification of
the same investigation do not. Withdrawn candidates retain one attempt. Pure
profiling, tests, bug repairs, documentation, and unbuilt proposals do not count.
Early summary-table rows take precedence over their repeated narrative lists.

New `*-promoted.md`, `*-promotion.md`, `*-assembly-port.md`, and
`*-release-default.md` reports automatically contribute one accepted attempt;
`*-rejected.md` reports contribute one rejected attempt. For multi-candidate
reports, duplicates, or outcomes that filenames cannot express, put stable IDs
in the report (one comment per candidate):

```markdown
<!-- optimization-attempt: 2026-11-09-example-variant-a accepted -->
<!-- optimization-attempt: 2026-11-09-example-variant-b rejected -->
```

Repeated IDs count once and conflicting outcomes fail the build. Mark pure
evidence/meta reports with `<!-- optimization-attempts: none -->`. Unknown
report types fail explicitly instead of silently changing the total. No build
counter or source version needs updating. Accepted and rejected are historical
decisions, not promises about present performance or physical 486 hardware.

Every build writes `nitroquake-build.h` and `optimization-inventory.json` beside
its executable. Runner freshness uses the same fingerprint as the product build
ID, including the inventory digest, so adding, removing, or reclassifying an
attempt regenerates the header, executable, and manifest. The former local
reservation counter is unused and left intact. Legacy compiles bypassing the
supported builder remain explicitly build zero. Protocol/save versions remain
independent.

Run `pwsh -NoProfile -File tools/test-build-number.ps1` for deterministic product
identity, full-history requirements, history provenance, and generated-header checks.
Inspect the full inventory with `python tools/optimization-history.py --output
out/optimization-inventory.json`.
## Runtime and historical workflows

Runtime smoke tests, deterministic replay, timing, profiling, selector
comparisons, and physical-machine acceptance are owned by the sibling
benchmarks/ repository. Start with its [documentation index](../benchmarks/docs/INDEX.md)
and [operations guide](../benchmarks/docs/OPERATIONS.md). The full dated
operations notebook is preserved at
[benchmarks/docs/history/OPERATIONS.md](../benchmarks/docs/history/OPERATIONS.md).

The current i486 release selector profile is maintained under
tools/renderer-profiles/; C-reference comparisons and selector changes
are covered by the [selector review checklist](docs/SELECTOR-CHANGE-CHECKLIST.md).
The i386 C-reference build is a diagnostic target, not a shipping product
configuration. Historical startup, profiling, and target notes remain in
the archived operations notebook.
