# Fashion Police — Showcase Image Style Guide & Prompt

Use this style spec to generate additional showcase cards (for Nexus Mods, GitHub, or release notes) that match `hero_banner.png` and sister mods **M.O.R.W.H.A** and **M.A.R.A.S**, while keeping all 3D outfit mesh + DDS texture renders **100% authentic and unaltered**.

---

## Reusable Generation Prompt

```text
Create crisp, authentic 2560×1440 (16:9) PNG showcase images (and optional 1300×372 Nexus header) from the raw Front + Back 3D outfit renders in FashionPolice-Core/Tools/TailorReport/public/report/renders/ and exact stats in report.json, rendered via headless Chrome (zero AI redrawing of meshes/textures and zero synthetic faces/heads/backgrounds).

Match the official Fashion Police visual style (sister aesthetic to M.O.R.W.H.A & M.A.R.A.S):
- Canvas: 2560×1440, deep obsidian slate gradient (#0c0f15 -> #090b10 -> #07090d) with subtle warm antique-gold radial top glow (rgba(196, 154, 78, 0.12)).
- Outer Frame: Double hairline inset border (22px outer + 5px inner) in antique gold (rgba(212, 175, 99, 0.28) and 0.10).
- Typography:
  - Titles / Card Headings / Badges: Cinzel (fallback: Palatino Linotype, Book Antiqua, Georgia, serif), uppercase, wide tracking.
  - Main titles use vertical antique-gold text gradient (#f8e6b8 -> #d8b263 -> #a88038) with a centered fading gold hairline rule underneath.
  - Subtitles / Labels / Feature Pills: Inter (fallback: Segoe UI, sans-serif), parchment white (#f4efe6) and warm silver (#b7b0a2).
  - Faction / Keyword Chips & Telemetry Values: JetBrains Mono (fallback: Consolas, monospace).
  - Top-right corner watermark: `FASHION POLICE` in Cinzel, rgba(216, 178, 99, 0.72), letter-spacing 5px.
- Unified Outfit Framing & SFW Masking Rules:
  - Always show unified Front + Back side-by-side raw 3D renders from TailorReport/CoverageInspectorCLI so full 360° mesh coverage is visible on every card.
  - Keep 100% of raw mesh/texture pixels sharp and unedited — never add AI-generated faces, heads, or fake backgrounds.
  - For sheer or revealing outfits, place minimal, surgical obsidian-and-gold SFW masks strictly over private parts (nipples and front groin apex only — never large blocks hiding the outfit; buttocks are fine).
  - Every displayed faction rank, keyword, and percentage must come directly from report.json.
  - Visually inspect every rendered PNG before finalizing.
```

---

## Gallery Lineup (`docs/images/`)

| File | Resolution | Purpose |
| :--- | :---: | :--- |
| `hero_banner.png` | `2560×1440` | Main 3-column unified Front + Back Nexus Mods cover banner |
| `nexus_header_1300x372.png` | `1300×372` | Nexus Mods page header banner |
| `01_blind_esp_vs_real_3d.png` | `2560×1440` | 3-column contrast: Vanilla ESP tags vs. Fashion Police 3D raycasts |
| `02_modesty_and_zones.png` | `2560×1440` | 4-column Modesty Tier & 16-zone telemetry showcase |
| `03_fit_and_silhouette.png` | `2560×1440` | 4-column Covered Fit Tiers (`Tight` → `Fitted` → `Loose` → `Bulky`) |
| `04_skirts_heels_and_sheer.png` | `2560×1440` | MORWHA-style dual panel with `HEEL PITCH DETAIL` & `SHEER MESH DETAIL` PiP callouts |
| `05_cold_warmth_spectrum.png` | `2560×1440` | 4-column ISO 9920 Cold Warmth spectrum (`16` → `41` → `80` → `100`) |
| `06_male_and_vanilla.png` | `2560×1440` | 4-column Male, Female, Vanilla & Modded body support showcase |
| `07_ecosystem_and_integrations.png` | `2560×1440` | Gold-bracket architecture & ecosystem diagram (OAR, Survival, SkyrimNet, MIT APIs) |
