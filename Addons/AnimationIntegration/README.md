# Fashion Police — Animation Integration

Plug-and-play **Open Animation Replacer (OAR)** `user.json` overrides, legacy **DAR** `_conditions.txt` overrides, and an optional **Conditional Expressions** ESL patch powered by **Fashion Police** (`TT_FashionPolice.esp`).

- **Zero `.hkx` animations redistributed** (100% non-destructive condition overrides).
- **Zero extra SKSE DLLs** (uses Fashion Police's 49 native per-actor `TESFaction`s and 18 `TESObjectARMO` `BGSKeyword`s, so it never breaks across OAR updates).
- **Zero KID patches / A.N.D. / `ArmorFrameWork.esm` / `CondHHW.esp` required** — works automatically on every vanilla and modded outfit or body mesh.

## Requirements
- **Fashion Police** (`FashionPolice.dll` + `TT_FashionPolice.esp` with `FP_SkirtFaction` `0x00085C` & `FP_Cut_Skirt` `0x00082A`)
- **Open Animation Replacer (OAR)**
- Load this add-on **after** any patched animation mods in MO2/Vortex so `user.json` and `_conditions.txt` win file order.

---

## Supported Animation & Expression Mods (Auto-Detected in FOMOD)

### Modesty & Exposure Animations
1. **Dynamic Feminine Female Modesty Animations** (`KP_nudePC` + `KP_nudeNPC` — Modular, Simple, & GS Hovering Magic)
   - *Replaces:* Advanced Nudity Detection (A.N.D.), `Modesty_Keyword.esp`, and manual slot/KID rules.
   - *FOMOD Presets:* **Standard**, **Strict**, or **Explicit Only**.
2. **EVG Conditional Idles** (`EVGCI`) — Modesty (`Standard`/`Strict`) + optional Cold Warmth Gate (`FP_WarmthFaction < 55`).
3. **EVG Conditionals Extended** (`EVGConditionalsExtended`) — All 24 Male/Female Player/NPC modesty submods (`Standard`/`Strict`).

### Armor Silhouette, Dresses, Heels, Sitting & Weather (OAR)
4. **Conditional Armor Type Animations (`CATA`)** — True 3D silhouette/material routing (`FP_OutfitFitFaction`, `FP_OutfitMaterialFaction`, `FP_SkirtFaction`).
5. **Modern Female Sitting Overhaul (`SDB MFSAO`)** — All 32 sitting submods (`FP_FootwearFaction == 2` for high heels + 3D `FP_OutfitFitFaction`, eliminating KID `HighHeel` & `HighHeelsCondition.esp`).
6. **Walk With Elegance (`WalkWithElegance`)** — Heels, Long Dress (`FP_SkirtFaction`), Heavy Armor, and Light Armor without `ArmorFrameWork.esm`.
7. **Regnante Animations – Dress Variants (`SDB Regnante Dress`)** — Adds `FP_SkirtFaction` to `1 Dress Movement All` so every skirt, dress, gown, and robe triggers automatically.
8. **Dynamic Female Weather Idles (`SDB DFWI`)** — Warmth gate (`FP_WarmthFaction < 55`) on Snow idles; headwear gate (`!FP_Part_Head`) on Rain/Ash idles.
9. **Take a Seat (`Take a Seat`)** — Prevents cross-legged ground/ledge sits from clipping skirts (`FP_SkirtFaction`) or bulky plate (`FP_OutfitFitFaction == 3`).

### Legacy DAR High-Heel Packs (Eliminates `CondHHW.esp` & `ConditionalHHWalk_KID.ini`)
10. **Conditional HH Walk** (Standard Ver A/B & Ver Mixed)
11. **Conditional HH Sitting**
12. **Conditional HH Idles** (Ver 1 / Ver 2 / Ver 3)

### Facial Expressions (Optional ESL Patch)
13. **Conditional Expressions** (`TT_FashionPolice_CondiExp_Patch.esp`) — Single-record ESL overriding `CondiExp_Effects` (`000D61`) so blushing checks `FP_ModestyFaction <= 1` and cold checks `FP_WarmthFaction < 55`.

---

## Building & Releasing
- **Validate all OAR/DAR patches & FOMOD XML:**
  `python Addons/AnimationIntegration/scripts/build_patches.py --validate-only`
- **Package FOMOD Archive:**
  `powershell -NoProfile -ExecutionPolicy Bypass -File Addons/AnimationIntegration/scripts/package_fomod.ps1`
- **GitHub Release (Separate from Main & Survival Releases):** Push a tag matching `animations-v*` (e.g. `git tag animations-v1.0.0 && git push origin animations-v1.0.0`) to trigger `.github/workflows/release-animations.yml`.

## License
MIT License (see [LICENSE](LICENSE)).
