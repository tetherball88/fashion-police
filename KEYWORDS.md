# Fashion Police — Faction, Equipment Keyword & API Reference (`TT_FashionPolice.esp`)

**Fashion Police** ships **48 native per-actor `TESFaction` records** (covering overall modesty/exposure/material/footwear/contour/warmth/visible-underwear, **bare exposure** and **translucent see-through visibility** across all **16 anatomical zones + nipples**, and **clothing fit** overall + 6 key body areas) and **17 native equipment `BGSKeyword` records** (`9` body parts incl. heels + `3` surface materials + `4` clothing fit keywords + `1` layered fur/feather trim keyword) inside the ESL-flagged plugin `TT_FashionPolice.esp`, plus a **public C++ POD API** (`FashionPoliceAPI.h`, `kAPIVersion = 3`) and **tasklet-safe Papyrus API** (`FashionPolice.psc`). Zero engine vtable hooks, zero spells/magic effects, zero offline training, and zero trust in author-supplied ESP slots or tags.

---

## Overview (NPC Factions vs. Equipment Keywords)

| Scope | Records in `TT_FashionPolice.esp` | How It Is Applied | Works With |
| :--- | :--- | :--- | :--- |
| **Per-Actor (NPC State)** | **48 `TESFaction`s** (`7` overall/summary + `17` bare exposure + `17` transparency + `7` clothing fit) | Native `Actor::AddToFaction` / `RemoveFromFaction` (`ExtraFactionChanges` per actor instance) | `GetInFaction`, `GetFactionRank`, OAR, Dialogue & Quest conditions, More Informative Console, SkyrimNet, Papyrus |
| **Armor Form (Equipment)** | **17 `BGSKeyword`s** (`FP_Part_*`, `FP_Mat_*`, `FP_Fit_*`, `FP_Trim_*`) | Native in-memory `TESObjectARMO` `BGSKeywordForm` sync | `Actor.WornHasKeyword(...)`, `Armor.HasKeyword(...)`, `Armor.GetKeywords()`, More Informative Console, Inventory filters |

---

## 1. Per-Actor Native Factions (`48` `TESFaction` Records — *NPCs & Player*)

All 48 factions carry `HiddenFromPC` and reflect the **final combined worn outfit** across all layers (`Exposed` = bare % of the zone, `Transparent` = see-through % of the covered portion, `Fit` = outermost visible cloth silhouette). Factions below `5%` (or opaque-covered / uncovered for fit / no visible underwear) are **removed** from the actor so More Informative Console only displays relevant state.

### Overall Summary (`7` Factions)

| EditorID | Local FormID | Rank Semantics |
| :--- | :---: | :--- |
| `FP_ModestyFaction` | `0x000800` | `0` = **Naked**, `1` = **Slutty**, `2` = **Skimpy**, `3` = **SemiCovered**, `4` = **Covered** |
| `FP_SkinExposureFaction` | `0x000801` | `0..100` = rounded overall visible skin % (bare + see-through combined) |
| `FP_OutfitMaterialFaction` | `0x000857` | `0` = **Soft**, `1` = **Hard**, `2` = **Mixed**, `3` = **Transparent** *(absent when naked)* |
| `FP_FootwearFaction` | `0x000858` | `0` = **Barefoot**, `1` = **Flat / Boots / Shoes**, `2` = **High Heels** |
| `FP_ContourFidelityFaction` | `0x000859` | `0..100` = overall body curve / silhouette visibility % (`0` = bulky plate, `100` = bare/second-skin) |
| `FP_VisibleUnderwearFaction` | `0x00085A` | `1` = **Top/Bra**, `2` = **Bottom/Panties**, `3` = **Both** *(absent when none visible on outside)* |
| `FP_WarmthFaction` | `0x00085B` | `0..100` = estimated thermal warmth / cold-weather insulation |

### All 16 Anatomical Zones + Nipples (`17` Bare Exposure + `17` Transparency Factions)

- **Exposed (`FP_Exposed<Zone>Faction`):** `5..100` (`round((1 - C_z) * 100)` — physically uncovered bare skin; absent when `< 5%`). For `Nipples`, `1` only when nipple apexes have no cloth; for `Genitals`, active only when genital apexes are physically bare.
- **Transparent (`FP_Transparent<Zone>Faction`):** `5..100` (`round((1 - O_z) * 100)` when `C_z >= 0.05` and `O_z < 0.85` — transparency % of the cloth covering the zone with nothing opaque underneath; absent when `< 5%`, bare, or opaque-covered).

| Body Area | Exposed Faction (Local ID) | Transparent Faction (Local ID) |
| :--- | :--- | :--- |
| **Cleavage** | `FP_ExposedCleavageFaction` (`0x000802`) | `FP_TransparentCleavageFaction` (`0x000807`) |
| **Breasts** | `FP_ExposedBreastsFaction` (`0x000803`) | `FP_TransparentBreastsFaction` (`0x000808`) |
| **Nipples** *(apex)* | `FP_ExposedNipplesFaction` (`0x000804`) | `FP_TransparentNipplesFaction` (`0x000809`) |
| **Genitals** *(groin apex)* | `FP_ExposedGenitalsFaction` (`0x000805`) | `FP_TransparentGenitalsFaction` (`0x00080A`) |
| **Buttocks** | `FP_ExposedButtocksFaction` (`0x000806`) | `FP_TransparentButtocksFaction` (`0x00080B`) |
| **Neck** | `FP_ExposedNeckFaction` (`0x000830`) | `FP_TransparentNeckFaction` (`0x00083C`) |
| **Upper Chest** | `FP_ExposedUpperChestFaction` (`0x000831`) | `FP_TransparentUpperChestFaction` (`0x00083D`) |
| **Midriff** *(stomach/belly)* | `FP_ExposedMidriffFaction` (`0x000832`) | `FP_TransparentMidriffFaction` (`0x00083E`) |
| **Upper Back** | `FP_ExposedBackUpperFaction` (`0x000833`) | `FP_TransparentBackUpperFaction` (`0x00083F`) |
| **Lower Back** | `FP_ExposedBackLowerFaction` (`0x000834`) | `FP_TransparentBackLowerFaction` (`0x000840`) |
| **Shoulders** | `FP_ExposedShouldersFaction` (`0x000835`) | `FP_TransparentShouldersFaction` (`0x000841`) |
| **Upper Arms** | `FP_ExposedUpperArmsFaction` (`0x000836`) | `FP_TransparentUpperArmsFaction` (`0x000842`) |
| **Forearms** | `FP_ExposedForearmsFaction` (`0x000837`) | `FP_TransparentForearmsFaction` (`0x000843`) |
| **Hands** | `FP_ExposedHandsFaction` (`0x000838`) | `FP_TransparentHandsFaction` (`0x000844`) |
| **Thighs** | `FP_ExposedThighsFaction` (`0x000839`) | `FP_TransparentThighsFaction` (`0x000845`) |
| **Calves** | `FP_ExposedCalvesFaction` (`0x00083A`) | `FP_TransparentCalvesFaction` (`0x000846`) |
| **Feet** | `FP_ExposedFeetFaction` (`0x00083B`) | `FP_TransparentFeetFaction` (`0x000847`) |

### Clothing Fit (`7` Factions — `0=Tight, 1=Fitted, 2=Loose, 3=Bulky`)

Measured on the **outermost visible clothing layer** (absent/removed when naked or `< 15%` covered):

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

## 2. Equipment Keywords (`17` `BGSKeyword` Records — *`TESObjectARMO` Only*)

### Garment Body Parts (`9` `FP_Part_*` Keywords)

| EditorID | Local FormID | API / Papyrus Token | Physical / Geometric Category |
| :--- | :---: | :---: | :--- |
| `FP_Part_Head` | `0x000810` | `head` | Cranial headwear (helmets, hoods, cowls enclosed over the head above the neck). |
| `FP_Part_Cloak` | `0x000811` | `cloak` | Back/shoulder capes, cloaks, and shawls (standalone or attached to an outfit). |
| `FP_Part_Torso` | `0x000812` | `torso` | Upper-body apparel (jackets w/ or w/o sleeves, shirts, bras, cuirasses w/o full legs, swimsuits/leotards). |
| `FP_Part_FullBody` | `0x000813` | `full_body` | Full-body outfits spanning both torso AND legs (long dresses, robes, full armor suits with greaves, jumpsuits). |
| `FP_Part_Arms` | `0x000814` | `arms` | Dedicated handwear and forearm apparel (gloves, gauntlets, bracers, sleeves without torso). |
| `FP_Part_Pelvis` | `0x000815` | `pelvis` | Standalone pelvic/mini-skirt apparel (panties, thongs, briefs, short mini-skirts, loincloths without legs). |
| `FP_Part_Legs` | `0x000816` | `legs` | Lower-body apparel covering thighs/calves (pants, leggings, long skirts, stockings without torso/boots). |
| `FP_Part_Feet` | `0x000817` | `feet` | Footwear enclosing the foot/ankle with plantar sole coverage (boots, shoes, heels, sabatons). |
| `FP_Part_Heels` | `0x000828` | `high_heels` | Pitched high-heel footwear (`>= ~5 cm` vertical heel drop below flat sole plane; closed heels & open sandals). |

### Surface Materials (`3` `FP_Mat_*` Keywords)

| EditorID | Local FormID | API / Papyrus Token | Physical / Optical Meaning |
| :--- | :---: | :---: | :--- |
| `FP_Mat_Soft` | `0x000820` | `soft` | Flexible matte or supple opaque materials (cloth, linen, silk/satin, leather, fur/hide). |
| `FP_Mat_Hard` | `0x000821` | `hard` | Rigid structural armor materials (metal plate, chainmail rings, bone, chitin, crystalline glass/stalhrim). |
| `FP_Mat_Transparent` | `0x000822` | `transparent` | Semi-transparent sheer silk/chiffon/nylon or perforated lace and fishnet mesh. |

### Clothing Fit (`4` `FP_Fit_*` Keywords)

| EditorID | Local FormID | API / Papyrus Token | Physical / Geometric Meaning |
| :--- | :---: | :---: | :--- |
| `FP_Fit_Tight` | `0x000824` | `tight` | Skin-tight / second-skin fit hugging body contours (standoff `< 0.70`, alignment `>= 0.88`). |
| `FP_Fit_Fitted` | `0x000825` | `fitted` | Tailored / form-following regular fit with moderate ease. |
| `FP_Fit_Loose` | `0x000826` | `loose` | Draped, flowing, flared, or baggy soft/sheer fabric (robes, flowing skirts, cloaks). |
| `FP_Fit_Bulky` | `0x000827` | `bulky` | Heavy rigid armor or thick structured padded/fur volume standing away from the body. |

### Surface Trim (`1` `FP_Trim_*` Keyword)

| EditorID | Local FormID | API / Papyrus Token | Physical / Geometric Meaning |
| :--- | :---: | :---: | :--- |
| `FP_Trim_FurFeather` | `0x000829` | `fur_feather` | Fur/pelt garments and trim, feather capes, or dense fringed trim (3D matte alpha-card shells, layered cutout pelts, or stationary anisotropic matte fur strands). |
