# Native Glide texture oracle

`r_native_texture_oracle` is an opt-in, one-shot diagnostic for the SST-1
Glide path with one or two TMUs. Its default is `0`.

`r_native_texture_oracle_face` optionally selects the BSP face index to sample.
Its default `0` keeps the first-eligible-face behavior. A positive integer
selects only that exact world face, which is useful when a capture needs to
bind its lightmap inputs to a specific submitted surface.

When enabled, the renderer selects the first opaque, non-turbulent world face
whose texture upload is not cropped. It then re-uploads that face through
`frame_texture_upload` and `frame_lightmap_upload`, derives expected RGB565
values from the production staging buffers, and submits constant-UV patches
through Glide. The one-TMU probe samples base texture, I8 lightmap, and their
product at `(24,24)`, `(64,24)`, and `(104,24)`. The two-TMU probe also samples
the lightmap and product at `(144,24)` and `(184,24)` with a second intensity
and the same base coordinates. It uses the S/T hint installed at Glide startup.
The LFB capture is requested separately with `r_native_lfb_capture 1` and is
read before the buffer swap.

## Build

From the engine checkout, with the public DOS Glide source tree already built:

```powershell
pwsh -NoProfile -File tools/build-dos.ps1 `
  -Configuration native-3dfx -NoBootstrap `
  -GlideRoot D:\path\to\built-glide-source `
  -LocalOutputDirectoryName native3dfx-texture-oracle
```

Replace the placeholder with the public DOS Glide source tree that contains
the built `glide2x\sst1\lib\sst1\libglide2x.a`. The builder runs the linked ISA
checks; do not enable ISA skips for a product build.

## Capture

From the workspace root, using the existing `tools/run-voodoo.py` runner and a
serialized DOSBox-X slot:

```powershell
python tools/run-voodoo.py native-engine-smoke --engine-root quake `
  --executable quake/out/local-native3dfx-texture-oracle/quake.exe `
  --data-root quake/testdata/id1 --map-name start --native-video-mode-index 20 `
  --viewsize 100 --capture-view --freeze-simulation --capture-lfb `
  --texture-oracle --output out/glide-texture-oracle
```

The runner sets `r_native_lfb_capture 1` and `r_native_texture_oracle 1` before
`map start`, saves `NQFRAME.RAW`, and checks the captured RGB565 samples against
the logged CPU texels and its own RGB565 calculation. Add `--voodoo-maxmem` and
use a distinct output directory to exercise the extended two-TMU configuration.

Set `r_native_texture_oracle 2` before map load to request the bank probe. It
requires two TMUs with 4 MiB each. It samples separate tags above and below
2 MiB through both Gu and direct texture binding, then drains and clears the
diagnostic arena. The workspace's `test-voodoo-texture-banks.py` checks the
captured tags, a 2 MiB rejection, and the full scene after cleanup.

## Limits

The oracle covers the selected face, its texture formats, and the constant
coordinates of the sampled patches. The two-TMU receipt reports independent
sampling when its selected intensities produce distinguishable composite
pixels. Texture edges, perspective gradients, and physical SST-1 behavior
require separate validation.

## Host fixture

`python tools/test-native-texture-oracle.py` checks the diagnostic wiring in
the production frame renderer, extracts the production texture-shape, RGB565
packing/compositing, repeat-sampling, and texture-memory admission helpers,
then compiles and runs them as a C89 host fixture. The regular
`tools/run-tests.ps1 -HostOnly` suite includes this gate. It selects a Windows
MinGW GCC or Windows-targeting Zig compiler through
`tools/native_host_test_compiler.py`, and removes its generated fixture files
after the run. This confirms host-side algorithm and state contracts only; it
does not validate Glide, DOS execution, emulated pixels, or a physical card.
