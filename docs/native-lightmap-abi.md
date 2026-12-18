# DOS lighting call contract (LM4)

This extends [LM2/LM3](native-lightmap-dos.md) with direct calls to existing
lighting functions. It changes test tooling only. The TMU, native raw-energy
consumer and GPU lighting gates remain open.

## Scope and acceptance

Use `test-lightmap-dos.py --abi` for C and add `--asm-leaves` for the three
existing ASM leaves. Both variants still execute the original 322-check matrix
and mismatch negative. The ABI variant adds 74 independently checked calls per
x87 environment (888 per image):

- Three normalization calls: fourteen threshold values, zero and negative count.
- Twenty-one fused calls: counts 1/2/3/4/5/17/289, maps 2/3/4.
- Forty-eight dynamic sample rectangles: tails, fractional T crossing zero,
  no/partial/full contributions and valid all-lit optimization inputs.
- One C dispatcher and one C animation call with real target globals/layouts.

The additional C sample reference is source-extracted from the existing
`R_AddDynamicLightSamples_C`, normally selected by assembly orchestration.
Its seven-word signature contains two floats. The ASM kernel instead takes
nine words with integer S/T plus floating T and an all-lit argument. Each
signature is marshalled separately; they are not interchangeable. Integer and
rational oracles verify every output sample and guards. C contribution status
is exact; ASM retains its documented zero/nonzero contract. Fixture storage and
inputs are synthetic; the actual engine functions and declarations are reused.

The test-only assembly observer checks EBX/ESI/EDI/EBP, post-call ESP, clear DF,
x87 control word, x87 TOP and stack guards. It saves/restores the caller's
registers, ESP, DF and control word so a known failed control can be reported.
Nine deliberately broken callees must return their distinct failure bits in
each environment: 108 negative controls per image. The TOP negative pushes
one private value, which its caller explicitly pops. The observer cannot
recover arbitrary lost x87 values or a callee that never returns.

This is a private, single-threaded, nonreentrant diagnostic, not an engine
dispatch interface. CW and TOP are sampled; full x87 register/tag/status or
general ABI equivalence is not claimed. Whole assembly orchestration, physical
hardware, GPU output and performance are outside this acceptance.

## Reproduce

From the engine directory, choose a fresh output path:

```powershell
$tools = Join-Path $env:LOCALAPPDATA '486quake/tools'
$env:SDL_VIDEODRIVER = 'dummy'
$env:SDL_AUDIODRIVER = 'dummy'
python tools/test-lightmap-dos.py --abi --asm-leaves `
  --output out/lightmap-abi/build `
  --host-compiler "$tools/host-tools/winlibs-gcc-12.2.0/mingw64/bin/gcc.exe" `
  --dosbox "$tools/dosbox-x-2026.08.31/dosbox-x.exe" `
  --profile ../tools/dosbox-x-voodoo.conf
```

Omit `--asm-leaves` for C. Omit both emulator arguments for build/ISA proof
only. Actual DOS acceptance requires twelve PC/RC case pairs, 888 calls,
108 negative controls, empty positive error output and the actual mismatch
negative. An ordinary LM3 receipt cannot satisfy the ABI variant. CI's two
complete-image lighting gates now include this variant; default non-ABI
protocols remain supported. No assets or vendor Glide runtime are staged.

All project objects, startup and the maintained DPMI provider require the
existing complete i486 proof with zero exemptions. Acceptance is recorded
only after both current C and ASM images execute successfully in DOSBox-X.

## Accepted execution

Both final images pass 3864 legacy oracle/guard checks, 888 direct-call checks
and 108 distinct fault-control invocations under the normal 486/387, 32 MiB,
33445-cycle DOSBox-X profile. C/ASM image proofs cover 70231/70702 relocated
instructions, each with 645 startup rows and 9207 provider instructions and
zero exemptions. Twelve protocol/eight shared-helper controls, native ownership,
source layout and runner parsing pass. The default host fixture remains
byte-identical to LM1; the selected production ASM object remains identical
to LM3. All production sources and public software profiles are unchanged.

| Private artifact | SHA-256 |
| --- | --- |
| Engine `out/lightmap-lm4-final-c/build/NQLIGHT.EXE` | `dd6a55af8dbe584533dea6211d70c473265056f563e6a4a8db3f6c412f82b724` |
| Adjacent C manifest | `963ac7cbca78b6fc653c9f52187e2f22ad6876dca510b07076a8fa27d7511f54` |
| Adjacent C runtime receipt | `2c4912d6773ddb8121c0f16b1b20633df0b4b2f4556da6a7093a015969c7b4f9` |
| Engine `out/lightmap-lm4-final-asm/build/NQLIGHT.EXE` | `8998c38bfbd8057cf28702223dd138bb0fee4cbfd02ee10e5803a759b22ab81e` |
| Adjacent ASM manifest | `d17f287fe89dceffc54b1089f007c903d7c41a9fc58a8c7cd60e7e6a926d8235` |
| Adjacent ASM runtime receipt | `b08371b18706a3ffa3ef902cb9a48006bb0f3927eda79c30f74252891f8d4d20` |
| Workspace `out/lm4-validation/acceptance.json` | `1cbd2ce9d4897a64f339dd238a24bc9bc52c2d7a1b150a8d03c9a9149ea7203e` |

The aggregate regenerates both fixtures/case tables, binds all seven extracted
function bodies, actual headers and source/object/assembly proofs, checks
exact guest protocols, and compares the common ABI/production ASM objects.
Fresh native camera/no-card regressions reuse the qualified DQ2 GPU image;
twenty untextured scenes retain their exact prior color/depth oracles.
This separate result is not native Quake or GPU lighting acceptance.

Early compile/fixture failures remain unaccepted evidence. The direct dispatcher
fixture initially omitted its prepared lightstyle weights; its oracle rejected
the ambient-only result. Explicit weights corrected the fixture, without
changing engine behavior. LM4 is complete for the stated bounded call contract;
the raw-energy consumer, whole-ASM, TMU and physical gates remain open.
