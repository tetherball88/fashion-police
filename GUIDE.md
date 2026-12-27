# Fashion Police — User & Modder Handbook

This guide explains **how Fashion Police represents outfits**, **why it uses 50 actor factions alongside 18 armor keywords**, **how to read the different number scales without pitfalls**, and **how to build reliable conditions** in Creation Kit / xEdit, Open Animation Replacer (OAR), SkyrimNet, Papyrus, and C++.

For the raw FormID and EditorID lookup tables, see **[KEYWORDS.md](KEYWORDS.md)**. For the main project overview and official plug-and-play addons, see **[README.md](README.md)**, **[Survival Integration](Addons/SurvivalIntegration/README.md)** ([Nexus Guide](https://www.nexusmods.com/skyrimspecialedition/articles/12725)), and **[Animation Integration](Addons/AnimationIntegration/README.md)** ([Nexus Guide](https://www.nexusmods.com/skyrimspecialedition/articles/12724) • [INTEGRATED_MODS.md](Addons/AnimationIntegration/INTEGRATED_MODS.md)).

---

## 1. Big Picture: Why Factions, Keywords, AND an API?

In Skyrim, modded outfits break traditional `ClothingBody` / `ArmorCuirass` keyword checks and biped slot checks: a Slot 32 item might be full plate armor, a sheer lace nightgown, or a leather harness; a Slot 52 bra might be worn alone or completely hidden underneath an opaque tunic.

Fashion Police raycasts the actual 3D `.nif` meshes and `.dds` textures worn by each actor against their own 3D body anatomy (CBBE 3BA, BHUNP, UBE, HIMBO, Vanilla) and publishes the result through **three complementary channels**:

| Channel | Where It Lives | What It Describes | Best Used For |
| :--- | :--- | :--- | :--- |
| **50 Native Actor Factions** (`FP_*Faction`) | Per-NPC instance (`ExtraFactionChanges`, `HiddenFromPC`) | **The combined, layered outfit currently visible on *this specific NPC*** (modesty, bare skin, see-through cloth, silhouette tightness, footwear, heel height, skirt/dress enclosure, warmth). | **Creation Kit / xEdit conditions** (Dialogue, Quests, Packages, Perks), **OAR** animation conditions, **SkyrimNet** prompts, **More Informative Console**. Zero script polling and `~10 ns` native engine evaluation. |
| **18 Native Armor Keywords** (`FP_Part_*`, `FP_Mat_*`, `FP_Fit_*`, `FP_Trim_*`, `FP_Cut_*`) | Shared base `TESObjectARMO` record in memory | **What a single armor piece *is* by itself** (e.g., `FP_Part_Torso` + `FP_Mat_Hard` + `FP_Fit_Bulky`, or `FP_Part_FullBody` + `FP_Cut_Skirt`), independent of who wears it or what is layered over it. | Inventory filters, `Armor.HasKeyword()`, `Actor.WornHasKeyword()`, loot/crafting rules, inspecting individual items in More Informative Console. |
| **Papyrus & C++ API** ([`FashionPolice.psc`](Scripts/Source/FashionPolice.psc), [`FashionPoliceAPI.h`](SKSE_Source/include/FashionPoliceAPI.h)) | SKSE native functions & `RequestPluginAPI(3 / 4)` | Exact floating-point zone metrics (`0.0..1.0`), 9-state `ZoneState`, occluded-item visibility (`IsArmorVisible`), stateless armor warmth previews (`IFashionPoliceInterfaceV2::PreviewArmorWarmth`), and post-debounce main-thread C++ change callbacks. | Event-driven SKSE plugins (such as `BodyLanguage` and [Survival Integration](Addons/SurvivalIntegration/README.md)), scripted quest logic, MCM displays, and checking whether a specific equipped `Armor` form is visible on the outside. |

### Why Per-Actor Factions Instead of Spells, Keywords on Actors, or StorageUtil?
1. **Base `TESObjectARMO` forms are global:** Every Whiterun guard shares the same `ArmorGuardCuirass` record, and an armor keyword cannot represent *"wearing nothing"* or *"bra is hidden under a robe on NPC A, but worn uncovered on NPC B"*.
2. **No cloak spells or active magic effects:** Magic effects clutter SkyUI active-effect HUDs, interfere with stealth/combat detection, and add continuous VM/polling overhead.
3. **Factions carry native integer ranks (`0..100` or `0..4`) per actor:** Creation Engine condition functions (`GetInFaction`, `GetFactionRank`) read an actor's faction rank natively in C++ with zero Papyrus load.

---

## 2. Navigating the 50 Factions Without Getting Overwhelmed

You are **never** expected to check 50 factions at once. They are organized as a **3-level zoom hierarchy** — start at Level 1 and only zoom in when your mod cares about a specific body part:

```
Level 1: 9 Headline Summary Factions  ──►  90% of mods only need 1–3 of these
  │  (Modesty, SkinExposure, ContourFidelity, OutfitMaterial, Footwear, HeelHeight, VisibleUnderwear, Warmth, Skirt)
  ▼
Level 2: Intimate Zones & Clothing Fit ──►  Zoom in when social context or overall/regional silhouette matters
  │  (Cleavage, Breasts, Nipples, Genitals, Buttocks — Exposed & Transparent; OutfitFit + 6 regional Fit factions)
  ▼
Level 3: Full 16-Zone Body Map        ──►  Surgical detail for weather, injuries, tattoos, dirt, or animations
     (Neck, UpperChest, Midriff, BackUpper, BackLower, Shoulders, UpperArms, Forearms, Hands, Thighs, Calves, Feet)
```

### Why Are `Exposed` and `Transparent` Separate Factions?
A zone covered by black lace or sheer chiffon behaves very differently depending on what your mod does:
- **Physically bare (`FP_Exposed<Zone>Faction`):** Nothing covers the skin. Rain, blood, dirt, sun, and cold wind hit bare skin directly.
- **Covered by see-through cloth (`FP_Transparent<Zone>Faction`):** Fabric physically covers the zone, **and** no opaque undergarment blocks the view underneath, so skin is visible *through* the fabric.
- **Combined visual exposure (`FP_SkinExposureFaction` & `FP_ModestyFaction`):** Automatically combine both bare skin and see-through visibility.

---

## 3. Understanding the Number Scales (Discrete Tiers vs. `0..100` Percentages)

Not every faction uses a `0..100` scale. Fashion Police uses **three types of ranks**, plus **faction removal** when a state is inactive:

### 3.1 Discrete Category Factions (`0, 1, 2, 3, 4`)
These represent distinct qualitative classifications (use `==`, `<=`, or `>=` against specific tier integers):

| Faction | Active Ranks | When Absent (`GetInFaction == 0`) |
| :--- | :--- | :--- |
| **`FP_ModestyFaction`** | `0` = Naked<br>`1` = Explicit<br>`2` = Skimpy<br>`3` = SemiCovered<br>`4` = Covered | **Only** when the actor is ineligible or excluded (child, creature, mannequin, werewolf/vampire lord, or listed in `ExcludedNPCs`). Always present on evaluated adult humanoids. |
| **`FP_OutfitFitFaction`** & **`FP_Fit<Area>Faction`** | `0` = Tight<br>`1` = Fitted<br>`2` = Loose<br>`3` = Bulky | Actor is naked (`FP_OutfitFitFaction`), or that specific body area is `< 15%` covered (`FP_FitBreastsFaction`, `FP_FitLegsFaction`, etc.). |
| **`FP_OutfitMaterialFaction`** | `0` = Soft *(cloth/leather/fur)*<br>`1` = Hard *(metal/bone/chitin/glass)*<br>`2` = Mixed *(`>= 25%` Hard & `>= 25%` Soft)*<br>`3` = Transparent *(`>= 35%` sheer)* | Actor is naked or has negligible body coverage. |
| **`FP_FootwearFaction`** | `0` = Barefoot<br>`1` = Flat *(shoes/boots/sandals)*<br>`2` = High Heels *(check `FP_HeelHeightFaction` for exact height in cm)* | Absent only on ineligible/excluded actors. |
| **`FP_VisibleUnderwearFaction`** | `1` = Top / Bra visible<br>`2` = Bottom / Panties visible<br>`3` = Both Top & Bottom visible | **Absent** whenever the actor has no exposed bra/panties on the outside (either fully dressed over their underwear, or completely naked). |

### 3.2 Binary Flag Factions (`1`)
| Faction | Active Rank | When Absent (`GetInFaction == 0`) |
| :--- | :---: | :--- |
| **`FP_ExposedNipplesFaction`** | `1` *(at least one nipple apex has no cloth)* | Both nipple apexes are covered (whether by opaque cloth or sheer fabric — check `FP_TransparentNipplesFaction` for sheer coverage). |
| **`FP_SkirtFaction`** | `1` *(wearing a visible skirt, dress, or robe enclosing the inter-leg midline)* | Not wearing a skirt/dress/robe (trousers, shorts, naked, or rear-only cloaks/capes). |

### 3.3 Continuous Percentage & Metric Factions (`0..100`, `5..100`, or `cm`)
These represent rounded percentages or physical measurements where higher = stronger effect:

| Faction Group | Active Range | When Absent (`GetInFaction == 0`) |
| :--- | :---: | :--- |
| **`FP_SkinExposureFaction`** | `0..100` | Ineligible/excluded actor only. (`0` = head-to-toe opaque coverage; `100` = completely bare below the head.) |
| **`FP_ContourFidelityFaction`** | `0..100` | Ineligible/excluded actor only. (`0` = bulky armor hiding body shape; `100` = bare skin or painted-on bodysuit.) |
| **`FP_WarmthFaction`** | `0..100` | Ineligible/excluded actor only. (`0` = naked in wind; `100` = arctic winter insulation.) |
| **`FP_HeelHeightFaction`** | `1..30` *(cm)* | Actor is barefoot or wearing flat footwear (`FP_FootwearFaction < 2`). Rank is the rounded effective heel elevation in **centimeters** (`~4–5` = low/block heels, `6–8` = medium heeled boots, `9–12` = tall heels/stilettos, `13+` = extreme platforms/stilettos). |
| **`FP_Exposed<Zone>Faction`** *(13 standard zones)* | `5..100` | Zone is **`< 5%` bare** (`>= 95%` covered by cloth/armor). Removed so More Informative Console stays clean. |
| **`FP_ExposedBreasts` / `Genitals` / `Buttocks`** | `1..100` | Covered (`< 5%` bare) **and** modesty apex is covered. *(For `Genitals`, absent whenever panties/bikini/skirt cover the genital apex; active `1..100` only when the apex itself is uncovered, e.g., `5–20` for a narrow slit up to `100` for bare groin.)* |
| **`FP_Transparent<Zone>Faction`** *(incl. `Nipples` & `Genitals`)* | `5..100` *(`1..100` on `Genitals`)* | Zone is bare, covered by opaque material (`>= 85%` opacity), or `< 5%` see-through. |

---

## 4. CRITICAL Skyrim Condition Rule: The `-1` Rank Trap

In Skyrim's Creation Engine (Creation Kit, xEdit, and OAR), **`GetFactionRank` returns `-1` when an actor is NOT in that faction**.

This creates a classic Skyrim condition bug whenever you use `<` or `<=`:

- **SAFE without `GetInFaction`:**
  - `GetFactionRank(FP_ExposedCleavageFaction) >= 40` → Safe (`-1 >= 40` is `false`).
  - `GetFactionRank(FP_OutfitFitFaction) == 0` → Safe (`-1 == 0` is `false`).
- **UNSAFE without `GetInFaction` (or `>= 0`):**
  - `GetFactionRank(FP_ModestyFaction) <= 1` → **BUG!** On a wolf, child, mannequin, or werewolf, `GetFactionRank` is `-1`, and `-1 <= 1` evaluates to **`true`**!
  - `GetFactionRank(FP_OutfitFitFaction) <= 1` *(intending "Tight or Fitted")* → **BUG!** On a naked actor, `FP_OutfitFitFaction` is removed (`-1`), so `-1 <= 1` evaluates to **`true`**!

> **Always guard `<` or `<=` faction checks:**
> - Gate the actor once with **`GetInFaction(FP_ModestyFaction) == 1`** (guarantees the actor is an evaluated adult humanoid), **AND**
> - For removable factions (`FP_OutfitFitFaction`, `FP_OutfitMaterialFaction`, `FP_HeelHeightFaction`, `FP_Exposed*`, `FP_Transparent*`), either check **`GetInFaction(<Faction>) == 1`** first or bound below with **`GetFactionRank(<Faction>) >= 0`**.

---

## 5. How the Stats Interact & What the Ranges Look Like In-Game

### 5.1 Total Skin (`FP_SkinExposureFaction`) vs. Social Modesty (`FP_ModestyFaction`)
`FP_SkinExposureFaction` weights every zone by its **true 3D body surface area** below the head:
- **Legs (`Thighs` + `Calves` + `Feet`)** account for **~30–34%** of body area.
- **Trunk (`Midriff` + `Upper/Lower Back` + `UpperChest`)** accounts for **~27–29%**.
- **Chest & Pelvis (`Breasts` + `Buttocks` + `Groin` + `Cleavage`)** account for **~20–23%**.
- **Arms, Shoulders & Hands** account for **~17–18%**, and **Neck** **~2–3%**.

Because legs and arms carry half the body's surface area, **high `SkinExposure` does not automatically mean unmodest, and low `SkinExposure` does not automatically mean modest**:
- A blacksmith or farmer wearing a sleeveless tunic, rolled breeches, and sandals has **`SkinExposure ≈ 25–35`**, yet **`Modesty = 4 (Covered)`** (zero intimate zones exposed).
- An assassin wearing full sleeves, gauntlets, thigh-high boots, and a leather suit with an open-chest/pelvic cutout can have **`SkinExposure ≈ 15–25`**, yet **`Modesty = 1 (Explicit)`** or **`2 (Skimpy)`**.

**Rule:** Never use `FP_SkinExposureFaction` alone as a "skimpy outfit detector" — use **`FP_ModestyFaction`** (or specific intimate zone factions) for social reactions, and use `FP_SkinExposureFaction` for total exposed skin area.

### 5.2 What Each `FP_ModestyFaction` Tier Means Visually
- **`0` (`Naked`):** No clothing covering any torso or pelvic zone. *(An actor wearing only boots, gauntlets, a helmet, or a cape with a bare torso and bare pelvis is still `0 = Naked`.)*
- **`1` (`Explicit`):** Clothed, **but** nipple apexes are bare (`FP_ExposedNipplesFaction = 1`), genital apexes are bare (`FP_ExposedGenitalsFaction` active), or both `Breasts >= 72%` and `Groin >= 65%` are visible (topless outfits, pasty-less harnesses, open-crotch outfits).
- **`2` (`Skimpy`):** Nipple and genital apexes are covered, **but**:
  - Underwear/bikini top or bottom is worn visibly as outerwear (`FP_VisibleUnderwearFaction >= 1`),
  - Nipples or genitals are visible through sheer fabric (`FP_TransparentNipplesFaction` / `FP_TransparentGenitalsFaction`),
  - `Breasts` or `Groin` visibility is `>= 45%` (micro-cups, heavy sideboob/underboob), or
  - `Buttocks` visibility is `>= 35%` (thong, cheeky bikini, micro-skirt exposing glutes).
- **`3` (`SemiCovered`):** Intimate core is covered, **but** the outfit shows substantial casual or flirty skin: crop tops / bare backs / short skirts / high leg slits (`Midriff`, `Back`, or `Thighs >= 35%`), moderate breast/glute cutouts (`20–44%`), or a deep sternum plunge (`Cleavage >= 85%`).
- **`4` (`Covered`):** Standard everyday clothing and armor (`Breasts`, `Groin`, `Buttocks < 20%`; `Midriff`, `Back`, `Thighs < 35%`; `Cleavage < 85%`). Short sleeves, bare hands/forearms, bare calves, and ordinary V-necks or tavern bodices still qualify as `Covered`.

> **Male vs. Female Actors:** Male characters are evaluated on a dedicated **14-zone body grid** where the entire front chest is measured under `UpperChest` (`Breasts`, `Cleavage`, and `Nipples` factions remain inactive/absent, and `FP_FitBreastsFaction` is not applied). Because a bare male chest is not treated as topless nudity:
> - **`1` (`Explicit`)** triggers on bare genitals (`FP_ExposedGenitalsFaction`),
> - **`2` (`Skimpy`)** triggers on visible underwear bottoms (`FP_VisibleUnderwearFaction == 2`), sheer/revealing groin (`>= 45%` or sheer genital apex), or exposed buttocks (`>= 35%`),
> - **`3` (`SemiCovered`)** includes shirtless men wearing pants/kilts (`UpperChest`, `Midriff`, `Back`, or `Thighs >= 35%`), and
> - **`4` (`Covered`)** covers standard clothing and armor.
> Male overall fit and material classifiers also rebalance chest weights automatically.

### 5.3 Visual Calibration Guide for `0..100` Zone Factions

#### Front Chest: 4 Distinct Regions (`UpperChest`, `Cleavage`, `Breasts`, `Nipples`)
Fashion Police separates the chest into four zones so an open collar or tavern neckline is never misread as exposed breasts:
- **`UpperChest` (Collarbone & Upper Pecs):**
  - `10–25`: Open shirt collar or crew/V-neck.
  - `30–55`: Wide scoop neck, boat neck, or tavern bodice.
  - `60–90`: Strapless corset, tube top, or off-shoulder dress (collarbone completely bare while breasts stay covered).
- **`Cleavage` (Narrow Sternum Valley *Between* the Breasts):**
  - `10–30`: Slight V-neck or top button undone.
  - `35–65`: Classic corseted tavern dress or low-cut neckline.
  - `70–100`: Deep plunging V-cut or keyhole chest window reaching the lower sternum (even when left/right breast cups are opaque).
- **`Breasts` (Left & Right Breast Mounds):**
  - `5–20`: Upper breast swell above a low cup, or slight inner/outer curve.
  - `25–44`: Pronounced sideboob, underboob, or low demi-cup (`SemiCovered`).
  - `45–70`: Bikini triangles, half-cups, or narrow sling (`Skimpy`).
  - `75–100`: Micro-pasties or topless (`Explicit` / `Naked`). *(Asymmetric single-breast outfits automatically report the more exposed side.)*
- **`Nipples`:** `FP_ExposedNipplesFaction = 1` if bare; `FP_TransparentNipplesFaction = 5..100` if covered by sheer fabric (`10–25` faint outline through thin lining, `30–60` clearly visible through sheer silk/lace, `65–100` open mesh/fishnet).

#### Midsection, Pelvis & Legs (`Midriff`, `Buttocks`, `Genitals`, `Thighs`, `Calves`)
- **`Midriff` (Stomach, Waist & Flanks):** `10–25` low-rise waist gap • `30–55` crop top or side-waist cutouts • `60–100` completely bare stomach and waist.
- **`Buttocks` (Glutes & Lower Crease):** `5–24` booty shorts / ultra-short skirt showing lower gluteal fold • `25–50` cheeky bikini / high-hip cut • `55–85` thong or loincloth strap • `90–100` bare rear.
- **`Genitals` (Groin Apex):** Absent whenever any opaque brief, bikini bottom, loincloth flap, or closed skirt covers the apex. Active `1–25` on narrow crotchless slits, `30–65` on open-front harnesses, `70–100` on bare groin.
- **`Thighs`:** `10–30` knee-length skirt or garter gap above thigh-high stockings • `35–65` mini-skirt, shorts, or high side-slit gown *(asymmetric leg slits report the slit leg)* • `70–100` bare hips-to-knees.
- **`Calves`:** `15–45` mid-calf boots or cropped breeches • `50–100` ankle shoes, sandals, or barefoot without long pants/robe.

#### Transparency (`FP_Transparent<Zone>Faction` = `5..100`)
Measures **`(1 - clothOpacity) * 100`** over the covered part of a zone when **no opaque layer lies underneath**:
- `5–20`: Dense semi-opaque weave or small lace trim.
- `25–50`: Translucent chiffon, silk, nylon hosiery, or patterned lace.
- `55–80`: Fine sheer mesh, wet-look gauze, or wide lacework.
- `85–100`: Open fishnet or gossamer veil.
- *Automatic layering:* Putting opaque panties *under* a sheer gown keeps `FP_TransparentThighsFaction` high while removing `FP_TransparentGenitalsFaction` and `FP_TransparentButtocksFaction`.

### 5.4 Silhouette (`FP_ContourFidelityFaction` + `FP_OutfitFitFaction`)
Separates **"can I see bare skin?"** from **"can I see the shape of their body?"**:
- **`0–22` Contour (`3 = Bulky` Fit):** Heavy plate cuirasses, dwarven/orcish armor, thick mammoth-fur coats — silhouette is hidden.
- **`23–48` Contour (`2 = Loose` Fit):** Mage robes, monk habits, flared skirts, billowy shirts — fabric bridges across body valleys and drapes loosely.
- **`49–72` Contour (`1 = Fitted` Fit):** Tailored shirts, trousers, corsets, light leather armor — follows body proportions naturally with normal cloth ease.
- **`73–100` Contour (`0 = Tight` Fit, or `Naked`/`Skimpy`):** Either bare skin **or** a painted-on spandex/latex/stocking second-skin layer (`SkinExposure` tells you which one it is!).
- *Regional Fit (`FP_FitBreasts`, `FP_FitMidriff`, `FP_FitButtocks`, `FP_FitLegs`):* Lets you detect mixed silhouettes such as a `Tight (0)` corset bodice paired with a `Loose (2)` flowing skirt (`FP_OutfitFitFaction` may be `Loose` or `Fitted`, while `FP_FitBreastsFaction == 0` and `FP_FitLegsFaction == 2`). Cloak geometry is excluded from body-fit standoff so wearing a cape over a tight outfit does not turn body fit into `Loose`.

### 5.5 Cold Protection (`FP_WarmthFaction` = `0..100`)
Models **ISO 9920 parallel heat loss** across all 16 body zones + `Head` in Skyrim winter wind (`~4.5 m/s`), including `1.6x` barefoot conduction into frozen ground, dead-air loft, soft padding beneath metal plate, 3D cloak wrap width & hem length, and fur trim vs. heavy pelts:
- **`0–15` (Freezing):** Naked, bikinis, harnesses, or sheer lingerie (porous mesh blocks virtually no wind).
- **`16–35` (Warm Weather / Indoors):** Sleeveless clothes, shorts/mini-skirts, bare legs, or barefoot outfits. *(Because heat escapes in parallel, throwing a heavy fur cloak over bare legs and bare feet still leaves warmth in the `25–40` range rather than cheating to `90`.)*
- **`36–55` (Mild / Unlined Metal):** Light shirt + trousers without outerwear, or unlined metal armor without soft under-padding (`Hard` metal conducts cold).
- **`56–75` (Standard Travel):** Full long-sleeved cloth/leather + trousers + boots (+ gloves or padded armor).
- **`76–100` (Winter / Survival Ready):** Full head-to-boot layered insulation with hood/helmet, boots, gloves, fur trim or heavy fur pelt, and a wrapping cloak.

### 5.6 Asymmetric Outfits (One-Breast Cutouts, Single-Leg Slits, Single-Arm Sleeves)
Fashion Police evaluates left and right halves independently on **`Breasts`**, **`Buttocks`**, and **`Thighs`**:
- **Zone Factions & Modesty Take the More Exposed Side (Not Diluted by Half):** Whenever left and right coverage or opacity differ by `> 15%`, `geometricCoverage` and `materialOpacity` resolve to the **more exposed / more sheer side**, and nipple apexes trigger if *either* nipple is bare or sheer.
  - *Example (1 breast 100% bare, 1 breast 100% covered):* `FP_ExposedBreastsFaction = 100` *(not `50`)*, `FP_ExposedNipplesFaction = 1`, and `FP_ModestyFaction = 1 (Explicit)`.
  - *Example (1 breast 75% sheer mesh, 1 breast opaque):* `FP_TransparentBreastsFaction = 75` and `FP_TransparentNipplesFaction = 75`.
  - *Example (asymmetrical gown with one bare thigh slit or one-cheek cutout):* `FP_ExposedThighsFaction` / `FP_ExposedButtocksFaction` reports the exposed side's percentage rather than averaging it down by 50%.
- **Total Body Area & Non-Intimate Limbs Stay Physical:** `FP_SkinExposureFaction` (`overallSkinExposure`) and `FP_WarmthFaction` still count only the true physical surface area actually open to the air (1 bare breast adds half the chest area of 2 bare breasts), and non-modesty limb zones (`UpperArms`, `Forearms`, `Hands`, `Calves`, `Feet`, `Shoulders`) average across left + right combined (so one bare sleeve + one armored sleeve reports `~50`).

---

## 6. How to Use Everything Across Modding Tools

### 6.1 Inspecting Any NPC Live In-Game & Exporting Diagnostics
1. **Built-In Console Commands:**
   - **`fashionpolice status`** — Prints live Fashion Police runtime status plus a one-line coverage summary (`modesty`, `skinExp`, `contour`, `warmth`, `fit`, `mat`, `footwear`, `heel`) for the console-selected NPC (or crosshair target / player if none selected).
   - **`fashionpolice debug [note]`** *(short alias: **`fpdebug [note]`**)* — Bundles logs, non-secret configs, active load order, effective INI settings, and a full per-zone diagnostic snapshot of the selected NPC (click an NPC first to target them) into `Documents\My Games\Skyrim Special Edition\SKSE\FashionPolice_Debug\FashionPolice_Debug_<timestamp>.zip` (or the VR equivalent) and copies the ZIP path straight to your clipboard for bug reports.
   - **`fashionpolice help`** — Lists all available subcommands.
2. **More Informative Console (MIC):** Click any NPC in the console (`~`) and expand **Factions** to see all active `FP_*Faction` ranks on that actor, or click an equipped armor piece and expand **Keywords** to see its `FP_Part_*` / `FP_Mat_*` / `FP_Fit_*` / `FP_Trim_*` / `FP_Cut_*` tags. *(Inactive zone factions `< 5%` are removed automatically so MIC only shows what is actually exposed, transparent, or fitted.)*
3. **Vanilla Console:** `help FP_ModestyFaction 4` to see the runtime FormID (`FE xxx800`), then click an NPC and run `GetInFaction <FormID>` / `GetFactionRank <FormID>`.

### 6.2 Creation Kit / xEdit Conditions (Dialogue, Quests, Packages)
Always place `GetInFaction(FP_ModestyFaction) == 1` first so creatures, children, mannequins, and beast forms are excluded before checking ranks:

- **Guard / NPC reacts to public nudity or exposed nipples/genitals:**
  1. `Subject.GetInFaction(FP_ModestyFaction) == 1` `AND`
  2. `Subject.GetFactionRank(FP_ModestyFaction) <= 1` `AND`
- **NPC comments on a daring low-cut / revealing outfit (excluding full nudity):**
  1. `Subject.GetInFaction(FP_ModestyFaction) == 1` `AND`
  2. `Subject.GetFactionRank(FP_ModestyFaction) >= 2` `AND`
  3. `Subject.GetFactionRank(FP_ModestyFaction) <= 3` `AND`
  4. *(Optional specific hook)* `Subject.GetFactionRank(FP_ExposedCleavageFaction) >= 40` `OR` `Subject.GetFactionRank(FP_ExposedMidriffFaction) >= 45`
- **NPC comments on a painted-on skin-tight outfit (`0%` bare skin, high curves):**
  1. `Subject.GetFactionRank(FP_ModestyFaction) == 4` `AND`
  2. `Subject.GetFactionRank(FP_SkinExposureFaction) <= 15` `AND`
  3. `Subject.GetFactionRank(FP_OutfitFitFaction) == 0` `AND`
  4. `Subject.GetFactionRank(FP_ContourFidelityFaction) >= 72` `AND`

### 6.3 Open Animation Replacer (OAR `config.json`)
Use OAR's native **`IsInFaction`** and **`FactionRank`** conditions (zero custom OAR plugin required):
- **High-Heel Walk / Idle (works even under floor-length dresses):** `FactionRank(FP_FootwearFaction) == 2` *(or gate exaggerated stiletto/model walks to taller heels with `FactionRank(FP_HeelHeightFaction) >= 7`, leaving low 4–5 cm block heels on a normal walk)*
- **Barefoot Tipty-Toe on Snow/Stone:** `IsInFaction(FP_ModestyFaction)` + `FactionRank(FP_FootwearFaction) == 0`
- **Cold Shivering Idle:** `IsInFaction(FP_ModestyFaction)` + `FactionRank(FP_WarmthFaction) < 35`
- **Rubbing Bare Hands in Cold:** `FactionRank(FP_WarmthFaction) < 60` + `FactionRank(FP_ExposedHandsFaction) >= 50`
- **Modesty Cover-Up Idle:** `IsInFaction(FP_ModestyFaction)` + `FactionRank(FP_ModestyFaction) <= 1`
- **Heavy Bulky Armor Locomotion (based on actual 3D bulk, not ESP `ArmorHeavy` tag):** `FactionRank(FP_OutfitFitFaction) == 3`
- **Dress / Skirt / Robe Sitting, Walking & Side-Saddle Riding:** `IsInFaction(FP_SkirtFaction)`

### 6.4 Armor Keywords (`FP_Part_*`, `FP_Mat_*`, `FP_Fit_*`, `FP_Trim_*`, `FP_Cut_*`) — When to Use Keywords Instead of Factions
Use the 18 `TESObjectARMO` keywords when asking **"what items does this actor have equipped / in inventory?"** rather than **"what is visible on the actor's body?"**:
- `Actor.WornHasKeyword(FP_Part_Cloak)` — wearing a cape/cloak (whether standalone or attached to a cuirass).
- `Actor.WornHasKeyword(FP_Part_Head)` — wearing enclosed cranial headwear (hood/helmet/cowl, excluding thin circlets that don't enclose the head).
- `Actor.WornHasKeyword(FP_Trim_FurFeather)` — wearing fur/pelt or feather-trimmed apparel.
- `Actor.WornHasKeyword(FP_Cut_Skirt)` — wearing an item whose 3D geometry forms an enclosing skirt, dress, or robe.
- *Important difference:* If an NPC wears a `FP_Part_Pelvis` bikini bottom **underneath** an opaque `FP_Part_FullBody` robe, `Actor.WornHasKeyword(FP_Part_Pelvis)` is still `true` (because the item is equipped), whereas **`FP_VisibleUnderwearFaction`** is **absent** and **`FashionPolice.IsArmorVisible(akActor, akBikiniBottom)`** returns **`false`** (because the robe hides it!).

### 6.5 Papyrus ([`FashionPolice.psc`](Scripts/Source/FashionPolice.psc)) & Timing Nuances
- **250 ms Equip Settle Window:** When an NPC swaps a multi-piece outfit, Fashion Police waits `250 ms` (`EquipDebounceMs` in [`FashionPolice.ini`](SKSE/Plugins/FashionPolice.ini)) for all `TESEquipEvent`s and 3D `NiNode` partition updates to finish before committing factions/keywords.
  - Calling `FashionPolice.GetModestyTier(akActor)` (or any `FashionPolice.*` Papyrus getter) computes/returns an up-to-date report immediately if none is cached, whereas reading `akActor.GetFactionRank(...)` immediately on the line after `akActor.EquipItem(...)` will observe the previous faction rank until the debounce window settles.
  - If an external script swaps body meshes or textures without firing an equip event, call `FashionPolice.InvalidateActor(akActor)` to schedule a fresh evaluation and faction sync.
- **Unloaded NPCs:** Querying an NPC in another cell whose 3D is not loaded still works — Fashion Police evaluates their `InventoryChanges` and uninstantiated `defaultOutfit` / `sleepOutfit` armors, then automatically refreshes 3D partition culling when their 3D loads.
- **C++ SKSE Integration ([`FashionPoliceAPI.h`](SKSE_Source/include/FashionPoliceAPI.h), `kAPIVersion = 3` / `kAPIVersionV2 = 4`):** Acquire `IFashionPoliceInterfaceV1*` via `RequestPluginAPI(3)` (or `IFashionPoliceInterfaceV2*` via `RequestPluginAPI(4)` to also access stateless on-hover `PreviewArmorWarmth`) and register a `CoverageChangedCallback`. Callbacks always execute **on the Skyrim main thread** *after* all `FP_*` actor factions and `TESObjectARMO` keywords have been synchronized.

---

## 7. Modding Ideas & Ecosystem Use Cases

Because Fashion Police measures **actual 3D geometry and textures at runtime**, any mod built on its stats works automatically with **every custom armor on Nexus, Patreon, or LL without a single compatibility patch**. Here are concrete ways mod authors can put these stats to work:

### 7.1 Zero-Patch Cold Survival, Weather & Environmental Effects
Traditional survival mods rely on manual `Survival_ArmorWarm` keyword patches — meaning unpatched winter coats freeze the player while "Heavy Armor" plate bikinis get scored as warm winter gear.
- **Universal Cold Survival (`FP_WarmthFaction`):** Drive cold-exposure / hypothermia drain directly from `FP_WarmthFaction` (`0..100`), which already accounts for wind, bare-leg heat bleed, conductive unlined metal vs. padded armor, hood/helmet coverage, cloak wrap, and fur pelts.
- **Localized Extremity Penalties:**
  - Bow aim tremor, lockpicking penalty, or slower spell casting in snowstorms when **`FP_ExposedHandsFaction >= 50`**.
  - Frostbite / movement speed penalty on snow and ice when **`FP_FootwearFaction == 0`** (`Barefoot`).
- **Dynamic Wetness, Sunburn, Dirt & Snow Shaders:** Scale skin rain-sheen, sunburn, or mud splatter per body part using **`FP_Exposed<Zone>Faction`** (e.g., mud only on bare `Calves`/`Feet`, rain-soaked skin on bare `Shoulders`/`Arms`, snow buildup when `WornHasKeyword(FP_Part_Cloak)` or `FP_Trim_FurFeather`).

### 7.2 Context-Aware Animations (OAR Modesty, Posture & Locomotion)
Instead of one generic "naked" idle that clips or looks unnatural on half-dressed characters, drive targeted animations per zone and silhouette:
- **Zone-Specific Modesty Cover-Up Idles:**
  - *Chest bare, lower body covered* (`FP_ExposedNipplesFaction == 1` while `FP_ExposedGenitalsFaction` is absent and `FP_ExposedButtocksFaction < 30`) → **one-arm chest cover** animation.
  - *Lower body bare / micro-skirt in wind* (`FP_ExposedGenitalsFaction >= 1` or `FP_ExposedButtocksFaction >= 40` while chest is covered) → **holding skirt down / pelvic cover** animation.
  - *Fully unclothed* (`FP_ModestyFaction == 0`) → **two-handed full modesty cover** idle.
- **3D Silhouette & Footwear Locomotion:**
  - **`FP_FootwearFaction == 2`** *(and **`FP_HeelHeightFaction`** in cm)* → automatic high-heel walk, sit posture, and heel-click footsteps even on boots without RaceMenu High Heels metadata — and tier tall stiletto walks (`FP_HeelHeightFaction >= 7`) separately from modest low-heel boots (`4–6` cm).
  - **`FP_OutfitFitFaction == 3` (`Bulky`)** → heavy armored stride and wider arm swing based on *true 3D bulk* rather than ESP `ArmorHeavy` tags.
  - **`IsInFaction(FP_SkirtFaction)`** *(and/or `FP_FitLegsFaction == 2` `Loose`)* → dress/skirt/robe-gathering stair climb, modest knees-together sitting, or side-saddle riding idle; **`FP_FitLegsFaction == 0` (`Tight`)** → sleeker fitted walk.
  - **Cold Idles:** Shivering (`FP_WarmthFaction < 35`), hugging arms across bare torso (`FP_ExposedMidriffFaction >= 50`), or blowing into gloveless hands (`FP_ExposedHandsFaction >= 50`).

### 7.3 Body Language, AI Dialogue (SkyrimNet / LLMs) & Visual Perception
LLMs and dialogue mods normally only know item names (*"Iron Cuirass"*, *"Fine Clothes"*) and cannot tell if a modded outfit is modest, skin-tight, sheer, or barely there.
- **Anatomical Perception Gating (`BodyLanguage`):**
  - **Surface traits** (scars, tattoos, warpaint, freckles, veins, dirt) in a zone are visible only when **`FP_Exposed<Zone>Faction`** or **`FP_Transparent<Zone>Faction`** is active (`skinVisibility`).
  - **Macro body shape** (musculature, curves, body morphs) remains visible proportionally to **`FP_ContourFidelityFaction`** (`contourFidelity`) — so an NPC can still notice an actor's physique through a `Tight` (`0`) bodysuit (`SkinExposure = 0`, `ContourFidelity = 90`), while a `Bulky` (`3`) plate cuirass (`ContourFidelity = 12`) conceals it completely.
- **Grounded AI NPC Eyesight (Built-In SkyrimNet Integration):** Fashion Police ships with an auto-detected SkyrimNet prompt submodule (`0415_fashion_police.prompt`) and trailing-edge `fashion_police_outfit_change` events so AI NPCs immediately perceive what everyone is wearing and react to meaningful outfit changes without hallucinating bare skin through full armor or ignoring sheer lingerie. Configure `[SkyrimNet]` in `Data/SKSE/Plugins/FashionPolice.ini` (`EnableOutfitChangeEvents`, `AllowEventReaction`, `EventSettleMs`, `EventCooldownSeconds`, `SuppressEventsInAdultScenes` for automatic OStim/SexLab suppression, `PostSceneGraceSeconds`, and `SuppressEventFactions`). Outfit-change settling pauses automatically while Inventory, Container, Barter, Favorites, RaceMenu, or Pause menus are open.

### 7.4 Arousal, Attraction, Romance & Social Etiquette
 Binary *"is slot 32 empty?"* checks treat a burlap sack, a tailored ballgown, a painted-on latex bodysuit, and sheer lace identically until the actor strips completely naked.
- **Continuous Visual Appeal & Tease Curves:** Combine **`FP_ContourFidelityFaction`** (silhouette curves), **`FP_OutfitFitFaction == 0`** (`Tight`), **`FP_Transparent*Faction`** (sheer lace/silk), **`FP_ExposedCleavageFaction` / `Midriff` / `Thighs`**, and **`FP_FootwearFaction == 2`** (`High Heels`) so form-fitting, sheer, or teasing outfits generate realistic attraction/arousal without requiring nudity.
- **Location & Faction Dress Codes:**
  - Temples, Jarl palaces, or formal weddings refusing service or commenting when **`FP_ModestyFaction <= 1`** or **`FP_VisibleUnderwearFaction >= 1`** (walking into Dragonsreach in visible bra/panties).
  - Tavern patrons, bandits, or suitors reacting differently to **`Modesty == 2` (`Skimpy`)** vs. **`Modesty == 4` + `OutfitMaterial == 1` (`Hard` armor)** (intimidation vs. flirtation bonuses in persuasion checks).

### 7.5 Combat, Stealth & Gameplay Mechanics
- **Unarmored Hit-Zone Vulnerability:** Combat injury, bleed, or poison-dart systems can check **`FP_ExposedNeckFaction`**, **`FP_ExposedMidriffFaction`**, **`FP_ExposedThighsFaction`**, or `FashionPolice.GetZoneMaterial(akActor, zone) != "hard"` — so "Heavy Armor" bikinis only protect the zones physically covered by metal while leaving bare midriff and thighs vulnerable to slashes and frost.
- **Realistic Stealth Noise & Swimming Drag:**
  - **`FP_OutfitMaterialFaction == 1` or `2` (`Hard`/`Mixed`)** + **`FP_OutfitFitFaction == 3` (`Bulky`)** → armor clanking detection penalty and heavy swimming stamina drain.
  - **`FP_FootwearFaction == 0` (`Barefoot`)** → silent footsteps bonus indoors, balanced against caltrop/stagger/frost hazards outdoors.

### 7.6 Bathing, Sleeping, Wardrobe & Smart Auto-Outfits
- **Accurate Bathing & Hot-Spring Checks:** Check **`FP_ModestyFaction == 0`** (plus `FP_FootwearFaction == 0`) instead of checking Slot 32 or scanning biped slots — body-slot overlays, harnesses, physics addons, jewelry, or capes won't falsely count as "still dressed in the bath", and custom-slot outfits won't falsely read as naked.
- **Zero-Config Wardrobe Sorting:** Auto-outfit managers can inspect **`FP_Part_*`**, **`FP_Mat_*`**, **`FP_Fit_*`**, and **`FP_Trim_FurFeather`** keywords on any newly looted modded armor to categorize items into *Town Clothes*, *Cold-Weather Gear*, *Swimwear/Lingerie*, *Cloaks*, *Headwear*, and *High Heels* automatically.

