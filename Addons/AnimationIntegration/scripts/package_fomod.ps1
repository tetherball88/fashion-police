param(
    [string]$Version = '1.0.0'
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$outDir = Join-Path $repoRoot 'Build'
New-Item -ItemType Directory -Force -Path $outDir | Out-Null

$zipPath = Join-Path $outDir "FashionPolice-AnimationIntegration-$Version.zip"
if (Test-Path -LiteralPath $zipPath) {
    Remove-Item -Force -LiteralPath $zipPath
}

$entries = @(
    'fomod',
    '01_DFFMA_Standard',
    '01_DFFMA_Strict',
    '01_DFFMA_Explicit',
    '02_EVGCI_Modesty_Standard',
    '02_EVGCI_Modesty_Strict',
    '02b_EVGCI_Cold',
    '03_EVGExt_Modesty_Standard',
    '03_EVGExt_Modesty_Strict',
    '04_CATA',
    '05_SDB_MFSAO',
    '06_WalkWithElegance',
    '07_SDB_Regnante_Dress',
    '08_SDB_DFWI',
    '09_TakeASeat',
    '10_CondHH_Walk_Standard',
    '10b_CondHH_Walk_Mixed',
    '11_CondHH_Sitting',
    '12_CondHH_Idles_Ver1',
    '12b_CondHH_Idles_Ver2',
    '12c_CondHH_Idles_Ver3',
    '13_CondiExp',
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
        Add-Type -AssemblyName System.IO.Compression
        Add-Type -AssemblyName System.IO.Compression.FileSystem
        $zipStream = [System.IO.File]::Open($zipPath, [System.IO.FileMode]::CreateNew)
        try {
            $archive = New-Object System.IO.Compression.ZipArchive(
                $zipStream,
                [System.IO.Compression.ZipArchiveMode]::Create,
                $false)
            try {
                foreach ($e in $entries) {
                    $fullEntry = Join-Path $repoRoot $e
                    if (Test-Path -LiteralPath $fullEntry -PathType Leaf) {
                        $rel = $e.Replace('\', '/')
                        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                            $archive,
                            $fullEntry,
                            $rel,
                            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
                    } else {
                        Get-ChildItem -LiteralPath $fullEntry -Recurse -File | ForEach-Object {
                            $rel = $_.FullName.Substring($repoRoot.Length).TrimStart('\', '/').Replace('\', '/')
                            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                                $archive,
                                $_.FullName,
                                $rel,
                                [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
                        }
                    }
                }
            } finally {
                $archive.Dispose()
            }
        } finally {
            $zipStream.Dispose()
        }
    }
} finally {
    Pop-Location
}

$fi = Get-Item -LiteralPath $zipPath
Write-Host "Packaged FOMOD archive: $($fi.FullName) ($($fi.Length) bytes)"
