<#
.SYNOPSIS
    Internal selector-driven build backend for benchmark and comparison tooling.

.DESCRIPTION
    This is not the shipping build interface. The supported product configurations
    are exposed by build-dos.ps1; benchmark runners own per-routine selectors,
    experimental variants, and dead-scratch probes.
#>
[CmdletBinding()]
param(
    [switch]$Clean,
    [switch]$Benchmark,
    [switch]$Instrumentation,
    [switch]$MemoryAllocationTrace,
    [switch]$NoBootstrap,
    # Minimum CPU the build targets. i486 is the default and retained release
    # profile; i386 is a separate, separately audited codepath whose object
    # directory and executable never share the i486 output tree. Both targets'
    # resolved flags and paths are pinned in tools\test-build-dos.py.
    [ValidateSet('i486', 'i386')]
    [string]$CpuTarget = 'i486',
    # Print the resolved flag lists and output paths as JSON and exit without
    # compiling.  tools\test-build-dos.py drives this so the i486 flag lists can
    # be golden-pinned without the guard having to re-implement the profile
    # suffix arithmetic.
    [switch]$DumpFlags,
    # Blocking ISA gate. On by default: audit the selected objects and compare
    # the linked i486 executable against every mapped input .text contribution.
    # The object audit also ratchets above-target encodings against
    # tools\golden\isa-baseline.json. -SkipIsaAudit disables these promotion
    # checks and is only for quantifying a residual.
    [switch]$SkipIsaAudit,
    # Ratchet the ISA baseline down to whatever this build just produced.  Read
    # the diff afterwards: --record on a release gate can hide a regression, so
    # the recorded figures must be checked against the ones you meant to change.
    [switch]$RecordIsaBaseline,
    [ValidateSet('baseline', 'aggressive')]
    [string]$OptimizationProfile = 'aggressive',
    [ValidateSet(64, 128, 256)]
    [int]$TextureAxisCacheEntries = 256,
    [ValidateSet('c', 'asm')]
    [string]$TextureAxisImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SurfaceCacheImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SurfaceDrawImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SurfaceZGradientImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SurfaceGradientImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SurfaceDispatcherImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$MipLevelImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$MemoryImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$FillRectImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$ZPointImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$SkySpanImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$WarpScreenImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SolidSurfaceImplementation = 'c',
    [ValidateSet('c', 'asm', 'stosb', 'pair', 'quad', 'octa', 'twelve', 'fourteen', 'fourteen-stosb')]
    [string]$TurbulentImplementation = 'stosb',
    [ValidateSet('c', 'asm')]
    [string]$TurbulentScanImplementation = 'c',
    [ValidateSet('byte', 'word', 'dword', 'loop', 'stosw')]
    [string]$TextureSpanStores = 'word',
    [ValidateSet('control', 'word')]
    [string]$TextureSpanTailStores = 'control',
    [ValidateSet('control', 'norowcross')]
    [string]$TextureSpanRowPath = 'control',
    [ValidateSet('control', 'zerot')]
    [string]$TextureSpanTZeroPath = 'control',
    [ValidateSet('control', 'zerot')]
    [string]$TextureSpanTailTZeroPath = 'control',
    [ValidateSet('control', 'nofxch')]
    [string]$ZSpanStartSchedule = 'control',
    [ValidateSet('control', 'loadfirst')]
    [string]$TextureSpanLoadOrder = 'control',
    [ValidateSet('control')]
    [string]$TextureSpanAddressing = 'control',
    [ValidateSet('control', 'branch')]
    [string]$AliasSpanAddressing = 'control',
    [ValidateSet('control', 'unroll4', 'unroll8', 'unroll16')]
    [string]$SurfaceBlockMip0Rows = 'unroll16',
    [ValidateSet('control', 'fast')]
    [string]$SurfaceBlockMip0HorizontalFlat = 'fast',
    [ValidateSet('control', 'unroll8')]
    [string]$SurfaceBlockMip1Rows = 'unroll8',
    [ValidateSet('control', 'fast')]
    [string]$SurfaceBlockMip1HorizontalFlat = 'fast',
    # Hoist the mip-1 flat row's colormap-index byte moves to the top of the
    # row.  Only has an effect when the flat path is on.
    [ValidateSet('control', 'hoist')]
    [string]$SurfaceBlockMip1IndexHoist = 'hoist',
    # Dead-scratch probe over one edge-scan block.  Duplicates a fixed,
    # side-effect-free instruction sequence at that block's inner point and
    # discards the result, so the timedemo delta prices those instructions.
    # Never a candidate: the probe only measures.  'control' is the release
    # path and must assemble instruction-for-instruction identically.
    [ValidateSet('control', 'entry', 'step', 'trailing', 'emit', 'insert', 'sort', 'newtop', 'leadin', 'insertexit')]
    [string]$EdgeScanProbe = 'control',
    # Dead-scratch probe at the head of the span16 per-segment setup.
    # $-O3 does not touch this file; the probe is assembler.
    [ValidateSet('control', 'setup')]
    [string]$SpanSetupProbe = 'control',
    # Dead-scratch probe over one block of R_RenderFace's C scaffolding.
    # $-O3 deletes a dead store, so the probe accumulates into a reported
    # global instead. Measurement only, never a candidate.
    [ValidateSet('control', 'prologue', 'edgeval')]
    [string]$RenderFaceProbe = 'control',
    [ValidateSet('control', 'setup')]
    [string]$AliasGlueProbe = 'control',
    [string]$AliasProjectImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasBBoxProjectImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasTransformFinalImplementation = 'asm',
    [ValidateSet('control', 'local', 'asm')]
    [string]$AliasPrepareImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasClipImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$AliasClipZImplementation = 'c',
    [ValidateSet('c', 'special', 'asm')]
    [string]$AliasMatrixCompositionImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasSetupLightingImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$AliasSetupFrameImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$AliasSetupSkinImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$AliasGradientImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasLineScanImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasEdgeTableImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasSkinTableImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$AliasRasterizeImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$TextureAnimationImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$LightMapNormalizeImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$LightMapStylesImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$FusedLightMapImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$DynamicLightImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$DynamicLightOrchestrationImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$DynamicLightPushImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$DlightContributesImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$MarkLightsImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$LightMapBuildImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$BspPlaneDotImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$BspClipImplementation = 'c',
    [ValidateSet('control', 'local')]
    [string]$BspFrameCountImplementation = 'local',
    [ValidateSet('c', 'asm')]
    [string]$BspWalkImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ParticleUpdateImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ParticleDrawImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$DamageParseImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ParticleExplosionImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ParseParticleEffectImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RunParticleEffectImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$EntityParticlesImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ParticleExplosion2Implementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$BlobExplosionImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$LavaSplashImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$TeleportSplashImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RocketTrailImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteBeamImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteClipImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteFrameImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteGradientImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteScanLeftImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteScanRightImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteDrawImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteSetupImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SpriteOrientationImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RenderMathImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$AnimatedLightImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$PointLightImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$FrameControlImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$LineGraphImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$TimeGraphImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$PaletteImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$MathClosureImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$VisibilityImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$PublicBindingsImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SkyImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RenderDispatchImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$DrawingDriverImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ViewControlImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$DrawingImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ConsoleImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenNotifyImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenCenterStringImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenEraseCenterStringImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenConsoleSetupImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenRefdefImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenDrawRamImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenOverlaysImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenUpdateImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenNetImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScreenTurtleImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ChaseImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$HullCheckImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [ValidateSet('c', 'asm')]
    [string]$HullForEntityImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ClipMoveToEntityImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ClipToLinksImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$FindTouchedLeafsImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$AliasControlImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$AliasStatsImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$PrintTimesImplementation = 'c',
    [ValidateSet(
        'c', 'asm', 'asm-fixture',
        'rotation', 'efrags', 'edges',
        'rotation-efrags', 'rotation-edges', 'efrags-edges'
    )]
    [string]$WorldControlImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RenderWorldImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RenderFaceImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RenderBmodelFaceImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$BmodelPolygonClipImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SolidClippedSubmodelPolygonsImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SubmodelPolygonsImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ZSubmodelPolygonsImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$TransformFrustumImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$TransformPlaneImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$EdgeDrawingImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$ScanEdgesImplementation = 'c',
    [ValidateSet('legacy', 'c', 'asm')]
    [string]$EdgeListMaintenanceImplementation = 'legacy',
    [ValidateSet('c', 'asm')]
    [string]$BackwardSpansImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$EfragStoreImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$EmitCachedEdgeImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$RenderPolyImplementation = 'asm',
    [ValidateSet('c', 'asm')]
    [string]$SbarPrimitiveImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$SbarDrawImplementation = 'c',
    [ValidateSet('c', 'asm')]
    [string]$SbarInventoryImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$SbarFragsImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$PlayerTranslationImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheCheckImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheAllocImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheMoveImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheFreeImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheFreeHighImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheFreeLowImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$CacheTryAllocImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$HunkMarkReleaseImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$HunkTempAllocImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$HunkNamedAllocImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$ZoneHeapImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VesaCopyRectsImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VesaSwapBuffersImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VgaPresentationImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VesaPaletteImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VesaDefaultModeImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VesaLifecycleImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VesaWaitImplementation = 'c',
    [ValidateSet('c', 'asm', 'asm-fixture')]
    [string]$VideoUpdateImplementation = 'c',
    [ValidateSet('control', 'skipzero')]
    [string]$GibTrailHorizontalIntegration = 'control',
    [string]$ToolRoot,
    # Optional Windows GCC used to build the host-side DJASM CPU-guard tool.
    [string]$HostCompiler,
    # Isolated, non-promotion output for explicitly skipped i486 diagnostics.
    # The resolved path must remain below this checkout's out\.
    [string]$DiagnosticOutputRoot,
    # Put an audited i486 build in a direct child of out\local-<name>.
    # This avoids externally redirected long-profile paths when needed.
    [string]$LocalOutputDirectoryName,
    [switch]$ConsoleOutputOnlyBenchmark,
    # Explicit i486 full-game link with the engine-owned BSP bridge and public
    # DOS Glide 2.x SST-1 library. Glide source/library is supplied separately.
    [switch]$Native3dfxEngine,
    [switch]$OwnedSst1,
    [string]$GlideRoot,
    # Optional QEMU-3dfx-Arch GlidePT wrapper source. This produces a separate
    # HLE executable whose wrapper object is compiled, source-proved, and linked
    # directly into the game; no DXE loader is required at guest startup.
    [string]$QemuGlideSourceRoot,
    [string]$QemuGlideWrapperDirectory
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'selectors.ps1')
Set-DefaultI486AssemblySelectors -CpuTarget $CpuTarget -BoundParameters $PSBoundParameters

if ($OwnedSst1 -and -not $Native3dfxEngine) {
    throw '-OwnedSst1 requires -Native3dfxEngine.'
}
if ($Native3dfxEngine) {
    # The native renderer replaces the framebuffer drawing and presentation
    # sinks. Keep these calls on their C entry points so they reach the Glide
    # overlay and grBufferSwap hooks below; the measured VGA assembly entry
    # points write directly to the software framebuffer and bypass both.
    $nativeCEntryPointSelectors = @(
        # Alias models currently terminate in the software rasterizer. Keep
        # their Quake-side transform/clip path in C so the D_PolysetDraw sites
        # can submit prepared triangles to Glide. The normal DOS profile keeps
        # its measured assembly implementation.
        'AliasControlImplementation',
        'AliasClipImplementation',
        'AliasClipZImplementation',
        'FrameControlImplementation',
        'SpriteDrawImplementation',
        'ParticleUpdateImplementation',
        'ParticleDrawImplementation',
        'ConsoleImplementation',
        'DrawingDriverImplementation',
        'DrawingImplementation',
        'ScreenNotifyImplementation',
        'ScreenCenterStringImplementation',
        'ScreenEraseCenterStringImplementation',
        'ScreenConsoleSetupImplementation',
        'ScreenDrawRamImplementation',
        'ScreenOverlaysImplementation',
        'ScreenNetImplementation',
        'ScreenTurtleImplementation',
        'ScreenUpdateImplementation',
        'ViewControlImplementation',
        'SbarPrimitiveImplementation',
        'SbarDrawImplementation',
        'SbarInventoryImplementation',
        'SbarFragsImplementation',
        'VideoUpdateImplementation'
    )
    foreach ($selectorName in $nativeCEntryPointSelectors) {
        $selectorValue = Get-Variable -Name $selectorName -ValueOnly -ErrorAction Stop
        if ($PSBoundParameters.ContainsKey($selectorName) -and $selectorValue -ne 'c') {
            throw "-Native3dfxEngine requires -$selectorName c so rendering calls reach the Glide integration."
        }
        Set-Variable -Name $selectorName -Value 'c'
    }
}

if ($AliasClipZImplementation -eq 'asm' -and $AliasClipImplementation -ne 'asm') {
    throw '-AliasClipZImplementation asm requires -AliasClipImplementation asm.'
}

if ($Instrumentation -and -not $Benchmark) {
    throw 'Profile builds require -Benchmark.'
}
if ($ConsoleOutputOnlyBenchmark -and -not $Benchmark) {
    throw '-ConsoleOutputOnlyBenchmark requires -Benchmark.'
}
if ($MemoryAllocationTrace -and ($Benchmark -or $Instrumentation)) {
    throw '-MemoryAllocationTrace is a standalone diagnostic build mode.'
}
if ($MemoryAllocationTrace -and [string]::IsNullOrWhiteSpace($LocalOutputDirectoryName)) {
    throw '-MemoryAllocationTrace requires -LocalOutputDirectoryName to isolate its executable and manifest.'
}
if ($Native3dfxEngine) {
    # Keep coarse hotspot profiling available on the owned SST-1 development
    # backend. The supported build-dos.ps1 product interface never exposes the
    # benchmark/profile switches, so release artifacts remain unchanged.
    if ($CpuTarget -ne 'i486') {
        throw '-Native3dfxEngine requires -CpuTarget i486.'
    }
    if (($Benchmark -xor $Instrumentation) -or $MemoryAllocationTrace -or $ConsoleOutputOnlyBenchmark) {
        throw '-Native3dfxEngine profiling requires -Benchmark and -Instrumentation together; memory-trace and console-only benchmark modes are unavailable.'
    }
    if ($SkipIsaAudit -or $RecordIsaBaseline) {
        throw '-Native3dfxEngine requires the normal ISA audit and must not record a baseline.'
    }
    if (-not [string]::IsNullOrWhiteSpace($DiagnosticOutputRoot)) {
        throw '-Native3dfxEngine cannot use the skipped-audit diagnostic output root.'
    }
    if ($OwnedSst1) {
        if (-not [string]::IsNullOrWhiteSpace($GlideRoot) -or
            -not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot) -or
            -not [string]::IsNullOrWhiteSpace($QemuGlideWrapperDirectory)) {
            throw 'The owned SST-1 backend cannot use external Glide inputs.'
        }
        $glideLibrary = $null
    }
    else {
    if ([string]::IsNullOrWhiteSpace($GlideRoot)) {
        throw '-Native3dfxEngine requires -GlideRoot pointing to a built public DOS Glide 2.x source tree.'
    }
    $GlideRoot = [IO.Path]::GetFullPath($GlideRoot)
    $glideSourceRoot = Join-Path $GlideRoot 'glide2x\sst1\glide\src'
    $glideMiscRoot = Join-Path $GlideRoot 'swlibs\fxmisc'
    $glideInitRoot = Join-Path $GlideRoot 'glide2x\sst1\init'
    $glidePciRoot = Join-Path $GlideRoot 'swlibs\newpci\pcilib'
    $staticGlideLibrary = Join-Path $GlideRoot 'glide2x\sst1\lib\sst1\libglide2x.a'
    if (-not (Test-Path -LiteralPath (Join-Path $glideSourceRoot 'glide.h') -PathType Leaf)) {
        throw "GlideRoot '$GlideRoot' must contain glide2x\sst1\glide\src\glide.h."
    }
    if (-not (Test-Path -LiteralPath (Join-Path $glideInitRoot 'sst1init.h') -PathType Leaf) -or
        -not (Test-Path -LiteralPath (Join-Path $glidePciRoot 'fxpci.h') -PathType Leaf)) {
        throw "GlideRoot '$GlideRoot' must include glide2x\sst1\init\sst1init.h and swlibs\newpci\pcilib\fxpci.h."
    }
    if ([string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
        if (-not (Test-Path -LiteralPath $staticGlideLibrary -PathType Leaf)) {
            throw "GlideRoot '$GlideRoot' must contain glide2x\sst1\lib\sst1\libglide2x.a."
        }
        $glideLibrary = $staticGlideLibrary
    }
    else {
        $QemuGlideSourceRoot = [IO.Path]::GetFullPath($QemuGlideSourceRoot)
        if (-not (Test-Path -LiteralPath $QemuGlideSourceRoot -PathType Container)) {
            throw "QEMU-3dfx-Arch source tree not found: '$QemuGlideSourceRoot'."
        }
        if ([string]::IsNullOrWhiteSpace($QemuGlideWrapperDirectory)) {
            throw '-QemuGlideSourceRoot requires -QemuGlideWrapperDirectory from build-voodoo-qemu-wrapper.ps1.'
        }
        $QemuGlideWrapperDirectory = [IO.Path]::GetFullPath($QemuGlideWrapperDirectory)
        if (-not (Test-Path -LiteralPath $QemuGlideWrapperDirectory -PathType Container)) {
            throw "QEMU Glide wrapper build directory not found: '$QemuGlideWrapperDirectory'."
        }
        # QEMU-3dfx-Arch supplies a DJGPP DXE plus its generated import library.
        # Link the import library so DJGPP loads GLIDE2X.DXE at runtime; linking
        # glidedxe.o directly bypasses the DXE loader and its module startup.
        $glideLibrary = Join-Path $QemuGlideWrapperDirectory 'libfxgl2.a'
        if (-not (Test-Path -LiteralPath $glideLibrary -PathType Leaf)) {
            throw "QEMU Glide import library not found: '$glideLibrary'."
        }
    }
    if ([string]::IsNullOrWhiteSpace($QemuGlideSourceRoot) -and
            -not [string]::IsNullOrWhiteSpace($QemuGlideWrapperDirectory)) {
        throw '-QemuGlideWrapperDirectory requires -QemuGlideSourceRoot.'
    }
    }
    if ([string]::IsNullOrWhiteSpace($LocalOutputDirectoryName)) {
        $LocalOutputDirectoryName = if ($OwnedSst1) {
            'native3dfx-sst1'
        }
        elseif ([string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
            'native3dfx-engine'
        }
        else {
            'native3dfx-qemu-hle'
        }
    }
}
elseif (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot) -or
        -not [string]::IsNullOrWhiteSpace($QemuGlideWrapperDirectory)) {
    throw '-QemuGlideSourceRoot and -QemuGlideWrapperDirectory require -Native3dfxEngine.'
}
if ($TextureSpanLoadOrder -eq 'loadfirst' -and $TextureSpanStores -ne 'word') {
    throw 'The loadfirst texture-span path requires -TextureSpanStores word.'
}
if ($TextureSpanStores -eq 'stosw' -and
		($TextureSpanLoadOrder -ne 'control' -or
		$TextureSpanAddressing -ne 'control' -or
		$TextureSpanRowPath -ne 'control' -or
		$TextureSpanTZeroPath -ne 'control' -or
		$TextureSpanTailTZeroPath -ne 'control')) {
	throw 'The stosw texture-span store path requires control load order, addressing, row path, and T-zero paths.'
}
if ($TextureSpanTailTZeroPath -eq 'zerot' -and $TextureSpanTailStores -ne 'control') {
	throw 'The exact-zero-T tail path requires -TextureSpanTailStores control.'
}

if ($AliasControlImplementation -in @('asm', 'asm-fixture')) {
    foreach ($dependency in @('AliasPrepareImplementation','AliasBBoxProjectImplementation','AliasMatrixCompositionImplementation','AliasSetupLightingImplementation','AliasSetupFrameImplementation','AliasSetupSkinImplementation')) {
        if ((Get-Variable -Name $dependency -ValueOnly) -ne 'asm') {
            throw "-AliasControlImplementation asm requires -$dependency asm."
        }
    }
}

$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$repoOutRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot 'out'))

function Assert-RendererOutputPathNoReparse {
    param(
        [Parameter(Mandatory)][string]$RepoOutRoot,
        [Parameter(Mandatory)][string]$Path
    )

    $rootFull = [IO.Path]::GetFullPath($RepoOutRoot)
    $pathFull = [IO.Path]::GetFullPath($Path)
    $prefix = $rootFull.TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    if (-not $pathFull.StartsWith($prefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Build output '$pathFull' is outside the repository out directory '$rootFull'."
    }

    # A fresh standalone clone has no ignored out directory yet. There can be
    # no redirected child when that root is absent; normal creation follows.
    if (-not (Test-Path -LiteralPath $rootFull)) { return }
    $rootItem = Get-Item -LiteralPath $rootFull -Force -ErrorAction Stop
    if ($rootItem.Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "Build output root '$rootFull' is a reparse point; refusing redirected output."
    }

    $relative = $pathFull.Substring($prefix.Length)
    $segments = @($relative -split '[\\/]+' | Where-Object { $_.Length -gt 0 })
    $current = $rootFull
    foreach ($segment in $segments) {
        $entry = $null
        foreach ($candidate in (Get-ChildItem -LiteralPath $current -Force -ErrorAction Stop)) {
            if ($candidate.Name -ceq $segment) {
                $entry = $candidate
                break
            }
        }
        if ($null -eq $entry) {
            break
        }
        if ($entry.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "Build output path '$($entry.FullName)' is a reparse point; refusing redirected output."
        }
        if ($segment -ne $segments[-1] -and
                -not ($entry.Attributes -band [IO.FileAttributes]::Directory)) {
            throw "Build output parent '$($entry.FullName)' is not a directory."
        }
        $current = $entry.FullName
    }
}
if ([string]::IsNullOrWhiteSpace($ToolRoot)) {
    $localAppData = [Environment]::GetFolderPath('LocalApplicationData')
    if ([string]::IsNullOrWhiteSpace($localAppData)) {
        throw 'Could not determine the Windows local application-data directory.'
    }
    $ToolRoot = Join-Path $localAppData '486quake\tools'
}
$ToolRoot = [IO.Path]::GetFullPath($ToolRoot)

$toolManifest = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'dos-toolchain.json') -Raw | ConvertFrom-Json
$djgppRoot = Join-Path $ToolRoot $toolManifest.djgpp.installDirectory
$compiler = Join-Path $djgppRoot ($toolManifest.djgpp.compiler -replace '/', [IO.Path]::DirectorySeparatorChar)
$objdump = Join-Path $djgppRoot ($toolManifest.djgpp.objdump -replace '/', [IO.Path]::DirectorySeparatorChar)
$bootstrap = Join-Path $PSScriptRoot 'bootstrap-dos.ps1'

# -DumpFlags is a pure inspection of this script's own arithmetic, so it must
# not depend on a bootstrapped toolchain.  tools\test-build-dos.py relies on
# that: the i486 flag lists are golden-pinned without a compiler installed.
if (-not $DumpFlags) {
    if (-not (Test-Path -LiteralPath $compiler -PathType Leaf)) {
        if ($NoBootstrap) {
            throw "DJGPP compiler not found at '$compiler'. Run bootstrap-dos.ps1 first or omit -NoBootstrap."
        }
        & $bootstrap -ToolRoot $ToolRoot
    }

    foreach ($requiredPath in @($compiler, $objdump)) {
        if (-not (Test-Path -LiteralPath $requiredPath -PathType Leaf)) {
            throw "Required DJGPP tool is missing: '$requiredPath'."
        }
    }
}

$sourceRoot = Join-Path $repoRoot 'src'
Assert-SelectorOrdersIsConsistent
Assert-SelectorManifestOrderIsConsistent

# ---------------------------------------------------------------------------
# The profile suffix: one pass over the selector table.
#
# The architecture token leads, and only for the non-default target, so every i486
# output directory keeps the exact name it has always had. Then each selector
# contributes its token if it has one for the resolved value. A selector whose
# resolved value is its default simply has no entry, which is how the default build
# keeps a short suffix.
# ---------------------------------------------------------------------------
$profileSuffixParts = @()
foreach ($name in $script:SuffixOrder) {
    $selector = Get-SelectorEntry -Name $name
    $value = Get-SelectorValue -Name $name
    if ($null -ne $selector -and $selector.ContainsKey('ArchToken')) {
        if ($selector.ArchToken.ContainsKey($value)) {
            $profileSuffixParts += $selector.ArchToken[$value]
        }
        continue
    }
    if ($null -ne $selector -and $selector.Suffix.ContainsKey($value)) {
        $profileSuffixParts += $selector.Suffix[$value]
    }
}
$profileSuffix = if ($profileSuffixParts.Count) {
    '-' + ($profileSuffixParts -join '-')
}
else {
    ''
}
$outputRoot = Join-Path $repoRoot ('out\dos' + $profileSuffix)
if (-not [string]::IsNullOrWhiteSpace($LocalOutputDirectoryName)) {
    if (-not [string]::IsNullOrWhiteSpace($DiagnosticOutputRoot)) {
        throw '-LocalOutputDirectoryName cannot be combined with -DiagnosticOutputRoot.'
    }
    if ($CpuTarget -ne 'i486') {
        throw '-LocalOutputDirectoryName is available only for i486 builds.'
    }
    if ($LocalOutputDirectoryName -notmatch '^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$' -or
            $LocalOutputDirectoryName.Contains('..')) {
        throw "Invalid local output directory name '$LocalOutputDirectoryName'; use one simple name without path separators."
    }
    $outputRoot = Join-Path $repoOutRoot ('local-' + $LocalOutputDirectoryName)
}
elseif (-not [string]::IsNullOrWhiteSpace($DiagnosticOutputRoot)) {
    if ($CpuTarget -ne 'i486' -or -not $SkipIsaAudit) {
        throw '-DiagnosticOutputRoot is only available for explicit i486 -SkipIsaAudit builds.'
    }
    $diagnosticOutputRoot = if ([IO.Path]::IsPathRooted($DiagnosticOutputRoot)) {
        [IO.Path]::GetFullPath($DiagnosticOutputRoot)
    } else {
        [IO.Path]::GetFullPath((Join-Path $repoRoot $DiagnosticOutputRoot))
    }
    $repoOutPrefix = $repoOutRoot.TrimEnd('\', '/') + [IO.Path]::DirectorySeparatorChar
    if ($diagnosticOutputRoot -eq $repoOutRoot -or
            -not $diagnosticOutputRoot.StartsWith($repoOutPrefix, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Diagnostic output must be a child of '$repoOutRoot'; got '$diagnosticOutputRoot'."
    }
    $outputRoot = $diagnosticOutputRoot
}
$objectDirectoryName = 'obj'
if ($MemoryAllocationTrace) {
    $objectDirectoryName += '-memtrace'
}
elseif ($Benchmark -and $Instrumentation) {
    # Combined selector suffixes can push object filenames beyond Windows'
    # legacy MAX_PATH limit. Keep the instrumented benchmark objects in a
    # compact, distinct directory while leaving release and qbench paths intact.
    $objectDirectoryName += '-bp'
}
else {
    if ($Benchmark) {
        $objectDirectoryName += '-bench'
    }
    if ($Instrumentation) {
        $objectDirectoryName += '-profile'
    }
}
$objectRoot = Join-Path $outputRoot $objectDirectoryName
$executableName = if ($Instrumentation) { 'qprof.exe' } elseif ($Benchmark) { 'qbench.exe' } else { 'quake.exe' }
$executable = Join-Path $outputRoot $executableName
$linkMap = Join-Path $outputRoot ($executableName + '.map')
$manifestName = if ($Instrumentation) { 'build-manifest-profile.json' } elseif ($Benchmark) { 'build-manifest-bench.json' } else { 'build-manifest.json' }

# The two targets must never resolve to the same output tree, because -Clean
# removes the directory it is handed.  They cannot collide by construction: the
# only difference between the targets is the leading arch token, so the i386 root
# is always the i486 root with `i386` inserted.  The assertion below states that
# invariant explicitly, and covers the case where the rest of the selector set is
# empty and the suffix degenerates to a bare `dos`.
$archToken = 'i386'
# The selector set for the *other* target is this one with the arch token
# removed, and only if the arch token was actually prepended -- for i486 the
# first token is the memory implementation, not the architecture.
$selectorPartsForOtherTarget = @($profileSuffixParts)
if (($CpuTarget -eq 'i386') -and $selectorPartsForOtherTarget.Count -gt 0 -and
    ($selectorPartsForOtherTarget[0] -eq $archToken)) {
    $selectorPartsForOtherTarget = @($selectorPartsForOtherTarget | Select-Object -Skip 1)
}
$otherSuffixBody = if ($selectorPartsForOtherTarget.Count) { '-' + ($selectorPartsForOtherTarget -join '-') } else { '' }
$i486RootForThisSelectorSet = Join-Path $repoRoot ('out\dos' + $otherSuffixBody)
$i386RootForThisSelectorSet = Join-Path $repoRoot ('out\dos-' + $archToken + $otherSuffixBody)
if ($CpuTarget -eq 'i386') {
    if (($outputRoot -ne $i386RootForThisSelectorSet) -or ($i486RootForThisSelectorSet -eq $i386RootForThisSelectorSet)) {
        throw "The i386 output root '$outputRoot' does not match the i486/i386 separation ('$i486RootForThisSelectorSet' vs '$i386RootForThisSelectorSet'). Refusing to build, because -Clean removes the directory it is given."
    }
}
elseif ([string]::IsNullOrWhiteSpace($DiagnosticOutputRoot) -and
        [string]::IsNullOrWhiteSpace($LocalOutputDirectoryName) -and
        $outputRoot -ne $i486RootForThisSelectorSet) {
    throw "The i486 output root '$outputRoot' does not match the i486/i386 separation ('$i486RootForThisSelectorSet' vs '$i386RootForThisSelectorSet')."
}

# Keep the profile's descriptive directory while the executable path fits the
# legacy Windows limit. If it does not, hash the complete profile directory into
# a short sibling under out\; the manifest still records every selector value.
if ([string]::IsNullOrWhiteSpace($LocalOutputDirectoryName) -and
        ($executable.Length -gt 259 -or $linkMap.Length -gt 259)) {
    $hashProvider = [System.Security.Cryptography.SHA256]::Create()
    try {
        $hashInput = [System.Text.Encoding]::UTF8.GetBytes(
            'profile-output-v1|' + $outputRoot)
        $outputPathHash = [BitConverter]::ToString(
            $hashProvider.ComputeHash($hashInput)).Replace('-', '').Substring(0, 16).ToLowerInvariant()
    }
    finally {
        $hashProvider.Dispose()
    }
    $outputRoot = Join-Path $repoOutRoot ('profile-' + $outputPathHash)
    $executable = Join-Path $outputRoot $executableName
    $linkMap = Join-Path $outputRoot ($executableName + '.map')
}

# The object directory is created here rather than next to the compile loop,
# because -Clean below needs to have removed it first.
#
# It is created AFTER the -DumpFlags early return, which is further down. That used
# to be the other way round, so a "pure inspection" -- the mode
# tools\test-build-dos.py, tools\guard-i486-release.py and tools\isa-audit-source.py
# all call, and which the builder's own comment promises "does not depend on the
# compile loop having run" -- created out\dos<suffix>\obj as a side effect. Four of
# those tools can now ask what a configuration resolves to without writing anything,
# which is also what let this whole script's flag arithmetic be pinned against a
# golden with no compiler installed.

$nativeSourcePrefix = [IO.Path]::GetFullPath((Join-Path $sourceRoot 'renderer/native')) + [IO.Path]::DirectorySeparatorChar
$nativeOwnership = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'native-build.json') -Raw | ConvertFrom-Json
if ($nativeOwnership.schemaVersion -ne 4 -or
        $nativeOwnership.engineSources -isnot [Array] -or
        $nativeOwnership.runtimeSources -isnot [Array] -or
        $nativeOwnership.runtimeHeaders -isnot [Array]) {
    throw 'Expected schema-v4 native engine and runtime source ownership.'
}
$nativeEnginePaths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
foreach ($groupName in @('engineSources', 'runtimeSources')) {
    foreach ($nativeEngineSource in $nativeOwnership.$groupName) {
        if ($nativeEngineSource -isnot [string] -or $nativeEngineSource -cnotmatch '^src/renderer/r_native_[a-z0-9_]+\.c$') {
            throw "Invalid native $groupName ownership: '$nativeEngineSource'."
        }
        $nativeEnginePath = [IO.Path]::GetFullPath((Join-Path $repoRoot $nativeEngineSource))
        if (-not (Test-Path -LiteralPath $nativeEnginePath -PathType Leaf) -or -not $nativeEnginePaths.Add($nativeEnginePath)) {
            throw "Missing/duplicate native $groupName source: '$nativeEngineSource'."
        }
    }
}
$nativeProductSources = @()
$nativeProductSourcePaths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$nativeDosSourcePaths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$nativeRuntimeSourcePaths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$nativeProductSourceGroups = [ordered]@{
    sources = @($nativeOwnership.sources)
    headers = @($nativeOwnership.headers)
    dosSources = @($nativeOwnership.dosSources)
    dosHeaders = @($nativeOwnership.dosHeaders)
    engineSources = @($nativeOwnership.engineSources)
    engineHeaders = @($nativeOwnership.engineHeaders)
    runtimeSources = @($nativeOwnership.runtimeSources)
    runtimeHeaders = @($nativeOwnership.runtimeHeaders)
}
if ($Native3dfxEngine) {
    $nativeObjectStems = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $nativeHeaderPaths = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($groupName in @('sources', 'dosSources', 'engineSources', 'runtimeSources')) {
        $groupPaths = $nativeOwnership.$groupName
        if ($groupPaths -isnot [Array] -or $groupPaths.Count -eq 0) {
            throw "Native i486 game build requires a nonempty '$groupName' source group."
        }
        foreach ($nativeSource in $groupPaths) {
            $isDeviceSource = $groupName -in @('sources', 'dosSources')
            $expectedPath = if ($isDeviceSource) {
                '^src/renderer/native/[a-z0-9_]+\.c$'
            } else {
                '^src/renderer/r_native_[a-z0-9_]+\.c$'
            }
            if ($nativeSource -isnot [string] -or $nativeSource -cnotmatch $expectedPath) {
                throw "Invalid native i486 '$groupName' path: '$nativeSource'."
            }
            $nativePath = [IO.Path]::GetFullPath((Join-Path $repoRoot $nativeSource))
            if (-not (Test-Path -LiteralPath $nativePath -PathType Leaf)) {
                throw "Missing native i486 '$groupName' source: '$nativeSource'."
            }
            if (-not $nativeObjectStems.Add([IO.Path]::GetFileNameWithoutExtension($nativePath))) {
                throw "Duplicate native i486 object basename: '$nativeSource'."
            }
            [void]$nativeProductSourcePaths.Add($nativePath)
            if ($groupName -eq 'dosSources') {
                [void]$nativeDosSourcePaths.Add($nativePath)
            }
            if ($groupName -eq 'runtimeSources') {
                [void]$nativeRuntimeSourcePaths.Add($nativePath)
            }
            $nativeProductSources += Get-Item -LiteralPath $nativePath
        }
    }
    foreach ($groupName in @('headers', 'dosHeaders', 'engineHeaders', 'runtimeHeaders')) {
        $groupPaths = $nativeOwnership.$groupName
        if ($groupPaths -isnot [Array] -or $groupPaths.Count -eq 0) {
            throw "Native i486 game build requires a nonempty '$groupName' header group."
        }
        foreach ($nativeHeader in $groupPaths) {
            $isDeviceHeader = $groupName -in @('headers', 'dosHeaders')
            $expectedPath = if ($isDeviceHeader) {
                '^src/renderer/native/[a-z0-9_]+\.h$'
            } else {
                '^src/renderer/r_native_[a-z0-9_]+\.h$'
            }
            if ($nativeHeader -isnot [string] -or $nativeHeader -cnotmatch $expectedPath) {
                throw "Invalid native i486 '$groupName' path: '$nativeHeader'."
            }
            $nativePath = [IO.Path]::GetFullPath((Join-Path $repoRoot $nativeHeader))
            if (-not (Test-Path -LiteralPath $nativePath -PathType Leaf) -or -not $nativeHeaderPaths.Add($nativePath)) {
                throw "Missing/duplicate native i486 '$groupName' header: '$nativeHeader'."
            }
        }
    }
}
$allCSources = @(Get-ChildItem -LiteralPath $sourceRoot -Filter '*.c' -File -Recurse |
    # Native-device code has a separate source lock/builder. Never include it
    # in software or benchmark binaries through recursive source discovery.
    Where-Object { -not $_.FullName.StartsWith($nativeSourcePrefix, [StringComparison]::OrdinalIgnoreCase) } |
    Where-Object { -not $nativeEnginePaths.Contains($_.FullName) } |
    Where-Object { $Benchmark -or $_.Name -ne 'bench486_harness.c' } |
    Sort-Object Name, FullName)
$includedCSources = @('net_comx.c')
$cSources = @($allCSources | Where-Object { $_.Name -notin $includedCSources })
$allAsmSources = @(Get-ChildItem -LiteralPath $sourceRoot -Filter '*.s' -File -Recurse |
    Where-Object { -not $_.FullName.StartsWith($nativeSourcePrefix, [StringComparison]::OrdinalIgnoreCase) } |
    Sort-Object Name, FullName)

# Which .s files are live, from the selector table's SelectsAsm column rather than
# from a hand-copied list of the implementation selectors. A -Benchmark
# build compiles all of them, because the bench harness compares C against asm and
# needs both sides present.
$asmIsLive = $Benchmark -or (@(
        $script:SelectorTable |
            Where-Object { $_.SelectsAsm -and ((Get-SelectorValue -Name $_.Param) -eq 'asm') }
    ).Count -gt 0)

# Alias, BSP, lighting, memory, surface-cache, and world units contain
# selector-independent assembly helpers. Keep them out of strict C-reference
# builds; the other assembly units guard their implementation bodies and can remain
# in the source inventory when no ASM selector is active.
$unconditionalAssemblySources = @(
    'asm486_alias.s', 'asm486_bsp.s', 'asm486_lighting.s',
    'asm486_memory.s', 'asm486_surface_cache.s', 'asm486_world.s'
)
$asmSources = @($allAsmSources | Where-Object {
    $asmIsLive -or $_.Name -notin $unconditionalAssemblySources
})
$allSources = @($cSources + $asmSources + $nativeProductSources)

# Keep descriptive selector suffixes in the executable output path. If their
# combined length would push an object filename past the legacy Windows MAX_PATH
# boundary, put just the objects in a deterministic short sibling under out\.
# The hash includes the full profile path and object class, so selector/profile
# combinations never share stale objects. Short profiles (including the pinned
# obj-bp instrumentation cache) retain their established objectRoot.
$objectRoot = Join-Path $outputRoot $objectDirectoryName
$longestObjectSource = $allSources |
    Sort-Object -Property @{ Expression = { $_.Name.Length }; Descending = $true } |
    Select-Object -First 1
if ($null -ne $longestObjectSource) {
    $longestObjectPath = Join-Path $objectRoot ($longestObjectSource.BaseName + '.obj')
    if ($longestObjectPath.Length -gt 259) {
        $hashProvider = [System.Security.Cryptography.SHA256]::Create()
        try {
            $hashInput = [System.Text.Encoding]::UTF8.GetBytes(
                'object-root-v1|' + $outputRoot + '|' + $objectDirectoryName)
            $objectPathHash = [BitConverter]::ToString(
                $hashProvider.ComputeHash($hashInput)).Replace('-', '').Substring(0, 16).ToLowerInvariant()
        }
        finally {
            $hashProvider.Dispose()
        }
        $repoOutRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot 'out'))
        $objectRoot = Join-Path $repoOutRoot ('obj-' + $objectPathHash + '-' + $objectDirectoryName)
    }
}

$repoOutRoot = [IO.Path]::GetFullPath((Join-Path $repoRoot 'out'))
$repoOutPrefix = $repoOutRoot.TrimEnd([IO.Path]::DirectorySeparatorChar) + [IO.Path]::DirectorySeparatorChar
$resolvedObjectRoot = [IO.Path]::GetFullPath($objectRoot)
if (-not $resolvedObjectRoot.StartsWith($repoOutPrefix, [StringComparison]::OrdinalIgnoreCase)) {
    throw "Object root '$resolvedObjectRoot' is outside the repository out directory '$repoOutRoot'."
}
$objectRoot = $resolvedObjectRoot

# Never create, clean, or compile through a junction/symlink under out\. The
# component walk enumerates each parent on this checkout's out volume and stops
# at the first missing component; it does not traverse a reparse point.
if (-not $DumpFlags) {
    Assert-RendererOutputPathNoReparse -RepoOutRoot $repoOutRoot -Path $outputRoot
    Assert-RendererOutputPathNoReparse -RepoOutRoot $repoOutRoot -Path $objectRoot
    New-Item -ItemType Directory -Path $repoOutRoot -Force | Out-Null
    if (-not [string]::IsNullOrWhiteSpace($LocalOutputDirectoryName)) {
        foreach ($entry in (Get-ChildItem -LiteralPath $repoOutRoot -Force -ErrorAction Stop)) {
            if ($entry.Name -ceq (Split-Path -Leaf $outputRoot)) {
                throw "Local build output '$outputRoot' already exists; choose a fresh -LocalOutputDirectoryName."
            }
        }
    }
}

if ($Clean) {
	if ($Benchmark) {
		foreach ($benchmarkPath in @($objectRoot, $executable,
				(Join-Path $outputRoot $manifestName))) {
			if (Test-Path -LiteralPath $benchmarkPath) {
				Remove-Item -LiteralPath $benchmarkPath -Recurse -Force
			}
		}
	}
	else {
		if (Test-Path -LiteralPath $objectRoot) {
			Remove-Item -LiteralPath $objectRoot -Recurse -Force
		}
		if (Test-Path -LiteralPath $outputRoot) {
			Remove-Item -LiteralPath $outputRoot -Recurse -Force
		}
	}
}

# The inventory pin. The expected counts are literal here for -DumpFlags and are
# independently mirrored in the target manifests and tools\test-build-dos.py.
# Update all of them when a source is legitimately added or removed.
#
# -DumpFlags stays pure and does NOT read the manifest: tools\test-build-dos.py
# drives it and then compares its output against the manifest, so having it read
# the manifest for its own expectations would make the comparison circular.  The
# manifest's counts are read only on a real build, and test-build-dos.py keeps
# its own literal pin, so the invariant is still enforced independently.
$expectedAllCSourceCount = 83
$expectedStandaloneCSourceCount = 82
$expectedAllAssemblySourceCount = 98
if (-not $DumpFlags) {
    $goldenFlagsPath = Join-Path $PSScriptRoot ('golden\build-flags-{0}.json' -f $CpuTarget)
    if (-not (Test-Path -LiteralPath $goldenFlagsPath -PathType Leaf)) {
        throw "Golden flag manifest not found: '$goldenFlagsPath'. It carries the expected source counts for target '$CpuTarget'."
    }
    $goldenFlags = Get-Content -LiteralPath $goldenFlagsPath -Raw | ConvertFrom-Json
    $expectedAllCSourceCount = [int]$goldenFlags.cSourceCount
    $expectedStandaloneCSourceCount = [int]$goldenFlags.standaloneCSourceCount
    $expectedAllAssemblySourceCount = [int]$goldenFlags.allAssemblySourceCount
}
if ($Benchmark) {
    $expectedAllCSourceCount++
    $expectedStandaloneCSourceCount++
}

# The expected active-assembly count is derived from $asmIsLive -- the same flag
# that selected the source files -- rather than from another selector list.
$expectedAssemblySourceCount = if ($asmIsLive) {
    $expectedAllAssemblySourceCount
}
else {
    $expectedAllAssemblySourceCount - $unconditionalAssemblySources.Count
}
if (($allCSources.Count -ne $expectedAllCSourceCount) -or ($cSources.Count -ne $expectedStandaloneCSourceCount) -or
	($allAsmSources.Count -ne $expectedAllAssemblySourceCount) -or ($asmSources.Count -ne $expectedAssemblySourceCount)) {
    throw ("Expected {1} retained C sources ({2} standalone), {3} total assembly sources, and {4} active assembly sources, found {5} C ({6} standalone), {7} total assembly, and {8} active assembly. If this change is intended, update {9} and re-record tools\test-build-dos.py." -f
        $CpuTarget, $expectedAllCSourceCount, $expectedStandaloneCSourceCount, $expectedAllAssemblySourceCount,
        $expectedAssemblySourceCount, $allCSources.Count, $cSources.Count, $allAsmSources.Count, $asmSources.Count,
        ('tools\golden\build-flags-{0}.json' -f $CpuTarget))
}

$objectNames = @($allSources | ForEach-Object { $_.BaseName + '.obj' })
$duplicateObjectNames = @($objectNames | Group-Object | Where-Object Count -gt 1)
if ($duplicateObjectNames.Count -gt 0) {
    throw "Source basename collision: $($duplicateObjectNames.Name -join ', ')"
}

$oldDjdir = $env:DJDIR
$oldGccExecPrefix = $env:GCC_EXEC_PREFIX
$oldPath = $env:PATH

try {
    $env:DJDIR = Join-Path $djgppRoot 'i586-pc-msdosdjgpp'
    $env:GCC_EXEC_PREFIX = Join-Path $djgppRoot 'lib\gcc\'
    $env:PATH = (Join-Path $djgppRoot 'bin') + ';' + (Join-Path $djgppRoot 'i586-pc-msdosdjgpp\bin') + ';' + $oldPath

    $optimizationLevel = if ($OptimizationProfile -eq 'aggressive') { '-O3' } else { '-O2' }
    # For i486 these are the exact strings the build has always used; the
    # parameterised form exists only so that the two targets cannot drift apart
    # in any other respect.
    $marchFlag = "-march=$CpuTarget"
    $mtuneFlag = "-mtune=$CpuTarget"
    $cpuModel = if ($CpuTarget -eq 'i486') { '486DX' } else { '386' }
    # Quake's renderer and supporting math require an x87.  Make the intended
    # 486DX-compatible floating-point instruction family explicit instead of
    # relying on GCC's target defaults.
    $fpuModel = '387-compatible'
    $floatingPointMode = '387'
    $cFlags = @(
        "-I$sourceRoot",
        $optimizationLevel,
        $marchFlag,
        $mtuneFlag,
        '-mfpmath=387',
        '-falign-loops=8',
        '-falign-jumps=16',
        '-falign-functions=8',
        '-freorder-blocks',
        '-freorder-functions',
        '-fomit-frame-pointer',
        '-frename-registers',
		'-fno-strict-aliasing',
        '-fcommon',
        '-ffast-math',
        '-std=gnu89',
        # Retain the exact compiler instruction listing from this compilation.
        '-save-temps=obj',
        "-DD_TEXAXIS_CACHE_SIZE=$TextureAxisCacheEntries"
    )
    if ($Benchmark) {
        $cFlags += '-DBENCH486'
    }
    if ($MemoryAllocationTrace) {
        $cFlags += '-DMEMORY_ALLOCATION_TRACE'
    }
    if ($ConsoleOutputOnlyBenchmark) {
        $cFlags += '-DBENCH486_CONSOLE_OUTPUT_ONLY'
    }

    # ---------------------------------------------------------------------------
    # Selector-driven defines, in the order each language has always emitted them.
    #
    # The base list above ends at -DD_TEXAXIS_CACHE_SIZE and is positional: it must
    # stay exactly where it is, because the golden manifest compares this array
    # element by element. Everything after it was a hand-written conditional per
    # selector, in three interleaved blocks; it is now one pass per language over an
    # order declared in tools\selectors.ps1.
    #
    # The three orders are different permutations and are declared separately,
    # because they are not derivable from one another. Assert-SelectorOrdersIsConsistent,
    # called at the top of this script, is what stops a selector being added to the
    # table and to only some of the orders.
    # ---------------------------------------------------------------------------
    foreach ($name in $script:CDefineOrder) {
        if ($name.StartsWith('BUILD:')) {
            $switch = $script:BuildSwitchDefines[$name]
            if (& $switch.Emit) {
                $cFlags += ('-D' + $switch.Define)
            }
            continue
        }
        $selector = Get-SelectorEntry -Name $name
        $value = Get-SelectorValue -Name $name
        if ($selector.C.ContainsKey($value)) {
            foreach ($define in $selector.C[$value]) {
                $cFlags += ('-D' + $define)
            }
        }
    }
if ($Native3dfxEngine) {
    $cFlags += '-DNQ_NATIVE_3DFX_ENGINE'
    $cFlags += '-DNQ_DOS_GLIDE'
    if ($OwnedSst1) { $cFlags += '-DNQ_DOS_SST1' }
    if ($nativeOwnership.cpuTarget -cne 'i486' -or $nativeOwnership.cFlags -isnot [Array]) {
        throw 'Native i486 game build requires the pinned i486 native compiler flags.'
    }
    foreach ($requiredNativeFlag in @('-march=i486', '-mtune=i486', '-mfpmath=387', '-ffreestanding')) {
        if ($nativeOwnership.cFlags -notcontains $requiredNativeFlag) {
            throw "Native i486 compiler flags omit '$requiredNativeFlag'."
        }
    }
    $nativeCFlags = @($nativeOwnership.cFlags) + @(
        '-save-temps=obj',
        "-I$sourceRoot",
        "-I$(Join-Path $sourceRoot 'renderer/native')",
        '-DNQ_NATIVE_3DFX_ENGINE'
    )
    if ($OwnedSst1) { $nativeCFlags += '-DNQ_DOS_SST1' }
    if (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
        $nativeCFlags += '-DNQ_NATIVE_3DFX_QEMU_HLE'
    }
    # The DJGPP DPMI API headers hide declarations in strict ANSI mode.
    # Match the diagnostic builder's GNU C99 compile for the DOS adapter only.
    $nativeDosCFlags = @($nativeCFlags | ForEach-Object {
        if ($_ -eq '-std=c99') { '-std=gnu99' } else { $_ }
    })
    # Runtime bridge sources include Quake engine and Glide headers, but must
    # not inherit the game's fast-math assumptions used by clipping math.
    $nativeRuntimeCFlags = @($cFlags | Where-Object { $_ -ne '-ffast-math' }) + @('-fno-fast-math')
    if (-not $OwnedSst1) {
    $nativeRuntimeCFlags += "-I$glideSourceRoot"
    $nativeRuntimeCFlags += "-I$glideMiscRoot"
    $nativeRuntimeCFlags += "-I$glideInitRoot"
    $nativeRuntimeCFlags += "-I$glidePciRoot"
    $nativeRuntimeCFlags += @('-D__DOS__', '-D__DOS32__', '-DGLIDE_HARDWARE', '-DGLIDE_LIB=1', '-DSST1')
    }
    if (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
        $nativeRuntimeCFlags += '-DNQ_NATIVE_3DFX_QEMU_HLE'
    }
}
else {
    $nativeCFlags = @()
    $nativeDosCFlags = @()
    $nativeRuntimeCFlags = @()
}

    $asmFlags = @(
        "-I$sourceRoot",
        $optimizationLevel,
        $marchFlag,
        $mtuneFlag,
        '-falign-loops=16',
        '-falign-jumps=16',
        '-falign-functions=16',
        '-x',
        'assembler-with-cpp'
    )
    if ($Native3dfxEngine) {
        $asmFlags += '-DNQ_NATIVE_3DFX_ENGINE'
    }
    foreach ($name in $script:AsmDefineOrder) {
        if ($name.StartsWith('BUILD:')) {
            $switch = $script:BuildSwitchDefines[$name]
            if (& $switch.Emit) {
                $asmFlags += ('-D' + $switch.Define)
            }
            continue
        }
        $selector = Get-SelectorEntry -Name $name
        $value = Get-SelectorValue -Name $name
        if ($selector.Asm.ContainsKey($value)) {
            foreach ($define in $selector.Asm[$value]) {
                $asmFlags += ('-D' + $define)
            }
        }
    }

    # GCC may lower a C null dereference into UD2, which is newer than the 486.
    # These two translation units contain cold legacy error paths where that
    # transformation occurs. Preserve the original 386-compatible memory access
    # behavior in those files without disabling the optimization project-wide.
    $buildNumberHeader = Join-Path $outputRoot 'nitroquake-build.h'
    $cSourceExtraFlags = [ordered]@{
        'host.c'    = @('-include', $buildNumberHeader)
        'r_main.c'   = @('-fno-jump-tables')
        'mathlib.c'  = @('-fno-jump-tables')
        # Keep support-command control flow directly decodable. Embedded switch
        # pointers in .text change their apparent ISA whenever code moves.
        'host_cmd.c' = @('-fno-jump-tables')
        'pr_edict.c' = @('-fno-delete-null-pointer-checks')
        'wad.c'      = @('-fno-delete-null-pointer-checks')
    }
    if ($Benchmark) {
        $cSourceExtraFlags['bench486_harness.c'] = @('-fno-jump-tables')
    }
    if ($Instrumentation -and $Native3dfxEngine -and $OwnedSst1) {
        # Native engine units use the isolated freestanding flags above rather
        # than the game's PROFILE486 flags. Enable the raster and upload
        # timing scopes in the profiling executable only.
        $cSourceExtraFlags['r_native_sst_raster.c'] = @('-DPROFILE486')
        $cSourceExtraFlags['r_native_sst_resources.c'] = @('-DPROFILE486')
    }
    $glideLinkInputs = if ($Native3dfxEngine -and -not $OwnedSst1) { @($glideLibrary) } else { @() }
    $linkFingerprintFlags = @($optimizationLevel, $marchFlag, $mtuneFlag, '-s', '<objects>') + $glideLinkInputs + @('-lm', "-Wl,-Map=$linkMap", '-o', $executable)
    $fingerprintConfig = [pscustomobject]@{
        cpuTarget = $CpuTarget
        cpuModel = $cpuModel
        fpuModel = $fpuModel
        fpuRequired = $true
        floatingPointMode = $floatingPointMode
        march = $marchFlag
        mtune = $mtuneFlag
        optimizationProfile = $OptimizationProfile
        optimizationLevel = $optimizationLevel
        profileSuffix = $profileSuffix
        outputRoot = $outputRoot
        executable = $executable
        cFlags = @($cFlags)
        cSourceExtraFlags = $cSourceExtraFlags
        asmFlags = @($asmFlags)
        linkFlags = $linkFingerprintFlags
        cSources = @($cSources.Name)
        assemblySources = @($asmSources.Name)
        includedCSources = @($includedCSources)
    }
    if ($Native3dfxEngine) {
        $fingerprintConfig | Add-Member -NotePropertyName native3dfxEngine -NotePropertyValue $true
        $fingerprintConfig | Add-Member -NotePropertyName ownedSst1 -NotePropertyValue ([bool]$OwnedSst1)
        $fingerprintConfig | Add-Member -NotePropertyName glideRoot -NotePropertyValue $GlideRoot
        $fingerprintConfig | Add-Member -NotePropertyName glideLibrary -NotePropertyValue $glideLibrary
        $fingerprintConfig | Add-Member -NotePropertyName qemuGlideHle -NotePropertyValue (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot))
        if (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
            $fingerprintConfig | Add-Member -NotePropertyName qemuGlideSourceRoot -NotePropertyValue $QemuGlideSourceRoot
            $fingerprintConfig | Add-Member -NotePropertyName qemuGlideWrapperDirectory -NotePropertyValue $QemuGlideWrapperDirectory
            $fingerprintConfig | Add-Member -NotePropertyName qemuGlideSourceCommit -NotePropertyValue '4e6c7823b2b393a3d98dd75c8da07a23490c7f58'
        }
        $fingerprintConfig | Add-Member -NotePropertyName nativeCFlags -NotePropertyValue @($nativeCFlags)
        $fingerprintConfig | Add-Member -NotePropertyName nativeDosCFlags -NotePropertyValue @($nativeDosCFlags)
        $fingerprintConfig | Add-Member -NotePropertyName nativeRuntimeCFlags -NotePropertyValue @($nativeRuntimeCFlags)
        $fingerprintConfig | Add-Member -NotePropertyName nativeSourceGroups -NotePropertyValue $nativeProductSourceGroups
    }
    if ($DumpFlags) {
        # The link list is reported with a placeholder for the object files so
        # that the dump does not depend on the compile loop having run.
        $resolvedFlags = [ordered]@{
            cpuTarget = $CpuTarget
            cpuModel = $cpuModel
            fpuModel = $fpuModel
            fpuRequired = $true
            floatingPointMode = $floatingPointMode
            march = $marchFlag
            mtune = $mtuneFlag
            optimizationProfile = $OptimizationProfile
            optimizationLevel = $optimizationLevel
            profileSuffix = $profileSuffix
            outputRoot = $outputRoot
            objectRoot = $objectRoot
            executable = $executable
            manifest = $manifestName
            cSourceCount = $allCSources.Count
            standaloneCSourceCount = $cSources.Count
            includedCSources = @($includedCSources)
            allAssemblySourceCount = $allAsmSources.Count
            assemblySourceCount = $asmSources.Count
            cFlags = @($cFlags)
            cSourceExtraFlags = $cSourceExtraFlags
            asmFlags = @($asmFlags)
            linkFlags = $linkFingerprintFlags
            cSources = @($cSources.Name)
            assemblySources = @($asmSources.Name)
        }
        if ($Native3dfxEngine) {
            $resolvedFlags['native3dfxEngine'] = $true
            $resolvedFlags['ownedSst1'] = [bool]$OwnedSst1
            $resolvedFlags['glideRoot'] = $GlideRoot
            $resolvedFlags['glideLibrary'] = $glideLibrary
            $resolvedFlags['qemuGlideHle'] = -not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)
            if (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
                $resolvedFlags['qemuGlideSourceRoot'] = $QemuGlideSourceRoot
                $resolvedFlags['qemuGlideWrapperDirectory'] = $QemuGlideWrapperDirectory
            }
            $resolvedFlags['nativeCFlags'] = @($nativeCFlags)
            $resolvedFlags['nativeDosCFlags'] = @($nativeDosCFlags)
            $resolvedFlags['nativeRuntimeCFlags'] = @($nativeRuntimeCFlags)
            $resolvedFlags['nativeSourceGroups'] = $nativeProductSourceGroups
            $resolvedFlags['nativeSourcePaths'] = @($nativeProductSources | ForEach-Object {
                [IO.Path]::GetRelativePath($repoRoot, $_.FullName) -replace '\\', '/'
            })
        }
        $resolvedFlags | ConvertTo-Json -Depth 6
        return
    }

    # Past this point the build touches the filesystem. Everything above -- the
    # inventory pin, the flag arithmetic, the source lists -- is inspection, and
    # -DumpFlags returns before any of it writes. See the note by the -Clean block.
    New-Item -ItemType Directory -Path $outputRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $objectRoot -Force | Out-Null

    . (Join-Path $PSScriptRoot 'common.ps1')
    . (Join-Path $PSScriptRoot 'build-number.ps1')
    $buildIdentity = New-NitroQuakeBuildIdentity -RepoRoot $repoRoot `
        -HeaderPath $buildNumberHeader -Resolved $fingerprintConfig
    Write-Host $buildIdentity.version
    Write-Host $buildIdentity.build

    $objects = @()
    $qemuGlideWrapperSource = $null
    $qemuGlideWrapperObject = $null
    $qemuGlideWrapperAssembly = $null
    $qemuGlideSourceCommit = $null
    if (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
        $qemuGlideSourceCommit = '4e6c7823b2b393a3d98dd75c8da07a23490c7f58'
        $actualQemuGlideCommit = (& git -C $QemuGlideSourceRoot rev-parse HEAD).Trim()
        if ($LASTEXITCODE -ne 0 -or $actualQemuGlideCommit -cne $qemuGlideSourceCommit) {
            throw "QEMU-3dfx-Arch must be checked out at pinned commit '$qemuGlideSourceCommit'; found '$actualQemuGlideCommit'."
        }
        $qemuGlideSourceStatus = @(& git -C $QemuGlideSourceRoot status --porcelain)
        if ($LASTEXITCODE -ne 0 -or $qemuGlideSourceStatus.Count -ne 0) {
            throw 'QEMU-3dfx-Arch source tree must be clean so the linked Glide wrapper is pinned.'
        }
        $qemuGlideWrapperRoot = Join-Path $QemuGlideSourceRoot 'wrappers\3dfx\dxe'
        $qemuGlideHeaderRoot = Join-Path $QemuGlideSourceRoot 'qemu-0\hw\3dfx'
        $qemuGlideWrapperSource = Join-Path $qemuGlideWrapperRoot 'glidedxe.c'
        $wrapperManifestPath = Join-Path $QemuGlideWrapperDirectory 'qemu-glide-wrapper.json'
        if (-not (Test-Path -LiteralPath $wrapperManifestPath -PathType Leaf)) {
            throw "QEMU Glide wrapper build manifest is missing: '$wrapperManifestPath'."
        }
        $wrapperManifest = Get-Content -LiteralPath $wrapperManifestPath -Raw | ConvertFrom-Json
        if ($wrapperManifest.schemaVersion -ne 1 -or
                $wrapperManifest.qemu3dfxCommit -cne $qemuGlideSourceCommit -or
                $wrapperManifest.wrapperSource -cne 'wrappers/3dfx/dxe/glidedxe.c') {
            throw 'QEMU Glide wrapper manifest does not describe the pinned DOS wrapper source.'
        }
        if (-not (Test-Path -LiteralPath $qemuGlideWrapperSource -PathType Leaf) -or
                (Get-FileHash -LiteralPath $qemuGlideWrapperSource -Algorithm SHA256).Hash.ToLowerInvariant() -cne
                    ([string]$wrapperManifest.wrapperSourceSha256).ToLowerInvariant()) {
            throw 'The QEMU Glide wrapper source does not match the helper build manifest.'
        }
        $revisionHeaderPath = Join-Path $QemuGlideWrapperDirectory 'qemu-revision.h'
        $expectedRevisionHeader = '#define __REV__ "' + $qemuGlideSourceCommit.Substring(0, 7) + '-"'
        if (-not (Test-Path -LiteralPath $revisionHeaderPath -PathType Leaf) -or
                (Get-Content -LiteralPath $revisionHeaderPath -Raw).TrimEnd("`r", "`n") -cne $expectedRevisionHeader -or
                (Get-FileHash -LiteralPath $revisionHeaderPath -Algorithm SHA256).Hash.ToLowerInvariant() -cne
                    ([string]$wrapperManifest.revisionHeaderSha256).ToLowerInvariant()) {
            throw 'The QEMU Glide revision header is missing or does not match the pinned source commit.'
        }
        if ((Get-FileHash -LiteralPath $compiler -Algorithm SHA256).Hash.ToLowerInvariant() -cne
                ([string]$wrapperManifest.compilerSha256).ToLowerInvariant()) {
            throw 'The QEMU Glide wrapper was built by a different DJGPP compiler binary.'
        }
        $wrapperFlags = @($wrapperManifest.compilerArguments)
        if ($wrapperFlags -notcontains '-march=i486' -or $wrapperFlags -notcontains '-mtune=i486') {
            throw 'The QEMU Glide wrapper build manifest does not prove an i486-compatible compile.'
        }
        foreach ($requiredQemuHeader in @(
                (Join-Path $qemuGlideWrapperRoot 'clib.h'),
                (Join-Path $qemuGlideHeaderRoot 'g2xfuncs.h'),
                (Join-Path $qemuGlideHeaderRoot 'szgrdata.h'))) {
            if (-not (Test-Path -LiteralPath $requiredQemuHeader -PathType Leaf)) {
                throw "Pinned QEMU Glide wrapper header is missing: '$requiredQemuHeader'."
            }
        }
        $wrapperObjectArtifact = $wrapperManifest.artifacts.PSObject.Properties['glidedxe.o']
        $wrapperAssemblyArtifact = $wrapperManifest.artifacts.PSObject.Properties['glidedxe.s']
        if ($null -eq $wrapperObjectArtifact -or $null -eq $wrapperAssemblyArtifact) {
            throw 'QEMU Glide wrapper manifest omits its source-proved COFF object or compiler listing.'
        }
        $builtWrapperObject = Join-Path $QemuGlideWrapperDirectory 'glidedxe.o'
        $builtWrapperAssembly = Join-Path $QemuGlideWrapperDirectory 'glidedxe.s'
        $builtWrapperDxe = Join-Path $QemuGlideWrapperDirectory 'glide2x.dxe'
        $builtWrapperImportLibrary = Join-Path $QemuGlideWrapperDirectory 'libfxgl2.a'
        if ((Get-FileHash -LiteralPath $builtWrapperObject -Algorithm SHA256).Hash.ToLowerInvariant() -cne
                ([string]$wrapperObjectArtifact.Value.sha256).ToLowerInvariant() -or
            (Get-FileHash -LiteralPath $builtWrapperAssembly -Algorithm SHA256).Hash.ToLowerInvariant() -cne
                ([string]$wrapperAssemblyArtifact.Value.sha256).ToLowerInvariant()) {
            throw 'QEMU Glide wrapper build artifacts do not match their SHA-256 manifest entries.'
        }
        foreach ($artifact in @(
                @{Path=$builtWrapperDxe; Name='glide2x.dxe'},
                @{Path=$builtWrapperImportLibrary; Name='libfxgl2.a'})) {
            $manifestArtifact = $wrapperManifest.artifacts.PSObject.Properties[$artifact.Name]
            if ($null -eq $manifestArtifact -or
                    (Get-FileHash -LiteralPath $artifact.Path -Algorithm SHA256).Hash.ToLowerInvariant() -cne
                        ([string]$manifestArtifact.Value.sha256).ToLowerInvariant()) {
                throw "QEMU Glide runtime artifact '$($artifact.Name)' does not match its SHA-256 manifest entry."
            }
        }
        $qemuGlideWrapperObject = Join-Path $objectRoot 'qemu-glidept-wrapper.obj'
        $qemuGlideWrapperAssembly = Join-Path $objectRoot 'qemu-glidept-wrapper.s'
        Copy-Item -LiteralPath $builtWrapperObject -Destination $qemuGlideWrapperObject
        Copy-Item -LiteralPath $builtWrapperAssembly -Destination $qemuGlideWrapperAssembly
    }

    # Compile sources in parallel by default: every invocation is independent
    # (distinct object files, per-source flags), so only the link order below
    # must stay pinned to $allSources order. Set NITROQUAKE_BUILD_JOBS=1 to
    # restore the strictly serial loop.
    $buildJobs = [Math]::Min(8, [Math]::Max(1, [Environment]::ProcessorCount))
    if (-not [string]::IsNullOrWhiteSpace($env:NITROQUAKE_BUILD_JOBS)) {
        $parsedJobs = 0
        if (-not [int]::TryParse($env:NITROQUAKE_BUILD_JOBS, [ref]$parsedJobs) -or
                $parsedJobs -lt 1 -or $parsedJobs -gt 16) {
            throw "NITROQUAKE_BUILD_JOBS must be an integer between 1 and 16; got '$($env:NITROQUAKE_BUILD_JOBS)'."
        }
        $buildJobs = $parsedJobs
    }
    $compileOneSource = {
        param($source, $objectRoot, $compiler, $cFlags, $asmFlags,
              $native3dfxEngine, $nativeRuntimeSourcePaths, $nativeDosSourcePaths,
              $nativeProductSourcePaths, $nativeCFlags, $nativeDosCFlags,
              $nativeRuntimeCFlags, $cSourceExtraFlags)
        $object = Join-Path $objectRoot ($source.BaseName + '.obj')
        $flags = if ($source.Extension -ieq '.c') { $cFlags } else { $asmFlags }
        if ($native3dfxEngine -and $source.Extension -ieq '.c') {
            if ($nativeRuntimeSourcePaths.Contains($source.FullName)) {
                $flags = $nativeRuntimeCFlags
            }
            elseif ($nativeDosSourcePaths.Contains($source.FullName)) {
                $flags = $nativeDosCFlags
            }
            elseif ($nativeProductSourcePaths.Contains($source.FullName)) {
                $flags = $nativeCFlags
            }
        }
        if ($source.Extension -ieq '.c' -and $cSourceExtraFlags.Contains($source.Name)) {
            $flags = @($flags) + @($cSourceExtraFlags[$source.Name])
        }
        Write-Host "Compiling $($source.Name)"
        # Capture compiler chatter so the job's success output stays exactly the
        # object path; stderr lines are forwarded to the host log.
        if ($source.Extension -ieq '.c') {
            $compileOutput = & $compiler @flags -c $source.FullName -o $object 2>&1
            $failed = $LASTEXITCODE -ne 0
            $failureKind = 'compilation'
        }
        else {
            # Preprocess maintained assembly once, retain it, then assemble that
            # exact stream. No C-to-assembly generation occurs here.
            $preprocessedAssembly = Join-Path $objectRoot ($source.BaseName + '.pp.s')
            $compileOutput = & $compiler @flags -E $source.FullName -o $preprocessedAssembly 2>&1
            if ($LASTEXITCODE -ne 0) {
                throw "Assembly preprocessing failed for '$($source.Name)': $((@($compileOutput) | Out-String).Trim())"
            }
            $compileOutput = & $compiler -c -x assembler $preprocessedAssembly -o $object 2>&1
            $failed = $LASTEXITCODE -ne 0
            $failureKind = 'assembly'
        }
        if ($compileOutput) {
            foreach ($compileLine in @($compileOutput)) { Write-Host ("  " + $compileLine) }
        }
        if ($failed) {
            throw "DJGPP $failureKind failed for '$($source.Name)' with exit code $LASTEXITCODE."
        }
        return $object
    }
    if ($buildJobs -eq 1 -or $PSVersionTable.PSVersion.Major -lt 7) {
        foreach ($source in $allSources) {
            $objects += (& $compileOneSource $source $objectRoot $compiler $cFlags $asmFlags `
                $Native3dfxEngine $nativeRuntimeSourcePaths $nativeDosSourcePaths `
                $nativeProductSourcePaths $nativeCFlags $nativeDosCFlags `
                $nativeRuntimeCFlags $cSourceExtraFlags)
        }
    }
    else {
        Write-Host "Compiling $($allSources.Count) sources with up to $buildJobs parallel jobs"
        $compileJobs = @(
            for ($sourceIndex = 0; $sourceIndex -lt $allSources.Count; $sourceIndex++) {
                [pscustomobject]@{ Index = $sourceIndex; Job = (Start-ThreadJob -ThrottleLimit $buildJobs `
                    -ScriptBlock $compileOneSource -ArgumentList @(
                        $allSources[$sourceIndex], $objectRoot, $compiler, $cFlags, $asmFlags,
                        $Native3dfxEngine, $nativeRuntimeSourcePaths, $nativeDosSourcePaths,
                        $nativeProductSourcePaths, $nativeCFlags, $nativeDosCFlags,
                        $nativeRuntimeCFlags, $cSourceExtraFlags)) }
            })
        Wait-Job -Job @($compileJobs | ForEach-Object { $_.Job }) | Out-Null
        $failures = @()
        $orderedObjects = [object[]]::CreateInstance([object], $allSources.Count)
        foreach ($entry in $compileJobs) {
            if ($entry.Job.State -ne 'Completed') {
                $failureText = (Receive-Job -Job $entry.Job 2>&1 | Out-String).Trim()
                $failures += "DJGPP compilation failed for '$($allSources[$entry.Index].Name)': $failureText"
            }
            else {
                $orderedObjects[$entry.Index] = Receive-Job -Job $entry.Job
            }
            Remove-Job -Job $entry.Job
        }
        if ($failures.Count -gt 0) {
            throw ("Parallel compilation failed for $($failures.Count) source(s): " +
                ($failures -join ' | '))
        }
        $objects += $orderedObjects
    }

    # The renderer stack constants used by R_RenderViewDispatch are tied to
    # the selected generated C/assembly frames. Check every release, reference,
    # benchmark and instrumented build before linking the executable.
    $rendererStackBudgetScript = Join-Path $PSScriptRoot 'renderer-stack-budget.py'
    $rendererStackFlags = @($cFlags) + @($asmFlags)
    $rendererStackBudgetArguments = @('--object-root', $objectRoot)
    foreach ($selection in @(
            @{ Flag = '-DASM486_FRAME_CONTROL'; Argument = '--asm-frame-control' },
            @{ Flag = '-DASM486_EDGE_DRAWING'; Argument = '--asm-edge' },
            @{ Flag = '-DASM486_RENDER_WORLD'; Argument = '--asm-world' },
            @{ Flag = '-DASM486_RENDER_POLY'; Argument = '--asm-poly' },
            @{ Flag = '-DASM486_BMODEL_POLYGON_CLIP'; Argument = '--asm-clip' },
            @{ Flag = '-DASM486_BSP_WALK'; Argument = '--asm-bsp-walk' })) {
        if ($rendererStackFlags -contains $selection.Flag) {
            $rendererStackBudgetArguments += $selection.Argument
        }
    }
    if ($Instrumentation) {
        $rendererStackBudgetArguments += '--instrumented'
    }
    Write-Host 'Checking generated renderer stack frames'
    & python $rendererStackBudgetScript @rendererStackBudgetArguments
    if ($LASTEXITCODE -ne 0) {
        throw "Generated renderer stack budget check failed with exit code $LASTEXITCODE."
    }

    Write-Host "Linking $executableName"
    $linkFlags = @($optimizationLevel, $marchFlag, $mtuneFlag, '-s') + $objects + $glideLinkInputs + @('-lm', "-Wl,-Map=$linkMap", '-o', $executable)
    & $compiler @linkFlags
    if ($LASTEXITCODE -ne 0) {
        throw "DJGPP link failed with exit code $LASTEXITCODE."
    }

    # Gate the shipping ISA before even the real-mode loader/DPMI provider.
    # The separate i386 C-reference diagnostic retains its original loader.
    if ($CpuTarget -eq 'i486') {
        $cpuGuardAssemblerRoot = Join-Path $outputRoot 'cpu-guard-djasm'
        $cpuGuardAssemblerArguments = @(
            '--bundle', (Join-Path $PSScriptRoot 'isa-runtime-reference'),
            '--output', $cpuGuardAssemblerRoot
        )
        if (-not [string]::IsNullOrWhiteSpace($HostCompiler)) {
            $cpuGuardAssemblerArguments += @('--host-compiler', $HostCompiler)
        }
        & python (Join-Path $PSScriptRoot 'djgpp-assembler-tool.py') @cpuGuardAssemblerArguments
        if ($LASTEXITCODE -ne 0) { throw 'Unable to build the CPU-guard assembler.' }
        & python (Join-Path $PSScriptRoot 'dos-cpu-guard.py') `
            --archive (Join-Path $ToolRoot 'downloads/djlsr205.zip') `
            --djasm (Join-Path $cpuGuardAssemblerRoot 'djasm-host.exe') --executable $executable
        if ($LASTEXITCODE -ne 0) { throw 'Unable to install the startup CPU guard.' }
    }

    if (-not (Test-Path -LiteralPath $executable -PathType Leaf)) {
        throw "Link reported success but '$executable' was not created."
    }

    $coffImage = Export-Go32CoffImage -Executable $executable -Output (Join-Path $outputRoot 'linked.coff')
    $format = (& $objdump -f $coffImage | Out-String)
    if ($LASTEXITCODE -ne 0) {
        throw 'Unable to inspect the linked DOS executable with objdump.'
    }
    if ($format -notmatch 'coff-go32') {
        throw ("The linked file does not report the expected COFF/GO32 format:" + [Environment]::NewLine + $format)
    }

    # --- Blocking ISA gate -------------------------------------------------
    # The object audit is the instruction-level gate for the selected target.
    # Its ratchet rejects new or increasing above-target encodings; the i486
    # release baseline is zero. Unknown instructions and non-exempt P6
    # instructions always fail. See tools\golden\isa-baseline.json.
    $isaBaselinePath = Join-Path $PSScriptRoot 'golden\isa-baseline.json'
    $isaAuditScript = Join-Path $PSScriptRoot 'isa-audit.ps1'
    # Each executable variant owns its evidence even when selector sets share a
    # profile directory. qprof must never replace quake.exe's instruction proof.
    $isaReportRoot = Join-Path $outputRoot ('isa-' + [IO.Path]::GetFileNameWithoutExtension($executableName))
    New-Item -ItemType Directory -Path $isaReportRoot -Force | Out-Null
    $isaReportPath = Join-Path $isaReportRoot 'isa-audit.json'
    $linkedIsaReportPath = Join-Path $isaReportRoot 'isa-audit-linked.json'
    $projectProofIndex = $null
    if (-not $SkipIsaAudit -and $CpuTarget -eq 'i486') {
        $proofRunId = Get-Date -Format 'yyyyMMdd-HHmmssfff'
        $projectProofRoot = Join-Path $isaReportRoot ('project-source-' + $proofRunId)
        $projectInputsPath = Join-Path $isaReportRoot ('project-inputs-' + $proofRunId + '.json')
        $projectInputs = @(foreach ($unit in $allSources) {
            $assemblyName = $unit.BaseName + $(if ($unit.Extension -ieq '.c') { '.s' } else { '.pp.s' })
            [ordered]@{source=$unit.FullName;object=(Join-Path $objectRoot ($unit.BaseName + '.obj'));
                assembly=(Join-Path $objectRoot $assemblyName);handwrittenAssembly=($unit.Extension -ine '.c')}
        })
        if ($null -ne $qemuGlideWrapperSource) {
            $projectInputs += [ordered]@{
                source=$qemuGlideWrapperSource
                object=$qemuGlideWrapperObject
                assembly=$qemuGlideWrapperAssembly
                handwrittenAssembly=$false
            }
        }
        ConvertTo-Json -InputObject $projectInputs -Depth 5 | Set-Content -LiteralPath $projectInputsPath -Encoding UTF8
        & python (Join-Path $PSScriptRoot 'project-source-proofs.py') --inputs $projectInputsPath `
            --compiler $compiler --output $projectProofRoot
        if ($LASTEXITCODE -ne 0) { throw 'Exact project source/instruction boundary reproduction failed.' }
        $projectProofIndex = Join-Path $projectProofRoot 'proof-index.json'
    }


    $isaExemptions = @('crc.obj:_crctable')
    # These are linker-runtime data, not executable instructions. The CRC table
    # is 256 words at .text+0x40; doserr2e's _map byte table is .text+0x30..12f.
    # DJGPP 12.2 libc's doprnt dispatch table is 123 relocated 32-bit text
    # pointers at .text offsets 0x2dc..0x4c7, indexed by the preceding indirect
    # jump. libc dpmiexcp's _except_to_sig has a 17-entry pointer table at
    # .text+0x2b8..0x2fb. Every exemption is applied only to its data range in
    # both objects and the linked executable.
    $linkedIsaExemptions = @()
    $linkedIsaExemptRanges = @(
        'crc.obj:.text:0x40:0x240',
        'libc-doserr2e.obj:.text:0x30:0x130',
        'libc-doprnt.obj:.text:0x2dc:0x4c8',
        'libc-dpmiexcp.obj:.text:0x2b8:0x2fc'
    )
    $isaExemptRanges = @()
    $benchHarnessObjectPath = Join-Path $objectRoot 'bench486_harness.obj'
    if ($Benchmark -and (Test-Path -LiteralPath $benchHarnessObjectPath -PathType Leaf)) {
        $benchHarnessSymbolLines = @(& $objdump -t $benchHarnessObjectPath)
        if ($LASTEXITCODE -ne 0) { throw "objdump -t failed for '$benchHarnessObjectPath'." }
        $benchHarnessHeaders = @(& $objdump -h $benchHarnessObjectPath)
        if ($LASTEXITCODE -ne 0) { throw "objdump -h failed for '$benchHarnessObjectPath'." }
        $benchHarnessTextHeaders = @($benchHarnessHeaders | Where-Object { $_ -match '^\s*\d+\s+\.text\s+' })
        if ($benchHarnessTextHeaders.Count -ne 1) { throw 'Expected one bench486_harness .text section.' }
        $benchHarnessTextNumber = [int]([regex]::Match($benchHarnessTextHeaders[0], '^\s*(\d+)').Groups[1].Value) + 1
        $modeNameTextPattern = '\(sec\s+' + $benchHarnessTextNumber + '\).*\s_mode_names\.\d+$'
        # A label table already stored in .data needs no .text boundary handling.
        $modeNameSymbolLines = @($benchHarnessSymbolLines | Where-Object { $_ -match $modeNameTextPattern })
        if ($modeNameSymbolLines.Count -gt 1) {
            throw "Expected at most one benchmark mode-name table in '$benchHarnessObjectPath'."
        }
        if ($modeNameSymbolLines.Count -eq 1) {
            $modeNameSymbolLine = [string]$modeNameSymbolLines[0]
            $modeNameMatch = [regex]::Match($modeNameSymbolLine, '0x(?<address>[0-9a-fA-F]+) (?<symbol>_mode_names\.\d+)$')
            if (-not $modeNameMatch.Success) {
                throw "Could not parse the benchmark mode-name table symbol in '$benchHarnessObjectPath': $modeNameSymbolLine"
            }
            $modeNameSymbol = $modeNameMatch.Groups['symbol'].Value
            $modeNameStart = [Convert]::ToInt64($modeNameMatch.Groups['address'].Value, 16)
            $modeNameEnd = $modeNameStart + (5 * 4)

            # DJGPP places this five-pointer benchmark label table in .text.
            # A linear disassembly interprets the third pointer's 0f 5d bytes as
            # MINPS, although all five words are linker relocations to .text.
            # Discover the range from the local symbol and fail closed unless
            # every expected word has exactly one DIR32 relocation.
            $benchHarnessRelocationLines = @(& $objdump -r $benchHarnessObjectPath)
            if ($LASTEXITCODE -ne 0) { throw "objdump -r failed for '$benchHarnessObjectPath'." }
            $currentRelocationSection = $null
            $modeNameRelocations = New-Object System.Collections.Generic.List[object]
            foreach ($relocationLine in $benchHarnessRelocationLines) {
                $sectionMatch = [regex]::Match($relocationLine, '^RELOCATION RECORDS FOR \[(?<section>[^\]]+)\]:$')
                if ($sectionMatch.Success) {
                    $currentRelocationSection = $sectionMatch.Groups['section'].Value
                    continue
                }
                if ($currentRelocationSection -ne '.text') { continue }
                $relocationMatch = [regex]::Match($relocationLine, '^\s*(?<offset>[0-9a-fA-F]+)\s+(?<type>\S+)\s+(?<target>\S+)')
                if (-not $relocationMatch.Success) { continue }
                $relocationOffset = [Convert]::ToInt64($relocationMatch.Groups['offset'].Value, 16)
                if ($relocationOffset -ge $modeNameStart -and $relocationOffset -lt $modeNameEnd) {
                    $modeNameRelocations.Add([pscustomobject]@{
                        offset = $relocationOffset
                        type = $relocationMatch.Groups['type'].Value
                        target = $relocationMatch.Groups['target'].Value
                    })
                }
            }
            if ($modeNameRelocations.Count -ne 5) {
                throw "Expected five relocated pointers for $modeNameSymbol in '$benchHarnessObjectPath'; found $($modeNameRelocations.Count)."
            }
            for ($pointerIndex = 0; $pointerIndex -lt 5; $pointerIndex++) {
                $expectedOffset = $modeNameStart + (4 * $pointerIndex)
                $pointerRelocation = @($modeNameRelocations | Where-Object { $_.offset -eq $expectedOffset })
                if ($pointerRelocation.Count -ne 1 -or
                    $pointerRelocation[0].type -ne 'dir32' -or
                    $pointerRelocation[0].target -ne '.text') {
                    throw "Benchmark mode-name table word at .text+0x$('{0:x}' -f $expectedOffset) is not one DIR32 .text relocation."
                }
            }

            $modeNameRange = 'bench486_harness.obj:.text:0x{0:x}:0x{1:x}' -f $modeNameStart, $modeNameEnd
            $isaExemptRanges += $modeNameRange
            $linkedIsaExemptRanges += $modeNameRange
            Write-Host ("Recognized relocated benchmark label data: {0} ({1})" -f $modeNameRange, $modeNameSymbol)
        }
    }
    # Audit exactly the objects this build produced.  A build recompiles sources
    # in place, so an object directory also holds objects left behind by selector
    # sets that are no longer active; auditing the directory would make the count
    # depend on build history rather than on the current sources, which made the
    # i386 figure oscillate between 1027 and 1029 across identical builds.
    $isaObjectNames = @($objects | ForEach-Object { Split-Path -Leaf $_ })

    $strictProjectParameters = @{}
    if ($null -ne $projectProofIndex) {
        $strictProjectParameters.ObjectCodeDataProofJson = $projectProofIndex
        # Source directives and exact reassembly replace every legacy waiver.
        $isaExemptions = @()
        $isaExemptRanges = @()
        $linkedIsaExemptions = @()
        $linkedIsaExemptRanges = @()
    }
    if ($SkipIsaAudit) {
        Write-Host 'ISA audit: SKIPPED (-SkipIsaAudit) -- this build is not a promotion candidate.'
    }
    else {
        & $isaAuditScript @strictProjectParameters -BuildRoot $outputRoot -ObjectRoot $objectRoot `
            -ExeName $executableName -MaxIsa $CpuTarget -SkipExecutable `
            -ObjectNames $isaObjectNames `
            -OutputJson $isaReportPath -Exempt $isaExemptions -ExemptRange $isaExemptRanges
        if (-not (Test-Path -LiteralPath $isaReportPath -PathType Leaf)) {
            throw "isa-audit.ps1 did not write a report to '$isaReportPath'; the ISA gate cannot be evaluated."
        }
    }

    if ((-not $SkipIsaAudit) -or $RecordIsaBaseline) {
        $isaReport = Get-Content -LiteralPath $isaReportPath -Raw | ConvertFrom-Json
        $isaBaseline = Get-Content -LiteralPath $isaBaselinePath -Raw | ConvertFrom-Json
        # Key on the variant as well as the target. -Benchmark compiles the
        # test-owned BENCH486 harness and -Instrumentation compiles the PROFILE486
        # counters, so each build has its own instruction mix and baseline.
        $isaVariantKey = '{0}/{1}' -f $CpuTarget, $executableName
        $isaTarget = $isaBaseline.targets.PSObject.Properties[$isaVariantKey]

        # Normalise the report's "encoding (isa)" strings into a plain count map.
        $isaFound = [ordered]@{}
        foreach ($entry in @($isaReport.violationEncodings)) {
            $isaFound[$entry.encoding] = [int]$entry.count
        }
        $isaFoundTotal = [int](($isaFound.Values | Measure-Object -Sum).Sum)

        # Encodings that are string data decoded as instructions.  DJGPP emits
        # string literals into .text, so objdump reads them as code; 62 and 63 are
        # the two opcodes this tree's message text decodes into ("ad" -> bound,
        # "ck " -> arpl, and so on).  They are excluded from enforcement, not
        # hidden: they still print, and their count still tracks the message
        # strings rather than any instruction.  They cannot be exempted by symbol
        # the way crc.obj:_crctable is, because they appear in ~50 objects.  This
        # is the same defect tools\isa-audit-source.py avoids at source level, and
        # it cannot affect the i486 variants because arpl and bound are i486
        # instructions.  See noiseEncodings in tools\golden\isa-baseline.json.
        $isaNoise = @('62', '63')
        $isaNoiseSeen = @($isaFound.Keys | Where-Object { $isaNoise -contains ($_ -split ' ')[0] })
        $isaNoiseTotal = [int](($isaNoiseSeen | ForEach-Object { $isaFound[$_] } | Measure-Object -Sum).Sum)
        $isaEnforced = New-Object System.Collections.Generic.List[string]
        foreach ($key in $isaFound.Keys) {
            if ($isaNoise -notcontains ($key -split ' ')[0]) {
                $isaEnforced.Add($key)
            }
        }
        $isaEnforcedTotal = $isaFoundTotal - $isaNoiseTotal

        if ($RecordIsaBaseline) {
            if ($null -eq $isaTarget) {
                throw "Cannot record an ISA baseline for variant '$isaVariantKey': it is absent from $isaBaselinePath. Add the variant first."
            }
            $recorded = [ordered]@{}
            foreach ($key in $isaEnforced) { $recorded[$key] = $isaFound[$key] }
            $isaTarget.Value.encodings = $recorded
            $isaTarget.Value.totalAbove = $isaEnforcedTotal
            $isaTarget.Value.recorded = (Get-Date).ToString('yyyy-MM-dd')
            $isaBaseline | ConvertTo-Json -Depth 8 | Set-Content -LiteralPath $isaBaselinePath -Encoding ASCII
            Write-Host ("ISA baseline recorded for {0}: {1} enforced above-{2} instruction(s) (+{3} string-data decode, not enforced)." -f
                $isaVariantKey, $isaEnforcedTotal, $CpuTarget, $isaNoiseTotal)
            Write-Host ('  diff {0} and confirm every changed figure is one you intended to change.' -f $isaBaselinePath)
        }
        elseif ($null -eq $isaTarget) {
            throw (("No ISA baseline recorded for variant '{0}'. The gate fails closed: record one with" -f $isaVariantKey) +
            ' -RecordIsaBaseline, or read tools\golden\isa-baseline.json.')
        }
        else {
            $isaFailures = New-Object System.Collections.Generic.List[string]

            if ([int]$isaReport.unclassifiedCount -ne 0) {
                $isaFailures.Add(("unclassified instructions: {0} (must be 0; an unclassified instruction never passes)" -f $isaReport.unclassifiedCount))
            }

            # p6 is MMX/SSE/3DNow and is never acceptable in this tree, so it is
            # absolute rather than ratcheted -- but the CRC table's exemption is
            # what keeps it out of the violation list, so it is counted here too.
            $isaP6 = [int]$isaReport.isaTotals.p6
            $isaP6Exempt = [int]$isaReport.exemptedCount
            if (($isaP6 - $isaP6Exempt) -gt 0) {
                $isaFailures.Add(("non-exempt p6 (MMX/SSE) instructions: {0} (must be 0)" -f ($isaP6 - $isaP6Exempt)))
            }

            $isaRecorded = $isaTarget.Value.encodings
            # Noise was computed above, before the record branch, so both paths
            # compare the same enforced set.
            foreach ($key in $isaEnforced) {
                $recordedCount = 0
                if ($null -ne $isaRecorded -and
                    @($isaRecorded.PSObject.Properties | ForEach-Object { $_.Name }) -contains $key) {
                    $recordedCount = [int]$isaRecorded.$key
                }
                if ($isaFound[$key] -gt $recordedCount) {
                    $isaFailures.Add(("encoding '{0}': {1} above baseline {2}" -f $key, $isaFound[$key], $recordedCount))
                }
            }
            $isaRemoved = @()
            if ($null -ne $isaRecorded) {
                # Empty JSON objects have no adapted Properties.Name member
                # under StrictMode. Enumerate the property collection itself so
                # a valid zero-above-target baseline produces an empty key list.
                $isaRecordedKeys = @($isaRecorded.PSObject.Properties | ForEach-Object { $_.Name })
                foreach ($key in $isaRecordedKeys) {
                    if (-not ($isaFound.Keys -contains $key)) {
                        $isaRemoved += $key
                    }
                }
            }

            $isaProgress = if ($null -ne $isaTarget.Value.totalAbove -and [int]$isaTarget.Value.totalAbove -gt 0) {
                'baseline {0}, now {1}' -f $isaTarget.Value.totalAbove, $isaEnforcedTotal
            }
            else {
                '{0}' -f $isaEnforcedTotal
            }
            Write-Host ('ISA gate {0}: {1} enforced above-{2} instruction(s) [{3}], {4} unclassified, {5} exempt, {6} not enforced.' -f
                $(if ($isaFailures.Count -eq 0) { 'PASS' } else { 'FAIL' }),
                $isaEnforcedTotal, $CpuTarget, $isaProgress, $isaReport.unclassifiedCount, $isaReport.exemptedCount, $isaNoiseTotal)
            if ($isaNoiseSeen.Count -gt 0) {
                Write-Host ('  not enforced, string data decoded as code: {0} ({1} instruction(s))' -f
                    ($isaNoiseSeen -join ', '),
                    (($isaNoiseSeen | ForEach-Object { $isaFound[$_] }) | Measure-Object -Sum).Sum)
            }

            if ($isaRemoved.Count -gt 0) {
                Write-Host ('  cleared since the baseline: {0} -- ratchet with -RecordIsaBaseline.' -f ($isaRemoved -join ', '))
            }
            if ($isaFailures.Count -gt 0) {
                Write-Host ('  {0}' -f ($isaFailures -join [Environment]::NewLine + '  '))
                throw (("ISA gate failed for variant '{0}'. The nominal target is a ratchet, not yet an absolute pass:" -f $isaVariantKey) +
                ' an above-target instruction count regressed. See tools\golden\isa-baseline.json and the' +
                " 'A separate i386 codepath exists' entry in docs/history/ASM486-HANDOFF.md.")
            }
        }
    }

    if ((-not $SkipIsaAudit) -and $CpuTarget -eq 'i486') {
        $verifyIsaArguments = @{}
        if (-not [string]::IsNullOrWhiteSpace($HostCompiler)) {
            $verifyIsaArguments.HostCompiler = $HostCompiler
        }
        if ($Native3dfxEngine) {
            if ($OwnedSst1) {
                $verifyIsaArguments.ExternalRuntimeObjectPattern = @('libc-*.obj')
            }
            elseif ([string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
                # Only the exact hand-written Glide CPUID object is classified
                # by the guarded path proof. Every Glide C member gets a
                # source-bound proof; libc remains fully decoded.
                $verifyIsaArguments.ExternalRuntimeObjectPattern = @(
                    'libglide2x-cpuid.obj',
                    'libc-*.obj'
                )
                $verifyIsaArguments.Native3dfxEngine = $true
                $verifyIsaArguments.GlideSourceRoot = $GlideRoot
            }
            else {
                # dxe3gen emits the loader/import thunk as a generated archive
                # member. The exact import-library hash was verified against
                # the pinned QEMU wrapper manifest above; the linked ISA audit
                # still decodes every instruction in this member.
                $verifyIsaArguments.ExternalRuntimeObjectPattern = @(
                    'libc-*.obj',
                    'libfxgl2-dxe_tmp.obj'
                )
                $verifyIsaArguments.ArtifactCodeDataLayoutJson = Join-Path $PSScriptRoot 'external-artifact-code-data.json'
            }
        }
        & (Join-Path $PSScriptRoot 'verify-executable-isa.ps1') -BuildRoot $outputRoot -MapPath $linkMap `
            -ReportRoot $isaReportRoot -ProjectProofIndex $projectProofIndex -ToolRoot $ToolRoot `
            -ExecutableName $executableName -ObjectRoot $objectRoot -ObjectNames $isaObjectNames `
            @verifyIsaArguments
        if (-not (Test-Path -LiteralPath $linkedIsaReportPath -PathType Leaf)) {
            throw 'The linked ISA audit did not produce a report; the executable compatibility gate cannot be evaluated.'
        }
        $linkedIsaReport = Get-Content -LiteralPath $linkedIsaReportPath -Raw | ConvertFrom-Json
        if (-not $linkedIsaReport.pass -or [int]$linkedIsaReport.instructionAudit.linkedInstructionsVerified -le 0) {
            throw 'The linked executable ISA audit did not inspect an instruction stream.'
        }
    }
    elseif ($CpuTarget -eq 'i386') {
        Write-Host 'Linked executable i486 audit: skipped for the separate i386 target.'
    }

    # The build passed.  Record what it was made from, so every runner can tell
    # whether the executable it is about to test is this build rather than an
    # older one that happens to sit at the same path.  The builder is the only
    # component that knows, so it is the only one that can write this: a runner
    # invoked with -SkipBuild after somebody else's build has nothing else to
    # check against, and "the file exists" is not evidence of anything.
    #
    # Placed after the ISA gate deliberately.  A build that failed the gate throws
    # before reaching this, so a failed build never leaves a fingerprint behind
    # claiming the tree matches.
    # Reuse the source/configuration and optimization-inventory fingerprint
    # embedded in the generated identity. Ledger changes affect the banner.
    Set-BuildFingerprint -Executable $executable -Fingerprint $buildIdentity.fingerprintSha256

    $version = ((& $compiler --version | Select-Object -First 1).ToString()).Trim()
    $manifest = [ordered]@{
        buildNumber = $buildIdentity.number
        productVersion = $buildIdentity.version
        productBuild = $buildIdentity.build
        productBuildId = $buildIdentity.id
        productBuildFingerprintSha256 = $buildIdentity.fingerprintSha256
        sourceTreeSha256 = $buildIdentity.sourceTreeSha256
        optimizationAttempts = $buildIdentity.inventory
        buildNumberHeaderSha256 = (Get-FileHash -LiteralPath $buildNumberHeader -Algorithm SHA256).Hash
        compiler = $version
        target = $toolManifest.djgpp.target
        cpuTarget = $CpuTarget
        cpuModel = $cpuModel
        fpuModel = $fpuModel
        fpuRequired = $true
        floatingPointMode = $floatingPointMode
        march = $marchFlag
        mtune = $mtuneFlag
        cSourceCount = $allCSources.Count
        standaloneCSourceCount = $cSources.Count
        includedCSourceCount = $includedCSources.Count
        includedCSources = $includedCSources
        assemblySourceCount = $asmSources.Count
        benchmarkBuild = [bool]$Benchmark
        profileBuild = [bool]$Instrumentation
        linkMap = $linkMap
    }
    if ($MemoryAllocationTrace) {
        $manifest['memoryAllocationTraceBuild'] = $true
    }

    # The selector echo, in the order the manifest has always listed it. That order
    # is SuffixOrder minus the three selectors already emitted above, which is
    # checked rather than assumed -- a fourth hand-maintained list here is exactly
    # what this refactor is removing.
    foreach ($name in $script:ManifestSelectorOrder) {
        $selector = Get-SelectorEntry -Name $name
        $manifest[$selector.Manifest] = Get-SelectorValue -Name $name
    }

    $manifest['optimizationProfile'] = $OptimizationProfile
    $manifest['optimizationLevel'] = $optimizationLevel
    $manifest['textureAxisCacheEntries'] = $TextureAxisCacheEntries
    $manifest['cSources'] = @($cSources.Name)
    $manifest['assemblySources'] = @($asmSources.Name)
    $manifest['sourcePaths'] = [ordered]@{
        c = @($cSources | ForEach-Object {
            [IO.Path]::GetRelativePath($sourceRoot, $_.FullName) -replace '\\', '/'
        })
        assembly = @($asmSources | ForEach-Object {
            [IO.Path]::GetRelativePath($sourceRoot, $_.FullName) -replace '\\', '/'
        })
    }
    if ($Native3dfxEngine) {
        $manifest['native3dfxEngine'] = $true
        $manifest['ownedSst1'] = [bool]$OwnedSst1
        if ($OwnedSst1) {
            $manifest['renderer'] = 'native-independent'
            $manifest['nativeBackend'] = 'project-owned'
        }
        elseif ([string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
            $manifest['renderer'] = 'glide-development'
            $manifest['nativeBackend'] = 'external-glide-static'
        }
        else {
            $manifest['renderer'] = 'qemu-glide-hle'
            $manifest['nativeBackend'] = 'qemu-glidept-wrapper'
        }
        $manifest['nativeSourceGroups'] = $nativeProductSourceGroups
        $manifest['nativeSourcePaths'] = @($nativeProductSources | ForEach-Object {
            [IO.Path]::GetRelativePath($repoRoot, $_.FullName) -replace '\\', '/'
        })
        $manifest['nativeCSourceCount'] = $nativeProductSources.Count
        $manifest['nativeCFlags'] = @($nativeCFlags)
        $manifest['nativeDosCFlags'] = @($nativeDosCFlags)
        $manifest['nativeRuntimeCFlags'] = @($nativeRuntimeCFlags)
        $manifest['qemuGlideHle'] = -not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)
        if (-not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot)) {
            $manifest['qemuGlideSourceRoot'] = $QemuGlideSourceRoot
            $manifest['qemuGlideWrapperDirectory'] = $QemuGlideWrapperDirectory
            $manifest['qemuGlideSourceCommit'] = $qemuGlideSourceCommit
            $manifest['qemuGlideWrapperSource'] = $qemuGlideWrapperSource
            $manifest['qemuGlideWrapperSourceSha256'] = (Get-FileHash -LiteralPath $qemuGlideWrapperSource -Algorithm SHA256).Hash
            $manifest['qemuGlideWrapperObjectSha256'] = (Get-FileHash -LiteralPath $qemuGlideWrapperObject -Algorithm SHA256).Hash
            $manifest['qemuGlideImportLibrary'] = $builtWrapperImportLibrary
            $manifest['qemuGlideImportLibrarySha256'] = (Get-FileHash -LiteralPath $builtWrapperImportLibrary -Algorithm SHA256).Hash
            $manifest['qemuGlideRuntimeDxe'] = $builtWrapperDxe
            $manifest['qemuGlideRuntimeDxeSha256'] = (Get-FileHash -LiteralPath $builtWrapperDxe -Algorithm SHA256).Hash
            $artifactLayout = Join-Path $PSScriptRoot 'external-artifact-code-data.json'
            $manifest['qemuGlideExternalCodeDataLayout'] = $artifactLayout
            $manifest['qemuGlideExternalCodeDataLayoutSha256'] = (Get-FileHash -LiteralPath $artifactLayout -Algorithm SHA256).Hash
        }
    }
    $manifest['sourceCommit'] = $buildIdentity.sourceRevision
    $manifest['executable'] = $executable
    $manifest['objectRoot'] = $objectRoot
    $manifest['executableSha256'] = (Get-FileHash -LiteralPath $executable -Algorithm SHA256).Hash
    $manifest['compatibilityPolicySha256'] = Get-CompatibilityPolicyFingerprint -RepoRoot $repoRoot
    $manifest['isaAuditStatus'] = if ($SkipIsaAudit) { 'SKIPPED' } else { 'PASS' }
    $manifest['isaAuditReport'] = if ($SkipIsaAudit) { $null } else { $isaReportPath }
    $manifest['isaAuditReportSha256'] = if ($SkipIsaAudit) { $null } else { (Get-FileHash -LiteralPath $isaReportPath -Algorithm SHA256).Hash }
    $manifest['isaLinkedAuditReport'] = if ($SkipIsaAudit -or $CpuTarget -ne 'i486') { $null } else { $linkedIsaReportPath }
    $manifest['isaLinkedAuditReportSha256'] = if ($SkipIsaAudit -or $CpuTarget -ne 'i486') { $null } else { (Get-FileHash -LiteralPath $linkedIsaReportPath -Algorithm SHA256).Hash }
    $manifest['sourceBoundIsa'] = (-not $SkipIsaAudit -and $CpuTarget -eq 'i486')
    $manifest['embeddedStartupIsa'] = if ($SkipIsaAudit -or $CpuTarget -ne 'i486') { $null } else { $linkedIsaReport.embeddedStartupIsa }
    $manifest['actualRelocatedIsa'] = if ($SkipIsaAudit -or $CpuTarget -ne 'i486') { $null } else { $linkedIsaReport.actualRelocatedIsa }
    $manifest['externalDpmiProviderIsa'] = if ($SkipIsaAudit -or $CpuTarget -ne 'i486') { $null } else { $linkedIsaReport.externalDpmiProvider }

    $manifest | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $outputRoot $manifestName) -Encoding ASCII

    Write-Host "Built $executable"
    Write-Host "C sources: $($allCSources.Count) retained, $($cSources.Count) standalone; assembly sources: $($asmSources.Count)"} finally {
    $env:DJDIR = $oldDjdir
    $env:GCC_EXEC_PREFIX = $oldGccExecPrefix
    $env:PATH = $oldPath
}
