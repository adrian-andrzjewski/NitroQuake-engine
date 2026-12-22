<#
.SYNOPSIS
    Verify the standalone game: source/build contracts and strict DOS ISA audits.
.DESCRIPTION
    No emulator or external benchmark checkout is required. -HostOnly omits
    compilation and compiler-dependent binary gates. Runtime and performance
    acceptance belongs to the separately versioned benchmark suite.
#>
[CmdletBinding()]
param(
    [switch]$HostOnly,
    [ValidateSet('i486', 'i386')]
    [string]$CpuTarget = 'i486',
    [switch]$NoBootstrap,
    [switch]$SkipReleaseGuard
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Continue'

$repoRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
$pushLocation = Get-Location
Set-Location $repoRoot

$results = New-Object System.Collections.Generic.List[object]
$sw = [System.Diagnostics.Stopwatch]::StartNew()

function Invoke-Gate {
    param(
        [Parameter(Mandatory = $true)][string]$Name,
        [Parameter(Mandatory = $true)][string]$Kind,
        [Parameter(Mandatory = $true)][string[]]$Command,
        [int]$TimeoutSeconds = 0
    )

    Write-Host ''
    Write-Host ('=' * 78)
    Write-Host ("  {0}" -f $Name)
    Write-Host ('=' * 78)

    $gateWatch = [System.Diagnostics.Stopwatch]::StartNew()
    try {
        if ($TimeoutSeconds -gt 0) {
            # A job, not an in-process call: the only way to bound a child that
            # wedges.  -ArgumentList takes ONE flat array whose elements become
            # the scriptblock's parameters, so the command vector and the
            # directory are its two elements.  Passing -ArgumentList twice is a
            # binding error, and wrapping the command in a unary comma nests it
            # one level too deep ($Command[0] is then the whole vector, which
            # splats as a single joined command name), so both of those forms
            # were broken and this branch was unreachable.  The job's last
            # statement is the child's exit code, because a job returns values
            # rather than setting the caller's $LASTEXITCODE.
            $job = Start-Job -ScriptBlock {
                param($Command, $RepoRoot)
                Set-Location $RepoRoot
                & $Command[0] @($Command[1..($Command.Count - 1)])
                $LASTEXITCODE
            } -ArgumentList @($Command, $repoRoot)
            try {
                if (-not (Wait-Job $job -Timeout $TimeoutSeconds)) {
                    Stop-Job $job
                    throw "timed out after $TimeoutSeconds s"
                }
                $output = @(Receive-Job $job)
                $output | Out-Host
                $code = if ($output.Count -gt 0) { [int]$output[-1] } else { 1 }
            }
            finally {
                Remove-Job $job -Force -ErrorAction SilentlyContinue
            }
        }
        else {
            & $Command[0] @($Command[1..($Command.Count - 1)]) 2>&1 | Out-Host
            $code = $LASTEXITCODE
        }
    }
    catch {
        Write-Host ("  FAILED: {0}" -f $_.Exception.Message) -ForegroundColor Red
        $code = 1
    }
    $gateWatch.Stop()

    $ok = ($code -eq 0)
    $results.Add([pscustomobject]@{
            gate     = $Name
            kind     = $Kind
            exit     = $code
            seconds  = [math]::Round($gateWatch.Elapsed.TotalSeconds, 1)
            result   = $(if ($ok) { 'PASS' } else { 'FAIL' })
        })
    if (-not $ok) {
        Write-Host ("  -> FAIL (exit {0})" -f $code) -ForegroundColor Red
    }
    else {
        Write-Host ("  -> PASS ({0:N1}s)" -f $gateWatch.Elapsed.TotalSeconds) -ForegroundColor Green
    }
    return $ok
}

$pwshExe = (Get-Command pwsh -ErrorAction SilentlyContinue)
if ($null -eq $pwshExe) { $pwshExe = (Get-Command powershell) }
$nb = if ($NoBootstrap) { @('-NoBootstrap') } else { @() }

# test-cpu-guard-dos.py is intentionally unregistered here: it is an optional
# DOSBox-X emulator test and belongs to the benchmark suite, not these gates.
foreach ($test in @('doc-structure-check.ps1', 'test-build-number.ps1', 'test-build-fingerprints.ps1', 'test-renderer-profile-completeness.ps1')) {
    Invoke-Gate -Name $test -Kind 'host' -Command @($pwshExe.Source, '-NoProfile', '-File', "tools/$test") | Out-Null
}
foreach ($test in @('test-source-layout.py', 'test-header-dependencies.py', 'test-build-dos.py', 'test-bootstrap-dos.py', 'test-frame-timing-export.py', 'test-profile-coarse.py', 'test-optimization-history.py', 'test-isa-audit.py', 'test-sysinfo-dos.py', 'test-video-dos.py', 'test-renderer-stack-budget.py', 'test-memory-budget.py', 'test-i486-release-guard.py', 'test-native-texel-oracle.py', 'test-native-texture-oracle.py', 'test-native-water-warp.py', 'test-native-font-overlay.py', 'test-native-fog.py', 'test-native-fog-policy.py', 'test-native-palette-shift.py', 'test-native-map-release.py', 'test-native-alias-vertex.py', 'test-native-bsp-uv-aspect.py', 'test-native-view-readiness.py', 'test-native-alias-cache.py', 'test-native-audio-service.py', 'test-native-backend-boundary.py', 'test-native-camera-projection.py', 'test-native-console-background.py', 'test-native-crop-row-copy.py', 'test-native-demo-loop.py', 'test-native-lightmap-input-export.py', 'test-native-lightmap-shape.py', 'test-native-masked-light-cells.py', 'test-native-opaque-depth-policy.py', 'test-native-provider-device.py', 'test-native-provider-frame-errors.py', 'test-native-provider-raster.py', 'test-native-provider-resources.py', 'test-native-provider-services.py', 'test-native-pvs-cache.py', 'test-native-sampler-state.py', 'test-native-sky-grid-cache.py', 'test-native-sprite-vertex.py', 'test-native-texture-lod-probe.py', 'test-native-warp-borrows.py', 'test-native-stub-boundary.py', 'test-native-warp-dispatch.py', 'test-bsp-lightmap-span.py', 'test-source-archive.py')) {
    Invoke-Gate -Name $test -Kind 'host' -Command @('python', "tools/$test") | Out-Null
}
foreach ($test in @('test-renderer-ownership.py', 'test-native-ownership.py', 'test-native-inputs.py', 'test-particle-dos-contract.py', 'test-visibility-dos-contract.py', 'test-native-control-dos-contract.py', 'test-lightmap-dos-contract.py', 'test-dos-observer.py')) {
    Invoke-Gate -Name $test -Kind 'host' -Command @('python', "tools/$test") | Out-Null
}
Invoke-Gate -Name 'test-native-fullbright.py (texture masks and Glide state transitions)' -Kind 'host' `
    -Command @('python', 'tools/test-native-fullbright.py') | Out-Null
if (-not $HostOnly) {
Invoke-Gate -Name 'test-native-core.py (mock behavior and strict i486 COFF)' -Kind 'host' `
    -Command @('python', 'tools/test-native-core.py') | Out-Null
Invoke-Gate -Name 'test-native-build.py (CPU and direct dependency rejection)' -Kind 'host' `
    -Command @('python', 'tools/test-native-build.py') | Out-Null
Invoke-Gate -Name 'test-native-dos.py (transport faults and strict i486 COFF)' -Kind 'host' `
    -Command @('python', 'tools/test-native-dos.py') | Out-Null
Invoke-Gate -Name 'test-native-engine-headers.py (target engine/native header type contract)' -Kind 'host' `
    -Command @('python', 'tools/test-native-engine-headers.py') | Out-Null
Invoke-Gate -Name 'test-native-brush.py (actual engine brush view and i486 object)' -Kind 'host' `
    -Command @('python', 'tools/test-native-brush.py') | Out-Null
Invoke-Gate -Name 'test-dos-fatal-exit.py (fatal status and shutdown order)' -Kind 'host' `
    -Command @('python', 'tools/test-dos-fatal-exit.py') | Out-Null
Invoke-Gate -Name 'test-renderer-startup.py (early software-product request policy)' -Kind 'host' `
    -Command @('python', 'tools/test-renderer-startup.py') | Out-Null
Invoke-Gate -Name 'test-particle-order.py (C traversal presentation and lifetime order)' -Kind 'host' `
    -Command @('python', 'tools/test-particle-order.py') | Out-Null
Invoke-Gate -Name 'test-native-resource-lifecycle.py (existing C map/cache release order)' -Kind 'host' `
    -Command @('python', 'tools/test-native-resource-lifecycle.py') | Out-Null
Invoke-Gate -Name 'test-native-lifecycle.py (native session/map/frame ownership and fault recovery)' -Kind 'host' `
    -Command @('python', 'tools/test-native-lifecycle.py') | Out-Null
Invoke-Gate -Name 'test-native-lightmap-contract.py (existing C light accumulation and animation)' -Kind 'host' `
    -Command @('python', 'tools/test-native-lightmap-contract.py') | Out-Null
Invoke-Gate -Name 'test-native-lightmap-transfer.py (production I8 transfer against independent rational oracle)' -Kind 'host' `
    -Command @('python', 'tools/test-native-lightmap-transfer.py') | Out-Null
Invoke-Gate -Name 'test-native-lightmap-animation.py (current-source animated material grouping and exact union)' -Kind 'host' `
    -Command @('python', 'tools/test-native-lightmap-animation.py') | Out-Null
Invoke-Gate -Name 'test-lightmap-dos.py (actual C lighting, ABI and complete ISA proof)' -Kind 'build' `
    -Command @('python', 'tools/test-lightmap-dos.py', '--abi') | Out-Null
Invoke-Gate -Name 'test-lightmap-dos.py (selected ASM leaves, ABI and complete ISA proof)' -Kind 'build' `
    -Command @('python', 'tools/test-lightmap-dos.py', '--asm-leaves', '--abi') | Out-Null
Invoke-Gate -Name 'test-native-visibility-contract.py (existing C PVS leaf marking)' -Kind 'host' `
    -Command @('python', 'tools/test-native-visibility-contract.py') | Out-Null
Invoke-Gate -Name 'test-visibility-extraction.py (exact i486 leaf marking owners)' -Kind 'host' `
    -Command @('python', 'tools/test-visibility-extraction.py') | Out-Null
Invoke-Gate -Name 'test-visibility-dos.py (actual C/ASM observer and complete ISA proof)' -Kind 'build' `
    -Command @('python', 'tools/test-visibility-dos.py') | Out-Null
Invoke-Gate -Name 'test-native-control-dos.py (32-bit driver fault model and complete ISA proof)' -Kind 'build' `
    -Command @('python', 'tools/test-native-control-dos.py') | Out-Null
Invoke-Gate -Name 'test-particle-extraction.py (exact i486 particle objects)' -Kind 'host' `
    -Command @('python', 'tools/test-particle-extraction.py') | Out-Null
Invoke-Gate -Name 'test-particle-asm-extraction.py (exact i486 assembly objects)' -Kind 'host' `
    -Command @('python', 'tools/test-particle-asm-extraction.py') | Out-Null
Invoke-Gate -Name 'particle DOS observer (complete executable proof)' -Kind 'build' `
    -Command @('python', 'tools/test-particle-dos.py') | Out-Null
Invoke-Gate -Name 'particle DOS observer zero-XY (complete executable proof)' -Kind 'build' `
    -Command @('python', 'tools/test-particle-dos.py', '--zero-xy') | Out-Null
Invoke-Gate -Name 'native DOS diagnostic (complete executable ISA proof)' -Kind 'build' `
    -Command @('python', 'tools/build-native-diagnostic.py') | Out-Null
# ---- 4: build, carrying the blocking ISA gate. ----------------------------
$configuration = if ($CpuTarget -eq 'i486') { 'i486-release' } else { 'c-reference' }
Invoke-Gate -Name "build-dos ($configuration / $CpuTarget; includes the blocking ISA gate)" -Kind 'build' `
    -Command (@($pwshExe.Source, '-NoProfile', '-File', 'tools/build-dos.ps1', '-Configuration', $configuration, '-CpuTarget', $CpuTarget) + $nb) | Out-Null

# Exercise the actual disassembler gate, including deliberately forbidden code.
# Runs after bootstrap/build so the pinned assembler and objdump are available.
Invoke-Gate -Name 'test-isa-audit-objects (permitted and forbidden machine code)' -Kind 'host' `
    -Command @('python', 'tools/test-isa-audit-objects.py') | Out-Null
foreach ($test in @('test-coff-code-data.py','test-runtime-source-proofs.py',
        'test-djgpp-assembler-tool.py','test-final-executable-isa-ranges.py',
        'test-source-bound-linked-isa.py','test-embedded-startup-isa.py','test-cws-provider-proof.py')) {
# test-djgpp-startup-helpers-proof.py, test-mz-loader-proof.py and
# test-startup-linked-proof.py require built artifacts as arguments
# (--object/--archive/--executable/--djasm/--objdump); they are invoked by
# the DOS build proofs with those arguments, not as bare gates here.
    Invoke-Gate -Name "$test (strict source/binary evidence)" -Kind 'host' `
        -Command @('python', "tools/$test") | Out-Null
}

# ---- 5: the source-level ISA cross-check -----------------------------------
# The gate above counts instructions in the real objects. This one counts them in
# the compiler's own output, which is a genuinely different measurement: the object
# tool sees every inlined copy, this one sees one hit per source construct. That
# independence is the point -- tools\golden\isa-baseline.json records that the two
# landing close together is the evidence its 62/63 string-data exclusion is sound --
# so an unregistered cross-check is not a cross-check.
#
# It was unregistered, which is the same defect run-tests.ps1's own .DESCRIPTION
# records about the six-command checklist this runner replaced.
#
# The ratchet checks each ISA bucket and keeps unknown/P6 counts at zero. This is
# host-only and requires the already installed DOS compiler, but no emulator.
#
# No -NoBootstrap is passed: this tool never installs the toolchain, it only needs
# it present, and it has no such switch. Appending one made argparse exit 2.
Invoke-Gate -Name 'isa-audit-source (source-level ISA ratchet, cross-check)' -Kind 'host' -TimeoutSeconds 600 `
    -Command @('python', 'tools/isa-audit-source.py', '-CpuTarget', $CpuTarget) | Out-Null

# ---- 11: release artefact pins.  Last: it judges a finished build. --------
if ($SkipReleaseGuard) {
    $results.Add([pscustomobject]@{
            gate    = 'guard-i486-release'
            kind    = 'repo'
            exit    = '-'
            seconds = 0
            result  = 'SKIP'
        })
}
else {
    Invoke-Gate -Name 'guard-i486-release' -Kind 'repo' `
        -Command @('python', 'tools/guard-i486-release.py') | Out-Null
}

}
$sw.Stop()

# ---- summary --------------------------------------------------------------
Write-Host ''
Write-Host ('=' * 78)
Write-Host '  SUMMARY'
Write-Host ('=' * 78)
$results | Format-Table -AutoSize | Out-Host

$failed = @($results | Where-Object { $_.result -eq 'FAIL' })
$skipped = @($results | Where-Object { $_.result -eq 'SKIP' })

Write-Host ("  {0} passed, {1} failed, {2} skipped, {3:N1}s total" -f
    @($results | Where-Object { $_.result -eq 'PASS' }).Count, $failed.Count, $skipped.Count, $sw.Elapsed.TotalSeconds)

if ($failed.Count -gt 0) {
    Write-Host ''
    Write-Host '  Failing gates:' -ForegroundColor Red
    foreach ($f in $failed) { Write-Host ("    - {0} (exit {1})" -f $f.gate, $f.exit) -ForegroundColor Red }
}

Write-Host ''
# Current qualification limits are documented with renderer status and the
# benchmark suite's physical-486 acceptance procedure.
Write-Host '  See docs/architecture/renderer-status.md and' -ForegroundColor Yellow
Write-Host '  ../benchmarks/docs/PHYSICAL-486-ACCEPTANCE.md for open qualification gates.' -ForegroundColor Yellow

Set-Location $pushLocation

if ($failed.Count -gt 0) { exit 1 }
exit 0
