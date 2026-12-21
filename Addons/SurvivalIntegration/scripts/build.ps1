param(
    [ValidateSet('release', 'debug')]
    [string]$Preset = 'release',
    [switch]$Configure,
    [switch]$Clean
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$skseDir = Join-Path $repoRoot 'SKSE_Source'

# Locate VS2022 CMake and vcpkg deterministically
$cmakeExe = $null
$vsRoot = $null
foreach ($pf in @($env:ProgramFiles, [Environment]::GetEnvironmentVariable('ProgramFiles(x86)'))) {
    if ([string]::IsNullOrWhiteSpace($pf)) { continue }
    foreach ($ed in @('Community', 'Professional', 'Enterprise', 'BuildTools')) {
        $candRoot = Join-Path $pf "Microsoft Visual Studio\2022\$ed"
        $candCmake = Join-Path $candRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
        if (Test-Path -LiteralPath $candCmake) {
            $vsRoot = $candRoot
            $cmakeExe = $candCmake
            break
        }
    }
    if ($cmakeExe) { break }
}
if (-not $cmakeExe) {
    $cmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if ($cmd) { $cmakeExe = $cmd.Source }
}
if (-not $cmakeExe) { throw 'Unable to locate VS2022 cmake.exe.' }

if ([string]::IsNullOrWhiteSpace($env:VCPKG_ROOT) -and $vsRoot) {
    $env:VCPKG_ROOT = Join-Path $vsRoot 'VC\vcpkg'
}

$buildDir = Join-Path $skseDir "build\$Preset"
if ($Clean -and (Test-Path -LiteralPath $buildDir)) {
    Remove-Item -Recurse -Force -LiteralPath $buildDir
}

Push-Location -LiteralPath $skseDir
try {
    if ($Configure -or -not (Test-Path -LiteralPath (Join-Path $buildDir 'CMakeCache.txt'))) {
        Write-Host "Configuring preset '$Preset'..."
        & $cmakeExe --preset $Preset -S $skseDir
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    }

    Write-Host "Building preset 'build-$Preset'..."
    & $cmakeExe --build --preset "build-$Preset" --parallel
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
} finally {
    Pop-Location
}

$dll = Join-Path $repoRoot '00_Core_SKSE_Bridge\SKSE\Plugins\FashionPoliceSurvivalBridge.dll'
if (Test-Path -LiteralPath $dll) {
    $fi = Get-Item -LiteralPath $dll
    Write-Host "SUCCESS: Built $($fi.FullName) ($($fi.Length) bytes)"
} else {
    throw "Expected output DLL missing at '$dll'"
}
