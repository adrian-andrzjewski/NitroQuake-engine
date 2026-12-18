# Reproducing the i486 executable proof

## Selected CPU and FPU contract

The selected hardware target is an Intel 80486DX-class processor with its
integrated, 80387-compatible x87 FPU present and enabled. A 486SX without an FPU
is outside this execution target. The instruction contract is the 486 integer
ISA plus the 387 x87 instruction set; Pentium and later instructions remain
forbidden.

The pinned DOSBox-X execution profile sets `cputype=486` and `fpu=387` to model
that target. DOSBox-X's CPU model is representative only and does not enforce
instruction-set limits, so the object and linked-code audits below remain the
compatibility gate. The i486 build target and its golden flag manifest identify
the same hardware/FPU contract.

## Build and instruction verification

Run `tools/build-dos.ps1 -NoBootstrap` after installing the toolchain described
by `tools/dos-toolchain.json`. The normal i486 build verifies project objects,
all linked runtime objects, the actual relocated executable instructions,
the embedded 16-bit startup code and the maintained CWSDPMI provider. An unknown encoding or an instruction outside
the i486/387 target fails the build. `-SkipIsaAudit` produces an explicitly
unverified artifact which the normal i486 execution runners reject.

The selected execution profile is a 486DX with x87 enabled, represented by
`tools/dosbox-x-486-high.conf` (`cputype=486`, `fpu=387`). `CpuTarget=i486`
remains the strict instruction-set floor; the x87 instructions used by Quake
are permitted on this profile.

For framebuffer diagnosis only, `render-parity-dos.ps1 -VisualParityOnly`
allows paired C/reference and assembly runs to use fresh i486-targeted binaries
with the renderer ISA audit skipped. It writes those binaries to a separate
`out\visual-parity-*` tree, verifies the requested selectors and executable
hashes, and independently checks the maintained CWSDPMI provider. The pair and
both child reports say `isaAuditStatus: SKIPPED`; this mode does not satisfy the
486 compatibility gate and must not be used to promote a renderer
implementation. The regular i486 runner remains strict by default.

For the accepted drawing conversion, build with the selectors in
`tools/renderer-profiles/i486-asm-drawing.json`. Profiles are JSON selector
tables; apply every selector to `build-dos-experimental.ps1`, or pass the profile
to `render-validation-dos.ps1`/`render-parity-dos.ps1`. Execution runners verify
the requested selectors against the build manifest before starting DOSBox-X.

`-save-temps=obj` retains each C compilation's actual instruction listing.
Maintained assembly is preprocessed once and assembled directly; the build
does not generate renderer assembly from C. `project-source-proofs.py` annotates
those exact streams with zero-byte labels and requires identical allocated
bytes, section properties and normalized relocations after reassembly.
`coff-code-data.py` distinguishes assembler-emitted constants from instructions
and rejects direct targets or fallthroughs into data. Inline assembly remains
code even when it uses numeric byte directives. Symbol boundaries never cut
instructions, and partially decoded bytes fail verification.

`isa-audit-linked.ps1` verifies every linked contribution against these proofs.
`final-executable-isa-ranges.py` maps their exact boundaries into the executable;
`isa-audit.ps1` independently disassembles every mapped instruction with its
full bytes and operands. The relocated instruction count must equal the verified
input count. Source-bound mode accepts no instruction exemptions, skipped
continuation bytes, arbitrary data-site allowances or relocation-field bypasses.
Reports identify the object, function, address, encoding and offending ISA.
When a proved initialized `STYP_DATA` section such as `.rodata` is linked into
output `.text`, the mapper checks its allocated-section proof, characteristics,
size, and exact linked bytes. DIR32 data relocations are checked against their
mapped section-relative targets. These bytes are recorded in `data-ranges.json`
and remain outside the CODE ranges sent to the instruction decoder.
The decoder batches up to 32 proved CODE ranges across target objects into one
pinned `objdump` process. Each range remains a separate raw-binary input, so
decoding starts at its proven boundary and never flows through adjacent data.
Target and range markers restore the matching object, section, code mode, symbol
range and address before classification. The temporary per-target disassembly
files are removed after the audit.
The linked audit also accounts continuously for every byte in output `.text`,
including wrapped input contributions such as `.text.unlikely` and `.rodata`.
It checks the actual bytes and address ranges of linker `*fill*` records. The
documented policy permits only even-length runs of `66 90` (`XCHG AX,AX`, valid
on the 486); a gap, overlap, or different fill pattern fails closed. The linked
report records the covered byte count, policy, and each accepted fill span.

## Runtime sources and embedded startup

`tools/isa-runtime-reference/manifest.json` pins 242 native runtime identities
and 515 accompanying files. The bundle includes primary DJGPP 2.05 sources,
original instruction listings, primary alias-generator inputs, GCC 12.2 helper
sources/configuration, reproduction flags and applicable licenses. The original
DJGPP C listings were reproduced with GCC 4.7.4; their original
`-mtune=i586 -march=i386` flags are recorded rather than described as i486 flags.
Their emitted instructions, rather than compiler settings alone, determine
compatibility. All five later GCC helpers also have exact source reproductions.

`runtime-source-proofs.py` validates every pinned source/listing file and
reassembles each requested native runtime member. Unknown or changed runtime
objects fail; the gate does not substitute a rebuilt library for the linked one.
A toolchain update requires a reviewed new source reproduction and compatibility
proof, not an exemption. The bundle manifest explains the original reproduction
inputs; the normal build repeats exact native-byte boundary reproduction using
the pinned listings.

The [DOS control observer](native-control-failures.md#dv3-execute-the-fault-model-under-dosdpmi)
adds exact reproductions of `assert`, `freopen` and `setvbuf`, plus DJGPP's
nonreturning assertion ABI boundary. Local returning replacements and ordinary
call fallthrough remain rejected; no instruction is exempted from ISA checks.

The primary DJGPP assembler is compiled as a Windows host verification tool.
A native Windows GCC is needed in addition to the DOS cross compiler. The helper
selects a Windows target and strips cross-compiler environment variables; the
Windows tool is not part of the DOS executable. `mz-loader-proof.py` rebuilds the
loaded MZ stub, including both overlapping entry streams. The CRT helper proof
rebuilds code copied from `.data`. `startup-linked-proof.py` binds the loader and
both helpers to their actual final executable bytes and linker locations.
All 1,660 loaded startup bytes are accounted for, with 529 instruction rows and
explicitly typed data.

The build manifest binds the executable, linked report, relocated report,
startup proof and current policy by SHA256. Cached execution fails if these
artifacts, decoder tools, boundary policy, primary runtime bundle or provider
change. `cws-provider-proof.py` verifies the exact maintained provider against
the primary CWSDPMI release, its two small assembly replacements, reviewed
16-bit code/data boundaries, direct and table targets, MZ relocations and
runtime instruction modifications. It decodes 9,207 instructions and the one
alternate runtime branch encoding with zero exemptions. Unrecognized provider
bytes fail. The staged provider must match the executable's verified provider
hash before the i486 runners start DOSBox-X. An alternative HDPMI32 host has no
equivalent proof and is rejected by the i486 timedemo runner.

These checks cover executable and provider machine code. The selected DOS,
BIOS and hardware interfaces remain execution-environment boundaries; their
implementations are not included in the application's binary proof. Use the
configured i486 emulator, not a later CPU profile, for execution acceptance.

## Tests and renderer equivalence

`tools/run-tests.ps1 -NoBootstrap` registers the strict encoding, boundary,
runtime identity, host-tool isolation, final mapping and genuine linked-binary
adversarial tests, including 21 provider mutation checks.
The focused linked-binary fixture also checks wrapped `.text.unlikely` map
entries, rejects a CMOV placed in that section, mutates a linked fill span to a
CMOV encoding, and fails when the map omits a fill range. Its scratch files are
confined to and removed with the fixture's temporary directory.
`test-embedded-startup-isa.py --manifest <build-manifest.json>`
runs all loader, CRT and final startup mutation checks against a verified build.
The full direct renderer suite allows 3,600 seconds and a 3,900-second outer
watchdog because correctness fixtures now include long continuous sequences.

Instruction compatibility is distinct from rendering equivalence. Run paired
profiles through `tools/render-parity-dos.ps1` with identical source, data and
fixed-time scenes. Acceptance compares post-warmup frame checksum streams,
indexed framebuffer bytes and all 768 palette bytes exactly. Historical
golden-image RGB tolerances do not replace the exact paired comparison.
When the toolchain cannot complete the full startup ISA proof, the explicit
visual-only diagnostic can be run with, for example:

```powershell
tools/render-parity-dos.ps1 `
  -VisualParityOnly -CpuTarget i486 `
  -ReferenceProfile tools/renderer-profiles/i486-c-reference.json `
  -CandidateProfile tools/renderer-profiles/i486-asm-frustum-transform.json `
  -Scenario demo1-vga-full,demo2-entity-workload,demo3-world-workload `
  -OutputRoot out/render-parity-frustum-visual
```

The resulting exact frame comparison is visual evidence only; renderer ISA
status remains explicitly skipped and must be established by the normal build
gate in a separate run.
Maintain routine-to-reference/test mappings in `docs/renderer-assembly` and
retain execution-bound binaries and reports with each acceptance result.
Timing measurements detect material regressions; a speed improvement is not a
conversion completion criterion. Remaining scope is tracked in
[renderer status](architecture/renderer-status.md).

## DQ2: local assertion ABI definitions

Final review after DV3 reproduced a gap in the new `___dj_assert` termination
contract. Its body check inherited a guard that required a C definition in the
original source. An untyped assembly definition could therefore return while
the preceding call still authorized literal DATA. A controlled COFF fixture
against engine `3ed9633` accepts three reachable bytes as DATA and records no
local termination check. This is a boundary-proof reproducer, not an executed
or fully linked unsafe image.

Every local `___dj_assert` label is now checked regardless of source function
inventory, like the existing `Sys_Error` rule. Four new controls cover inline/
untyped and handwritten assembly: exit-terminating definitions are accepted
and recorded; returning definitions are rejected specifically for violating
the termination contract. C-defined, encoded-return, escaping-branch and
ordinary-call controls remain intact. All 52 boundary controls, 13 source-bound
linked-image checks and 19 final-range rejections pass. No operation becomes
DATA merely because its symbol is untyped, and no instruction exemption is
added. The retained before/after fixture binds identical inputs to both tool
versions and the specific rejection.

This changes verification tools only. Production source, device register
values, software profiles, runtime bundle and the DOS observer are unchanged.
DV3's artifacts remain historical evidence under their original policy; DQ2
requires fresh complete-image qualification under the tightened rule.

Fresh control and native diagnostic images pass 26976 and 45063 relocated
instructions respectively, each with 645 startup rows, 9207 provider
instructions and zero exemptions. The three observer/eleven native project
objects remain byte-identical to DV3. The control observer again passes its
intentional guest assertion failure and complete 1998/260 positive matrices.

| Private engine artifact | SHA-256 |
| --- | --- |
| `out/assert-abi-review/comparison.json` | `1d1914d4ab2bccb726fb786ee43728bf844b297a9cc32695ce4f06a34304f927` |
| `out/dq2/control/build/NQFCTL.EXE` | `91324359b0e82e71b0b4e29297b8cfd48b9b69edc79fa62546234bcc81822144` |
| Adjacent `control-diagnostic-manifest.json` | `c9c7d324b1b8b5b0bb15db1d9e5b759d2ed810408c52c38dfa6aba356fbbd506` |
| Adjacent `runtime/verification.json` | `a55b5fb84fc125549fee1eb6bc6a31a24e9c26f0d99a0e9defabe331570f095b` |
| `out/dq2/native/build/NQCTRL.EXE` | `4566ce798c19cbd5c313c2b586982051c173cfb04e459c5b0775c612241ce054` |
| Adjacent `native-diagnostic-manifest.json` | `8b298e100726432194b08e52b7fc21dda16dd819f754a0fd3dc0c9666a8f6292` |

The fresh native camera run passes twenty scenes/five lifetimes with the same
color/depth captures, and no-card rejection precedes initialization. The
configured normal 486/387, 33445-cycle, 32 MiB, software Voodoo1, `glide=false`
and SDL dummy profile is unchanged. These GPU regressions and the CPU fault
model are separate from physical compatibility and fault recovery; no Quake
game, software fallback, assets or vendor Glide implementation is present.

Workspace `out/dq2/acceptance.json`, SHA-256
`5037128f83f079fb926fd3b627e73d7eb482bdbf5738098153f7cb33e2599db6`,
rechecks current source/header/image/provider/direct-proof identity, the policy
hash in every project/runtime boundary proof, the before/after fixture, exact
guest logs, unchanged project objects and native camera/no-card oracles.
This closes DQ2's verification defect, not a TMU or hardware-game milestone.
