# Native triangle-path CPU cleanup promoted (2026-12-20)

## Change

`src/renderer/r_native_sst_raster.c`, `triangle_packet_shared`: the shared
geometry build already stores `16/area` in `shared->inverse`, but the packet
path divided again before computing gradients. The duplicate x87 division is
gone. When the fused base+lightmap halves describe the same screen triangle,
gradient computation now also skips the planes whose registers the first half
already latched (planes 0-4 and 7). With a raster trace observer installed the
full math still runs, so diagnostic records remain complete. The emitted FIFO
stream is unchanged: the preceding pair-reuse change already suppressed those
register writes.

`src/renderer/r_native_frame.c`, `frame_triangle` vertex loop: the 56-byte
vertex record is fully assigned instead of cleared and then mostly
overwritten, and `oow` is computed once per vertex and reused for the S/T
phase term. Every value written is identical to the previous code.

## Profile basis

The instrumented PROFILE486 owned-SST1 build at HEAD `50c19122` ran
`benchprofile 300` on E1M1 under the pinned
`voodoo1-pentium-200mmx-approx` DOSBox-X profile: 300 frames in 54.742517 s.
Self-time ranking: `native-triangle-submit` 12.96 s (23.7%),
`native-triangle-callback` 8.90 s (16.3%), `native-raster-io` 4.87 s (8.9%),
`native-face-visit` 4.70 s (8.6%), `native-raster-packet` 3.96 s (7.2%),
`native-raster-planes` 2.85 s (5.2%), `native-raster-texture-bind` 2.42 s
(4.4%). The run recorded 7,346,530 profile timer reads; at the 5.779 us
timer-read floor the self times rank work but are not timing evidence. The
receipt is [`out/profile-head-e1m1-20261220-r3`](../../../out/profile-head-e1m1-20261220-r3).

## Matched timing

Uninstrumented `native-engine-smoke` `timedemo demo1` runs (969 frames) under
DOSBox-X 2026.08.31 and the `voodoo1-486dx4-100-approx` evidence profile, three
runs per variant, same executable settings and game data:

| Variant | Samples (s) | Mean (s) | Mean FPS |
| --- | --- | ---: | ---: |
| Control | 207.2, 207.2, 207.2 | 207.2 | 4.676641 |
| Candidate | 207.1, 207.1, 207.1 | 207.1 | 4.678899 |

Pooled mean FPS change: **+0.0483%**. The direction repeated exactly in all
three matched pairs (each pair differs by one 0.1 s timer tick).

The faster `voodoo1-pentium-200mmx-approx` iteration profile cannot resolve the
change: demo1 over six runs per variant gave a control mean of 62.4667 s
against a candidate mean of 62.7333 s (one outlier per variant; both medians
62.3 s), and demo3 gave 81.4 s for all three runs of both variants. Those runs
are retained in [`out/m4-ab-*`](../../../out) and
[`out/m4-ab3-*`](../../../out).

## Exact LFB parity

The frame-300 640x480 RGB565 LFB capture (614,400 bytes) is byte-identical
between control and candidate:

`9006608434DD6A601F30AC375952A662F65212DA9CA2D7C83BC83D8B7BB3AA3F`

This is the same capture cited by the preceding pair-reuse commit. The
`test-native-provider-raster.py` host suite also passes, including the fused
pair final-register and trace assertions. Receipts:
[`out/m4-ab-baseline-lfb300`](../../../out/m4-ab-baseline-lfb300) and
[`out/m4-ab-candidate-lfb300`](../../../out/m4-ab-candidate-lfb300).

## i486 build evidence

Both `native-3dfx` owned-SST1 i486 builds pass the complete executable ISA
gate with zero above-i486, unknown, or exempt instructions: the control links
236,390 instructions and the candidate 236,433, each with 645 startup rows and
9,207 provider instructions. Executable SHA-256 values:

| Variant | Executable SHA-256 |
| --- | --- |
| Control | `9A9450ECC0DE344EE28DF1573238C2D006AC0E64E216C20DC7EFF43EF424ABAE` |
| Candidate | `CF0450F399CC785DF5210B1167D72FE419B74D8AB1F1CE87B5EFE27304A04D09` |

`run-tests.ps1 -HostOnly -NoBootstrap` finished 61 passed, 0 failed.

## Limits

The 0.048% gain is one timer tick on the 0.1 s timedemo counter, repeated in
every matched pair; no minimum percentage is required by policy, but the
effect is small. DOSBox-X does not establish real 486 cycle counts, cache
behavior, or physical Voodoo/486 FPS, and no physical hardware was used. The
faster iterator profile shows no resolvable change, so the accepted figure
rests on the 486 evidence profile.
