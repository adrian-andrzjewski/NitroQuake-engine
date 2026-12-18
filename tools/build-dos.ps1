<#
.SYNOPSIS
    Build one of the supported NitroQuake DOS configurations.

.DESCRIPTION
    This is the shipping build interface. It intentionally accepts named
    configurations only; per-routine selector changes, experimental schedules,
    and dead-scratch probes belong to the benchmark suite and its internal
    build-dos-experimental.ps1 backend.
#>
[CmdletBinding()]
param(
    [ValidateSet('i486-release', 'c-reference', 'native-3dfx')]
    [string]$Configuration = 'i486-release',
    [ValidateSet('i486', 'i386')]
    [string]$CpuTarget = 'i486',
    [switch]$Clean,
    [switch]$NoBootstrap,
    [switch]$DumpFlags,
    [switch]$SkipIsaAudit,
    [switch]$RecordIsaBaseline,
    [string]$ToolRoot,
    [string]$HostCompiler,
    [ValidateSet('auto', 'owned-sst1', 'glide-development')]
    [string]$NativeBackend = 'auto',
    [string]$GlideRoot,
    [string]$QemuGlideSourceRoot,
    [string]$QemuGlideWrapperDirectory,
    [string]$DiagnosticOutputRoot,
    [string]$LocalOutputDirectoryName
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

if ($Configuration -eq 'i486-release' -and $CpuTarget -ne 'i486') {
    throw "The i486-release configuration requires -CpuTarget i486; use -Configuration c-reference for the i386 reference build."
}
if ($Configuration -eq 'native-3dfx' -and $CpuTarget -ne 'i486') {
    throw 'The native-3dfx configuration requires -CpuTarget i486.'
}
$ownedSst1 = $NativeBackend -eq 'owned-sst1' -or
    ($NativeBackend -eq 'auto' -and [string]::IsNullOrWhiteSpace($GlideRoot) -and
     [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot))
if ($Configuration -eq 'native-3dfx' -and -not $ownedSst1 -and [string]::IsNullOrWhiteSpace($GlideRoot)) {
    throw 'The native-3dfx configuration requires -GlideRoot with the public DOS Glide 2.x headers and initialization sources.'
}
if ($Configuration -eq 'native-3dfx' -and $ownedSst1 -and
    (-not [string]::IsNullOrWhiteSpace($GlideRoot) -or
     -not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot) -or
     -not [string]::IsNullOrWhiteSpace($QemuGlideWrapperDirectory))) {
    throw 'The owned-sst1 backend cannot use external Glide inputs.'
}
if ($Configuration -ne 'native-3dfx' -and $PSBoundParameters.ContainsKey('NativeBackend')) {
    throw '-NativeBackend is available only with -Configuration native-3dfx.'
}
if ($Configuration -ne 'native-3dfx' -and
    (-not [string]::IsNullOrWhiteSpace($GlideRoot) -or
     -not [string]::IsNullOrWhiteSpace($QemuGlideSourceRoot) -or
     -not [string]::IsNullOrWhiteSpace($QemuGlideWrapperDirectory))) {
    throw '-GlideRoot and QEMU Glide wrapper arguments are available only with -Configuration native-3dfx.'
}

$profileName = if ($Configuration -eq 'c-reference') {
    'i486-c-reference.json'
} else {
    'i486-asm-selectable-current.json'
}
$profilePath = Join-Path $PSScriptRoot ('renderer-profiles\' + $profileName)
if (-not (Test-Path -LiteralPath $profilePath -PathType Leaf)) {
    throw "The supported '$Configuration' configuration file is missing: '$profilePath'."
}

$profile = Get-Content -LiteralPath $profilePath -Raw | ConvertFrom-Json
$expectedProfileId = if ($Configuration -eq 'c-reference') {
    'i486-c-reference'
} else {
    'i486-asm-selectable-current'
}
if ([int]$profile.schemaVersion -ne 1 -or $profile.id -cne $expectedProfileId) {
    throw "The '$Configuration' configuration has an unsupported schema or id."
}
$selectorsProperty = $profile.PSObject.Properties['selectors']
if ($null -eq $selectorsProperty -or $null -eq $selectorsProperty.Value) {
    throw "The '$Configuration' configuration has no selectors object."
}

$buildArguments = @{
    CpuTarget = $CpuTarget
    OptimizationProfile = 'aggressive'
    TextureAxisCacheEntries = 256
}
if ($Configuration -ne 'native-3dfx') {
    foreach ($property in $selectorsProperty.Value.PSObject.Properties) {
        $buildArguments[$property.Name] = [string]$property.Value
    }
}
foreach ($name in @('Clean', 'NoBootstrap', 'DumpFlags', 'SkipIsaAudit', 'RecordIsaBaseline')) {
    if ((Get-Variable -Name $name -ValueOnly)) {
        $buildArguments[$name] = $true
    }
}
foreach ($name in @('ToolRoot', 'HostCompiler', 'GlideRoot', 'QemuGlideSourceRoot', 'QemuGlideWrapperDirectory', 'DiagnosticOutputRoot', 'LocalOutputDirectoryName')) {
    $value = Get-Variable -Name $name -ValueOnly
    if (-not [string]::IsNullOrWhiteSpace($value)) {
        $buildArguments[$name] = $value
    }
}
if ($Configuration -eq 'native-3dfx') {
    $buildArguments.Native3dfxEngine = $true
    $buildArguments.OwnedSst1 = $ownedSst1
}

$experimentalBuilder = Join-Path $PSScriptRoot 'build-dos-experimental.ps1'
if (-not (Test-Path -LiteralPath $experimentalBuilder -PathType Leaf)) {
    throw "The internal build backend is missing: '$experimentalBuilder'."
}
& $experimentalBuilder @buildArguments
