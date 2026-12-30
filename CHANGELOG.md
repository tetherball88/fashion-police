# Changelog

All notable user-facing changes to **Fashion Police** are documented here.

## v1.0.0

### Added
- **Real-Time 3D Apparel Evaluation (SE 1.5.97 / AE 1.6.x / VR):** Analyzes actual 3D meshes and textures worn on every adult humanoid character across 16 body zones — completely independent of armor keywords, biped slots, or item names, with zero compatibility patches required (loose files and BSAs supported).
- **50 Per-Actor Native Factions & 18 Dynamic Armor Keywords (`TT_FashionPolice.esp`):** ESL-flagged plugin (0 full plugin slots, zero vanilla record edits) publishing layered modesty tiers (`Naked`, `Explicit`, `Skimpy`, `Semi-Covered`, `Covered`), separate bare vs. see-through exposure per zone, overall and regional clothing fit (`Tight`, `Fitted`, `Loose`, `Bulky`), silhouette fidelity, skirts/dresses, footwear (`Barefoot`, `Flat`, `High Heels`) + numeric heel height in cm (`FP_HeelHeightFaction`), visible underwear, materials, fur/feather trim, cloaks, headwear, and realistic 0–100 cold-weather warmth.
- **Sex-Appropriate Anatomy & Asymmetric Cutout Detection:** Evaluates male and female characters against their actual body meshes (CBBE 3BA, BHUNP, UBE, HIMBO, Vanilla, and custom BodySlide builds) with separate male/female modesty & fit rules, and accurately registers single-breast cutouts and one-leg slits.
- **Built-In SkyrimNet Integration:** Auto-detected character bio / Omnisight outfit awareness and trailing-edge outfit-change reactions with menu-pause settling, configurable timers, and automatic OStim/SexLab adult-scene suppression in `FashionPolice.ini`.
- **Live Console Inspector & Diagnostic Exporter:** Added `fashionpolice status` and one-command `fpdebug` (`fashionpolice debug`) console commands to inspect live coverage or zip safe logs, configs, load order, and target NPC diagnostics into `SKSE\FashionPolice_Debug\`.
- **Persistent Disk Cache:** Saves analyzed armor geometry profiles to `Data/SKSE/Plugins/FashionPolice/cache/armor_coverage_v3.bin` so each armor piece is only scanned once.
- **MIT-Licensed Modder APIs:** Ships `FashionPolice.psc` (Papyrus) and `FashionPoliceAPI.h` (C++ SKSE API v3 & v4 with stateless on-hover armor warmth previews).
- **Official Plug-and-Play Optional Addons:**
  - **Fashion Police - Survival Integration:** Zero-ESP FOMOD with an SE/AE SKSE warmth + live zero-SWF Item Card preview bridge (CC Survival Mode, Survival Mode Improved - SKSE, Starfrost, SunHelm SE/AE, The Frozen North) and standalone overrides (Frostfall, Hypothermia Plus SSE, Frostbite, SunHelm VR).
  - **Fashion Police - Animation Integration:** Auto-detecting FOMOD patching 13 popular OAR/DAR animation and expression packs (zero `.hkx` files redistributed, no Nemesis/Pandora re-run required).
