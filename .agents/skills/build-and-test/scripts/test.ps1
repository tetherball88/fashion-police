param(
    [ValidateSet('release', 'debug')]
    [string]$Preset = 'release',

    [string]$Filter = '',

    [switch]$NoBuild,
    [switch]$ListTests,
    [switch]$VerboseOutput,
    [switch]$DryRun
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..\..\..')).Path
$coreRepo = Join-Path (Split-Path -Parent $repoRoot) 'FashionPolice-Core'
$coreTestScript = Join-Path $coreRepo '.agents\skills\build-and-test\scripts\test.ps1'

if (-not (Test-Path -LiteralPath $coreTestScript)) {
    Write-Output "[FashionPolice] Sibling private repo '$coreRepo' not present; offline core tests live in FashionPolice-Core."
    exit 0
}

& $coreTestScript `
    -Preset $Preset `
    -Filter $Filter `
    -NoBuild:$NoBuild `
    -ListTests:$ListTests `
    -VerboseOutput:$VerboseOutput `
    -DryRun:$DryRun
exit $LASTEXITCODE
