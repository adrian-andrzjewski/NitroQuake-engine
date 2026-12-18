# NitroQuake engine

NitroQuake is an independent DOS and 486-focused derivative of id Software's
Quake engine. Its default `i486-release` build keeps Quake's indexed software
renderer and the project's measured engine optimizations. An opt-in
`native-3dfx` build links DOS Glide 2.x and submits supported Quake geometry to
Voodoo Graphics hardware; qualification currently uses DOSBox-X emulation. No
physical Voodoo board is available in this development environment.

This repository contains the engine source, build system, and source-bound ISA
verification tools. Runtime profiling and comparison automation live in the
[NitroQuake workspace repository](https://github.com/adrian-andrzjewski/NitroQuake).

## Build

On Windows with PowerShell 7 and Python 3:

```powershell
pwsh -NoProfile -File tools/bootstrap-dos.ps1
pwsh -NoProfile -File tools/build-dos.ps1 -Configuration i486-release
```

The bootstrap downloads the pinned DJGPP build components. A native Windows GCC
is also required for the host-side source verification tools. See
[BUILD-DOS.md](BUILD-DOS.md) for prerequisites, output locations, and tests.

## Native 3dfx renderer

The software renderer remains the default. Build the project-owned SST-1
backend with `-Configuration native-3dfx -NativeBackend owned-sst1`; it needs
no Glide SDK or library. Full-game emulator qualification is in progress.
The external Glide development backend remains available with `-GlideRoot`.
No Glide source, proprietary Glide binary, or Quake game data is bundled here.
See the [native build instructions](BUILD-DOS.md#optional-native-3dfx-renderer)
and [texture oracle notes](docs/native-glide-texture-oracle.md). DOSBox-X
captures provide emulator evidence only. Physical-board qualification is
unavailable in this environment. QEMU's separate GlidePT API pass-through path
is documented in the [workspace QEMU guide](https://github.com/adrian-andrzjewski/NitroQuake/blob/main/docs/3dfx/qemu-3dfx-arch-workflow.md);
it does not emulate SST-1 registers.

## Game data

This repository does not contain Quake PAK files or other commercial game data.
To run the engine, place legally obtained registered Quake data in the standard
`id1/` directory on the runtime search path. The root `.gitignore` excludes
common game-data formats and the `id1/` directory; keep personal game files
outside version control.

## Licensing

The Quake-derived engine source is licensed under GNU GPL version 2 or, at your
option, any later version. Original copyright notices are retained. Modified
Quake-derived source files carry a NitroQuake change notice; Git history records
the individual changes. Some build-verification references have separate
licenses, documented in [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).

Quake is a trademark of id Software. NitroQuake is independent and is not
affiliated with or endorsed by id Software. Game data and game branding are not
included.
