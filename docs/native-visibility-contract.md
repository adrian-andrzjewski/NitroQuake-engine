# Existing PVS marking contract

Date: 2026-11-20. **PV0 complete: existing C characterization only.**
Production baseline: engine `7671996`. No renderer source, source selection,
function binding, layout, timing or device capability changes in this item.

## Behavior to preserve

[R_MarkLeaves](../src/renderer/r_main.c) compares `r_oldviewleaf` with
`r_viewleaf` before touching the world or PVS. Equality returns without any
frame/cache/stamp update, including both pointers NULL. Otherwise it increments
`r_visframecount` and updates the cached pointer before calling `Mod_LeafPVS`.
The returned bitmap is consumed immediately: bit zero selects `leafs[1]`,
not the reserved solid leaf zero. Bits beyond `numleafs` are ignored. Visible
leaves and their ancestors receive the new stamp, stopping at an already
stamped ancestor or NULL parent. Unselected stamps and all other fields remain
unchanged. Shared ancestors therefore avoid repeated upper-tree work.

This is a trusted, loaded-model operation, not a validating public API.
Noncached calls require a live world, backed bitmap/leaf arrays, valid common
node/leaf prefix and terminating parent chains. Its common-prefix cast relies
on the software builder's existing `-fno-strict-aliasing` contract. Host pointer
sizes do not establish DOS layout/ABI. Signed frame overflow at `INT_MAX` is
not qualified: tests cover negative values, zero and the last representable
increment. No new wrap policy is introduced.

The cache key is only the view-leaf pointer. A future map/generation owner must
respect the existing frame/map reset sequence and prevent stale pointer reuse;
this function adds no world/generation check. Existing software frame setup
and public ASM bindings are authoritative until separately qualified.
The PVS bitmap is temporary model service storage, not a persistent native
cache. Neither entity gathering, frustum traversal, geometry collection nor
backend dispatch follows from these markings alone.

## Reproducible characterization

`python tools/test-native-visibility-contract.py --host-compiler <host-gcc>`
extracts the actual reviewed C definition and compiles it with the actual
engine `client_state_t`, model, node and leaf headers. The
[fixture](../tools/tests/native/visibility.c) supplies a controlled PVS callback
and generated ancestor-set expectations independent of the production ordered
bitmap walk. It does not implement/copy the PVS decompressor.

Each of six GNU89/GNU99, O0/O2/O3 configurations passes 792 scenarios and 2376
calls (14256 total). Cases cover leaf counts 0/1/7/8/9/31/32/33/63/64/65,
six bitmap patterns, four premark arrangements, shared/detached roots, orphan
leaves, the three frame values and cached non-NULL/NULL leaves with no world.
Whole-record comparisons preserve model/client state, PVS bytes, untouched
leaf/node fields, reserved leaf zero, array tails and surrounding canaries.
The callback checks call count, world/view identity and stamp/cache ordering.

Seven compiled faults must fail with a fixture diagnostic: selecting leaf
zero, scanning a surplus leaf, reversing bitmap bit order, ignoring premarked
stops, ignoring the leaf cache, using the wrong stamp and omitting the cache
update. The compiler-dependent gate is registered in `tools/run-tests.ps1`.
Source-layout, PowerShell parsing and local documentation targets pass.

Private receipt: `out/native-visibility-contract-lb_0k70j/report.json`, SHA-256
`a60d64dbbe39a675936d3f2084f1adb75adf492365b7e1f265d5e152d0fe3edd`.
It binds source/function, fixture, generated cases, runner, host compiler,
compiler-traced headers and executable identities. Production `src/` is
unchanged; I1c's software/native build and emulator receipts remain historical
evidence, not fresh runs for PV0. No DOS, assembly, decompressor, game, GPU,
physical-board or performance acceptance is claimed.

## Next acceptance boundary

- [x] PV0: characterize existing C semantics and register rejecting controls.
- [x] PV1: extract the existing C and both identical maintained ASM bodies for
  reuse; retain direct symbols, conditions, ABI and exact software target
  objects. Do not add a dormant backend or per-frame dispatch.
- [x] PV2: execute actual shared C/ASM with real DOS layouts, callee-register
  checks and explicit observations. Host expectations alone cannot qualify it.
- [ ] Integrate a real native map/PVS/entity consumer only with its own lifetime,
  material/device dependencies and complete software regression acceptance.

## PV1 shared ownership and acceptance

The existing [C body](../src/renderer/r_visibility_mark.inc) is included at its
original conditional/alias site in `r_main.c`. The identical maintained release
and profiling assembly bodies now use a single
[implementation include](../src/renderer/r_visibility_mark_asm.inc). Original
symbols, local labels, state owners, early cache return, call order, offsets,
stack and register instructions are retained. There is one implementation per
selected software owner, with no callback, function table, new TU or backend.
Historical assembly comments/provenance retain their original source lines;
the extraction record supplies current ownership without rewriting history.

The checked-in [baseline](../tools/golden/visibility-extraction-i486.json) was
captured at engine `b0fdba7` before changing production source. The registered
`test-visibility-extraction.py` reconstructs all three original owners modulo
trailing horizontal whitespace and requires sixteen exact compiler-pinned
COFF objects. It covers both public flag sets, BENCH486 and PROFILE486 off/on.
Only the standalone ASM component test forces its existing selector for
C-reference; product source/flag arrays remain unchanged. That test does not
claim execution of its isolated components.

The actual C characterization now reads the shared body through its checked
owner binding. Its original source reconstructs modulo trailing whitespace, and all six variants
and seven fault controls pass again. The benchmark source audit ends its
`R_ViewChanged` window at the new explicit include rather than an absent
function comment; all 117 benchmark tests pass. Source layout, header
dependencies, native ownership and renderer inventory controls pass. The full
build-test suite passes without changing pinned source counts or flag arrays.

PV1's final exact-object receipt is `out/visibility-extraction-ih3gzonq/report.json`,
SHA-256 `a2a8d74988e39948148897d03243b14d3755eb52bdd8e57f942a4669b0ee988a`.
The repeated C contract receipt is `out/native-visibility-contract-5yn0lb_q/report.json`,
SHA-256 `b5c0743c90a38bbaf382dcf9112800575ea651a7f2a33c10e049cefe316e9111`.

| Fresh engine-relative artifact | SHA-256 |
| --- | --- |
| `out/local-pv1-release-20261120/quake.exe` | `9c0faa4ab78b98d9706b7701b029fe0041b9341ec6795fdca35d792a0a1f46ad` |
| Adjacent `build-manifest.json` | `75864a623ce9e36c062ea3bb3e3b6a11e212bf6d5164bb65edda4eac96f37a50` |
| `out/local-pv1-creference-20261120/quake.exe` | `aad29b9e1075630396f1c669401305de7ff0fcc12dd44b9bae692cdff9d9bb4e` |
| Adjacent `build-manifest.json` | `1ce4383d59b7ec915d5a337fe6b0f882102f77755e1365104b0b1a46cbcf0dd0` |

Both fresh public products pass complete source-bound i486 final-image audits
(166444/177103 relocated instructions, 645 startup rows and 9207 provider
instructions each; zero exemptions). The selected 83/82 C sets remain intact.
Against I1c, 178/180 release and 172/174 C-reference objects match exactly.
The two differences in each are `host`/`host_cmd`; their assembly differs only
in the embedded compile timestamp. That supplemental comparison does not
normalize or replace the actual executable proofs.

Workspace `out/pv1-visibility/` holds fresh software smoke for each product,
with exact I1c screenshot matches, twenty unchanged native camera scenes and
the expected no-card control using I1c's still-qualified v23 diagnostic.
Its aggregate `acceptance.json` revalidates direct proof chains, source inputs,
object comparisons and output streams; SHA-256
`78236afc1e8244461b015a855145ecf254c8deb8b4f966515e3b05ee5659e273`.
The full images/proofs bind the retained pre-cleanup source snapshot `9d4ab2d`
(`evidence/pv1-before-whitespace-cleanup`). Final staging removed only inherited
trailing whitespace and final blank lines in the two new includes. The
aggregate verifies that restricted source difference; reconstruction, all
six host variants/seven faults and sixteen exact target objects pass again
after cleanup. Full images were not rebuilt after whitespace removal and do
not claim raw source-tree equality with the final commit. Their exact objects
and final-image proofs remain intact; no executable bytes are normalized.
Runs use the same pinned normal 486/387, software Voodoo1, `glide=false`, SDL
dummy audio/video profile documented by I1c. These are software smoke and
untextured native regressions, not DOS execution of an isolated PVS observer,
native demo1/2/3, broad gameplay state/performance or physical acceptance.

## PV2 actual DOS observer

[DQ1](dos-observer-tooling.md) subsequently shares its complete-image and
launch mechanics with the particle observer and repeats this exact protocol.
The fixture and both qualified PVS project objects remain unchanged.

`python tools/test-visibility-dos.py --host-compiler <host-gcc>` builds and
completely qualifies an asset-free `NQVIS.EXE`. Supply `--dosbox <dosbox-x.exe>
--profile <workspace>/tools/dosbox-x-voodoo.conf --timeout 600` to run it too,
with `SDL_VIDEODRIVER=dummy` and `SDL_AUDIODRIVER=dummy` for headless use.
Use a new `--output` directory for every attempt; failures and private evidence
are retained. On DOS the standalone executable and qualified `CWSDPMI.EXE`
can run directly. This describes invocation, not physical qualification.

The builder uses the configured native i486/387/freestanding flags, GNU99 and
the existing common-prefix `-fno-strict-aliasing` contract. It compiles the
actual typed fixture and shared C body, and preprocesses the actual shared
ASM body with a test-only ABI observer. Compile-time assertions bind every
hardcoded ASM field: `cl.worldmodel=2692`, model count/leaf pointers=136/140,
leaf stride=48, common stamp=4 and parent=20, with 32-bit pointers/integers.
No copied engine layouts or decompressor are introduced.

The observer seeds EBX/ESI/EDI/EBP and checks their return values plus ESP,
preserving call-site alignment and restoring its own caller. Five deliberately
broken test functions must produce the five distinct register/stack failure
bits. It is an observation shim for these controlled functions, not a recovery
boundary for arbitrary corrupt code. The production body still calls the
controlled PVS service, whose identity/order checks run in the real target.

Both C and ASM pass 792 scenarios/2376 calls at each of twelve x87 settings
(24/53/64-bit precision times four rounding modes): 19008 scenarios and 57024
leaf-marking calls total. Each call preserves the sampled control word; each
setting restores the incoming word. This is control-word evidence, not full
x87 stack/status/environment preservation. The original independent ancestor
expectations, full-record/cache/canary comparisons and null-world cached calls
are shared verbatim with the host fixture. Memory comparisons are guest
assertions; no raw node/leaf result stream is serialized for a host oracle.

The runtime stages only observer, provider and commands, checks current
source/header/image identities and direct linked/relocated/startup/provider
proof hashes, requires zero exemptions, nonerror guest/process status and all
27 exact ordered log lines. Seven receipt tests reject missing/duplicate lines,
reordering, incorrect ABI/layout/count/precision and rendering claims. The
host C characterization still passes six variants and seven injected faults.
Both gates are registered in `tools/run-tests.ps1`; source-layout and script
parsing pass. Production `src/` and all software flags/source sets are unchanged
since PV1, so this item does not claim fresh software image builds.

| Private engine-relative artifact | SHA-256 |
| --- | --- |
| `out/pv2/build/NQVIS.EXE` | `64ef80f7d63cfcbdfe1c7444e495bcd2ea2a5abde349c264e33b508171733ea4` |
| Adjacent `visibility-diagnostic-manifest.json` | `d510942128caee39c7591516dd2d7c647069bb187b27dd29ae29c4bcd6a7a1f2` |
| `out/pv2/build/runtime/verification.json` | `ddfcc349f7c1d78c57c28275d1df718e386e050d5fc428a9096803158e8bdaa7` |
| `out/pv2/build/runtime/drive/VIS.TXT` | `ebb7f2e2012789873b2ee33408d5bdb86c6fd1747fb6dd48cc0abb62d61e93e6` |
| `out/native-visibility-contract-hyu9kzen/report.json` | `9601774c0c2696816ab28c1434302190d76fa6c1c3bf7f0cf1f51d20ee0789c5` |

The complete image has two project and 113 runtime objects, 19373 relocated
instructions, 645 startup rows and 9207 provider instructions, zero exemptions.
Fresh execution uses pinned DOSBox-X `2026.08.31`, normal 486/387, 33445 cycles,
32 MiB, software Voodoo1 hardware emulation, `glide=false` and SDL dummy IO.
The emulator/profile hashes match I1c/PV1. There is no GPU access, software game
or fallback in this CPU observer. PV2 accepts neither real PVS decompression,
untrusted model data, native geometry/entity collection, game/map lifetime,
signed frame overflow, GPU rendering, physical 486/3dfx support nor performance.
