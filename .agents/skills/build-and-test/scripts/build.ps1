param(
    [ValidateSet('release', 'debug')]
    [string]$Preset = 'release',

    [ValidateSet('all', 'core', 'plugin', 'tests', 'tools')]
    [string]$Target = 'all',

    [switch]$Configure,
    [switch]$Clean,
    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'toolchain.ps1')
$tc = Resolve-FashionPoliceToolchain

$coreRepo = Join-Path (Split-Path -Parent $tc.RepoRoot) 'FashionPolice-Core'
$coreBuildScript = Join-Path $coreRepo '.agents\skills\build-and-test\scripts\build.ps1'

if ($Target -in @('tests', 'tools')) {
    if (-not (Test-Path -LiteralPath $coreBuildScript)) {
        throw "Target '$Target' requires the sibling FashionPolice-Core repository at '$coreRepo'."
    }
    & $coreBuildScript -Preset $Preset -Target $Target -Configure:$Configure -Clean:$Clean -DryRun:$DryRun
    exit $LASTEXITCODE
}

$cacheFile = Join-Path $tc.SkseSourceDir "build\$Preset\CMakeCache.txt"
$needsConfigure = $Configure.IsPresent -or (-not (Test-Path -LiteralPath $cacheFile))

$targetArgs = switch ($Target) {
    'all'    { @() }
    'core'   { @('--target', 'fashion_police_core') }
    'plugin' { @('--target', 'FashionPolice') }
}

$buildArgs = @('--build', '--preset', "build-$Preset")
if ($Clean.IsPresent) {
    $buildArgs += '--clean-first'
}
$buildArgs += $targetArgs

if ($DryRun.IsPresent) {
    Write-Output "[DryRun] RepoRoot:         $($tc.RepoRoot)"
    Write-Output "[DryRun] SkseSourceDir:    $($tc.SkseSourceDir)"
    Write-Output "[DryRun] CMakeExe:         $($tc.CMakeExe)"
    Write-Output "[DryRun] VcpkgRoot:        $($tc.VcpkgRoot)"
    Write-Output "[DryRun] SkyrimModsFolder: $($tc.SkyrimModsFolder)"
    Write-Output "[DryRun] NeedsConfigure:   $needsConfigure (cache='$cacheFile')"
    if ($needsConfigure) {
        Write-Output "[DryRun] Would run configure: `"$($tc.CMakeExe)`" --preset $Preset"
    }
    Write-Output "[DryRun] Would run build:     `"$($tc.CMakeExe)`" $($buildArgs -join ' ')"
    exit 0
}

$global:LASTEXITCODE = 0
Push-Location -LiteralPath $tc.SkseSourceDir
try {
    if ($needsConfigure) {
        Write-Output "[FashionPolice] Configuring CMake preset '$Preset'..."
        & $tc.CMakeExe --preset $Preset
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }

    Write-Output "[FashionPolice] Building target '$Target' (preset='$Preset')..."
    & $tc.CMakeExe @buildArgs
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }
} finally {
    Pop-Location
}

Write-Output "[OK] Built target '$Target' ($Preset)."
