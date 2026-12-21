param(
    [string]$PapyrusCompiler = 'E:\SteamLibrary\steamapps\common\Skyrim Special Edition\Papyrus Compiler\PapyrusCompiler.exe',
    [string]$FlagsFile = 'E:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data\Source\Scripts\TESV_Papyrus_Flags.flg',
    [string]$VanillaScripts = 'E:\SteamLibrary\steamapps\common\Skyrim Special Edition\Data\Source\Scripts',
    [string]$ModsFolder = 'D:\Modlists\SEF\mods',
    [string]$FashionPoliceScripts = '',
    [string]$UpstreamSourcesRoot = '',
    [string]$StubsDir = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
if ([string]::IsNullOrWhiteSpace($FashionPoliceScripts)) {
    $FashionPoliceScripts = (Resolve-Path -LiteralPath (Join-Path $repoRoot '..\..\Scripts\Source')).Path
}

$baseImports = @(
    $FashionPoliceScripts,
    (Join-Path $ModsFolder "powerofthree's Papyrus Extender\Source\scripts"),
    (Join-Path $ModsFolder "PapyrusUtil SE - Modders Scripting Utility Functions\Source\Scripts"),
    (Join-Path $ModsFolder "SkyUI\scripts\Source"),
    (Join-Path $ModsFolder "Skyrim Script Extender (SKSE64)\Scripts\Source")
)
if (-not [string]::IsNullOrWhiteSpace($StubsDir) -and (Test-Path -LiteralPath $StubsDir)) {
    $baseImports += $StubsDir
}
$baseImports += $VanillaScripts
$baseImports = $baseImports | Where-Object { Test-Path -LiteralPath $_ }

$targets = @(
    @{ Name = 'Frostfall';       Src = Join-Path $repoRoot '01_Frostfall\Scripts\Source\_Frost_ClothingSystem.psc';          Out = Join-Path $repoRoot '01_Frostfall\Scripts';       UpstreamRel = 'Frostfall_extracted\scripts\source' },
    @{ Name = 'HypothermiaPlus'; Src = Join-Path $repoRoot '02_HypothermiaPlus\Scripts\Source\HypoPlayerListenerScript.psc'; Out = Join-Path $repoRoot '02_HypothermiaPlus\Scripts'; UpstreamRel = 'HypothermiaPlus\Data\scripts\Source' },
    @{ Name = 'Frostbite';       Src = Join-Path $repoRoot '03_Frostbite\Scripts\Source\_JSW_FB_HandlerScript.psc';          Out = Join-Path $repoRoot '03_Frostbite\Scripts';       UpstreamRel = 'Frostbite\Data\scripts\source' },
    @{ Name = 'SunHelm_VR';      Src = Join-Path $repoRoot '04_SunHelm_VR\Scripts\Source\_SHColdSystem.psc';                 Out = Join-Path $repoRoot '04_SunHelm_VR\Scripts';      UpstreamRel = 'SunHelm_extracted\source\scripts' }
)

foreach ($t in $targets) {
    Write-Host "=== Compiling $($t.Name) ==="
    $ownSrc = Split-Path -Parent $t.Src
    $imports = @($ownSrc)
    if (-not [string]::IsNullOrWhiteSpace($UpstreamSourcesRoot)) {
        $up = Join-Path $UpstreamSourcesRoot $t.UpstreamRel
        if (Test-Path -LiteralPath $up) { $imports += $up }
    }
    $imports += $baseImports
    $impArg = ($imports -join ';')
    & $PapyrusCompiler "$($t.Src)" "-f=$FlagsFile" "-i=$impArg" "-o=$($t.Out)"
    if ($LASTEXITCODE -ne 0) {
        throw "Papyrus compilation failed for $($t.Name) (exit code $LASTEXITCODE)"
    }
}
Write-Host "All 4 Papyrus override modules compiled cleanly."
