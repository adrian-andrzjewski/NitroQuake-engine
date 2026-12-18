# Shared DOS CPU observer tooling

Date: 2026-11-20. **DQ1 complete.** This is test infrastructure for executing
existing CPU code under DJGPP/DPMI, not a renderer backend or hardware feature.

The [shared helper](../tools/_dos_observer.py) owns complete-image qualification
and isolated launch for the existing particle and PVS observers. Each caller
still owns fixture generation, compile options, source inventory, executable
and guest filenames, strict ordered log validation and result interpretation.
There is no generic rendering interface or new shipping source selection.

`qualify` proves the exact caller-compiled objects, links them in their original
order, installs the existing pre-DPMI i486/x87 guard and runs the complete
relocated/startup/provider verifier. `snapshot` checks the declared CPU-only
kind, current sources/includes, exact image, source-bound i486 linked proof,
all three direct proof hashes/bindings and provider identity. The helper's
source hash joins each observer manifest's inputs.

Launch uses a new private mount containing only the observer, qualified provider
and commands. Copied inputs must match hashes captured before staging. This
also corrects the old particle runner's weaker source-versus-copy comparison,
which could accept both changing together after preflight. The manifest bytes
must match the in-memory preflight metadata. A profile with guest commands or
host Glide forwarding is rejected. Only the process started by the helper can
be terminated on timeout; partial evidence and a failed receipt are retained.
Guest/process success and the caller's complete validation are both required.

Eight helper tests cover valid snapshots, wrong kind/readiness/renderer, source/
header/image/provider mutation, direct-proof mutation/exemptions, wrong linked
CPU/image, staging races, profile commands and caller-validator failure. The
existing ten particle/seven PVS receipt tests pass. The helper test is registered
for the host-only runner. Script parsing and source-layout checks also pass.

## Fresh acceptance

All three existing observer configurations were rebuilt and run under pinned
DOSBox-X 2026.08.31, normal 486/387, 33445 cycles, 32 MiB, software Voodoo1,
`glide=false` and SDL dummy video/audio. No game assets were staged. Fixture
sources, compiler selections and guest case protocols are unchanged.

| Engine-relative build | EXE SHA-256 | Relocated instructions |
| --- | --- | ---: |
| `out/dq1/particle/build/NQPART.EXE` | `837a09baff9dbc87420d9aa740a0d2952a05144e5bd570256f15b8dd9691741a` | 21899 |
| `out/dq1/particle-zero/build/NQPART.EXE` | `72238d8bd87bba4117bebcce3f72595b828a1e854a2edac934d113994108557f` | 21320 |
| `out/dq1/visibility/build/NQVIS.EXE` | `e083fe3a39dc498c2d5bd481f3a0c02bbd2727d3e6143562b8d97d8f58213f24` | 19373 |

Each complete image has 645 qualified startup rows and 9207 provider
instructions, zero exemptions. The particle variants repeat 416 total calls;
both ordered logs have SHA-256
`4ab6fc3691531f52f05b29c1404243712e8c9fbf230ca05502940ac2fb68afac`.
PVS repeats 19008 scenarios/57024 calls and five ABI fault controls; its log
retains SHA-256 `ebb7f2e2012789873b2ee33408d5bdb86c6fd1747fb6dd48cc0abb62d61e93e6`.
Both PVS project objects match the retained PV2 objects byte for byte.

Private `out/dq1/acceptance.json`, SHA-256
`cb0d4ab30400e5eb2ba02692e663596291c6b7d00eb11da55b39498c6b6ffe1f`,
rechecks current tooling, all image/source/direct-proof identities, the three
runtime receipts and exact log protocols. Historical manifests remain bound
to their original tool versions; they are not relabeled as fresh runs.

Production `src/`, library exports, engine bindings and software profiles are
unchanged. DQ1 does not execute the native driver fault matrix, test a GPU,
initialize TREX, prove real MS-DOS/486 compatibility or measure performance.
The next independent step is a CPU observer for that existing fault matrix.

## DQ3: bind project artifacts before launch

The pre-DQ3 helper accepted a changed private `fixture.c` while its generated
source hash no longer matched. The executable and direct ISA proofs were
unchanged; this was a provenance/preflight gap, not modified guest execution.
The control restored the source exactly. Private workspace
`out/dq3-before-n35o73cs/before.json`, SHA-256
`6c30b71363c989eef3bcecfd8f1b3e2fb97237a4095c24e1d47254fc76719cbb`,
records the reproduction against the LM4 C image and engine `954b7cf` helper.

Qualification now checks the input inventory against its source-proof index,
then binds original source, compiler assembly, native objects, saved C/assembly,
annotated assembly/objects, project proofs, annotation policy and merged proof
inventory. The resulting hash map is embedded in the linked report before the
driver hashes that report into its manifest. Launch preflight requires every
recorded artifact to match before creating the guest mount or starting DOSBox-X.
Changed project input during qualification fails against its recorded proof hash.

Earlier observer records remain historical; rebuilding is required after the
helper changes. An absent/empty project binding explicitly requests a rebuild.
Keep the build's source/listing/object/proof artifacts with its development
receipt; restore missing artifacts exactly or rebuild before using this launcher.
This is local artifact integrity, not signed provenance, a proof of C compiler
correctness or a lock preventing future edits after the preflight snapshot.
All existing executable/startup/provider and maintained-header checks remain.
No runtime dependency or production engine binding changes.

Fifteen helper tests cover the existing gates plus original/saved/annotated
input mutation, incomplete inventories, mismatched source proofs, absent
binding and rejection before staging/launch. Their synthetic metadata fixtures
test identity checks, not actual COFF/ISA validity. Actual acceptance requires
fresh complete-image proofs and DOS runs for both particle variants, visibility,
control fault model and both LM4 lighting variants, with unchanged project
objects/guest protocols and real-artifact negative controls.

### DQ3 acceptance

All six configurations were freshly qualified and executed in the isolated
normal-core 486/387 DOSBox-X profile. Each image retains 645 startup rows,
9207 provider instructions and zero exemptions:

| Observer | Relocated instructions | Bound project artifacts | Unchanged project objects |
| --- | ---: | ---: | ---: |
| Particle | 21899 | 27 | 3 |
| Particle, zero-XY | 21320 | 27 | 3 |
| Visibility | 19373 | 19 | 2 |
| Control fault model | 26976 | 28 | 3 |
| LM4 C | 70231 | 19 | 2 |
| LM4 selected ASM | 70702 | 26 | 3 |

All sixteen project objects and ordered guest logs match the prior controls.
The original particle/PVS counts, control model's 1998/260 cases and assertion
negative, and both LM4 matrices/direct-call/fault controls pass. These are
independently qualified new images; whole-executable byte identity is not claimed.

Ten real private artifacts (generated source, native listing/object, inventory,
project proof/index, saved/annotated listing/object and merged proof inventory)
were mutated one at a time. Every mutation failed specifically at project
identity checking, before drive creation or emulator launch, and was restored
exactly. A separate actual-source mutation after its existing COFF proof is
rejected during qualification capture as well. No altered program was executed.

| Private receipt | SHA-256 |
| --- | --- |
| Engine `out/dq3-observers-3h48js3s/regression.json` | `267dcdecabbbbfec2bf39061f333cac52725fd485251dfb0400f1d5ad7f95a44` |
| Workspace `out/dq3-validation/acceptance.json` | `f1bf348c645381a00a050cfaba58a7f53b64c04d5fce4a8e8ac91f22048e46d5` |
| Workspace `out/dq3-validation/qualification-control.json` | `22b5c970e1b02fc497cc4c08309fc84e4794bb5a1ccceee9728eba4460276e67` |
| Workspace `out/dq3-validation/qualification-control.json` | `22b5c970e1b02fc497cc4c08309fc84e4794bb5a1ccceee9728eba4460276e67` |

The aggregate rechecks current source/header/image/project/direct-proof bindings,
all six receipts, sixteen objects and exact prior log identities. Fifteen helper,
39 protocol and sixteen ownership tests pass. Production `src/`, public software
profiles, ABI fixture algorithms and pinned runtime are unchanged. DQ3 accepts
this preflight correction only; TMU startup, native game rendering, physical
hardware and performance remain outside it.

The follow-on [DV3 control observer](native-control-failures.md#dv3-execute-the-fault-model-under-dosdpmi)
now uses the same helper for actual 32-bit guest execution of that matrix and
an intentionally failing assertion control. Its qualification and limited
scope are recorded separately from DQ1's three existing observers above.
