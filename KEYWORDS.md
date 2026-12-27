# Fashion Police — Faction, Equipment Keyword & API Reference (`TT_FashionPolice.esp`)

> **Looking for practical range explanations, what numbers like `SkinExposure = 30` or `Cleavage = 80` actually look like in-game, and how to combine factions in OAR / Dialogue / SkyrimNet / Papyrus?** See **[GUIDE.md](GUIDE.md)** (or **[README.md](README.md)** for the project overview and official addons).

**Fashion Police** ships **50 native per-actor `TESFaction` records** (covering overall modesty/exposure/material/footwear/heel-height/contour/warmth/visible-underwear/skirt, **bare exposure** and **translucent see-through visibility** across all **16 anatomical zones + nipples**, and **clothing fit** overall + 6 key body areas) and **18 native equipment `BGSKeyword` records** (`9` body parts incl. heels + `3` surface materials + `4` clothing fit keywords + `1` layered fur/feather keyword + `1` garment cut keyword) inside the ESL-flagged plugin `TT_FashionPolice.esp`, plus a **public C++ POD API** ([`FashionPoliceAPI.h`](SKSE_Source/include/FashionPoliceAPI.h), `kAPIVersion = 3` / `kAPIVersionV2 = 4`) and **Papyrus API** ([`FashionPolice.psc`](Scripts/Source/FashionPolice.psc) / `FashionPolice.pex`). Zero engine vtable hooks, zero spells/magic effects, zero offline training, and zero trust in author-supplied ESP slots or tags.

---

## Overview (NPC Factions vs. Equipment Keywords)

| Scope | Records in `TT_FashionPolice.esp` | How It Is Applied | Works With |
| :--- | :--- | :--- | :--- |
| **Per-Actor (NPC State)** | **50 `TESFaction`s** (`9` overall/summary + `17` bare exposure + `17` transparency + `7` clothing fit) | Native `Actor::AddToFaction` / `RemoveFromFaction` (`ExtraFactionChanges` per actor instance; cleared automatically on creatures, beast forms, children, mannequins, and `ExcludedNPCs`) | `GetInFaction`, `GetFactionRank`, OAR, Dialogue & Quest conditions, More Informative Console, SkyrimNet, Papyrus |
| **Armor Form (Equipment)** | **18 `BGSKeyword`s** (`FP_Part_*`, `FP_Mat_*`, `FP_Fit_*`, `FP_Trim_*`, `FP_Cut_*`) | Native in-memory `TESObjectARMO` `BGSKeywordForm` sync | `Actor.WornHasKeyword(...)`, `Armor.HasKeyword(...)`, `Armor.GetKeywords()`, More Informative Console, Inventory filters |

---

## 1. Per-Actor Native Factions (`50` `TESFaction` Records — *NPCs & Player*)

All 50 factions carry `HiddenFromPC` and reflect the **final combined worn outfit** across all layers (`Exposed` = physically bare % of the zone, `Transparent` = see-through % of the cloth covering the zone with nothing opaque underneath, `Fit` = outermost visible non-cloak cloth silhouette). Factions below threshold (or opaque-covered / uncovered for fit / no visible underwear / non-skirt / flat or barefoot for heel height) are **removed** from the actor (`GetInFaction == 0`) so More Informative Console only displays active state. Male actors evaluate on a **14-zone body grid** (entire front chest under `UpperChest`), so `Breasts`, `Cleavage`, and `Nipples` exposure/transparency/fit factions remain inactive/absent on male actors.

### Overall Summary (`9` Factions)

| EditorID | Local FormID | Rank Semantics |
| :--- | :---: | :--- |
| `FP_ModestyFaction` | `0x000800` | `0` = **Naked**, `1` = **Explicit**, `2` = **Skimpy**, `3` = **SemiCovered**, `4` = **Covered** *(always present on evaluated adult humanoid actors; absent on ineligible/excluded actors)* |
| `FP_SkinExposureFaction` | `0x000801` | `0..100` = rounded 3D body surface-area visible skin % below the head (bare + see-through combined) |
| `FP_OutfitMaterialFaction` | `0x000857` | `0` = **Soft**, `1` = **Hard**, `2` = **Mixed**, `3` = **Transparent** *(absent when naked)* |
| `FP_FootwearFaction` | `0x000858` | `0` = **Barefoot**, `1` = **Flat / Boots / Shoes**, `2` = **High Heels** |
| `FP_ContourFidelityFaction` | `0x000859` | `0..100` = perceptually weighted body curve / silhouette visibility % (`0` = concealed by rigid/bulky armor, `100` = bare skin or painted-on second-skin) |
| `FP_VisibleUnderwearFaction` | `0x00085A` | `1` = **Top/Bra**, `2` = **Bottom/Panties**, `3` = **Both** *(absent when none visible on the outside)* |
| `FP_WarmthFaction` | `0x00085B` | `0..100` = ISO 9920 parallel heat-loss thermal protection in Skyrim winter wind (`0` = naked, `100` = full arctic layered insulation) |
| `FP_SkirtFaction` | `0x00085C` | `1` = **Wearing Skirt / Dress / Robe** *(3D garment encloses the inter-leg midline front & back, `kCutSkirtEnclosure`; absent when not wearing a skirt/dress/robe)* |
| `FP_HeelHeightFaction` | `0x00085D` | `1..30` = effective heel elevation in **centimeters** when wearing high heels (`FP_FootwearFaction == 2`); **absent** when barefoot or wearing flat footwear |

### All 16 Anatomical Zones + Nipples (`17` Bare Exposure + `17` Transparency Factions)

- **Standard Zones (`Cleavage` + 12 non-apex zones):**
  - **Exposed (`FP_Exposed<Zone>Faction`):** Rank `5..100` (`round((1 - C_z) * 100)` — physically uncovered bare skin % of that zone; **removed/absent** when `< 5%`).
  - **Transparent (`FP_Transparent<Zone>Faction`):** Rank `5..100` (`round((1 - O_z) * 100)` when `C_z >= 0.05` and `O_z < 0.85` — see-through % of the cloth covering that zone with no opaque layer underneath; **removed/absent** when `< 5%`, bare, or opaque-covered).
- **Modesty-Apex Zones (`Nipples`, `Breasts`, `Genitals`, `Buttocks`):**
  - **`FP_ExposedNipplesFaction`:** Rank is `1` (boolean flag) when at least one nipple apex has no cloth (`< 50%` apex hit coverage); absent when covered. **`FP_TransparentNipplesFaction`:** Rank `5..100` = see-through % specifically at sheer-covered nipple apexes.
  - **`FP_ExposedGenitalsFaction`:** Active **only** when the genital apex is physically uncovered (`ModestyApexState::Bare`); rank `1..100` = bare % of `Zone::Groin` (`1..20` for narrow crotchless slits, `70..100` for bare groin). **`FP_TransparentGenitalsFaction`:** Active **only** when the genital apex is sheer-covered (`>= 5%` apex transparency); rank `1..100` = `Zone::Groin` transparency %.
  - **`FP_ExposedBreastsFaction` & `FP_ExposedButtocksFaction`:** Active when zone bare exposure `>= 5%` **or** their modesty apex is bare (e.g., nipple-cutout window); rank `1..100` = bare % of the zone (asymmetric left/right cutouts report the *more exposed* side when `> 15%` asymmetric).

| Body Area | Exposed Faction (Local ID) | Transparent Faction (Local ID) |
| :--- | :--- | :--- |
| **Cleavage** *(sternum valley)* | `FP_ExposedCleavageFaction` (`0x000802`) | `FP_TransparentCleavageFaction` (`0x000807`) |
| **Breasts** *(mounds)* | `FP_ExposedBreastsFaction` (`0x000803`) | `FP_TransparentBreastsFaction` (`0x000808`) |
| **Nipples** *(apex)* | `FP_ExposedNipplesFaction` (`0x000804`) | `FP_TransparentNipplesFaction` (`0x000809`) |
| **Genitals** *(groin apex)* | `FP_ExposedGenitalsFaction` (`0x000805`) | `FP_TransparentGenitalsFaction` (`0x00080A`) |
| **Buttocks** *(glutes)* | `FP_ExposedButtocksFaction` (`0x000806`) | `FP_TransparentButtocksFaction` (`0x00080B`) |
| **Neck** | `FP_ExposedNeckFaction` (`0x000830`) | `FP_TransparentNeckFaction` (`0x00083C`) |
| **Upper Chest** *(collarbone/upper pecs)* | `FP_ExposedUpperChestFaction` (`0x000831`) | `FP_TransparentUpperChestFaction` (`0x00083D`) |
| **Midriff** *(stomach/waist/flanks)* | `FP_ExposedMidriffFaction` (`0x000832`) | `FP_TransparentMidriffFaction` (`0x00083E`) |
| **Upper Back** | `FP_ExposedBackUpperFaction` (`0x000833`) | `FP_TransparentBackUpperFaction` (`0x00083F`) |
| **Lower Back** | `FP_ExposedBackLowerFaction` (`0x000834`) | `FP_TransparentBackLowerFaction` (`0x000840`) |
| **Shoulders** | `FP_ExposedShouldersFaction` (`0x000835`) | `FP_TransparentShouldersFaction` (`0x000841`) |
| **Upper Arms** | `FP_ExposedUpperArmsFaction` (`0x000836`) | `FP_TransparentUpperArmsFaction` (`0x000842`) |
| **Forearms** | `FP_ExposedForearmsFaction` (`0x000837`) | `FP_TransparentForearmsFaction` (`0x000843`) |
| **Hands** | `FP_ExposedHandsFaction` (`0x000838`) | `FP_TransparentHandsFaction` (`0x000844`) |
| **Thighs** *(hip/crotch to knee)* | `FP_ExposedThighsFaction` (`0x000839`) | `FP_TransparentThighsFaction` (`0x000845`) |
| **Calves** *(knee to ankle)* | `FP_ExposedCalvesFaction` (`0x00083A`) | `FP_TransparentCalvesFaction` (`0x000846`) |
| **Feet** *(below ankle)* | `FP_ExposedFeetFaction` (`0x00083B`) | `FP_TransparentFeetFaction` (`0x000847`) |

### Clothing Fit (`7` Factions — `0=Tight, 1=Fitted, 2=Loose, 3=Bulky`)

Measured on the **outermost visible non-cloak clothing layer** (absent/removed when naked or `< 15%` covered in that zone):

| EditorID | Local FormID | Scope |
| :--- | :---: | :--- |
| `FP_OutfitFitFaction` | `0x000850` | Overall clothing fit across covered body zones (absent when naked) |
| `FP_FitBreastsFaction` | `0x000851` | Breasts (`Zone::Breasts`) |
| `FP_FitMidriffFaction` | `0x000852` | Stomach / midriff (`Zone::Midriff`) |
| `FP_FitButtocksFaction` | `0x000853` | Buttocks (`Zone::Buttocks`) |
| `FP_FitLegsFaction` | `0x000854` | Combined legs (`Zone::Thighs + Zone::Calves`) |
| `FP_FitThighsFaction` | `0x000855` | Thighs (`Zone::Thighs`) |
| `FP_FitCalvesFaction` | `0x000856` | Calves (`Zone::Calves`) |

---

## 2. Equipment Keywords (`18` `BGSKeyword` Records — *`TESObjectARMO` Only*)

### Garment Body Parts (`9` `FP_Part_*` Keywords)

Tokens below work directly with `FashionPolice.IsWearingGarment(akActor, token)` (which also accepts the full keyword EditorID such as `"FP_Part_Torso"`), and `GetZoneGarment(akActor, aiZone)` returns `"head".."feet"` (or `"none"`).

| EditorID | Local FormID | `IsWearingGarment` Token | Physical / Geometric Category |
| :--- | :---: | :---: | :--- |
| `FP_Part_Head` | `0x000810` | `head` | Cranial headwear (helmets, hoods, cowls enclosed over the head above the neck). |
| `FP_Part_Cloak` | `0x000811` | `cloak` | Back/shoulder capes, cloaks, and shawls (standalone or attached to an outfit). |
| `FP_Part_Torso` | `0x000812` | `torso` | Upper-body apparel (jackets w/ or w/o sleeves, shirts, bras, cuirasses w/o full legs, swimsuits/leotards). |
| `FP_Part_FullBody` | `0x000813` | `full_body` | Full-body outfits spanning both torso AND legs (long dresses, robes, full armor suits with greaves, jumpsuits). |
| `FP_Part_Arms` | `0x000814` | `arms` | Dedicated handwear and forearm apparel (gloves, gauntlets, bracers, sleeves without torso). |
| `FP_Part_Pelvis` | `0x000815` | `pelvis` | Standalone pelvic/mini-skirt apparel (panties, thongs, briefs, short mini-skirts, loincloths without legs). |
| `FP_Part_Legs` | `0x000816` | `legs` | Lower-body apparel covering thighs/calves (pants, leggings, long skirts, stockings without torso/boots). |
| `FP_Part_Feet` | `0x000817` | `feet` | Footwear enclosing the foot/ankle with plantar sole coverage (boots, shoes, heels, sabatons). |
| `FP_Part_Heels` | `0x000828` | `high_heels` / `heels` | Pitched high-heel footwear (`>= ~5 cm` vertical heel drop below flat sole plane; closed heels & open sandals). |

### Surface Materials (`3` `FP_Mat_*` Keywords)

Tokens below work directly with `FashionPolice.IsWearingMaterial(akActor, token)` (which also accepts `"FP_Mat_Soft"`, etc.), and `GetZoneMaterial(akActor, aiZone)` returns `"soft"`, `"hard"`, `"transparent"`, or `"none"`.

| EditorID | Local FormID | `IsWearingMaterial` Token | Physical / Optical Meaning |
| :--- | :---: | :---: | :--- |
| `FP_Mat_Soft` | `0x000820` | `soft` | Flexible matte or supple opaque materials (cloth, linen, silk/satin, leather, fur/hide). |
| `FP_Mat_Hard` | `0x000821` | `hard` | Rigid structural armor materials (metal plate, chainmail rings, bone, chitin, crystalline glass/stalhrim). |
| `FP_Mat_Transparent` | `0x000822` | `transparent` | Semi-transparent sheer silk/chiffon/nylon or perforated lace and fishnet mesh. |

### Clothing Fit (`4` `FP_Fit_*` Keywords)

Queried per-actor via `GetOutfitFit(akActor)`, `GetZoneFit(akActor, aiZone)`, or `GetLegsFit(akActor)` (`0=Tight, 1=Fitted, 2=Loose, 3=Bulky, 4=None`), and applied monotonically onto evaluated `TESObjectARMO` forms.

| EditorID | Local FormID | Fit Tier (`0..3`) | Physical / Geometric Meaning |
| :--- | :---: | :---: | :--- |
| `FP_Fit_Tight` | `0x000824` | `0` (`tight`) | Skin-tight / second-skin soft fit hugging body contours (zone/piece standoff `< 0.60`, tenting `< 1.35`, alignment `>= 0.88`). |
| `FP_Fit_Fitted` | `0x000825` | `1` (`fitted`) | Tailored / form-following regular fit with moderate ease (`< 1.12` soft / `< 0.95` hard standoff). |
| `FP_Fit_Loose` | `0x000826` | `2` (`loose`) | Draped, flowing, flared, or baggy soft/sheer fabric (robes, flowing skirts, cloaks, wide sleeves). |
| `FP_Fit_Bulky` | `0x000827` | `3` (`bulky`) | Heavy rigid armor (`Hard` standoff `>= 0.95`) or thick structured winter/fur volume standing away from the body. |

### Surface Trim & Fur (`1` `FP_Trim_*` Keyword)

| EditorID | Local FormID | C++ `SummaryFlags` Distinction | Physical / Geometric Meaning |
| :--- | :---: | :---: | :--- |
| `FP_Trim_FurFeather` | `0x000829` | `kFlagHasFurTrim` (`1 << 18`) & `kFlagHasHeavyFurPelt` (`1 << 19`) | Applied to any armor piece containing 3D fur/feather/fringe cards, layered cutout pelts, or matte fibrous fur pelts. *(Note: On `TESObjectARMO`, both fur trim and full heavy pelts share `FP_Trim_FurFeather`; internally and in the C++ POD API, `kFlagHasFurTrim` vs. `kFlagHasHeavyFurPelt` and per-garment `furTier` `1` vs. `2` are tracked separately to drive `FP_WarmthFaction` and `FP_OutfitFitFaction` bulk.)* |

### Garment Cut (`1` `FP_Cut_*` Keyword)

| EditorID | Local FormID | `IsWearingGarment` Token | C++ `CutFlags` Bit | Physical / Geometric Meaning |
| :--- | :---: | :---: | :---: | :--- |
| `FP_Cut_Skirt` | `0x00082A` | `skirt` / `skirt_enclosure` | `kCutSkirtEnclosure` (`1 << 0`) | 3D garment encloses the inter-leg midline front & back (skirts, dresses, robes; excludes rear-only cloaks/capes). Applied orthogonally alongside `FP_Part_FullBody`, `FP_Part_Legs`, or `FP_Part_Pelvis`. |

---

## 3. Papyrus ([`FashionPolice.psc`](Scripts/Source/FashionPolice.psc)) & C++ ([`FashionPoliceAPI.h`](SKSE_Source/include/FashionPoliceAPI.h)) Quick Reference

- **Papyrus Global Natives ([`Scripts/Source/FashionPolice.psc`](Scripts/Source/FashionPolice.psc) — MIT-licensed):**
  - **Eligibility & Lifecycle:** `IsEligibleActor(akActor)`, `InvalidateActor(akActor)`
  - **Overall Summaries:** `GetModestyTier(akActor)` (`0..4`), `IsNaked(akActor)`, `GetOverallSkinExposure(akActor)` (`0..100`), `GetOverallContourFidelity(akActor)` (`0..100`), `GetOutfitWarmth(akActor)` (`0..100`), `GetOutfitFit(akActor)` (`0..4`), `GetLegsFit(akActor)` (`0..4`), `GetOutfitMaterial(akActor)` (`0..4`), `GetFootwearStyle(akActor)` (`0..2`), `IsWearingHighHeels(akActor)`, `GetHeelHeightCm(akActor)` (`0..30`), `IsWearingSkirt(akActor)`, `GetVisibleUnderwear(akActor)` (`0..3`)
  - **Garment & Armor Visibility:** `IsWearingGarment(akActor, asGarment)` *(incl. `"heels"` & `"skirt"` / `"FP_Cut_Skirt"`)*, `IsWearingMaterial(akActor, asMaterial)`, `IsArmorVisible(akActor, akArmor)`
  - **Intimate Boolean Checks:** `HasCleavageExposed`, `HasBreastsExposed`, `HasNipplesExposed`, `HasGenitalsExposed`, `HasButtocksExposed`, `HasCleavageTransparent`, `HasBreastsTransparent`, `HasNipplesTransparent`, `HasGenitalsTransparent`, `HasButtocksTransparent`
  - **Per-Zone Queries (`aiZone = 0..15`):** `GetZoneState`, `GetZoneSkinVisibility`, `GetZoneBareExposure`, `GetZoneTransparency`, `GetZoneContourFidelity`, `GetZoneFit`, `GetZoneMaterial`, `GetZoneGarment`, `GetAllZoneSkinVisibilities`, `GetAllZoneContourFidelities`
- **C++ SKSE Interface ([`SKSE_Source/include/FashionPoliceAPI.h`](SKSE_Source/include/FashionPoliceAPI.h), `kAPIVersion = 3` / `kAPIVersionV2 = 4` — MIT-licensed):**
  - Acquire `IFashionPoliceInterfaceV1` via `RequestPluginAPI(FashionPolice::kAPIVersion)` or `IFashionPoliceInterfaceV2` (adding stateless `PreviewArmorWarmth`) via `RequestPluginAPI(FashionPolice::kAPIVersionV2)` on `FashionPolice.dll`.
  - Inline `constexpr` helpers on `ActorCoverageReport` / `WornGarmentSummary`: `GetZoneBareExposure`, `GetZoneTransparency`, `ClassifyOverallOutfitFit(report[, isFemale])`, `ClassifyZoneFit`, `ClassifyLegsFit`, `ClassifyOverallOutfitMaterial(report[, isFemale])`, `ClassifyFootwearStyle`, `GetHeelHeightCm`, `ClassifyVisibleUnderwear`, `ComputeOutfitWarmth`, `ComputeStandalonePieceWarmth`, `HasSkirtEnclosure`, `IsArmorVisibleInReport`. *(Single-argument `ClassifyOverallOutfitFit` and `ClassifyOverallOutfitMaterial` auto-detect male 14-zone vs. female 16-zone reports via `Detail::IsMaleCoverageReport`; pass explicit `isFemale` when passing synthetic fixtures.)*
  - `RegisterCallback` invokes listeners **on the Skyrim main thread** strictly *after* all 50 `FP_*` actor factions and 18 `TESObjectARMO` keywords have been synchronized for that evaluation.
