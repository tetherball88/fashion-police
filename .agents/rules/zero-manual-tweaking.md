# Hard Rule: Zero Manual Number Tweaking, Per-Armor Overrides, or ML Calibration

This rule is mandatory and always active across `Fashion Police Dev`. Breaking any item below is strictly forbidden.

1. **NEVER Add Per-Armor Overrides or Ad-Hoc Hacks**
   - Never add or adjust per-armor special cases, FormID exceptions, or `if/else` patches to chase individual armors, `samples/` failures, or synthetic unit-test edge cases.
   - Zero offline training, calibration sweeps, or generated prototype headers: all classification must run deterministically at runtime (`< 5-15 ms` per cold NIF+DDS piece) directly from 3D NIF geometry and decoded DDS textures.

2. **Exact Skyrim GPU Shader Math & Physics**
   - `MaterialPhysics` must evaluate Skyrim's actual shader rules strictly and uniformly (`Lighting.hlsl` sampling `Normal.a` when Slot 5 `envMaskPath` is unbound while distinguishing BC1/non-alpha normal maps, TruePBR `RMAOS`, ENB Complex Material, `BSEffectShaderProperty`, and `NiAlphaProperty` blend/cutout modes) without ad-hoc overrides.

3. **Zero Runtime String, Slot, FormID, or ArmorType Cheats**
   - Never use EditorID, FormID, `.nif`/`.dds` path tokens, biped-slot masks, or `BGSBipedObjectForm::GetArmorType()` to infer material, rigidity, or garment category.
   - **Single Approved Exception (`PaintedFurArmors.json`):** Because 2D-painted fur on smooth single-sheet solid meshes (without 3D fin-and-shell layering or alpha-card silhouettes) is physically non-identifiable from wrinkled leather/embossed cloth in first/second-order 2D texture statistics, `SKSE/Plugins/FashionPolice/PaintedFurArmors.json` is permitted as an external, user-editable JSON registry of official Vanilla, DLC, and Creation Club `(plugin, localFormID)` armors (plus `templateArmor` inheritance, without mesh-path guards so Vanilla/CC replacer overhauls retain fur flags). Never hardcode FormID lists in C++ source, and never extend FormID overrides to material, rigidity, modesty, or garment categories.

4. **Strict Anti-Tweaking Gates (Mechanical Hard Constraints)**
   - **No Threshold-Nudging or Branch-Stacking:** Never fix a misclassified outfit by nudging an existing numeric cutoff (e.g., `0.35 -> 0.25`, `1.90 -> 2.50`) or stacking another `||` / `else if` branch onto `MaterialPhysics`, `GarmentDecomposer`, `OutfitCompositor`, or `ClassifyOverallOutfitFit`.
   - **Branch Budget (Simplify-Only):** Every edit to a classification or scoring function must leave it with **equal or fewer** conditional branches and numeric constants than before—never more. Needing another branch means an upstream physical feature is missing or a raycast/geometry measurement is broken.
   - **Mandatory Pre-Edit Gate:** Before editing any classification or physics file, explicitly state in chat:
     1. Does this edit add a branch or change a threshold constant?
     2. What upstream measurement or continuous physical formula is wrong or missing?
     If the answer to (1) is **yes**, **STOP and ask the user** before touching code.
   - **No Watchlist-Fitting:** Never tune cutoffs against a list of user-reported outfits to turn them green. Derive the formula from physical definitions first, then evaluate once across the full dataset; if failures remain, diagnose the missing measurement rather than moving cutoffs.
