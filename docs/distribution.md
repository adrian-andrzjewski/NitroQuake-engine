# Source and executable distribution

The engine is GPL-2.0-or-later, subject to retained individual-file notices and
separately licensed verification references. Game data is not covered by that
grant. Keep PAKs, models/maps, audio/music, game demos/captures, firmware,
vendor SDKs and private benchmark outputs out of public source and artifacts.

The selected distribution strategy is a compatible device layer and
project-owned renderer code. The current `native-3dfx` integration does not yet
follow that strategy: it links an externally supplied custom-license Glide
implementation for emulator development. That build is not approved for
distribution, and the release packager rejects its native manifest. Linux
`sstfb` GPLv2 code is a candidate for a native DOS initialization port, not an
already implemented full Glide runtime. If GPL-2.0-only code is incorporated,
the combined native program uses GPL version 2 while preserving individual-file
notices.

Publish exact corresponding source/build inputs with each executable version.
The modified DJGPP loader needs primary `djlsr205.zip`, the maintained guard
fragment and transformation/build scripts. Include DJGPP notices/acquisition
information, GCC `COPYING.RUNTIME`/`COPYING3` and unchanged `COPYING.CWS` with
CWSDPMI reference/source distribution. ISA proof is not a substitute for these
obligations.

The initial application bundle omits a standalone DPMI executable; users provide
a compatible host. Two tracked CWSDPMI verification binaries have narrow hash
identities and accompanying primary source/notices. Any future runtime bundle
needs a version-specific source/license/notification review. Historical
TCC/TASM makefile references do not authorize tool redistribution.

For commercial/shareware bundling, review the `COPYING.CWS` notification
requirement for reference binaries inside the source archive as well. Omitting
a standalone runtime does not remove obligations for included references.
The selected initial model is a no-charge GPL application/source release,
with separately licensed game data supplied by the user.

The release includes `SOURCE-BUILD.json`, containing source hashes and the
complete recorded optimization inventory. Extract `source.zip` into a fresh
directory and copy that JSON beside `BUILD-DOS.md`; run the supported builder
there. It validates every recorded file and the source file inventory before
using the recorded count/revision. No Git history or private historical
payloads are needed. A normal Git checkout still requires full history;
archive metadata cannot override it or repair a shallow clone.

This is an exact-snapshot reproduction path. To develop modifications, initialize
your own Git history or use a reviewed complete checkout and let the normal
builder derive its new identity. The GPL permits modification; snapshot hashes
prevent modified files from being represented as the unchanged release. Build
IDs/timestamps can differ; the source package is not a bit-identical EXE promise.

Release packaging lives in the independent NitroQuake workspace. From there:

```powershell
python tools/test-distribution.py
python tools/check-distribution.py source --repository quake
python tools/check-distribution.py prepare --engine-repository quake --directory out/release-candidate --build-manifest <build-root>/build-manifest.json --executable <build-root>/quake.exe --djgpp-source <tool-cache>/downloads/djlsr205.zip --review <local-review.json>
python tools/check-distribution.py bundle --engine-repository quake --directory out/release-candidate
```

The gate checks source commit, payload hashes, notices, primary loader source
and declared provenance, not legal title or hardware. Run build/test/ISA gates
and human origin review first. Do not upload an EXE-only CI artifact or private
benchmark ISO. Retain complete source/notices alongside direct downloads for
every released version.

The workspace's `docs/3dfx/licensing-and-distribution.md` contains the full
inventory, evidence, decisions, permission requests and release checklist.
Local packaging does not authorize pushing or publishing.
