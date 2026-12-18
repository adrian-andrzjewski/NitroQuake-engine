# Owned raster finite-check profile (2026-12-15)

<!-- optimization-attempts: none -->

## Candidate

`src/renderer/r_native_sst_raster.c` now rejects non-finite `float` values by
checking the IEEE-754 binary32 exponent bits already exposed by the file's
`bits()` helper. The prior predicate used two x87 range comparisons against
`FLT_MAX`. On the DOS i486 target, exponent `0xff` denotes either infinity or
NaN, so both predicates reject the same inputs. The change leaves accepted
finite values and the raster output path unchanged.

This report records a diagnostic candidate. It does not classify the change as
an accepted or rejected performance optimization: the available timing is from
an instrumented renderer profile, and no matched uninstrumented product
benchmark was run.

## Correctness and i486 build

The focused host provider-raster suite passed 1,000 fractional-plane cases,
six triangle permutations, shared W, flat/texture state, FIFO credits/timeouts,
injected I/O faults, clear, and quarantine. Its retained report is
[`provider-raster-report.json`](../../out/native-provider-raster-sygl36e4/provider-raster-report.json).

The normal owned-SST-1 product build passed the strict i486 gates: 234,288
linked instructions, 645 startup code rows, and 9,207 external-provider
instructions; no above-i486, unknown, or exempt instruction was reported. The
build manifest is
[`build-manifest.json`](../../out/local-local-owned-head-finite-bits-product-20261215/build-manifest.json).

## Matched instrumented profile

The baseline and candidate used pinned DOSBox-X 2026.10.01, the
`voodoo1-486dx4-100-approx` profile, standard 4 MiB single-TMU Voodoo1
emulation, E1M1, mode 20 (640x480), and 32 demo frames. The baseline was the
unmodified `234928d5` source build. The candidate changed only the finite-value
predicate described above. All runs had 852,772 profile timer reads, zero
stack overflows, and zero discarded scopes.

| Build | Elapsed | FPS | Corrected triangle-submit cost | Corrected raster-plane cost |
|---|---:|---:|---:|---:|
| Baseline | 17.663410 s | 1.811655 | 80.1972 ms/frame | 15.0842 ms/frame |
| Candidate, run 1 | 17.328880 s | 1.846628 | 73.8754 ms/frame | 11.6096 ms/frame |
| Candidate, run 2 | 17.328882 s | 1.846628 | 73.8765 ms/frame | 11.6115 ms/frame |

Both candidate runs recorded the same work counts as baseline: 24,384 triangle
callbacks, 49,728 triangle submissions, and 50,556 native raster submissions.
Candidate elapsed time repeated within 2 microseconds. The two candidate scope
costs are within 0.002 ms/frame of each other. Scope costs subtract the
5.779-microsecond timer-read floor recorded by the profiler.

The single baseline-to-candidate run comparison is 1.89% lower elapsed time;
the corrected triangle-submit scope is about 7.88% lower, and raster-plane
setup about 23.03% lower. These are diagnostic results, not accepted product
performance: instrumentation is intrusive, only one baseline profile was
captured, and the runner does not assert renderer selection for profile builds.
The reports are
[`baseline receipt`](../../../out/current-head-owned-raster-profile-e1m1-640x480-234928d5-20261215/verification.json),
[`candidate receipt`](../../../out/current-head-owned-raster-profile-e1m1-640x480-234928d5-20261215-finite-bits/verification.json),
and [`candidate repeat receipt`](../../../out/current-head-owned-raster-profile-e1m1-640x480-234928d5-20261215-finite-bits-repeat/verification.json).

## Product-path emulator capture

The non-instrumented product selected emulator Glide and completed E1M1 frame
31 under the same Voodoo1 emulator with a 2 MiB per-TMU Glide allocation cap.
The receipt reports 233 BSP faces, 756 triangles, 756 lightmap passes, one TMU,
and zero lightmap, texture, or unsupported-face fallbacks. Its 640x480 RGB565
LFB is 614,400 bytes with stride 2,048; the raw capture SHA-256 is
`3218EECBF8F186A88079750B7FC9EEAE45C60654755F3337E170294CB9FD316C`.
This confirms the product path rendered a populated scene in DOSBox-X. Pixel
parity with another build was not tested. See the
[`product LFB receipt`](../../../out/current-head-owned-finite-bits-product-lfb-e1m1-20261215/verification.json)
and [captured PNG](../../../out/current-head-owned-finite-bits-product-lfb-e1m1-20261215/drive/NQFRAME.PNG).

## Disposition and limits

Retain the equivalent finite-value predicate in the owned raster hot path.
The host regression suite, strict i486 product build, and non-instrumented
emulated Glide frame all pass. Keep the 486 performance score unchanged until
matched uninstrumented product timings and broader replay coverage are
available. The agreed validation scope is emulator-only; physical Voodoo
testing is out of scope and is not treated as a remaining project gate. No
physical-card behavior is claimed.
