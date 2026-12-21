# Agent Rules & C++ Development Guidelines (`Fashion Police`)

## Mandatory Workflow Rules

0. **NON-NEGOTIABLE: Zero Manual Per-Armor Overrides, No Threshold-Nudging/Branch-Stacking, Exact Shader Math**
   - **Never** invent per-armor special cases, FormID/string overrides, or ad-hoc `if/else` patches to fix individual armors or synthetic unit tests.
   - **Hard Anti-Tweaking Gates:** Never nudge an existing cutoff or stack another `||`/`else if` branch onto any classifier, never tune cutoffs against a user watchlist, and always keep conditional branches/constants equal or fewer. Before editing any classification/physics logic, explicitly declare whether a branch/threshold is being changed—if yes, STOP and ask the user first. (See `.agents/rules/zero-manual-tweaking.md`.)
   - All optical/geometric classification logic lives exclusively inside the sibling private `FashionPolice-Core` repository (`../FashionPolice-Core`) and is consumed here strictly through the opaque `FashionPoliceCore.h` facade.

1. **Build & Test Deterministically via the `build-and-test` Skill (No Ad-Hoc Path Probing)**
   - `cmake.exe` and `ctest.exe` live inside Visual Studio 2022 rather than default `PATH`, so never run bare `cmake`/`msbuild`/`ctest` commands or spend iterations probing compiler paths.
   - Read [.agents/skills/build-and-test/SKILL.md](.agents/skills/build-and-test/SKILL.md) and always use the workspace scripts:
     - Full plugin build (`FashionPolice.dll`, building `fashion_police_core` from `../FashionPolice-Core` when present or linking prebuilt `SKSE_Source/external/fashion_police_core/lib/Release/fashion_police_core.lib`):
       `powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/build-and-test/scripts/build.ps1" -Target all`
     - Core Catch2 unit tests (delegates to `../FashionPolice-Core` when present):
       `powershell -NoProfile -ExecutionPolicy Bypass -File ".agents/skills/build-and-test/scripts/test.ps1"`
   - Pass `-Configure` only after changing `CMakePresets.json`, `CMakeLists.txt`, or `vcpkg.json`.

2. **Do NOT Leave Outdated or Deprecated Code**
   - When refactoring or replacing a subsystem, **delete** all superseded classes, functions, headers, `.cpp` files, and obsolete configuration/data files immediately.
   - Do not leave commented-out code blocks, `#if 0` dead regions, `[[deprecated]]` shims, unused helper functions, or legacy fallback paths unless explicitly requested by the user.
   - Keep `CMakeLists.txt`, `vcpkg.json`, `#include` directives, and `plugin.cpp` clean of any references to removed modules or unused third-party libraries.

3. **Dual-Mode Core Boundary & Licensing Integrity**
   - **Never** add GPL-licensed dependencies (such as `nifly` or GPL CommonLib forks) to `Fashion Police Dev` or `fashion_police_core.lib`. `COMMONLIB_SSE_FOLDER` must point to MIT `FatelessAI/CommonLibVR`.
   - **Never** copy proprietary core `.cpp` implementations, internal design docs (`ARCHITECTURE.md`), or Release `.pdb` files into `Fashion Police Dev`. Only the single opaque header `SKSE_Source/external/fashion_police_core/include/fashion_police/core/FashionPoliceCore.h` and stripped static archive `SKSE_Source/external/fashion_police_core/lib/Release/fashion_police_core.lib` belong under `external/fashion_police_core/`.
   - Keep `SKSE_Source/include/FashionPoliceAPI.h` (`kAPIVersion = 3`) and `Scripts/Source/FashionPolice.psc` MIT-licensed and ABI-stable.

---

## C++ Language & Architecture Standards

### 1. Language Standard & Target Environment
- **Standard:** C++23 (`cxx_std_23`) targeting MSVC (`x64-windows-static`) with baseline x64 compatibility and runtime CPUID dispatch for AVX2/F16C kernels.
- **Framework:** MIT `FatelessAI/CommonLibVR` (`RE::` and `SKSE::` namespaces) targeting Skyrim SE, AE, and VR.
- **Thin SKSE Adapter Layer (`FashionPolice.dll` — `plugin.cpp` and `src/plugin/*.cpp`):**
  - Keep `src/plugin/` strictly as a thin engine-translation boundary (`SkseVfsStreamReader`, `ActorEquipmentExtractor`, `CoverageRuntimeService`, `EquipDebounceSink`, `FormSyncService`, `PapyrusBindings`) calling into `FashionPolice::Core::*` (`fashion_police/core/FashionPoliceCore.h`).
  - Never put deterministic domain/geometry/optical/caching/debounce/config rules in `src/plugin/` — those belong in `../FashionPolice-Core`.
  - Every `.cpp` file in `plugin.cpp` and `src/plugin/` **must** begin with `#include "PCH.h"`.
- **Modern C++ Idioms:**
  - Prefer `std::string_view`, `std::span`, `std::optional`, `std::array`, and `<ranges>` / `<algorithm>` over raw pointers and C-style arrays.
  - Use `constexpr` and `static constexpr` for compile-time constants instead of preprocessor macros (`#define`).
  - Use RAII for all resources (streams, handles, locks). Never use raw `new` / `delete`.

### 2. Code Formatting & Naming Conventions (`.clang-format`)
- **Base Style:** Google C++ Style customized via `SKSE_Source/.clang-format`.
- **Indentation:** 4 spaces, never tabs (`UseTab: Never`, `IndentWidth: 4`).
- **Line Length:** Maximum 120 characters (`ColumnLimit: 120`).
- **Namespaces:** All plugin code belongs under `namespace FashionPolice` (consuming `FashionPolice::Core::*`).
- **Access Modifiers:** Offset by `-4` (`public:`, `private:`, `protected:` aligned with `class`/`struct`).
- **Naming:** `PascalCase` types/methods, `camelCase` locals/params, `m_camelCase` private members, `kPascalCase` constants.

### 3. Skyrim Engine, VFS, & Concurrency Best Practices
- **Virtual File System (VFS) & BSA Compatibility:**
  - Always read game assets (`.nif`, `.dds`) through `RE::BSResourceNiBinaryStream` using Data-relative paths (`"meshes\\..."`, `"textures\\..."`) so both loose files (MO2 VFS/Vortex) and BSA-packed assets work transparently.
  - Only use `std::filesystem` / `std::ifstream` for plugin configuration and disk cache files under `Data/SKSE/Plugins/FashionPolice/`.
- **Null Safety & Engine Pointers:**
  - Never store raw `RE::Actor*` pointers in caches—key all runtime entries by `std::uint32_t` FormID and resolve `RE::TESForm::LookupByID<RE::Actor>(formID)` inside guarded scopes.
  - Never assume an actor's 3D scene graph (`Is3DLoaded()` / `GetBiped()`) is loaded; fall back gracefully to `InventoryChanges` or `TESNPC::defaultOutfit` / `sleepOutfit`.
- **Thread Safety, Lock Ordering, & Concurrent API Queries:**
  - **Strict Lock-Ordering Invariant:** **Never** call `SKSE::GetTaskInterface()->AddTask(...)` while holding any internal `FashionPolice` mutex.
  - Never allow C++ exceptions to escape across SKSE messaging listeners, `RequestPluginAPI` vtable boundaries, or Papyrus native boundaries.
- **Logging:**
  - Use `spdlog` (`spdlog::info`, `spdlog::warn`, `spdlog::error`, `spdlog::debug`) only in `plugin.cpp` and `src/plugin/*.cpp` with a consistent module prefix tag (e.g., `[CoverageRuntimeService]`, `[EquipDebounceSink]`, `[FormSync]`).
