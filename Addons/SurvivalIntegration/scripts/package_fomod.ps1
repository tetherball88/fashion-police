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
    '00_Marker',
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
        # Use System.IO.Compression.ZipArchive with explicit forward-slash '/' entry paths
        # (Windows PowerShell 5.1 Compress-Archive writes backslash '\' separators into ZIP headers).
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
