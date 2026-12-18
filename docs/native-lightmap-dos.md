# DOS CPU lightmap qualification

Date: 2026-11-20. LM2 executes the existing C lighting stage on the DOS target.
It adds no production algorithm, engine hook, lightmap encoding or GPU operation.
The [LM1 contract](native-lightmap-contract.md) remains the arithmetic reference.

## Actual code and target layouts

[test-lightmap-dos.py](../tools/test-lightmap-dos.py) reuses LM1's six exact
source-extracted functions and independent integer/rational expectations. Its
owning `model_t`, `client_state_t`, `refdef_t` and all leaf types come from the
actual engine headers. Only fixture storage and inputs are synthetic. Compile-time
checks bind 32-bit pointers, 64-byte surfaces, 44-byte draw descriptors and the
lightmap-relevant offsets in the existing assembly layout header.

The fixture runs the actual current `R_AddDynamicLights`, not the older legacy
reference with different fractional-S quantization. In the default C variant,
ASM/BENCH/PROFILE selectors remain off. Target flags retain i486/x87 and disable
inlining, matching the host
fixture's intent to exercise the functions. The unchanged C-only `all_lit`
declaration retains its existing unused-variable warning; no production flag changes.

Each of the twelve 24/53/64-bit precision and four rounding combinations runs
322 checks: 221 dispatcher cases, 85 raw/fused/normalize checks, twelve animation
steps, two fractional witnesses and two weight-ownership checks. All 3864 checks
must match their exact expectations. Ordinary grids, styles, LUT invalidation,
fullbright/no-lightdata, dynamic thresholds/bit 31, guards, unchanged inputs and
persistent animation/cache state retain LM1's bounded input domain.

Each complete sequence must preserve its selected x87 control word; the wrapper
restores the incoming word before the next sequence and at return. This is
control-word evidence, not a claim about all x87 status/stack/register state or
every possible engine input. Inverse software-colormap coordinates remain
distinct from raw energy, fullbright semantics and future GPU intensity.

## Negative control and qualification

A separate first guest invocation normalizes zero with the actual C function,
then deliberately compares its result, 16320, with zero. Nonzero guest status,
an arming marker and the exact mismatch diagnostic are required. Only afterward
does a fresh invocation run the positive matrix. Ten receipt tests reject
missing/reordered/duplicate output, wrong layouts/counts/rounding/scope and false
negative results. No assertion disabling or stubbed lighting function is used.

The shared [observer helper](../tools/_dos_observer.py) gains an optional `-lm`
link for the existing DJGPP math library; other callers retain their old link
arguments. Complete source-bound/final/startup/provider verification still applies.
The first qualification correctly rejected previously unproved `s_ceil`/`s_fabs`
members. Their unchanged DJGPP 2.05 Sun sources and private `fdlibm.h` were
reproduced with original GCC 4.7.4 and the existing `libm.rsp`. Every allocated
byte, flag and normalized relocation matches the installed members. Original
notices, sources, listings and compiler/archive identities are retained in the
[math reproduction record](../tools/isa-runtime-reference/reproduction/lightmap-math.json).
The bundle now pins 242 runtime objects/515 files; unknown inputs still fail.
The original compiler's 128 MiB Pentium tool environment is not a target requirement.

The host generator accepts actual-target types/owners without altering its
default generated fixture: its SHA-256 remains
`32f18686ce75881ed2877f035023dae1151eeba82576de1a875155ad5bcd6111`.
All 322 host checks and four specifically rejected mutants pass. The new
receipt and compiler-dependent complete-image gates are registered in the test runner.

## Reproduce and interpret

From the engine root, choose a fresh directory each time:

```powershell
$tools = Join-Path $env:LOCALAPPDATA '486quake/tools'
$env:SDL_VIDEODRIVER = 'dummy'
$env:SDL_AUDIODRIVER = 'dummy'
python tools/test-lightmap-dos.py --output out/lightmap-observer/build `
  --host-compiler "$tools/host-tools/winlibs-gcc-12.2.0/mingw64/bin/gcc.exe" `
  --dosbox "$tools/dosbox-x-2026.08.31/dosbox-x.exe" `
  --profile ../tools/dosbox-x-voodoo.conf
```

Omit both emulator arguments for build/ISA qualification only. Launch binds
current source/header/generated-object proofs, exact image and DPMI provider
before staging. Runs use the normal 486/387, 33445-cycle, 32 MiB, software
Voodoo1, `glide=false`, SDL dummy profile. No game assets are staged.

`RENDERING=NONE` is intentional: this is actual DOS CPU execution, not native
Glide rendering or a software-renderer fallback. Production `src/`, public
software profiles and native library exports remain unchanged. Selected ASM
paths, a bounded raw-energy adapter, resource/upload ownership, GPU lightmaps,
physical hardware, game fidelity and performance retain their own acceptance gates.

## LM2 acceptance

The final image passes 66484 relocated instructions, 645 startup rows and
9207 provider instructions with zero exemptions (one project/137 runtime
objects). Both guest invocations pass. Ten receipt/eight shared-helper tests,
13 runtime mutation controls, source layout, native ownership and runner parsing pass.

Three existing particle/PVS observers were freshly rebuilt and executed through
the helper's unchanged default link path. All eight project objects match DQ1
byte for byte; their ordered logs retain the original hashes (416 particle
calls and 57024 PVS calls). Their complete-image proofs retain 21899/21320/19373
relocated instructions and 645/9207 startup/provider counts, zero exemptions.

Fresh native camera/no-card regressions reuse the qualified DQ2 diagnostic;
twenty untextured scenes retain exact prior color/depth captures and no-card
rejection precedes initialization. This is separate from the CPU lighting test;
no fresh software-game/native-GPU build or GPU lightmap result is claimed.

| Private artifact | SHA-256 |
| --- | --- |
| Engine `out/lightmap-lm2-final/build/NQLIGHT.EXE` | `68c7c349eb8310697a8f5f75c4827f051bb6722c1b8e674795f0567b328f865d` |
| Adjacent `lightmap-diagnostic-manifest.json` | `a5f62d8fe9e7493200f101c6410bbad87f225ae860c35c3322d118307bbd70d6` |
| Adjacent `runtime/verification.json` | `68a043663756fa554c9261ab3bd9e568c8e0da71edbef33fa7ef312556e67abb` |
| Engine `out/lightmap-lm2-runtime/reproduction.json` | `5506cd902d68c30a94d87380c7fff64de5857efc9732cb03ee09252d2e8992fe` |
| Engine `out/lm2-observer-regressions/regression.json` | `787dcf092277b709964a31508200e83087f05608364017f0554652046b9b1477` |
| Workspace `out/lm2-validation/acceptance.json` | `64f811299a2bcca703eb7e0f93d772f51a0079a9c6bb8fc7ddbb3d53ec103688` |

The aggregate rechecks current inputs/headers/generated source, all direct
image proofs, exact positive/negative protocols, the unchanged host fixture,
admitted math objects, eight identical observer objects and native GPU/no-card
oracles. Failed early builds retain their evidence and have no success manifest.
LM2 is complete within this CPU-only scope; the parent lighting task stays open.

## LM3: selected assembly leaves

Add `--asm-leaves` to the same command, with a fresh output directory, to select
`ASM486_FUSED_LIGHTMAP`, `ASM486_LIGHTMAP_NORMALIZE` and `ASM486_DYNAMIC_LIGHTS`
in the six unchanged source-extracted C functions. The original
[asm486_lighting.s](../src/renderer/asm486_lighting.s) is preprocessed and built
as a separate object without its optional whole-dispatcher/projection selectors.
No assembly body is extracted, edited, replaced or stubbed. Actual COFF exports
must be exactly the fused, normalization and dynamic-sample leaves; the C object
must have direct relative call/tail-jump relocations to all three. The default C object
must have no such references. Source-bound proofs cover both objects, including
the dynamic kernel's relocated jump tables.

The 221 dispatcher scenarios now select these leaves through the existing C
orchestration. The two fractional witnesses also exercise the assembly dynamic
sample kernel. The 85 direct raw/fused/normalize helper checks continue to call
C, as do animation and weight-ownership checks. In particular, the fused ASM
contract is maps 2..4, not the C helper's maps 1..4. The independent expectations
and total remain 322 checks per environment, 3864 per variant. `PATH=ASM_LEAVES`
is required on every case and summary; a C receipt cannot satisfy this variant.
The mismatch control calls the selected normalization leaf before verifying
against the deliberately wrong oracle.

An initial run correctly exposed a C-only observer assumption: on a partially
lit rectangle the ASM kernel returns a count (three in the first witness),
while C returns one. The all-lit ASM shortcut returns one, so the result is
neither a stable sample count nor an exact C integer. Existing C/ASM cache
consumers store it and test zero versus nonzero. The ASM variant therefore
checks that truth value against the independent sample oracle, retaining exact
sticky sentinels on early/unmarked paths. C retains its original exact integer
checks, and the default host fixture is byte-identical. No production fix or
normalization is appropriate for this compatible behavior.

Private deliberately wrong ASM returns are separately rejected for both missing
and phantom contribution, with their specific guest diagnostic and incomplete
positive log. These are unqualified mutation probes, not accepted shipping
images. Three real-object negative controls reject a C-only caller paired with
ASM, extra/wrong exports, and ASM references without their implementation.
Positive target errors now go to `LIGHTERR.TXT`; success requires an empty file.

This qualifies selected C-to-ASM arithmetic integration and sampled x87 control
words. It does not qualify the whole ASM dispatcher, style kernel, projection,
orchestration, animation or every register/stack/x87-state ABI property. It adds
no raw-energy consumer, native renderer callback, GPU lighting, physical result
or performance claim. The parent lighting and TMU gates remain open.

### LM3 acceptance

Both fresh variants pass 3864 checks, twelve x87 settings and the actual
mismatch negative in the normal 486/387 DOSBox-X profile. Their complete
images pass 66491 (C) / 66883 (selected ASM) relocated instructions, each with
645 startup rows and 9207 provider instructions, zero exemptions. The pinned
runtime bundle and shared helper are unchanged. Eleven receipt tests, eight
shared-helper tests, native ownership, source layout and runner parsing pass.

The standalone ASM object's first 1272 bytes through the final return, all
32 jump-table bytes, ten relocations and three entry offsets match the retained
software-build object. Only eight following bytes of EOF/next-function padding
differ; both complete-image proofs audit their own padding. This is bounded
leaf identity, not whole software-object identity or new software-game parity.
Production `src/` and public profiles remain unchanged.

| Private artifact | SHA-256 |
| --- | --- |
| Engine `out/lightmap-lm3-c-v2/build/NQLIGHT.EXE` | `c7ebc7485a3610367707c221016ee5ddab9ee6fb46db6ef2ff5b6b79965749d1` |
| Adjacent C manifest | `5c269328859b30495dfe7c9630295ee4a5f2a0bbaff7fd2687fb5ca72c79bcf4` |
| Adjacent C `runtime/verification.json` | `f726ab3f1241a7de8988d13388defed1d08cee75814d7a2f107475d898dc0a8f` |
| Engine `out/lightmap-lm3-asm-v2/build/NQLIGHT.EXE` | `456e71974bf6383475841eb00777cfa6f6ac8c33ea0da340b76861d2f4d796fc` |
| Adjacent ASM manifest | `a6201369a62f94724633dafcc5045684020d17343d7da962ea777a215cc3341d` |
| Adjacent ASM `runtime/verification.json` | `27a1399a92b3ac74d783fde7690e10ea6705716cf4880bc533552f58ba3e3d4d` |
| Workspace `out/lm3-controls-v2/verification.json` | `f23ffcc5b896807b66403bfadc6626b6a184822b57827c97f708f1661b414e0a` |
| Workspace `out/lm3-acceptance.json` | `cfd37884b0deeb211108ec67760bafa9500703ebcfd2b460c56724a01d355d8c` |

The aggregate regenerates both current fixtures, checks source/header/command/
object bindings and all direct image proofs, and validates exact guest protocols.
It also checks the unchanged default host fixture against its retained 322-check/
four-mutant execution record and verifies the private mutation/binding controls.
The early failed ASM run and private diagnosis remain separate, unaccepted evidence.
LM3 is complete for these selected leaves; the parent native lighting task stays open.

[LM4](native-lightmap-abi.md) subsequently adds direct-call register/stack/DF
and sampled CW/TOP checks with nine active fault controls per environment.
Its additional execution evidence is separate from LM3's arithmetic record.
