param(
    [Parameter(Mandatory = $true)]
    [string]$Version,

    [string]$BaseTag = "",

    [switch]$ApplyVersion
)

$ErrorActionPreference = "Stop"

$CleanVer = $Version.Trim() -replace '^[vV]', ''
if ($CleanVer -notmatch '^(\d+)\.(\d+)\.(\d+)(?:[-.]([A-Za-z0-9._-]+))?$') {
    Write-Error "Invalid version '$Version'. Expected format: vX.Y.Z or vX.Y.Z-alpha (e.g., v1.0.0, v1.0.0-beta.1)."
    exit 1
}

$Major      = $Matches[1]
$Minor      = $Matches[2]
$Patch      = $Matches[3]
$BaseSemVer = "$Major.$Minor.$Patch"
$FullVer    = $CleanVer
$Tag        = "v$FullVer"
$CommaVer   = "$Major,$Minor,$Patch,0"
$DotFourVer = "$Major.$Minor.$Patch.0"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..\..\..\..")).Path

if ([string]::IsNullOrWhiteSpace($BaseTag)) {
    $tags = git -C $RepoRoot tag --list "v*" --sort=-creatordate 2>$null
    if ($LASTEXITCODE -eq 0 -and $tags) {
        foreach ($t in $tags) {
            $trimmed = $t.Trim()
            if ($trimmed -and $trimmed -ne $Tag) {
                $BaseTag = $trimmed
                break
            }
        }
    }
}

$script:PassCount = 0
$script:WarnCount = 0
$script:FailCount = 0

function Write-Pass {
    param([string]$Message)
    $script:PassCount++
    Write-Host ("[PASS] {0}" -f $Message) -ForegroundColor Green
}

function Write-Warn {
    param([string]$Message)
    $script:WarnCount++
    Write-Host ("[WARN] {0}" -f $Message) -ForegroundColor Yellow
}

function Write-Fail {
    param([string]$Message)
    $script:FailCount++
    Write-Host ("[FAIL] {0}" -f $Message) -ForegroundColor Red
}

function Write-Utf8NoBom {
    param(
        [string]$Path,
        [string]$Text
    )
    $enc = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Path, $Text, $enc)
}

Write-Host ("=== Fashion Police Release Preparation Audit ({0}) ===" -f $Tag) -ForegroundColor Cyan
if ($BaseTag) {
    Write-Host ("Base tag: {0}" -f $BaseTag)
} else {
    Write-Host "Base tag: (none detected)"
}
Write-Host ""

$CMakePath        = Join-Path $RepoRoot "SKSE_Source\CMakeLists.txt"
$VersionRcPath    = Join-Path $RepoRoot "SKSE_Source\version.rc"
$SkyrimNetManRel  = "SKSE\Plugins\SkyrimNet\external\tetherball88.fashionpolice\manifest.json"
$SkyrimNetManPath = Join-Path $RepoRoot $SkyrimNetManRel
$MetaIniPath      = Join-Path $RepoRoot "meta.ini"
$ChangelogPath    = Join-Path $RepoRoot "CHANGELOG.md"

# -----------------------------------------------------------------------------
# Optional -ApplyVersion: bump CMakeLists.txt, version.rc, SkyrimNet manifest, meta.ini
# -----------------------------------------------------------------------------
if ($ApplyVersion) {
    Write-Host "--> Applying version $FullVer (numeric $BaseSemVer) metadata..." -ForegroundColor Cyan

    if (Test-Path $CMakePath) {
        $cmakeRaw = [System.IO.File]::ReadAllText($CMakePath)
        $newCmake = [regex]::Replace(
            $cmakeRaw,
            '(project\(\s*FashionPolice\s+VERSION\s+)[^\s\)]+(\s+LANGUAGES\s+CXX\s*\))',
            ('${1}' + $BaseSemVer + '${2}'),
            1
        )
        if ($newCmake -ne $cmakeRaw) {
            Write-Utf8NoBom -Path $CMakePath -Text $newCmake
            Write-Host ("[UPDATED] SKSE_Source\CMakeLists.txt -> VERSION {0}" -f $BaseSemVer) -ForegroundColor Green
        } else {
            Write-Host ("[OK] SKSE_Source\CMakeLists.txt already at {0}" -f $BaseSemVer)
        }
    }

    if (Test-Path $VersionRcPath) {
        $rcRaw = [System.IO.File]::ReadAllText($VersionRcPath)
        $newRc = $rcRaw
        $newRc = [regex]::Replace($newRc, '(?m)^(\s*FILEVERSION\s+)\d+,\d+,\d+,\d+', ('${1}' + $CommaVer))
        $newRc = [regex]::Replace($newRc, '(?m)^(\s*PRODUCTVERSION\s+)\d+,\d+,\d+,\d+', ('${1}' + $CommaVer))
        $newRc = [regex]::Replace($newRc, '(VALUE\s+"FileVersion",\s*")[^"]*(")', ('${1}' + $DotFourVer + '${2}'))
        $newRc = [regex]::Replace($newRc, '(VALUE\s+"ProductVersion",\s*")[^"]*(")', ('${1}' + $DotFourVer + '${2}'))
        if ($newRc -ne $rcRaw) {
            Write-Utf8NoBom -Path $VersionRcPath -Text $newRc
            Write-Host ("[UPDATED] SKSE_Source\version.rc -> {0} ({1})" -f $DotFourVer, $CommaVer) -ForegroundColor Green
            Write-Host "[INFO] Run build.ps1 -Target all -Configure to embed updated version resources into FashionPolice.dll." -ForegroundColor Cyan
        } else {
            Write-Host ("[OK] SKSE_Source\version.rc already at {0}" -f $DotFourVer)
        }
    }

    if (Test-Path $SkyrimNetManPath) {
        $manRaw = [System.IO.File]::ReadAllText($SkyrimNetManPath)
        $newMan = [regex]::Replace(
            $manRaw,
            '("version"\s*:\s*")[^"]*(")',
            ('${1}' + $BaseSemVer + '${2}'),
            1
        )
        if ($newMan -ne $manRaw) {
            Write-Utf8NoBom -Path $SkyrimNetManPath -Text $newMan
            Write-Host ("[UPDATED] {0} -> ""version"": ""{1}""" -f $SkyrimNetManRel, $BaseSemVer) -ForegroundColor Green
        } else {
            Write-Host ("[OK] {0} already at {1}" -f $SkyrimNetManRel, $BaseSemVer)
        }
    }

    if (Test-Path $MetaIniPath) {
        $metaRaw = [System.IO.File]::ReadAllText($MetaIniPath)
        $newMeta = [regex]::Replace($metaRaw, '(?m)^(version=).*$', ('${1}' + $BaseSemVer))
        if ($newMeta -ne $metaRaw) {
            Write-Utf8NoBom -Path $MetaIniPath -Text $newMeta
            Write-Host ("[UPDATED] meta.ini -> version={0}" -f $BaseSemVer) -ForegroundColor Green
        }
    }
    Write-Host ""
}

# -----------------------------------------------------------------------------
# 1. Version Metadata Sync
# -----------------------------------------------------------------------------
Write-Host "1. Version Metadata Sync" -ForegroundColor Cyan

if (Test-Path $CMakePath) {
    $cmakeContent = [System.IO.File]::ReadAllText($CMakePath)
    if ($cmakeContent -match 'project\(\s*FashionPolice\s+VERSION\s+([^\s\)]+)') {
        $cmakeVer = $Matches[1]
        if ($cmakeVer -eq $BaseSemVer) {
            Write-Pass ("SKSE_Source\CMakeLists.txt project VERSION is '{0}'" -f $BaseSemVer)
        } else {
            Write-Fail ("SKSE_Source\CMakeLists.txt project VERSION is '{0}' (expected '{1}'). Run with -ApplyVersion." -f $cmakeVer, $BaseSemVer)
        }
    } else {
        Write-Fail "Could not parse project(FashionPolice VERSION ...) in SKSE_Source\CMakeLists.txt"
    }
} else {
    Write-Fail "Missing SKSE_Source\CMakeLists.txt"
}

if (Test-Path $VersionRcPath) {
    $rcContent = [System.IO.File]::ReadAllText($VersionRcPath)
    $fvMatch  = $rcContent -match ('(?m)^\s*FILEVERSION\s+' + [regex]::Escape($CommaVer) + '\b')
    $pvMatch  = $rcContent -match ('(?m)^\s*PRODUCTVERSION\s+' + [regex]::Escape($CommaVer) + '\b')
    $fvsMatch = $rcContent -match ('VALUE\s+"FileVersion",\s*"' + [regex]::Escape($DotFourVer) + '"')
    $pvsMatch = $rcContent -match ('VALUE\s+"ProductVersion",\s*"' + [regex]::Escape($DotFourVer) + '"')
    if ($fvMatch -and $pvMatch -and $fvsMatch -and $pvsMatch) {
        Write-Pass ("SKSE_Source\version.rc matches '{0}' ({1})" -f $DotFourVer, $CommaVer)
    } else {
        Write-Fail ("SKSE_Source\version.rc does not match '{0}' ({1}). Run with -ApplyVersion." -f $DotFourVer, $CommaVer)
    }
} else {
    Write-Fail "Missing SKSE_Source\version.rc"
}

if (Test-Path $SkyrimNetManPath) {
    try {
        $manJson = [System.IO.File]::ReadAllText($SkyrimNetManPath) | ConvertFrom-Json
        if ($manJson.version -eq $BaseSemVer) {
            Write-Pass ("{0} version is '{1}'" -f $SkyrimNetManRel, $BaseSemVer)
        } else {
            Write-Fail ("{0} version is '{1}' (expected strictly numeric '{2}'). Run with -ApplyVersion." -f $SkyrimNetManRel, $manJson.version, $BaseSemVer)
        }
    } catch {
        Write-Fail ("Invalid JSON in {0}: {1}" -f $SkyrimNetManRel, $_.Exception.Message)
    }
} else {
    Write-Fail ("Missing {0}" -f $SkyrimNetManRel)
}

if (Test-Path $ChangelogPath) {
    $changelogContent = [System.IO.File]::ReadAllText($ChangelogPath)
    if ($changelogContent -match ('(?m)^##\s+v?' + [regex]::Escape($FullVer) + '\b')) {
        Write-Pass ("CHANGELOG.md contains section for {0}" -f $Tag)
    } else {
        Write-Warn ("CHANGELOG.md has no '## {0}' section (main-release.yml will use fallback release body)" -f $Tag)
    }
} else {
    Write-Warn "CHANGELOG.md not present yet (main-release.yml will use fallback release body)"
}
Write-Host ""

# -----------------------------------------------------------------------------
# 2. Release Zip Required Paths
# -----------------------------------------------------------------------------
Write-Host "2. Release Zip Required Paths" -ForegroundColor Cyan

$RequiredPaths = @(
    "TT_FashionPolice.esp",
    "SKSE\Plugins\FashionPolice.dll",
    "SKSE\Plugins\FashionPolice.ini",
    $SkyrimNetManRel,
    "SKSE\Plugins\SkyrimNet\external\tetherball88.fashionpolice\prompts\submodules\character_bio\0415_fashion_police.prompt",
    "SKSE\Plugins\SkyrimNet\external\tetherball88.fashionpolice\prompts\submodules\omnisight_actor\0010_fashion_police.prompt",
    "SKSE\Plugins\SkyrimNet\external\tetherball88.fashionpolice\prompts\submodules\user_final_instructions\0502_fashion_police_attire.prompt",
    "Scripts\FashionPolice.pex",
    "Scripts\Source\FashionPolice.psc",
    "GUIDE.md",
    "KEYWORDS.md",
    "LICENSE",
    "SKSE_Source\include\FashionPoliceAPI.h",
    "SKSE_Source\external\fashion_police_core\lib\Release\fashion_police_core.lib",
    "SKSE_Source\external\fashion_police_core\include\fashion_police\core\FashionPoliceCore.h"
)

foreach ($rel in $RequiredPaths) {
    $full = Join-Path $RepoRoot $rel
    if (Test-Path $full) {
        Write-Pass ("Present: {0}" -f $rel)
    } else {
        Write-Fail ("Missing required path: {0}" -f $rel)
    }
}
Write-Host ""

# -----------------------------------------------------------------------------
# 3. SKSE Plugin (FashionPolice.dll), Core Lib & ESP Freshness
# -----------------------------------------------------------------------------
Write-Host "3. SKSE Plugin DLL, Core Archive & ESP Audit" -ForegroundColor Cyan

$DeployedDll = Join-Path $RepoRoot "SKSE\Plugins\FashionPolice.dll"
$BuiltDll    = Join-Path $RepoRoot "SKSE_Source\build\release\Release\FashionPolice.dll"

if (Test-Path $DeployedDll) {
    if (Test-Path $BuiltDll) {
        $deployedHash = (Get-FileHash -Path $DeployedDll -Algorithm SHA256).Hash
        $builtHash    = (Get-FileHash -Path $BuiltDll -Algorithm SHA256).Hash
        if ($deployedHash -eq $builtHash) {
            Write-Pass "SKSE\Plugins\FashionPolice.dll matches Release build output (SHA-256)"
        } else {
            Write-Fail "SKSE\Plugins\FashionPolice.dll differs from SKSE_Source\build\release\Release\FashionPolice.dll (post-build copy was likely blocked by SkyrimSE.exe)"
        }
    } else {
        Write-Warn "SKSE_Source\build\release\Release\FashionPolice.dll not present locally; cannot compare build hash"
    }

    $dllTime = (Get-Item $DeployedDll).LastWriteTimeUtc
    $cppSources = Get-ChildItem -Path (Join-Path $RepoRoot "SKSE_Source") -Recurse -File | Where-Object {
        $_.FullName -notmatch '[\\/]build[\\/]' -and
        ($_.Extension -in ".cpp", ".h", ".hpp", ".lib" -or $_.Name -in "CMakeLists.txt", "version.rc")
    }
    $staleCpp = @($cppSources | Where-Object { $_.LastWriteTimeUtc -gt $dllTime.AddSeconds(2) })
    if ($staleCpp.Count -eq 0) {
        Write-Pass "SKSE\Plugins\FashionPolice.dll is newer than all SKSE_Source files"
    } else {
        $names = ($staleCpp | ForEach-Object { $_.Name }) -join ", "
        Write-Fail ("SKSE\Plugins\FashionPolice.dll is older than modified source(s): {0}. Run build.ps1 -Target all." -f $names)
    }

    $fvi = [System.Diagnostics.FileVersionInfo]::GetVersionInfo($DeployedDll)
    $numericVer = "{0}.{1}.{2}.{3}" -f $fvi.FileMajorPart, $fvi.FileMinorPart, $fvi.FileBuildPart, $fvi.FilePrivatePart
    if ($fvi.FileVersion -eq $DotFourVer -and $numericVer -eq $DotFourVer) {
        Write-Pass ("Embedded DLL FileVersion is '{0}'" -f $DotFourVer)
    } else {
        Write-Fail ("Embedded DLL FileVersion is '{0}' (numeric {1}, expected '{2}'). Rebuild with -Target all -Configure." -f $fvi.FileVersion, $numericVer, $DotFourVer)
    }

    $dllRaw = [System.IO.File]::ReadAllText($DeployedDll, [System.Text.Encoding]::GetEncoding(28591))
    if ($dllRaw -notmatch 'VCRUNTIME140|MSVCP140') {
        Write-Pass "FashionPolice.dll links static CRT (no VCRUNTIME140/MSVCP140 imports)"
    } else {
        Write-Fail "FashionPolice.dll imports dynamic MSVC runtime (VCRUNTIME140/MSVCP140)"
    }
}

$EspPath = Join-Path $RepoRoot "TT_FashionPolice.esp"
$SpriggitDir = Join-Path $RepoRoot ".spriggit\TT_FashionPolice.esp"
if ((Test-Path $EspPath) -and (Test-Path $SpriggitDir)) {
    $espTime = (Get-Item $EspPath).LastWriteTimeUtc
    $staleYaml = @(Get-ChildItem -Path $SpriggitDir -Recurse -File -Filter "*.yaml" | Where-Object {
        $_.LastWriteTimeUtc -gt $espTime.AddSeconds(2)
    })
    if ($staleYaml.Count -eq 0) {
        Write-Pass "TT_FashionPolice.esp is up to date with .spriggit\TT_FashionPolice.esp\ YAMLs"
    } else {
        $names = ($staleYaml | ForEach-Object { $_.Name }) -join ", "
        Write-Fail ("TT_FashionPolice.esp is older than modified Spriggit YAML(s): {0}. Run skyrim-spriggit deserialize_plugin." -f $names)
    }
}

$ExternalCoreDir = Join-Path $RepoRoot "SKSE_Source\external\fashion_police_core"
if (Test-Path $ExternalCoreDir) {
    $leakedCorePdbs = @(Get-ChildItem -Path $ExternalCoreDir -Recurse -File -Filter "*.pdb")
    if ($leakedCorePdbs.Count -eq 0) {
        Write-Pass "No .pdb files leaked under SKSE_Source\external\fashion_police_core\"
    } else {
        Write-Fail "Found .pdb file(s) under SKSE_Source\external\fashion_police_core\ (remove before release)"
    }
}
Write-Host ""

# -----------------------------------------------------------------------------
# 4. Papyrus .psc -> .pex Audit (Read-Only)
# -----------------------------------------------------------------------------
Write-Host "4. Papyrus .psc -> .pex Audit (read-only)" -ForegroundColor Cyan

$PscDir = Join-Path $RepoRoot "Scripts\Source"
$PexDir = Join-Path $RepoRoot "Scripts"
$MissingPex = @()
$StalePex   = @()

if (Test-Path $PscDir) {
    $pscFiles = Get-ChildItem -Path $PscDir -Filter "*.psc" -File
    foreach ($psc in $pscFiles) {
        $pexName = "$($psc.BaseName).pex"
        $pexPath = Join-Path $PexDir $pexName
        if (-not (Test-Path $pexPath)) {
            $MissingPex += $psc.Name
            continue
        }
        $pex = Get-Item $pexPath
        if ($psc.LastWriteTimeUtc -gt $pex.LastWriteTimeUtc.AddSeconds(2)) {
            $StalePex += "$($psc.Name) (disk timestamp newer than $pexName)"
        }
    }
    if ($MissingPex.Count -eq 0 -and $StalePex.Count -eq 0) {
        Write-Pass ("All {0} Papyrus .psc script(s) have matching up-to-date .pex files" -f $pscFiles.Count)
    } else {
        foreach ($m in $MissingPex) { Write-Fail ("Missing compiled .pex for {0}" -f $m) }
        foreach ($s in $StalePex)   { Write-Fail ("Stale compiled .pex for {0}" -f $s) }
    }
}
Write-Host ""

# -----------------------------------------------------------------------------
# 5. Release Folder Hygiene & BBCode Check
# -----------------------------------------------------------------------------
Write-Host "5. Release Hygiene & BBCode Validation" -ForegroundColor Cyan

$ArtifactExts = @(".pdb", ".iobj", ".ipdb", ".ilk", ".exp", ".lib", ".tmp", ".bak", ".orig", ".log")
$StrayFiles = @()
foreach ($zipFolder in @("Scripts", "SKSE")) {
    $folderFull = Join-Path $RepoRoot $zipFolder
    if (Test-Path $folderFull) {
        $hits = Get-ChildItem -Path $folderFull -Recurse -File | Where-Object {
            $_.Extension -in $ArtifactExts -or $_.FullName -match '[\\/]FashionPolice[\\/]cache[\\/]'
        }
        $StrayFiles += $hits
    }
}
$RootBaks = @(Get-ChildItem -Path $RepoRoot -Filter "*.bak" -File -ErrorAction SilentlyContinue)
$StrayFiles += $RootBaks

if ($StrayFiles.Count -eq 0) {
    Write-Pass "No stray debug/temp/backup/cache files inside Scripts/, SKSE/, or repo root"
} else {
    foreach ($sf in $StrayFiles) {
        Write-Fail ("Disallowed stray file: {0}" -f $sf.FullName)
    }
}

$BbFiles = @(
    "nexusdescription.bbcode",
    "Addons\SurvivalIntegration\installation_guide.bbcode",
    "Addons\AnimationIntegration\installation_guide.bbcode"
)
$BbFailures = @()
foreach ($rel in $BbFiles) {
    $full = Join-Path $RepoRoot $rel
    if (-not (Test-Path $full)) { continue }
    $text = [System.IO.File]::ReadAllText($full)
    $stack = New-Object System.Collections.Generic.Stack[string]
    $matches = [regex]::Matches($text, '\[(/?)(b|i|u|s|center|quote|list|color|size|url|spoiler)(?:=[^\]]*)?\]', [System.Text.RegularExpressions.RegexOptions]::IgnoreCase)
    $ok = $true
    foreach ($m in $matches) {
        $isClose = $m.Groups[1].Value -eq "/"
        $tagName = $m.Groups[2].Value.ToLowerInvariant()
        if (-not $isClose) {
            $stack.Push($tagName)
        } else {
            if ($stack.Count -eq 0 -or $stack.Peek() -ne $tagName) {
                $BbFailures += "$rel (unexpected [/$tagName])"
                $ok = $false
                break
            }
            $null = $stack.Pop()
        }
    }
    if ($ok -and $stack.Count -gt 0) {
        $BbFailures += "$rel (unclosed [$($stack.Peek())])"
    }
}
if ($BbFailures.Count -eq 0) {
    Write-Pass "All Nexus BBCode files have balanced tags"
} else {
    foreach ($bf in $BbFailures) { Write-Fail ("BBCode error in {0}" -f $bf) }
}
Write-Host ""

# -----------------------------------------------------------------------------
# 6. Git Context & Summary
# -----------------------------------------------------------------------------
Write-Host "6. Git Context" -ForegroundColor Cyan
if ($BaseTag) {
    Write-Host ("Commits since {0}:" -f $BaseTag)
    $commits = git -C $RepoRoot log "$BaseTag..HEAD" --oneline 2>$null
    if ($commits) {
        $commits | ForEach-Object { Write-Host ("  {0}" -f $_) }
    } else {
        Write-Host "  (none)"
    }
}

Write-Host "Working tree status (git status -s):"
$statusLines = git -C $RepoRoot status -s 2>$null
if ($statusLines) {
    $statusLines | ForEach-Object { Write-Host ("  {0}" -f $_) }
} else {
    Write-Host "  (clean)"
}
Write-Host ""

Write-Host ("Summary: {0} PASS, {1} WARN, {2} FAIL" -f $script:PassCount, $script:WarnCount, $script:FailCount) -ForegroundColor Cyan

if ($script:FailCount -gt 0) {
    exit 1
}
exit 0
