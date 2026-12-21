param(
    [string]$Version = '1.0.0'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$outDir = Join-Path $repoRoot 'Build'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$zipPath = Join-Path $outDir "FashionPolice-SurvivalIntegration-$Version.zip"
if (Test-Path -LiteralPath $zipPath) {
    Remove-Item -Force -LiteralPath $zipPath
}

$entries = @(
    'fomod',
    '00_Core_SKSE_Bridge',
    '01_Frostfall',
    '02_HypothermiaPlus',
    '03_Frostbite',
    '04_SunHelm_VR',
    'README.md',
    'LICENSE'
)

foreach ($e in $entries) {
    $full = Join-Path $repoRoot $e
    if (-not (Test-Path -LiteralPath $full)) {
        throw "Missing FOMOD entry: $full"
    }
}

$sevenZip = $null
$cmd7z = Get-Command 7z -ErrorAction SilentlyContinue
if ($cmd7z) {
    $sevenZip = $cmd7z.Source
} elseif (Test-Path 'C:\Program Files\7-Zip\7z.exe') {
    $sevenZip = 'C:\Program Files\7-Zip\7z.exe'
}

Push-Location -LiteralPath $repoRoot
try {
    if ($sevenZip) {
        & $sevenZip a -tzip $zipPath @entries | Out-Null
        if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    } else {
        Compress-Archive -Path $entries -DestinationPath $zipPath -Force
    }
} finally {
    Pop-Location
}

$fi = Get-Item -LiteralPath $zipPath
Write-Host "Packaged FOMOD archive: $($fi.FullName) ($($fi.Length) bytes)"
