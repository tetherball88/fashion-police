# Fashion Police — Animation Integration

Plug-and-play **Open Animation Replacer (OAR)** `user.json` overrides, legacy **DAR** `_conditions.txt` overrides, and an optional **Conditional Expressions** ESL patch powered by **[Fashion Police](../../README.md)** (`TT_FashionPolice.esp`).

- **Zero `.hkx` animations redistributed** (100% non-destructive condition overrides).
- **Zero extra SKSE DLLs** (uses Fashion Police's native per-actor factions and equipment keywords, compatible across SE, AE, and VR).
- **Auto-detecting FOMOD installer** (detects installed animation mods and whether *[Fashion Police - Survival Integration](../SurvivalIntegration/README.md)* is installed).

> **Guides & References:** **[Nexus Mods Installation & FOMOD Guide (Article #12724)](https://www.nexusmods.com/skyrimspecialedition/articles/12724)** • **[Complete Animation & Condition Reference (INTEGRATED_MODS.md)](INTEGRATED_MODS.md)** • **[Survival Integration](../SurvivalIntegration/README.md)** ([Nexus Guide](https://www.nexusmods.com/skyrimspecialedition/articles/12725)) • **[Fashion Police Handbook (GUIDE.md)](../../GUIDE.md)** • **[Faction & Keyword Reference (KEYWORDS.md)](../../KEYWORDS.md)**.

## Requirements & Load Order
- **Fashion Police** (`FashionPolice.dll` + `TT_FashionPolice.esp`)
- **Open Animation Replacer (OAR)**
- Any supported animation/expression mod *(DFFMA also requires **Open Animation Replacer - Detection Plugin**)*
- Enable target mods before running the FOMOD, and load this add-on **after** any patched animation mods in MO2/Vortex so `user.json` and `_conditions.txt` win file order.

## Covered Mods (13)
- **Modesty:** Dynamic Feminine Female Modesty Animations (PC & NPC), EVG Conditional Idles (Modesty), EVG Conditionals Extended (Modesty)
- **Armor / Dresses / Heels / Sitting / Weather (OAR):** CATA, Modern Female Sitting Overhaul (MFSAO), Walk With Elegance, Regnante Animations — Dress Variants, EVG Conditional Idles (Cold), Dynamic Female Weather Idles (DFWI), Take a Seat
- **Legacy DAR High-Heels:** Conditional HH Walk, Conditional HH Sitting, Conditional HH Idles
- **Configurable High-Heel Height Threshold (Conditional FOMOD Page):** When any high-heel pack is selected, choose between **Medium & Tall (`7+ cm`, Recommended)**, **Tall / Stilettos Only (`11+ cm`)**, or **All High Heels (`4+ cm`, any height)** via `FP_HeelHeightFaction` / `FP_FootwearFaction`.
- **Facial Expressions (Optional ESL):** Conditional Expressions (`TT_FashionPolice_CondiExp_Patch.esp`)

See **[INTEGRATED_MODS.md](INTEGRATED_MODS.md)** for exact trigger rules and replaced patches.

## Note for Mod Authors
These patches are MIT-licensed and exist purely to make installation easier for end users. If you are the author of any animation or expression mod covered here and would like to add native Fashion Police faction/keyword support directly to your own mod, **feel free to take any of these configs as-is or adapt them however you like** (or reach out to me if you'd like help integrating). Once you integrate Fashion Police natively, let me know and I will gladly remove your mod from this patch pack so you retain 100% ownership and control over your configs.

## Building & Releasing
- **Validate all OAR/DAR patches & FOMOD XML:**
  `python Addons/AnimationIntegration/scripts/build_patches.py --validate-only`
- **Package FOMOD Archive:**
  `powershell -NoProfile -ExecutionPolicy Bypass -File Addons/AnimationIntegration/scripts/package_fomod.ps1`
- **GitHub Release:** Push a tag matching `animations-v*` (e.g. `animations-v1.0.0`) to trigger `.github/workflows/release-animations.yml`.

## License
MIT License (see [LICENSE](LICENSE)).
