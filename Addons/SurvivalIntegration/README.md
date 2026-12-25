# Fashion Police — Survival Integration

Bridges **[Fashion Police](../../README.md)**'s real-time 3D ISO 9920 outfit warmth (`0..100`) and opaque 3D coverage evaluation into Skyrim's major survival mods — eliminating manual `Survival_ArmorWarm` / `Survival_ArmorCold` / Frostfall / FormList armor patching for custom outfits.

> **Installation, Load Order, FOMOD & Mid-Save Safety Guide:** See the **[Nexus Mods Installation Guide (Article #12725)](https://www.nexusmods.com/skyrimspecialedition/articles/12725)** • Also see **[GUIDE.md](../../GUIDE.md)**, **[KEYWORDS.md](../../KEYWORDS.md)**, and **[Animation Integration](../AnimationIntegration/README.md)** ([Nexus Guide](https://www.nexusmods.com/skyrimspecialedition/articles/12724)).

## Requirements
- **Fashion Police** (`FashionPolice.dll` API v4+ for ItemCard previews, backward-compatible with API v3 for `GetWarmthRating` + `Scripts/FashionPolice.pex`)
- **SKSE64** + **Address Library for SKSE Plugins** (for the Core SKSE Bridge on SE 1.5.97 / AE 1.6.x)
- One of the supported survival mods below

---

## Supported Survival Mods

### Automatic via Core SKSE Bridge (`FashionPoliceSurvivalBridge.dll` — SE / AE)
Zero `.esp` edits, zero script overrides, zero conflicts:
- **Creation Club Survival Mode** (`ccQDRSSE001-SurvivalMode.esl`)
- **Survival Mode Improved - SKSE**
- **Starfrost - A Survival Overhaul**
- **SunHelm Survival and Needs (SE / AE)**
- **The Frozen North**

#### How It Works & Keyword Patch Alignment
Skyrim's native `Actor::GetWarmthRating()` runs an internal inventory visitor (`WarmthCalcFunc`) over equipped armor items and then adds non-armor warmth bonuses (`ActorValue::kVariable09` / Fortify Warmth effects: Nord/Khajiit racials, torches, hot soups, Flame Cloak, SunHelm frost-resist warmth, Starfrost meal/drunk/werewolf buffs).

`FashionPoliceSurvivalBridge.dll` intercepts `Actor::GetWarmthRating()` together with `WarmthCalcFunc::Visit`:
- For any eligible actor evaluated by Fashion Police, **only the worn-armor visitor contribution is suppressed (`0.0`)** and replaced by `ComputeOutfitWarmth(report) / 100.0 * fMaxArmorWarmth` (default `131.0`, matching vanilla full warm armor: `54 + 29 + 24 + 24`).
- **100% of non-armor bonuses** (racials, torches, soups, spells, frost-resist warmth) pass through natively untouched.
- **Third-party armor warmth keyword patches** (`Survival_ArmorWarm`, `Survival_ArmorCold`, `Starfrost_KID.ini`, Xtudo's patches, etc.) are cleanly superseded for gameplay cold calculations without conflicts or needing removal.
- **Inventory, Container, Shop & Crafting Item Cards (Zero `.swf` Overrides):** Hooks `ItemCard::SetItem` and `ItemCard::SetForm` directly in C++ (no Flash/SWF edits, compatible with Vanilla UI, SkyUI Survival Mode, SunHelm's `itemcard.swf`, Dear Diary, Edge UI, etc.). Hovering **any** armor piece—even never-worn loot or shop items—lazily raycasts it against the player's body grid (~5–15 ms once, cached to disk forever) and populates **both**:
  - `warmth` on the Item Card (standalone ISO 9920 area-weighted thermal score—including real warmth for cloaks and custom slots, and `0` for bikinis/sheer lingerie; note extremity pieces like gloves/boots show their proportional surface-area contribution while closing a bare extremity gap yields a larger harmonic whole-outfit gain), and
  - `warmthChange` on the Bottom Bar (exact green/red `(+/-)` whole-outfit delta predicting what your warmth will become after equipping an unequipped item, or `0` for already-equipped armor).
- Ineligible actors (creatures, children, transformed beast forms, mannequins, or `ExcludedNPCs`) automatically fall back to vanilla engine warmth.

### Optional FOMOD Script Overrides (Standalone Papyrus Survival Mods)
Install only the override matching your survival mod, and load this mod **after** it:
- **Frostfall (`01_Frostfall`)**: Feeds **both** Warmth (`0..333`) and rain/wind Coverage (`0..291`, combining opaque 3D body coverage + headwear + cloak) into `_Frost_ClothingSystem.pex`, while preserving all Frostfall perks, torches, soups, spells, and HUD meters. Also triggers updates on custom-slot apparel.
- **Hypothermia Plus SSE (`02_HypothermiaPlus`)**: Feeds whole-outfit warmth (`0.0..0.65`, preserving Khajiit racial bonus) and 3D cloak detection (for rain saturation protection) into `HypoPlayerListenerScript.pex`.
- **Frostbite (`03_Frostbite`)**: Feeds whole-outfit warmth (`0.0..2.0`) into `_JSW_FB_HandlerScript.pex` and suppresses unknown-clothing popup dialogs.
- **SunHelm Survival — Skyrim VR Only (`04_SunHelm_VR`)**: Feeds whole-outfit warmth (`0..160`, preserving Torch & Soup bonuses) into SunHelm's `VRCalcArmorWarmth()` fallback. *(SE/AE users do not need this—use the Core SKSE Bridge instead.)*

---

## Configuration (`SKSE/Plugins/FashionPoliceSurvivalBridge.ini`)
- `bEnableNativeWarmthHook = true` — Master toggle for the SE/AE `Actor::GetWarmthRating()` bridge.
- `bEnableItemCardWarmth = true` — Lazy on-hover Item Card `warmth` + Bottom Bar `warmthChange` previews (zero `.swf` overrides).
- `bForceShowItemCardWarmth = false` — Set `true` to show Item Card warmth even when CC Survival Mode / SunHelm cold UI is not active.
- `bPlayerOnly = false` — Set `true` to override warmth only for the Player (`0x14`).
- `fMaxArmorWarmth = 131.0` — Armor warmth ceiling mapped to Fashion Police Warmth `100` (vanilla full warm set = `131.0`).
- `sLogLevel = info` — `trace`, `debug`, `info`, `warn`, `error`, or `off`.

---

## Note for Survival Mod Authors
These integration scripts and bridges are MIT-licensed and exist purely to make setup effortless for end users. If you are the author of any survival mod covered here and would like to integrate Fashion Police directly (via our MIT-licensed [`FashionPoliceAPI.h`](../../SKSE_Source/include/FashionPoliceAPI.h), [`FashionPolice.psc`](../../Scripts/Source/FashionPolice.psc), or `FP_WarmthFaction`), **feel free to take these files as-is or adapt them however you prefer** (or reach out if you'd like help). Once you add native support, let me know and I will gladly remove your mod from this addon so you have 100% control and ownership over your integration.

---

## Building & Releasing
- **Build SKSE Bridge DLL:** `powershell -NoProfile -ExecutionPolicy Bypass -File Addons/SurvivalIntegration/scripts/build.ps1 -Preset release -Configure`
- **Compile Papyrus Overrides:** `powershell -NoProfile -ExecutionPolicy Bypass -File Addons/SurvivalIntegration/scripts/compile_papyrus.ps1`
- **Package FOMOD Archive:** `powershell -NoProfile -ExecutionPolicy Bypass -File Addons/SurvivalIntegration/scripts/package_fomod.ps1`
- **GitHub Release (Separate from Main Fashion Police Releases):** Push a tag matching `survival-v*` (e.g. `git tag survival-v1.0.0 && git push origin survival-v1.0.0`) to trigger `.github/workflows/release-survival.yml`. Main `v*` releases are unaffected.

## License
MIT License (see [LICENSE](LICENSE)).
