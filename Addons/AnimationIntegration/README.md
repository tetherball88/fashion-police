# Fashion Police — Animation Integration

Make popular Skyrim animation and facial-expression mods react to **what characters are actually wearing** — automatically, on every vanilla and modded outfit, with no manual patches or keyword lists.

- **No animation files included:** Non-destructive condition overrides only (`user.json` for OAR, `_conditions.txt` for legacy DAR, and one optional ESL for Conditional Expressions).
- **No extra SKSE DLLs required:** Runs directly on Fashion Police's built-in factions and keywords, so it works on SE, AE, and VR and won't break when OAR updates.
- **Auto-detecting FOMOD installer:** Automatically picks the options matching the mods in your load order (including whether you use *Fashion Police - Survival Integration*).

---

## Requirements & Install Order

1. **Fashion Police** (`FashionPolice.dll` + `TT_FashionPolice.esp`)
2. **Open Animation Replacer (OAR)**
3. Any of the supported animation / expression mods below *(note: DFFMA also requires **Open Animation Replacer - Detection Plugin**)*

**Important:** Enable your animation/expression mods (and *Fashion Police - Survival Integration*, if you use it) **before** installing this FOMOD so auto-detection sees them, then load **Fashion Police — Animation Integration AFTER** those animation mods in MO2/Vortex so our override files win.

---

## What You Can Safely Disable or Skip

Because Fashion Police detects nudity, dresses/skirts, armor bulk, warmth, headwear, and high heels directly from each outfit's 3D model, you **no longer need** these helper plugins/patches for the mods below:

| Old Requirement / Patch | Replaced By Fashion Police For |
| :--- | :--- |
| **Advanced Nudity Detection (A.N.D.)** & `Modesty_Keyword.esp` | Dynamic Feminine Female Modesty Animations (DFFMA) |
| **`ArmorFrameWork.esm`** & its keyword patches | Walk With Elegance |
| **`HighHeelsCondition.esp`** & KID `HighHeel` configs | Modern Female Sitting Overhaul (MFSAO) |
| **`CondHHW.esp`** & `ConditionalHHWalk_KID.ini` | Conditional HH Walk, Sitting, and Idles |
| **Hardcoded dress mod / keyword lists** | Regnante Animations — Dress Variants |

*(Only disable a helper mod if no other mod in your load order still depends on it.)*

---

## Supported Mods (What Changes & What Is Replaced)

### 1. Modesty & Exposure Animations

#### Dynamic Feminine Female Modesty Animations (DFFMA)
- **What it overrides:** All Player (`KP_nudePC`) and NPC (`KP_nudeNPC`) submods across Modular, Simple, and GS Hovering Magic.
- **What it replaces:** **A.N.D.**, `Modesty_Keyword.esp`, and raw armor-slot checks.
- **What stays untouched:** All DFFMA presets, line-of-sight detection (*OAR Detection Plugin*), weapon/shield/sneak rules, `NoModesty` opt-outs, and animation variants.
- **FOMOD Presets:**
  - **Standard *(Recommended)*:** Covers up top, bottom, or both when naked, wearing very revealing or see-through outfits, or showing bra/panties.
  - **Strict:** More conservative — also covers up in skimpy outfits, revealing cutouts, and lightly sheer clothing.
  - **Explicit Only:** Only covers up when fully naked or when bare nipples or genitals are exposed (bikinis and sheer outfits won't trigger cover-ups).

#### EVG Conditional Idles — Modesty
- **What it overrides:** Player and NPC Male/Female Modesty idles.
- **What it replaces:** The vanilla *"is the body slot empty?"* check (`ArmorCuirass` / `ClothingBody`), which breaks on skimpy Slot-32 modded outfits.
- **What stays untouched:** All EVG MCM toggles and player-home privacy exemptions.
- **FOMOD Presets:** **Standard** (naked or explicitly exposed) or **Strict** (also skimpy, sheer, or visible underwear).

#### EVG Conditionals Extended — Modesty
- **What it overrides:** All 24 Male/Female Player/NPC modesty submods.
- **What it replaces:** The vanilla body-slot empty check across every modesty submod.
- **FOMOD Presets:** **Standard** or **Strict**.

---

### 2. Armor Style, Dresses, Heels & Sitting (OAR)

#### Conditional Armor Type Animations (CATA)
- **What it overrides:** `Heavy Armor`, `Light Armor`, `No armor`, and `No armor Mage`.
- **What it replaces:** Slot-32 `ArmorHeavy`, `ArmorLight`, and `ClothingBody` keyword checks.
- **What changes in-game:** Characters move according to how their outfit **actually looks in 3D**. Skimpy "heavy armor" bikinis won't stomp around like full steel plate, bulky winter coats and real plate armor will, and robes/dresses automatically trigger unarmored/mage stances.

#### Modern Female Sitting Overhaul (MFSAO)
- **What it overrides:** All 32 chair, bench, barstool, throne, and stool sitting submods.
- **What it replaces:** `HighHeelsCondition.esp`, KID `HighHeel` keywords, and `ArmorHeavy` / `ArmorLight` tag checks.
- **What changes in-game:** Every high heel and bulky/fitted outfit is recognized automatically without keyword patching.

#### Walk With Elegance (OAR)
- **What it overrides:** `Heels`, `LDress` (All/F/M), `HeavyArmor` (All/F/M), and `LightArmor` (All/F/M).
- **What it replaces:** `ArmorFrameWork.esm` keyword requirements.
- **What stays untouched:** Fantasy race folders (`Claws`, `Cyborg`, `Fins`, `Fly`, `Hooves`).

#### Regnante Animations — Dress Variants
- **What it overrides:** `1 Dress Movement All`.
- **What it replaces:** The 37-entry hardcoded list of specific dress mods and keywords.
- **What changes in-game:** Dress movement animations play automatically on **every** skirt, dress, gown, and robe in Skyrim (vanilla and modded).

#### Take a Seat (OAR)
- **What it overrides:** Cross-legged ground/ledge sitting animations (`Sitting Animation 1–7`).
- **What it adds:** A clipping guard that skips cross-legged sits when wearing a skirt/dress or bulky plate armor so cloth and armor don't clip through the legs.
- **What stays untouched:** Greybeard meditation (`Sitting Animation 8`).

---

### 3. Cold & Weather Idles (Auto-Adapts to Survival Integration)

Both mods below automatically detect whether you have **Fashion Police — Survival Integration** installed (across SE/AE Core SKSE Bridge, Frostfall, Hypothermia Plus, Frostbite, and Skyrim VR SunHelm; if using an older pre-marker standalone install without `FashionPoliceSurvivalBridge.dll`, simply select *Survival Integration Mode* in the FOMOD) so your animations never contradict your survival mod:

- **Without Survival Integration (`Fashion Police Warmth`):** Uses Fashion Police clothing warmth directly in snow and ignores unpatched survival-mod warmth tags so broken vanilla keywords can't contradict Fashion Police.
- **With Survival Integration (`Survival Integration Mode`):** Defers shivering to your survival mod (which already gets its clothing warmth from Fashion Police, plus campfires, hot soups, torches, and freezing water) and falls back to Fashion Police warmth in snow when no survival mod is active.

#### EVG Conditional Idles — Cold Shivering
- **What it overrides:** `Player Cold` and `NPC Cold`.
- **What changes in-game:** Characters in warm winter outfits stop shivering in the snow, while lightly dressed characters still shiver.

#### Dynamic Female Weather Idles (DFWI)
- **What it overrides:** `Rain Idle`, `Ash Idle`, and all 4 `Snow Idle` variants (plain, torch, lantern, Dwemer lantern).
- **What it replaces:** Legacy Head-slot `ArmorHeavy` / `ArmorLight` checks on `Ash Idle` (which falsely blocked circlets and hairpins), plus unpatched SunHelm warmth checks when using *Fashion Police Warmth* mode.
- **What changes in-game:**
  - **Rain & Ash:** Wearing a real hood or helmet stops characters from shielding their face (circlets don't block it; face masks still count in Ash).
  - **Snow:** Warm winter outfits stop snow shivering (or follow SunHelm when using *Survival Integration Mode*).

---

### 4. Legacy DAR High-Heel Packs

#### Conditional HH Walk *(Standard Ver A/B & Ver Mixed)*, Conditional HH Sitting, & Conditional HH Idles *(Ver 1 / Ver 2 / Ver 3)*
- **What they override:** Every `_conditions.txt` file in the installed variant.
- **What they replace:** `CondHHW.esp` and `ConditionalHHWalk_KID.ini`.
- **What changes in-game:** High-heel walks, sits, and idles trigger automatically on any high-heel footwear Fashion Police detects. You can safely disable `CondHHW.esp` and its KID file.

---

### 5. Facial Expressions (Optional ESL)

#### Conditional Expressions (`TT_FashionPolice_CondiExp_Patch.esp`)
- **What it overrides:** Only the single `CondiExp_Effects` ability record (zero script edits, ESL-flagged — uses no ESP slot).
- **What it replaces:** The vanilla body-slot check on the **"No Clothes"** blushing expression, and adds a warmth check to the **Cold** expression.
- **What changes in-game:** Characters blush when actually naked or explicitly exposed (including skimpy Slot-32 outfits) and stop looking cold when wearing warm winter clothes.

---

## How to Verify It's Working In-Game

1. Press **`Shift + O`** to open Open Animation Replacer.
2. Expand any patched mod — every patched submod should show a **`[User]`** tag in front of its name (this confirms our `user.json` won file order and completely replaced the old conditions).
3. Expand a `[User]` submod's **Conditions** to see `TT_FashionPolice.esp` turning green/red live as you swap outfits.
4. For legacy DAR high-heel packs, expand **`Legacy`** at the bottom of `Shift + O` and confirm they reference `TT_FashionPolice.esp` instead of `CondHHW.esp`.

*If `[User]` is missing on a mod, drag **Fashion Police — Animation Integration** below that animation mod in MO2/Vortex.*

---

## Note for Mod Authors
These patches are MIT-licensed and exist purely to make installation easier for end users. If you are the author of any animation or expression mod covered here and would like to add native Fashion Police faction/keyword support directly to your own mod, **feel free to take any of these configs as-is or adapt them however you like** (or reach out to me if you'd like any help integrating). Once you integrate Fashion Police natively, let me know and I will gladly remove your mod from this patch pack so you retain 100% ownership and control over your configs.

---

## For Developers (Validation & Packaging)
- **Validate all OAR/DAR patches & FOMOD XML:**
  `python Addons/AnimationIntegration/scripts/build_patches.py --validate-only`
- **Package FOMOD Archive:**
  `powershell -NoProfile -ExecutionPolicy Bypass -File Addons/AnimationIntegration/scripts/package_fomod.ps1`
- **Release Workflow:** Pushing a tag matching `animations-v*` (e.g. `animations-v1.0.0`) runs `.github/workflows/release-animations.yml`.

## License
MIT License (see [LICENSE](LICENSE)).
