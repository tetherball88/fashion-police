# Fashion Police (`FashionPolice.dll`)

**Fashion Police** is a standalone SKSE C++23 plugin that evaluates real-time 3D apparel coverage, optical transparency, cutout holes, garment tightness, materials, and warmth across 16 anatomical zones—completely independent of armor keywords, biped slot guesses, or `GetArmorType()`.

## Highlights
- **Dual-Mode Opaque Core Architecture**: `FashionPolice.dll` (`SKSE_Source/src/plugin/` + `plugin.cpp`) is a thin `CommonLibVR` SKSE adapter consuming the prebuilt, engine-free `fashion_police_core` static library (`SKSE_Source/external/fashion_police_core/`) via a narrow opaque C++23 facade (`FashionPoliceCore.h`). When the sibling private `FashionPolice-Core` repository is present alongside `Fashion Police Dev`, CMake builds `fashion_police_core` directly from source; otherwise it links the prebuilt `SKSE_Source/external/fashion_police_core/lib/Release/fashion_police_core.lib` automatically.
- **9-State Per-Zone Classification**: Resolves each of 16 anatomical zones into `Bare`, `ExplicitlyUncovered`, `SheerSecondSkin`, `SheerDraped`, `MicroSkimpy`, `PartialRevealing`, `OpaqueSecondSkin`, `OpaqueFitted`, or `OpaqueBulky`, alongside continuous `skinVisibility` (`V_z`) and `contourFidelity` (`F_z`).
- **BodyLanguage & Ecosystem Integration**:
  - **C++ POD API (`SKSE_Source/include/FashionPoliceAPI.h`, `kAPIVersion = 3` / `kAPIVersionV2 = 4`)**: MIT-licensed interface acquired via `RequestPluginAPI(3)` (`IFashionPoliceInterfaceV1`) or `RequestPluginAPI(4)` (`IFashionPoliceInterfaceV2`, adding stateless `PreviewArmorWarmth`) with post-debounce `CoverageChangedCallback` notifications, per-zone metrics, `GetModestyTier`, and `GetSummaryFlags`.
  - **Native Per-Actor Factions (`TT_FashionPolice.esp`)**: 49 `HiddenFromPC` `TESFaction` records (`FP_ModestyFaction`, `FP_SkinExposureFaction`, `FP_Exposed*Faction`, `FP_Transparent*Faction`, `FP_OutfitFitFaction`, `FP_OutfitMaterialFaction`, `FP_FootwearFaction`, `FP_WarmthFaction`, `FP_SkirtFaction`, etc.) synced natively per actor instance (zero engine hooks).
  - **Native Equipment Keywords (`TT_FashionPolice.esp`)**: 18 `FP_Part_*`, `FP_Mat_*`, `FP_Fit_*`, `FP_Trim_*`, and `FP_Cut_*` keywords synced in memory onto `TESObjectARMO` forms.
  - **Tasklet-Safe Papyrus Natives**: `Scripts/Source/FashionPolice.psc` (MIT-licensed public interop file).
  - **Built-In SkyrimNet Integration & Console Diagnostics**: Auto-detected SkyrimNet character-bio decorator & trailing-edge outfit-change events (with automatic OStim/SexLab scene suppression), plus in-game `fashionpolice status` and `fashionpolice debug` (`fpdebug`) diagnostic ZIP exporter.
  - **Official Plug-and-Play Addons (`Addons/`)**: MIT-licensed FOMOD packs for **Survival Integration** (SE/AE SKSE warmth + zero-SWF Item Card preview bridge + Frostfall/Hypothermia Plus/Frostbite/SunHelm VR overrides) and **Animation Integration** (13 OAR/DAR animation & expression mods).

## Directory Structure
- `.agents/skills/build-and-test/` — Deterministic CMake build and test skill + PowerShell scripts (`build.ps1`, `test.ps1`).
- `SKSE_Source/include/FashionPoliceAPI.h` — MIT-licensed public POD C++ API header.
- `SKSE_Source/external/fashion_police_core/` — Prebuilt opaque `fashion_police_core` static library and single public facade header (`include/fashion_police/core/FashionPoliceCore.h`).
- `SKSE_Source/src/plugin/` — Thin `CommonLibVR` SKSE adapter layer (`VfsStreamReader`, `ActorEquipmentExtractor`, `CoverageRuntimeService`, `EquipDebounceSink`, `FormSyncService`, `PapyrusBindings`, `SkyrimNetIntegration`, `DebugConsoleCommand`, `DebugBundleWriter`).
- `Scripts/Source/FashionPolice.psc` & `Scripts/FashionPolice.pex` — MIT-licensed Papyrus native bindings source and compiled bytecode.
- `SKSE/Plugins/FashionPolice.ini` — Runtime settings (general, cache, debounce, exclusions, and `[SkyrimNet]` event/scene controls).
- `SKSE/Plugins/SkyrimNet/` — Built-in SkyrimNet character bio / Omnisight prompt submodule (`0415_fashion_police.prompt`).
- `Addons/SurvivalIntegration/` & `Addons/AnimationIntegration/` — Official MIT-licensed plug-and-play FOMOD addon packs.
- `GUIDE.md` — User & modder handbook covering faction navigation, number scales (`0..4` tiers vs. `0..100` percentages), visual stat ranges, tool-by-tool integration, and modding ideas across survival, OAR animations, BodyLanguage/LLMs, arousal/social reactions, and combat.
- `KEYWORDS.md` — Complete FormID, EditorID, rank, keyword, and API reference (`TT_FashionPolice.esp`).

## Note for Mod Authors (Animation, Survival & Ecosystem Integrations)
Our official MIT-licensed integration addons (`Addons/AnimationIntegration` and `Addons/SurvivalIntegration`) exist purely to give end users plug-and-play installation. If you are the author of any animation, expression, or survival mod covered by our patches and want to integrate Fashion Police's factions, keywords, Papyrus API (`FashionPolice.psc`), or C++ API (`FashionPoliceAPI.h`) directly into your own mod, **feel free to take our configs/scripts as-is or adapt them however you like** — or reach out if you'd like help integrating. Once your mod integrates Fashion Police natively, let me know and I will gladly remove it from our patch packs so you retain 100% control and ownership of your configs.

## Licensing
Fashion Police is distributed under the **Fashion Police — Source-Available Modding License** (see [LICENSE](LICENSE)). `SKSE_Source/include/FashionPoliceAPI.h` and `Scripts/Source/FashionPolice.psc` are explicitly carved out under the **MIT License** so third-party SKSE plugins and Papyrus mods can compile against and integrate with Fashion Police freely.
