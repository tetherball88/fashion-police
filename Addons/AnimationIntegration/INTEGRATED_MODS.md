# Fashion Police — Animation Integration: Complete Animation & Condition Reference

> **[Animation Integration README](README.md)** • **[Nexus Mods Installation & FOMOD Guide (Article #12724)](https://www.nexusmods.com/skyrimspecialedition/articles/12724)** • **[Survival Integration Guide (Article #12725)](https://www.nexusmods.com/skyrimspecialedition/articles/12725)** • **[Fashion Police Handbook (GUIDE.md)](../../GUIDE.md)** • **[Faction & Keyword Reference (KEYWORDS.md)](../../KEYWORDS.md)**

Exact list of every patched animation/submod across all 13 integrated mods, **when it plays in plain language**, the **exact Fashion Police (`TT_FashionPolice.esp`) conditions and numeric values**, and **what old check/mod it replaces**.

> **New Playthrough vs. Ongoing Save Note:** **"Replaces"** below means you can skip installing those old dependencies/patches on a **new playthrough** (unless another unrelated mod requires them). On an **ongoing playthrough**, **do NOT disable or remove existing `.esm`/`.esp` plugins or scripted mods** (such as `A.N.D.`, `ArmorFrameWork.esm`, `Modesty_Keyword.esp`, `HighHeelsCondition.esp`, or `CondHHW.esp`) — leave them enabled, as our OAR `user.json` and DAR `_conditions.txt` overrides cleanly bypass them. Only pure `.ini`-only KID files (zero `.esp`, zero scripts) are safe to disable mid-save.

---

## Fashion Police Value Legend (`TT_FashionPolice.esp`)

| Record | Local FormID | Values / Meaning |
| :--- | :---: | :--- |
| `FP_ModestyFaction` | `0x800` | `0` = Naked, `1` = Explicit, `2` = Skimpy, `3` = Semi-Covered, `4` = Covered *(also acts as adult-humanoid eligibility guard)* |
| `FP_ExposedBreastsFaction` | `0x803` | `5..100` = bare breasts % |
| `FP_ExposedNipplesFaction` | `0x804` | `1` (present) = bare nipple apex |
| `FP_ExposedGenitalsFaction` | `0x805` | `1..100` (present) = bare genital apex |
| `FP_TransparentBreastsFaction` | `0x808` | `5..100` = see-through breasts % |
| `FP_TransparentNipplesFaction` | `0x809` | `5..100` = see-through nipple apex % |
| `FP_TransparentGenitalsFaction` | `0x80A` | `1..100` = see-through genital apex % |
| `FP_OutfitFitFaction` | `0x850` | `0` = Tight, `1` = Fitted, `2` = Loose, `3` = Bulky *(absent when naked)* |
| `FP_OutfitMaterialFaction` | `0x857` | `0` = Soft, `1` = Hard, `2` = Mixed, `3` = Transparent *(absent when naked)* |
| `FP_FootwearFaction` | `0x858` | `0` = Barefoot, `1` = Flat / Boots / Shoes, `2` = High Heels |
| `FP_HeelHeightFaction` | `0x85D` | `1..30` = effective heel height in centimeters *(present only when wearing high heels; absent when flat or barefoot)* |
| `FP_VisibleUnderwearFaction` | `0x85A` | `1` = Top (Bra), `2` = Bottom (Panties), `3` = Both *(absent when none)* |
| `FP_WarmthFaction` | `0x85B` | `0..100` = whole-outfit warmth (`0` = naked, `55+` = warm winter gear, `100` = arctic fur) |
| `FP_SkirtFaction` | `0x85C` | `1` (present) = wearing skirt, dress, or robe enclosing legs front & back |
| `FP_Part_Head` *(Keyword)* | `0x810` | Enclosed cranial headwear (hoods, helmets; excludes circlets/earrings) |
| `FP_Part_Heels` *(Keyword)* | `0x828` | Pitched high-heel footwear (`>= ~5 cm` vertical heel drop) |

---

## 1. Dynamic Feminine Female Modesty Animations (`KP_nudePC` / `KP_nudeNPC`)

**Replaces:** Advanced Nudity Detection (A.N.D.), `Modesty_Keyword.esp`, and manual armor-slot/keyword checks.
**Applies to:** All 88 PC & NPC submods across Modular, Simple, and GS Hovering Magic (`*_free`, `*_shield`, `*_sneak*`, `*_weapon_*`, `*_GS_hovering_magic`).

### Animation Routing
| Animation Group | Submods Patched | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **Cover breasts (Top only)** | All `*_top_*` (PC & NPC: idle, shield, sneak, weapons, magic, GS hover) | Top exposed, bottom covered | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `<Top>` **AND** `NOT <Bottom>` |
| **Cover bottom (Bottom only)** | All `*_bottom_*` (PC & NPC: idle, shield, sneak, weapons, magic, GS hover) | Bottom exposed, top covered | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `<Bottom>` **AND** `NOT <Top>` |
| **Cover both** | All `*_both_*` (PC & NPC: idle, shield, sneak, weapons, magic, GS hover) | Fully naked, or both top and bottom exposed | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** (`FP_ModestyFaction (0x800) == 0` **OR** (`<Top>` **AND** `<Bottom>`)) |
| **Simple cover-up** | All `*_asimple*` / `npc_asimpl` (PC & NPC: idle, shield, sneak, weapons, magic, GS hover) | Fully naked, or either top or bottom exposed | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** (`FP_ModestyFaction (0x800) == 0` **OR** `<Top>` **OR** `<Bottom>`) |

### Exact `<Top>` and `<Bottom>` Thresholds by FOMOD Preset

| FOMOD Preset | `<Top>` Exposed Condition (any 1 true) | `<Bottom>` Exposed Condition (any 1 true) |
| :--- | :--- | :--- |
| **Standard** *(Recommended)* | `IsInFaction(FP_ExposedNipplesFaction, 0x804)`<br>**OR** `FP_ExposedBreastsFaction (0x803) >= 45`<br>**OR** `FP_TransparentNipplesFaction (0x809) >= 30`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 1`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 3` | `IsInFaction(FP_ExposedGenitalsFaction, 0x805)`<br>**OR** `FP_TransparentGenitalsFaction (0x80A) >= 30`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 2`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 3` |
| **Strict** | `IsInFaction(FP_ExposedNipplesFaction, 0x804)`<br>**OR** `FP_ExposedBreastsFaction (0x803) >= 25`<br>**OR** `FP_TransparentNipplesFaction (0x809) >= 15`<br>**OR** `FP_TransparentBreastsFaction (0x808) >= 25`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 1`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 3` | `IsInFaction(FP_ExposedGenitalsFaction, 0x805)`<br>**OR** `FP_TransparentGenitalsFaction (0x80A) >= 15`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 2`<br>**OR** `FP_VisibleUnderwearFaction (0x85A) == 3` |
| **Explicit Only** | `FP_ModestyFaction (0x800) == 0`<br>**OR** `IsInFaction(FP_ExposedNipplesFaction, 0x804)` | `FP_ModestyFaction (0x800) == 0`<br>**OR** `IsInFaction(FP_ExposedGenitalsFaction, 0x805)` |

---

## 2. EVG Conditional Idles — Modesty (`EVGCI`)

**Replaces:** `NOT (ArmorCuirass OR ClothingBody)` empty-body-slot check (preserves EVG MCM toggles and player-home exemptions).

| Animation / Submod | FOMOD Preset | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **Modesty idle (Player & NPC, Male & Female)**<br>`Player Modesty F`, `Player Modesty M`, `NPC Modesty F`, `NPC Modesty M` | **Standard** | Modesty is **Naked** or **Explicit** | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_ModestyFaction (0x800) <= 1` |
| **Modesty idle (Player & NPC, Male & Female)**<br>`Player Modesty F`, `Player Modesty M`, `NPC Modesty F`, `NPC Modesty M` | **Strict** | Modesty is **Naked**, **Explicit**, or **Skimpy** | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_ModestyFaction (0x800) <= 2` |

---

## 3. EVG Conditionals Extended — Modesty (`EVGConditionalsExtended`)

**Replaces:** `NOT (ArmorCuirass OR ClothingBody)` empty-body-slot check across all 24 Male/Female Player/NPC modesty combo submods (`Modesty and headache`, `Modesty and stamina`, `Shield Alt`, `Stage 1`, `bow sneak`, `Sword Alt`, `StaffRight alt`, etc.).

| Animation / Submod | FOMOD Preset | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **All 24 Modesty combo submods** (Player & NPC, Male & Female) | **Standard** | Modesty is **Naked** or **Explicit** | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_ModestyFaction (0x800) <= 1` |
| **All 24 Modesty combo submods** (Player & NPC, Male & Female) | **Strict** | Modesty is **Naked**, **Explicit**, or **Skimpy** | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_ModestyFaction (0x800) <= 2` |

---

## 4. EVG Conditional Idles — Cold Shivering (`EVGCI`)

**Replaces / Gates:** Unpatched survival cold checks (in *FP Warmth* mode) or gates pure snow-weather shivering so warm winter outfits stop shivering (in *Survival Integration* mode).

| Animation / Submod | FOMOD Mode (Auto-Selected) | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **Cold shivering**<br>`Player Cold`, `NPC Cold` | **Fashion Police Warmth**<br>*(when Survival Integration is NOT installed)* | Snow weather **and** FP outfit is cold | `CurrentWeatherHasFlag(Snow)` **AND** `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_WarmthFaction (0x85B) < 55` |
| **Cold shivering**<br>`Player Cold`, `NPC Cold` | **Survival Integration Mode**<br>*(when Survival Integration IS installed)* | Active survival cold debuff, **or** (if no survival mod active) Snow weather **and** FP outfit is cold | `(CurrentWeatherHasFlag(Snow) AND EVG_SurvivalCompat == 0 AND IsInFaction(FP_ModestyFaction, 0x800) AND FP_WarmthFaction (0x85B) < 55)` **OR** *(Active Survival Cold debuff)* |

---

## 5. Conditional Armor Type Animations (`CATA`)

**Replaces:** Slot-32 `ArmorHeavy`, `ArmorLight`, and `ClothingBody` keyword checks.

| Animation / Submod | Priority | When It Plays | Exact Fashion Police Condition *(+ CATA Gates)* |
| :--- | :---: | :--- | :--- |
| **Mage / robe stance & walk**<br>`CATA\No armor Mage` | `68506` | **High-level mage** wearing FP loose outfit or skirt/dress (soft/transparent only) | (`FP_OutfitFitFaction (0x850) == 2` **OR** `IsInFaction(FP_SkirtFaction, 0x85C)`) **AND** `NOT (FP_OutfitFitFaction (0x850) == 3)` **AND** `NOT (FP_OutfitMaterialFaction (0x857) == 1)` **AND** `NOT (FP_OutfitMaterialFaction (0x857) == 2)`<br>*(+ CATA's gate: any Magic skill `>= 65` OR Magicka `>= 300`)* |
| **Unarmored stance & walk**<br>`CATA\No armor` | `68505` | **Non-mage** wearing FP loose outfit, or skirt/dress, or Naked/Explicit | `FP_OutfitFitFaction (0x850) == 2`<br>**OR** `IsInFaction(FP_SkirtFaction, 0x85C)`<br>**OR** (`IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_ModestyFaction (0x800) <= 1`) |
| **Heavy armor stance & walk**<br>`CATA\Heavy Armor` | `68501` | FP bulky outfit **or** hard non-skin-tight armor | `FP_OutfitFitFaction (0x850) == 3`<br>**OR** (`FP_OutfitMaterialFaction (0x857) == 1` **AND** `FP_OutfitFitFaction (0x850) >= 1`) |
| **Light armor stance & walk**<br>`CATA\Light Armor` | `68500` | FP tight/fitted outfit that is **not** hard material | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `IsInFaction(FP_OutfitFitFaction, 0x850)` **AND** `FP_OutfitFitFaction (0x850) <= 1` **AND** `NOT (FP_OutfitMaterialFaction (0x857) == 1)` |

---

## 6. Modern Female Sitting Overhaul (`SDB MFSAO`)

**Replaces:** `HighHeelsCondition.esp`, KID `HighHeel` keywords, and `ArmorHeavy` / `ArmorLight` slot checks across all 32 sitting submods (Chairs, Misc Chairs, Benches, Barstools/Tables, Solitude/Riften/Morthal Thrones, Stools).

### High-Heel Threshold (`<Heels>`) by FOMOD Preset (Page 4)
Shared across **MFSAO**, **Walk With Elegance**, and **Conditional HH Walk / Sitting / Idles** (customizable anytime in OAR `Shift + O`):

| FOMOD Heel Tier | OAR Condition (`<Heels>`) | Legacy DAR Condition (`<Heels_DAR>`) | What Triggers It |
| :--- | :--- | :--- | :--- |
| **Medium & Tall — `7+ cm`** *(Recommended)* | `FP_HeelHeightFaction (0x85D) >= 7` | `NOT IsFactionRankLessThan(7, "TT_FashionPolice.esp" \| 0x00085D)` | Medium/tall heels & stilettos (`>= 7 cm` / `~2.75"+`); skips low `4–6 cm` block-heeled boots and modest pumps |
| **Tall / Stilettos Only — `11+ cm`** | `FP_HeelHeightFaction (0x85D) >= 11` | `NOT IsFactionRankLessThan(11, "TT_FashionPolice.esp" \| 0x00085D)` | Dramatic tall stilettos & platforms (`>= 11 cm` / `~4.3"+`) only; leaves `4–10 cm` heeled boots on normal animations |
| **All High Heels — Any (`4+ cm`)** | `FP_FootwearFaction (0x858) == 2` | `IsInFaction("TT_FashionPolice.esp" \| 0x00085D)` | Every high-heel shoe/boot/pump detected by Fashion Police regardless of height |

| Animation / Submod Group | Submods Patched | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **High-heel sits (No Armor / Thrones / Stool)** | `a1MISC_Chairs_NA_HH`, `b1CHAIRS_NA_HH`, `c1BENCHES_NA_HH`, `d1BARSTOOL_TABLE_NA_HH`, `e1SolitudeThrone_HH`, `e2RiftenThrone_HH`, `e3MorthalThrone_HH`, `f1ExtStool_HH` | Meets selected `<Heels>` threshold | `<Heels>` *(default: `FP_HeelHeightFaction (0x85D) >= 7`)* |
| **Non-heel sits (No Armor / Thrones / Stool)** | `a1MISC_Chairs_NA`, `b1CHAIRS_NA`, `c1BENCHES_NA`, `d1BARSTOOL_TABLE_NA`, `e1SolitudeThrone`, `e2RiftenThrone`, `e3MorthalThrone`, `f1ExtStool` | Below selected `<Heels>` threshold (barefoot, flat, or shorter heels) | `NOT (<Heels>)` |
| **Light armor sits (non-heel)** | `a2MISC_Chairs_LA`, `b2CHAIRS_LA`, `c2BENCHES_LA`, `d2BARSTOOL_TABLE_LA` | FP tight/fitted non-hard outfit **and** below `<Heels>` threshold | `NOT (<Heels>)` **AND** `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `IsInFaction(FP_OutfitFitFaction, 0x850)` **AND** `FP_OutfitFitFaction (0x850) <= 1` **AND** `NOT (FP_OutfitMaterialFaction (0x857) == 1)` |
| **Light armor sits (high heels)** | `a2MISC_Chairs_LA_HH`, `b2CHAIRS_LA_HH`, `c2BENCHES_LA_HH`, `d2BARSTOOL_TABLE_LA_HH` | FP tight/fitted non-hard outfit **and** meets `<Heels>` threshold | `<Heels>` **AND** `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `IsInFaction(FP_OutfitFitFaction, 0x850)` **AND** `FP_OutfitFitFaction (0x850) <= 1` **AND** `NOT (FP_OutfitMaterialFaction (0x857) == 1)` |
| **Heavy armor sits (non-heel)** | `a3MISC_Chairs_HA`, `b3CHAIRS_HA`, `c3BENCHES_HA`, `d3BARSTOOL_TABLE_HA` | FP bulky/hard armor **and** below `<Heels>` threshold | `NOT (<Heels>)` **AND** (`FP_OutfitFitFaction (0x850) == 3` **OR** (`FP_OutfitMaterialFaction (0x857) == 1` **AND** `FP_OutfitFitFaction (0x850) >= 1`)) |
| **Heavy armor sits (high heels)** | `a3MISC_Chairs_HA_HH`, `b3CHAIRS_HA_HH`, `c3BENCHES_HA_HH`, `d3BARSTOOL_TABLE_HA_HH` | FP bulky/hard armor **and** meets `<Heels>` threshold | `<Heels>` **AND** (`FP_OutfitFitFaction (0x850) == 3` **OR** (`FP_OutfitMaterialFaction (0x857) == 1` **AND** `FP_OutfitFitFaction (0x850) >= 1`)) |

---

## 7. Walk With Elegance (`WalkWithElegance`)

**Replaces:** `ArmorFrameWork.esm` keyword checks. *(Fantasy folders `Claws`, `Cyborg`, `Fins`, `Fly`, `Hooves` are untouched.)* Uses your FOMOD Page 4 `<Heels>` preset (`7+ cm` Recommended, `11+ cm`, or `Any 4+ cm`) on `Heels`.

| Animation / Submod | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- |
| **High-heels walk**<br>`Heels` | Meets selected `<Heels>` threshold | `<Heels>` *(default: `FP_HeelHeightFaction (0x85D) >= 7`)* |
| **Long dress walk**<br>`LDress`, `LDressF`, `LDressM` | FP skirt / dress / robe detected | `IsInFaction(FP_SkirtFaction, 0x85C)` |
| **Heavy armor walk**<br>`HeavyArmor`, `HeavyArmorF`, `HeavyArmorM` | FP bulky outfit **or** hard non-skin-tight armor | `FP_OutfitFitFaction (0x850) == 3`<br>**OR** (`FP_OutfitMaterialFaction (0x857) == 1` **AND** `FP_OutfitFitFaction (0x850) >= 1`) |
| **Light armor walk**<br>`LightArmor`, `LightArmorF`, `LightArmorM` | FP tight/fitted outfit that is **not** hard material | `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `IsInFaction(FP_OutfitFitFaction, 0x850)` **AND** `FP_OutfitFitFaction (0x850) <= 1` **AND** `NOT (FP_OutfitMaterialFaction (0x857) == 1)` |

---

## 8. Regnante Animations — Dress Variants (`SDB Regnante Dress`)

**Replaces:** Hardcoded 37-entry `OR` list of specific dress mod FormIDs & keywords.

| Animation / Submod | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- |
| **Dress movement (walk/run/idle)**<br>`1 Dress Movement All` | FP skirt / dress / robe detected (adult female) | `IsInFaction(FP_SkirtFaction, 0x85C)` |

---

## 9. Dynamic Female Weather Idles (`SDB DFWI`)

**Replaces:** Legacy Head-slot `ArmorHeavy` / `ArmorLight` checks on `Ash Idle`, plus unpatched SunHelm warmth checks (in *FP Warmth* mode).

| Animation / Submod | FOMOD Mode | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **Rain face-shielding**<br>`Rain Idle` | Both modes | Rain weather **and** FP detects no hood/helmet | `NOT IsWornHasKeyword(FP_Part_Head, 0x810)` |
| **Ash face-shielding**<br>`Ash Idle` | Both modes | Ash weather **and** FP detects no hood/helmet (and no `Mask`) | `NOT IsWornHasKeyword(FP_Part_Head, 0x810)` |
| **Snow shivering (4 variants)**<br>`Snow Idle`, `Snow Idle Plus Torch`, `Snow Idle Plus Lantern`, `Snow Idle Dwemer Lantern` | **Fashion Police Warmth**<br>*(no Survival Integration)* | Snow weather **and** FP outfit is cold | `CurrentWeatherHasFlag(Snow)` **AND** `IsInFaction(FP_ModestyFaction, 0x800)` **AND** `FP_WarmthFaction (0x85B) < 55` |
| **Snow shivering (4 variants)**<br>`Snow Idle`, `Snow Idle Plus Torch`, `Snow Idle Plus Lantern`, `Snow Idle Dwemer Lantern` | **Survival Integration Mode**<br>*(Survival Integration installed)* | Not SunHelm Warm, **and** (SunHelm Cold active **or** Snow weather with FP cold outfit) | `NOT HasMagicEffect(SunHelm Warm)` **AND** (`(CurrentWeatherHasFlag(Snow) AND IsInFaction(FP_ModestyFaction, 0x800) AND FP_WarmthFaction (0x85B) < 55)` **OR** *(SunHelm Cold active)*) |

---

## 10. Take a Seat (`Take a Seat`)

**Adds:** Clipping guard on cross-legged ground/ledge sits (`Sitting Animation 8` Greybeard meditation is untouched).

| Animation / Submod | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- |
| **Cross-legged sits (1–7)**<br>`Sitting Animation 1` .. `Sitting Animation 7` | Blocked when FP skirt/dress **or** bulky armor detected | `NOT IsInFaction(FP_SkirtFaction, 0x85C)` **AND** `NOT (FP_OutfitFitFaction (0x850) == 3)` |

---

## 11–13. Legacy DAR High-Heel Packs

**Replaces:** `CondHHW.esp|0x800` and `ConditionalHHWalk_KID.ini` in every `_conditions.txt` file. Uses your FOMOD Page 4 `<Heels_DAR>` threshold (`7+ cm` Recommended, `11+ cm`, or `Any 4+ cm` — see table in Section 6).

| Animation Pack | DAR Folder(s) Patched | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- | :--- |
| **Conditional HH Walk (Standard Ver A / B)** | `68599` | Meets `<Heels_DAR>` threshold (female, weapon sheathed) | `<Heels_DAR>` *(default: `NOT IsFactionRankLessThan(7, "TT_FashionPolice.esp" \| 0x00085D)`)* |
| **Conditional HH Walk (Ver Mixed)** | `68598`, `68599` | Meets `<Heels_DAR>` threshold (female, weapon sheathed) | `<Heels_DAR>` *(default: `NOT IsFactionRankLessThan(7, "TT_FashionPolice.esp" \| 0x00085D)`)* |
| **Conditional HH Sitting** | `16191635`, `16191636`, `16191637` | Meets `<Heels_DAR>` threshold (female sitting) | `<Heels_DAR>` *(default: `NOT IsFactionRankLessThan(7, "TT_FashionPolice.esp" \| 0x00085D)`)* |
| **Conditional HH Idles (Ver 1 / Ver 2 / Ver 3)** | `68600` (Ver 1), `68601–68606` (Ver 2), `68600–68606` (Ver 3) | Meets `<Heels_DAR>` threshold (female, weapon sheathed) | `<Heels_DAR>` *(default: `NOT IsFactionRankLessThan(7, "TT_FashionPolice.esp" \| 0x00085D)`)* |

---

## 14. Conditional Expressions (`TT_FashionPolice_CondiExp_Patch.esp`)

**Replaces:** Vanilla `ArmorCuirass` / `ClothingBody` check on `No Clothes`, and adds warmth gating to `Cold` inside `CondiExp_Effects` (`000D61:Conditional Expressions.esp`). Zero script overrides.

| Facial Expression Effect | When It Plays | Exact Fashion Police Condition |
| :--- | :--- | :--- |
| **No Clothes (Blushing / Shy)** (`000809`) | Modesty is **Naked** or **Explicit** (outside player-owned home) | `GetInFaction(FP_ModestyFaction, 0x800) == 1` **AND** `GetFactionRank(FP_ModestyFaction, 0x800) <= 1` |
| **Cold Expression** (`00081A`) | Cold weather **and** FP outfit is cold | `GetInFaction(FP_ModestyFaction, 0x800) == 1` **AND** `GetFactionRank(FP_WarmthFaction, 0x85B) < 55` |
