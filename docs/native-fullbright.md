# Native fullbright texels

## Implemented behavior

The native Glide world and brush paths now preserve Quake's stock fullbright
palette range, indices **224–255**, in a companion ARGB1555 texture. The alias
skin path builds the same mask after applying its player color translation;
classification always uses the original source index, before translation.
Indices below 224 are transparent in the mask, so the existing texture and
lightmap or vertex-color pass shades them normally.

The mask is generated from all four loaded Quake mip levels. World texture
crops use the same source origin as the base texture and wrap at each mip
level, preserving the selected face's original texel alignment. No mip levels
are synthesized. Textures without fullbright texels retain only their base
allocation and do not issue an overlay draw.

`{` masked textures pass source index 255 as transparent to the mask builder.
That index remains transparent even though it is in the fullbright range, so
the overlay cannot fill holes in grates or fences. Alias skins currently follow
their existing opaque-skin convention, including index 255.

## Glide composition and state

After the regular base and optional lightmap passes, the renderer draws the
fullbright mask using the same projected vertices and texture coordinates.
The overlay uses an equal-depth test, disables depth writes, rejects zero
texture alpha, and selects the texture color without vertex-light modulation.
The standard textured pipeline is restored before the next BSP triangle; the
alias pipeline and its point-filtered single-level state are restored after an
alias overlay. This keeps the mask from changing depth ownership or leaking
state into later surfaces, weapons, and overlays.

Each mask is cached alongside its base texture or alias skin and invalidated
with the same Glide texture-arena generation. If mask preparation or the
companion TMU allocation fails, the lit base texture remains available and the
frame counters report the missing fullbright pass. The renderer does not reset
the whole texture arena to make room for a companion mask.

Turbulent water and sky are intentionally excluded from this first slice to
preserve their current specialized mapping. They need separate evaluation of
the fullbright mask against water warping and sky behavior.

## Validation

`tools/test-native-fullbright.py` compiles the production texture conversion
and the production Glide pipeline state functions with host stubs. It checks
all 256 indices, light-independent masks at four lighting levels, translated
palette colors, masked index 255, four mip levels, wrapped crop origins,
failure atomicity, equal-depth/no-write overlay state, and restoration of the
world and alias pipelines. The state fixture also compiles the production
TMU0 clamp/filter cache helpers, verifies redundant writes are suppressed, and
checks that cache invalidation forces the sampler state to be reissued.
`tools/test-native-brush.py` includes the same
texture fixture and performs the source-bound i486 object audit (79 BSP,
23 mip-conversion, 84 texture-staging, and 1,050 fullbright checks).

These are host data and state tests only. They do not prove pixels on a Voodoo
device, alpha-test behavior in DOSBox-X, texture-memory pressure on low-memory
cards, or frame cost. The DOSBox-X native fullbright capture and physical
Voodoo pixel check remain open. A useful scene should contain an emissive
surface, a darkly lit fullbright texel, a `{` masked surface with source index
255, and neighboring ordinary texels at different light levels.

## Next checks

- [ ] Capture the same Quake view in software and native Glide with `r_fullbright
  0`; verify bright texels remain at palette color while adjacent ordinary
  texels follow lightmaps, and the `{` index-255 hole stays clear.
- [ ] Repeat at multiple mip distances and across a cropped surface boundary.
- [ ] Exercise one-TMU and two-TMU Voodoo configurations and confirm the equal
  depth overlay passes without writing depth.
- [ ] Force low texture memory and confirm only fullbright passes are omitted,
  base surfaces still render, and fallback counters increment.
- [ ] Review fullbright behavior for turbulent water, sky, sprites, particles,
  custom palettes/colormaps, and any alias assets that may encode transparent
  index 255.
- [ ] Measure alias and world pass costs on DOSBox-X and a Pentium-class system.
