# Target engine/native header contract

Date: 2026-11-20. **I2: compile-only prerequisite**, not an engine adapter,
linked ABI test, geometry policy, software parity or device acceptance.

The existing native library and diagnostic use `-ffreestanding`. The configured
DJGPP headers choose different underlying `int32_t`/`uint32_t` types in hosted
and freestanding translation units. On this target they have the same width:
freestanding uses `int`/`unsigned int`, while hosted headers use `long`/`unsigned
long`. Width alone does not make different C types compatible across an API.
The actual engine's `model_t.surfedges` is `int *`.

The [compile fixture](../tools/tests/native/engine-headers.c) includes the real
engine common/math/memory/BSP/model headers and the real native BSP header.
It verifies type identity, endpoint representation, `medge_t` offsets/stride,
32-bit pointers and the qualified native topology/triangle/workspace layouts.
A syntax-only borrowed-view expression assigns the actual engine `surfedges`
without a cast. It does not dereference a model, validate a face or call the
production topology helper.

[test-native-engine-headers.py](../tools/test-native-engine-headers.py) uses the
existing DOS-toolchain environment and native build flags. Four accepted cases
cover C99/GNU99 and both engine-first/native-first include orders. Two hosted
negative controls reject the incompatible types. A third hosted control adds a
pointer cast: it still rejects the type contract, demonstrating that a cast is
not an integration remedy. Rejection must name the actual signed and unsigned
type guards, not merely fail because of an unrelated compiler/include error.

Every case records its command/result, fixture and compiler hashes, compiler-
reported include paths and their content hashes. The aggregate also binds the
runner, native flags, toolchain manifest and environment helper. Dependencies
come from the actual compiler include trace, including its target headers;
there are no copied or modeled engine structures. No object, executable,
source/ISA proof or instruction audit is produced by `-fsyntax-only`.

Run from the engine checkout:

```text
python tools/test-native-engine-headers.py
python tools/test-native-engine-headers.py --tool-root <existing-DOS-tools>
```

The future engine adapter must deliberately use a compatible native-header
translation-unit contract and validate signed ranges before producing a view.
Do not include these native interfaces in arbitrary hosted units and cast
away incompatibilities. This test does not alter public software flags, model
layouts or existing native declarations, and it does not solve lifetime,
visibility, geometry or resource ownership. Those remain separate roadmap items.

## Validation

Four accepts and three specific rejects pass in the isolated worktree and in
the canonical engine checkout. The canonical receipt is
`out/native-engine-headers-pvyc0653/report.json`; its identity is recorded in
the workspace's parallel-development handoff. The normal toolchain-dependent
host gates register this test; `-HostOnly` retains its existing toolchain-free
scope. PowerShell parsing of the updated runner succeeds.
This test checks compilation and static layout/type assertions only; there is
no claim about actual argument passing, linkage, target execution, visual
results, physical hardware or performance.
