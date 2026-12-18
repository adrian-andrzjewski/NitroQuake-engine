# Third-party notices

## id Software Quake source

The DOS engine is derived from id Software's Quake GPL source release. Original
file notices are retained; `gnu.txt`, `readme.txt`, and `LICENSE` accompany the
source. The license covers the engine code, not Quake's game data or marks. No
PAK files, commercial game assets, original Quake logos, or rendered gameplay
images are distributed. See the [upstream source release](https://github.com/id-Software/Quake).

## CWSDPMI

The maintained DOS DPMI provider and its original comparison executable are
covered by the GPL and Charles W. Sandmann's additional terms in
`tools/isa-provider-reference/primary/COPYING.CWS`. The complete corresponding
source and provider change inputs are kept in
`tools/isa-provider-reference/primary/` and `cpu486-and-hex.s`. The two
executables are retained solely for the DOS runtime/provider verification and
are not Quake game data.

## DJGPP and GCC reference material

Selected DJGPP and GCC source files are included only as reproducibility inputs
for the linked-runtime ISA checks. Their upstream copyright and license files
remain under `tools/isa-runtime-reference/licenses/` and alongside the GCC
reference files. The DJGPP compiler packages and GCC toolchain binaries are not
vendored; the build bootstrap downloads the pinned components from their
upstream distribution sources. DJGPP redistribution guidance is documented by
[DJ Delorie](https://www.delorie.com/djgpp/doc/ug/basics/copy-redist.html).

The Windows host-only DJASM verifier is built from its pinned source and
requires a native Windows GCC. It is generated under `out/` and is not checked
in.

The DOS CPU guard rebuilds the pinned DJGPP loader with the maintained
`tools/dos-cpu-guard.asm` fragment; bootstrap downloads `djlsr205.zip`, and
`tools/dos-cpu-guard.py` contains the reproducible transformation. Original
loader notices are retained. This product includes software developed by
DJ Delorie and contributors to the djgpp project.

## Other tools

DOSBox-X and the optional HX/HDPMI runtime are not included. Obtain them
separately and follow their respective licenses. No vendor executables or
vendor documentation are bundled for the optional HDPMI path.

## Native renderer and public executable packaging

Unmodified Linux `sstfb.c` and `sstfb.h` source references at
`4405c18c95d2d0f99f6c581ef0ee8591a1aa6ccd` are retained under
`tools/native-reference/linux/`, with their original copyright/contributor
notices and `GPL-2.0` license text. These are GPL version 2-only device porting
inputs, excluded from software compilation. See the [native input inventory](docs/native-device.md)
for exact hashes, dependencies, port scope and outstanding acceptance.

Custom/vendor Glide source, SDK headers/libraries and drivers are not approved
product or distribution dependencies. The current `native-3dfx` development
build still links `libglide2x.a` from the external DOS Glide tree for local
emulator validation. Under the current distribution policy that executable is
not a release candidate; the release packager rejects its native build
manifest. The diagnostic `NQ_SST_*` routines are not yet integrated as a full
replacement for the renderer's external Glide calls. A Linux GPLv2 Voodoo1/2
initialization port is a candidate, not an implemented runtime. No license
grant or compatibility conclusion for the linked Glide library is assumed.

Publish complete corresponding engine/build source and primary DJGPP runtime
source with each executable, including the modified loader transformation and
notices. GCC's Runtime Library Exception applies to eligible GCC runtime use;
it does not clear unrelated libraries. Retain unchanged `COPYING.CWS` and
complete accompanying source for the two CWSDPMI verification references;
do not apply the official-binary source exception to the modified provider.

The initial application package omits a standalone DPMI executable. Any future
bundle needs version-specific source, license and notification review. See
[distribution instructions](docs/distribution.md) for the workspace gate,
asset exclusions and required release evidence. No physical 3dfx compatibility
is established by a licensing or packaging check.
