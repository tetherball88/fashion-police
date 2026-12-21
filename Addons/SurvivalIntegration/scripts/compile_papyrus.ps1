param(
    [string]$PapyrusCompiler = '',
    [string]$FlagsFile = '',
    [string]$VanillaScripts = '',
    [string]$ModsFolder = '',
    [string]$FashionPoliceScripts = '',
    [string]$UpstreamSourcesRoot = '',
    [string]$StubsDir = '',
    [ValidateSet('All', 'Frostfall', 'HypothermiaPlus', 'Frostbite', 'SunHelm_VR')]
    [string[]]$Target = @('All'),
    [string]$OutputRoot = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Resolve-SkyrimSeRoot {
    foreach ($candidate in @(
        $env:SKYRIM_SE_ROOT,
        $env:Skyrim64Path
    )) {
        if (-not [string]::IsNullOrWhiteSpace($candidate) -and (Test-Path -LiteralPath $candidate)) {
            return (Resolve-Path -LiteralPath $candidate).Path
        }
    }

    foreach ($regPath in @(
        'HKLM:\SOFTWARE\WOW6432Node\Bethesda Softworks\Skyrim Special Edition',
        'HKLM:\SOFTWARE\Bethesda Softworks\Skyrim Special Edition'
    )) {
        try {
            if (Test-Path -LiteralPath $regPath) {
                $inst = (Get-ItemProperty -LiteralPath $regPath -ErrorAction Stop).'Installed Path'
                if (-not [string]::IsNullOrWhiteSpace($inst) -and (Test-Path -LiteralPath $inst)) {
                    return (Resolve-Path -LiteralPath $inst).Path
                }
            }
        } catch {
        }
    }

    foreach ($fallback in @(
        'E:\SteamLibrary\steamapps\common\Skyrim Special Edition',
        'C:\Program Files (x86)\Steam\steamapps\common\Skyrim Special Edition',
        'D:\SteamLibrary\steamapps\common\Skyrim Special Edition'
    )) {
        if (Test-Path -LiteralPath $fallback) {
            return (Resolve-Path -LiteralPath $fallback).Path
        }
    }

    return ''
}

$skyrimRoot = Resolve-SkyrimSeRoot

if ([string]::IsNullOrWhiteSpace($PapyrusCompiler)) {
    if (-not [string]::IsNullOrWhiteSpace($env:PAPYRUS_COMPILER)) {
        $PapyrusCompiler = $env:PAPYRUS_COMPILER
    } elseif (-not [string]::IsNullOrWhiteSpace($skyrimRoot)) {
        $PapyrusCompiler = Join-Path $skyrimRoot 'Papyrus Compiler\PapyrusCompiler.exe'
    }
}
if ([string]::IsNullOrWhiteSpace($PapyrusCompiler) -or -not (Test-Path -LiteralPath $PapyrusCompiler)) {
    throw "Unable to locate PapyrusCompiler.exe ('$PapyrusCompiler'). Pass -PapyrusCompiler or set SKYRIM_SE_ROOT / PAPYRUS_COMPILER."
}

if ([string]::IsNullOrWhiteSpace($VanillaScripts) -and -not [string]::IsNullOrWhiteSpace($skyrimRoot)) {
    foreach ($rel in @('Data\Source\Scripts', 'Data\Scripts\Source')) {
        $cand = Join-Path $skyrimRoot $rel
        if (Test-Path -LiteralPath $cand) {
            $VanillaScripts = $cand
            break
        }
    }
}
if ([string]::IsNullOrWhiteSpace($VanillaScripts) -or -not (Test-Path -LiteralPath $VanillaScripts)) {
    throw "Unable to locate Skyrim vanilla Papyrus scripts directory ('$VanillaScripts'). Pass -VanillaScripts or unpack Scripts.zip from Creation Kit."
}

if ([string]::IsNullOrWhiteSpace($FlagsFile)) {
    $candFlags = Join-Path $VanillaScripts 'TESV_Papyrus_Flags.flg'
    if (Test-Path -LiteralPath $candFlags) {
        $FlagsFile = $candFlags
    } elseif (-not [string]::IsNullOrWhiteSpace($skyrimRoot)) {
        foreach ($rel in @('Data\Source\Scripts\TESV_Papyrus_Flags.flg', 'Data\Scripts\Source\TESV_Papyrus_Flags.flg')) {
            $cand = Join-Path $skyrimRoot $rel
            if (Test-Path -LiteralPath $cand) {
                $FlagsFile = $cand
                break
            }
        }
    }
}
if ([string]::IsNullOrWhiteSpace($FlagsFile) -or -not (Test-Path -LiteralPath $FlagsFile)) {
    throw "Unable to locate TESV_Papyrus_Flags.flg ('$FlagsFile'). Pass -FlagsFile."
}

$modRoots = @()
if (-not [string]::IsNullOrWhiteSpace($ModsFolder)) {
    if (-not (Test-Path -LiteralPath $ModsFolder)) {
        throw "Specified -ModsFolder does not exist: '$ModsFolder'"
    }
    $modRoots += (Resolve-Path -LiteralPath $ModsFolder).Path
} else {
    foreach ($candModRoot in @(
        $env:PAPYRUS_MODS_FOLDER,
        $env:SKYRIM_MODS_FOLDER,
        'D:\Modlists\SEF\mods'
    )) {
        if (-not [string]::IsNullOrWhiteSpace($candModRoot) -and (Test-Path -LiteralPath $candModRoot)) {
            $modRoots += (Resolve-Path -LiteralPath $candModRoot).Path
        }
    }
}
$modRoots = $modRoots | Select-Object -Unique

$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if ([string]::IsNullOrWhiteSpace($FashionPoliceScripts)) {
    $FashionPoliceScripts = (Resolve-Path -LiteralPath (Join-Path $repoRoot '..\..\Scripts\Source')).Path
}
if (-not (Test-Path -LiteralPath $FashionPoliceScripts)) {
    throw "Unable to locate FashionPolice Scripts\Source directory at '$FashionPoliceScripts'."
}

if ([string]::IsNullOrWhiteSpace($StubsDir)) {
    $defaultStubs = Join-Path $PSScriptRoot 'stubs'
    if (Test-Path -LiteralPath $defaultStubs) {
        $StubsDir = $defaultStubs
    }
}

$baseImports = @($FashionPoliceScripts)
foreach ($modRoot in $modRoots) {
    foreach ($subRel in @(
        "powerofthree's Papyrus Extender\Source\scripts",
        "powerofthree's Papyrus Extender\Scripts\Source",
        "PapyrusUtil SE - Modders Scripting Utility Functions\Source\Scripts",
        "PapyrusUtil SE - Modders Scripting Utility Functions\Scripts\Source",
        "SkyUI\Scripts\Source",
        "SkyUI\Source\Scripts",
        "Skyrim Script Extender (SKSE64)\Scripts\Source",
        "Skyrim Script Extender (SKSE64)\Source\Scripts"
    )) {
        $cand = Join-Path $modRoot $subRel
        if (Test-Path -LiteralPath $cand) {
            $baseImports += (Resolve-Path -LiteralPath $cand).Path
        }
    }
}
if (-not [string]::IsNullOrWhiteSpace($StubsDir) -and (Test-Path -LiteralPath $StubsDir)) {
    $baseImports += (Resolve-Path -LiteralPath $StubsDir).Path
}
$baseImports += (Resolve-Path -LiteralPath $VanillaScripts).Path
$baseImports = $baseImports | Select-Object -Unique

$allTargets = @(
    @{ Name = 'Frostfall';       Src = Join-Path $repoRoot '01_Frostfall\Scripts\Source\_Frost_ClothingSystem.psc';          Out = Join-Path $repoRoot '01_Frostfall\Scripts';       UpstreamRel = 'Frostfall_extracted\scripts\source' },
    @{ Name = 'HypothermiaPlus'; Src = Join-Path $repoRoot '02_HypothermiaPlus\Scripts\Source\HypoPlayerListenerScript.psc'; Out = Join-Path $repoRoot '02_HypothermiaPlus\Scripts'; UpstreamRel = 'HypothermiaPlus\Data\scripts\Source' },
    @{ Name = 'Frostbite';       Src = Join-Path $repoRoot '03_Frostbite\Scripts\Source\_JSW_FB_HandlerScript.psc';          Out = Join-Path $repoRoot '03_Frostbite\Scripts';       UpstreamRel = 'Frostbite\Data\scripts\source' },
    @{ Name = 'SunHelm_VR';      Src = Join-Path $repoRoot '04_SunHelm_VR\Scripts\Source\_SHColdSystem.psc';                 Out = Join-Path $repoRoot '04_SunHelm_VR\Scripts';      UpstreamRel = 'SunHelm_extracted\source\scripts' }
)

if ($Target -contains 'All') {
    $selectedTargets = $allTargets
} else {
    $selectedTargets = $allTargets | Where-Object { $Target -contains $_.Name }
}

foreach ($t in $selectedTargets) {
    Write-Host "=== Compiling $($t.Name) ==="
    if (-not (Test-Path -LiteralPath $t.Src)) {
        throw "Missing Papyrus source file: '$($t.Src)'"
    }
    $outDir = if ([string]::IsNullOrWhiteSpace($OutputRoot)) {
        $t.Out
    } else {
        Join-Path $OutputRoot $t.Name
    }
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null

    $ownSrc = Split-Path -Parent $t.Src
    $imports = @($ownSrc)
    if (-not [string]::IsNullOrWhiteSpace($UpstreamSourcesRoot)) {
        $up = Join-Path $UpstreamSourcesRoot $t.UpstreamRel
        if (Test-Path -LiteralPath $up) {
            $imports += (Resolve-Path -LiteralPath $up).Path
        }
    }
    $imports += $baseImports
    $impArg = (($imports | Select-Object -Unique) -join ';')
    & $PapyrusCompiler "$($t.Src)" "-f=$FlagsFile" "-i=$impArg" "-o=$outDir"
    if ($LASTEXITCODE -ne 0) {
        throw "Papyrus compilation failed for $($t.Name) (exit code $LASTEXITCODE)"
    }
}
Write-Host "Compiled $($selectedTargets.Count) Papyrus override module(s) cleanly."
