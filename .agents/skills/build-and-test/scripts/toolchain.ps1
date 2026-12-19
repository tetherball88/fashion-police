Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-FashionPoliceToolchain {
    [CmdletBinding()]
    param()

    $repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\..\..')).Path
    $skseSourceDir = Join-Path $repoRoot 'SKSE_Source'
    if (-not (Test-Path -LiteralPath (Join-Path $skseSourceDir 'CMakePresets.json'))) {
        throw "Could not locate SKSE_Source/CMakePresets.json under resolved RepoRoot '$repoRoot'."
    }

    $cmakeExe = $null
    $ctestExe = $null
    $vsInstallDir = $null

    $programFilesRoots = @()
    if (-not [string]::IsNullOrWhiteSpace($env:ProgramFiles)) {
        $programFilesRoots += $env:ProgramFiles
    }
    $pf86 = [Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
    if (-not [string]::IsNullOrWhiteSpace($pf86)) {
        $programFilesRoots += $pf86
    }

    foreach ($pfRoot in $programFilesRoots) {
        foreach ($edition in @('Community', 'Professional', 'Enterprise', 'BuildTools')) {
            $vsRoot = Join-Path $pfRoot "Microsoft Visual Studio\2022\$edition"
            $binDir = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
            $candidateCmake = Join-Path $binDir 'cmake.exe'
            $candidateCtest = Join-Path $binDir 'ctest.exe'
            if ((Test-Path -LiteralPath $candidateCmake) -and (Test-Path -LiteralPath $candidateCtest)) {
                $vsInstallDir = $vsRoot
                $cmakeExe = $candidateCmake
                $ctestExe = $candidateCtest
                break
            }
        }
        if ($null -ne $cmakeExe) {
            break
        }
    }

    if ($null -eq $cmakeExe -and -not [string]::IsNullOrWhiteSpace($pf86)) {
        $vswhere = Join-Path $pf86 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $detectedPath = (& $vswhere -latest -products * -requires Microsoft.Component.MSBuild -property installationPath | Select-Object -First 1)
            if (-not [string]::IsNullOrWhiteSpace($detectedPath)) {
                $binDir = Join-Path $detectedPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin'
                $candidateCmake = Join-Path $binDir 'cmake.exe'
                $candidateCtest = Join-Path $binDir 'ctest.exe'
                if ((Test-Path -LiteralPath $candidateCmake) -and (Test-Path -LiteralPath $candidateCtest)) {
                    $vsInstallDir = $detectedPath
                    $cmakeExe = $candidateCmake
                    $ctestExe = $candidateCtest
                }
            }
        }
    }

    if ($null -eq $cmakeExe) {
        $cmdCmake = Get-Command cmake.exe -ErrorAction SilentlyContinue
        $cmdCtest = Get-Command ctest.exe -ErrorAction SilentlyContinue
        if ($null -ne $cmdCmake -and $null -ne $cmdCtest) {
            $cmakeExe = $cmdCmake.Source
            $ctestExe = $cmdCtest.Source
        }
    }

    if ($null -eq $cmakeExe -or $null -eq $ctestExe) {
        throw 'Unable to locate cmake.exe and ctest.exe (checked Visual Studio 2022 bundled CMake, vswhere, and PATH).'
    }

    $vcpkgCandidates = @()
    if (-not [string]::IsNullOrWhiteSpace($env:VCPKG_ROOT)) {
        $vcpkgCandidates += $env:VCPKG_ROOT.TrimEnd('\', '/')
    }
    if ($null -ne $vsInstallDir) {
        $vcpkgCandidates += (Join-Path $vsInstallDir 'VC\vcpkg')
    }

    $vcpkgRoot = $null
    foreach ($candidate in $vcpkgCandidates) {
        $toolchainScript = Join-Path $candidate 'scripts\buildsystems\vcpkg.cmake'
        if (Test-Path -LiteralPath $toolchainScript) {
            $vcpkgRoot = $candidate
            break
        }
    }

    if ($null -eq $vcpkgRoot) {
        throw "Unable to locate valid VCPKG_ROOT containing 'scripts\buildsystems\vcpkg.cmake'."
    }
    $env:VCPKG_ROOT = $vcpkgRoot

    if ([string]::IsNullOrWhiteSpace($env:SKYRIM_MODS_FOLDER) -or -not (Test-Path -LiteralPath $env:SKYRIM_MODS_FOLDER)) {
        $env:SKYRIM_MODS_FOLDER = Split-Path -Parent $repoRoot
    }

    return [PSCustomObject]@{
        RepoRoot         = $repoRoot
        SkseSourceDir    = $skseSourceDir
        CMakeExe         = $cmakeExe
        CTestExe         = $ctestExe
        VcpkgRoot        = $vcpkgRoot
        SkyrimModsFolder = $env:SKYRIM_MODS_FOLDER
    }
}
