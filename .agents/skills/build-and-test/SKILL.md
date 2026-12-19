---
name: build-and-test
description: Deterministic CMake build and core Catch2 test workflow for Fashion Police (Dual-Mode FashionPolice-Core integration).
---

# Fashion Police Build & Test Skill

Use these scripts whenever building `FashionPolice.dll` or running `FashionPolice-Core` tests. Do not probe for `cmake.exe` or `ctest.exe` manually.

## Commands

- **Build `FashionPolice.dll` (and `fashion_police_core` when sibling `../FashionPolice-Core` is present):**
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/build-and-test/scripts/build.ps1" -Target all
  ```
  Options: `-Preset release|debug`, `-Target all|plugin|core|tests|tools`, `-Configure`, `-Clean`, `-DryRun`.

- **Run `FashionPolice-Core` Catch2 unit tests (delegates to `../FashionPolice-Core` when present):**
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/build-and-test/scripts/test.ps1"
  ```
  Options: `-Preset release|debug`, `-Filter "[tag]"`, `-ListTests`, `-NoBuild`, `-VerboseOutput`, `-DryRun`.
