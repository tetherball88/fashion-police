---
name: fashion-police-release
description: >-
  Prepare, bump, and verify a new Fashion Police release (main vX.Y.Z, survival-vX.Y.Z, or animations-vX.Y.Z). Activate when asked to prepare a release, bump version numbers, generate or finalize CHANGELOG.md, audit release readiness (FashionPolice.dll, fashion_police_core.lib, TT_FashionPolice.esp, FashionPolice.pex, SkyrimNet manifest, BBCode/Markdown docs, addon FOMODs), or prepare GitHub/Nexus release notes.
---

# Fashion Police Version Release Runbook

Use this workflow whenever preparing a **Fashion Police** main release (`vX.Y.Z` / `vX.Y.Z-alpha`) or optional addon release (`survival-vX.Y.Z`, `animations-vX.Y.Z`).

## How Fashion Police Releases Work

All three workflows publish both a **GitHub Release** and (when the `nexusmods` GitHub Environment credentials/IDs are configured and `dry_run` is false) an automatic **Nexus Mods** upload via `Nexus-Mods/upload-action@v1.0.0-beta.11`:

1. **Main Release ([.github/workflows/main-release.yml](../../../.github/workflows/main-release.yml))**
   - Trigger: push a `v*` tag (`.\tag-push.bat vX.Y.Z`) or `workflow_dispatch` (default `dry_run: true`).
   - Packages committed `TT_FashionPolice.esp`, `SKSE/` (excluding `*.pdb`, `*.bak`, `*.log`, `.gitkeep`, `SKSE/Plugins/FashionPolice/cache/*`), `Scripts/` (`FashionPolice.pex` + MIT `Source/FashionPolice.psc`), `GUIDE.md`, `KEYWORDS.md`, and `LICENSE` into `FashionPolice_vX.Y.Z.zip` (+ `.sha256`).
   - Extracts `## vX.Y.Z` (or `## X.Y.Z`) from `CHANGELOG.md`, converts to plain text for Nexus Mods, and uploads to `NEXUSMODS_FILE_ID` (`category: main`, `update_mod_version: true`, `primary_mod_manager_download: true`).
   - **CI does not compile `FashionPolice.dll`, `TT_FashionPolice.esp`, or `FashionPolice.pex`** — all compiled artifacts must be rebuilt, verified, and committed before tagging.
2. **Survival Integration FOMOD ([.github/workflows/release-survival.yml](../../../.github/workflows/release-survival.yml))**
   - Trigger: push a `survival-v*` tag (`.\tag-push.bat survival-vX.Y.Z`) or `workflow_dispatch`.
   - Builds `FashionPoliceSurvivalBridge.dll` on `windows-2022`, stamps `fomod/info.xml`, verifies DLL + Papyrus `.pex` overrides + FOMOD XML, packages `FashionPolice-SurvivalIntegration-X.Y.Z.zip`, publishes GitHub Release, and uploads `X.Y.Z.Survival` to `NEXUSMODS_SURVIVAL_FILE_ID` (`category: optional`, `update_mod_version: false`).
3. **Animation Integration FOMOD ([.github/workflows/release-animations.yml](../../../.github/workflows/release-animations.yml))**
   - Trigger: push an `animations-v*` tag (`.\tag-push.bat animations-vX.Y.Z`) or `workflow_dispatch`.
   - Stamps `fomod/info.xml`, runs `python Addons/AnimationIntegration/scripts/build_patches.py --validate-only`, packages `FashionPolice-AnimationIntegration-X.Y.Z.zip`, verifies zero `.hkx` files, publishes GitHub Release, and uploads `X.Y.Z.Animations` to `NEXUSMODS_ANIMATIONS_FILE_ID` (`category: optional`, `update_mod_version: false`).

### Required GitHub `nexusmods` Environment Variables & Secrets
- **Secret:** `NEXUSMODS_API_KEY`
- **Variables (or Secrets):**
  - `NEXUSMODS_MOD_ID`
  - `NEXUSMODS_FILE_ID` (Main mod file)
  - `NEXUSMODS_SURVIVAL_FILE_ID` (Optional Survival Integration file)
  - `NEXUSMODS_ANIMATIONS_FILE_ID` (Optional Animation Integration file)

---

## Main Release Preparation Steps

### 1. Inspect Changes Since Previous Release

```powershell
git tag --list "v*" --sort=-creatordate | Select-Object -First 5
git log <prev_tag>..HEAD --stat
git status -s
```

Determine the target semantic version `vX.Y.Z` (or prerelease `vX.Y.Z-alpha`).

### 2. Bump Version Metadata

Run [prepare_release.ps1](./scripts/prepare_release.ps1) with `-ApplyVersion`:

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/fashion-police-release/scripts/prepare_release.ps1" -Version vX.Y.Z -ApplyVersion
```

This updates version strings across:
- `SKSE_Source/CMakeLists.txt` (`project(FashionPolice VERSION X.Y.Z LANGUAGES CXX)`)
- `SKSE_Source/version.rc` (`FILEVERSION`, `PRODUCTVERSION`, `FileVersion`, `ProductVersion`)
- `SKSE/Plugins/SkyrimNet/external/tetherball88.fashionpolice/manifest.json` (`"version": "X.Y.Z"` — strictly numeric `X.Y.Z`, never pre-release suffixes)
- `meta.ini` (`version=X.Y.Z`, if present locally)

### 3. Update `CHANGELOG.md` & Audit Docs

1. Prepend a `## vX.Y.Z` section (`### Added`, `### Changed`, `### Fixed`) in `CHANGELOG.md`.
   - **Plain-English End-User Copy Only (Mandatory)**: `CHANGELOG.md` is extracted verbatim for GitHub Releases and **Nexus Mods**. Write player-visible benefits and fixes in plain language — **never** dump internal C++ class/struct/function names, raw hex FormIDs, or internal architecture jargon (only mention user-facing files/settings/commands like `FashionPolice.ini`, `fpdebug`, or `TT_FashionPolice.esp`).
2. Verify docs & descriptions are in sync if APIs, INI keys, factions, keywords, or addon integrations changed:
   - `README.md`, `GUIDE.md`, `KEYWORDS.md`, `nexusdescription.bbcode`
   - `Addons/SurvivalIntegration/README.md` & `installation_guide.bbcode`
   - `Addons/AnimationIntegration/README.md`, `INTEGRATED_MODS.md`, & `installation_guide.bbcode`

### 4. Rebuild Compiled Binaries, Sync ESP & Run Core Tests

1. Ensure `SkyrimSE.exe` / `SkyrimVR.exe` is closed so post-build copies and Spriggit deserialization are not file-locked.
2. Activate [build-and-test](../build-and-test/SKILL.md) and rebuild with `-Configure` so updated `CMakeLists.txt` / `version.rc` metadata is embedded in `FashionPolice.dll`, then run core Catch2 unit tests:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/build-and-test/scripts/build.ps1" -Target all -Configure
   powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/build-and-test/scripts/test.ps1"
   ```
3. If `../FashionPolice-Core` changed since the last core sync, make sure `SKSE_Source/external/fashion_police_core/lib/Release/fashion_police_core.lib` and `FashionPoliceCore.h` are synced and stripped (no Release `.pdb` copied into `Fashion Police Dev`).
4. If `.spriggit/TT_FashionPolice.esp/` YAML files were edited, compile them back to `TT_FashionPolice.esp` via the `skyrim-spriggit` MCP `deserialize_plugin` tool and delete any leftover `TT_FashionPolice.esp.bak`.
5. **Papyrus (`Scripts/Source/FashionPolice.psc` -> `Scripts/FashionPolice.pex`)**: `prepare_release.ps1` audits `.pex` freshness read-only; if `FashionPolice.psc` was edited without recompiling `FashionPolice.pex`, flag it for the user to compile via `skyrimse.ppj` (`pyro: Compile Project`).

### 5. Run Full Pre-Release Audit

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/fashion-police-release/scripts/prepare_release.ps1" -Version vX.Y.Z
```

Confirm all checks report `[PASS]` (DLL SHA-256 parity, embedded `FileVersion`, static CRT, `TT_FashionPolice.esp` freshness vs. `.spriggit/`, `FashionPolice.pex` freshness, SkyrimNet `manifest.json` JSON validity, BBCode tag balance, and zero stray `.pdb`/`.bak`/cache files inside `SKSE/` or `Scripts/`).

### 6. Hand-off Checklist (Never Auto-Commit or Auto-Tag)

Do **not** commit, push, or run `tag-push.bat` unless the user explicitly asks you to. Instead, provide:
1. The `prepare_release.ps1` audit summary (`PASS` / `WARN` / `FAIL`) plus Catch2 test results.
2. Any manual actions needed before tagging (closing `SkyrimSE.exe`, recompiling `FashionPolice.pex`, updating Nexus description / articles / requirements).
3. Suggested release commit & tag commands:
   ```powershell
   git commit -m "release vX.Y.Z"
   git push
   .\tag-push.bat vX.Y.Z
   # Optional addon releases (when addon files changed):
   .\tag-push.bat survival-vX.Y.Z
   .\tag-push.bat animations-vX.Y.Z
   ```
