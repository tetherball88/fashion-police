#!/usr/bin/env python3
"""
Deterministic OAR/DAR Animation Integration patch generator & static validator for
Fashion Police - Animation Integration (Addons/AnimationIntegration).

Generates strictly non-destructive OAR `user.json` overrides and DAR `_conditions.txt`
overrides targeting `TT_FashionPolice.esp` factions/keywords, with zero `.hkx` files.

Usage:
  python Addons/AnimationIntegration/scripts/build_patches.py --validate-only
  python Addons/AnimationIntegration/scripts/build_patches.py --sources "<extracted_mods_dir>"
"""

from __future__ import annotations

import argparse
import copy
import json
import re
import shutil
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from typing import Any

FP_PLUGIN = "TT_FashionPolice.esp"

FP_FACTIONS = {
    "Modesty": "800",
    "SkinExposure": "801",
    "ExposedCleavage": "802",
    "ExposedBreasts": "803",
    "ExposedNipples": "804",
    "ExposedGenitals": "805",
    "ExposedButtocks": "806",
    "TransparentCleavage": "807",
    "TransparentBreasts": "808",
    "TransparentNipples": "809",
    "TransparentGenitals": "80A",
    "TransparentButtocks": "80B",
    "ExposedHands": "838",
    "OutfitFit": "850",
    "FitLegs": "854",
    "OutfitMaterial": "857",
    "Footwear": "858",
    "ContourFidelity": "859",
    "VisibleUnderwear": "85A",
    "Warmth": "85B",
    "Skirt": "85C",
    "HeelHeight": "85D",
}

FP_KEYWORDS = {
    "Part_Head": "810",
    "Part_Cloak": "811",
    "Part_Heels": "828",
    "Trim_FurFeather": "829",
    "Cut_Skirt": "82A",
}


def cond_in_faction(faction_key: str, *, negated: bool = False) -> dict[str, Any]:
    c: dict[str, Any] = {
        "condition": "IsInFaction",
        "requiredVersion": "1.0.0.0",
        "Faction": {
            "pluginName": FP_PLUGIN,
            "formID": FP_FACTIONS[faction_key],
        },
    }
    if negated:
        c["negated"] = True
    return c


def cond_faction_rank(
    faction_key: str,
    comparison: str,
    value: float,
    *,
    negated: bool = False,
) -> dict[str, Any]:
    c: dict[str, Any] = {
        "condition": "FactionRank",
        "requiredVersion": "1.0.0.0",
        "Faction": {
            "pluginName": FP_PLUGIN,
            "formID": FP_FACTIONS[faction_key],
        },
        "Comparison": comparison,
        "Numeric value": {"value": float(value)},
    }
    if negated:
        c["negated"] = True
    return c


def cond_worn_fp_keyword(kw_key: str, *, negated: bool = False) -> dict[str, Any]:
    c: dict[str, Any] = {
        "condition": "IsWornHasKeyword",
        "requiredVersion": "1.0.0.0",
        "Keyword": {
            "form": {
                "pluginName": FP_PLUGIN,
                "formID": FP_KEYWORDS[kw_key],
            }
        },
    }
    if negated:
        c["negated"] = True
    return c


def cond_and(children: list[dict[str, Any]], *, negated: bool = False) -> dict[str, Any]:
    c: dict[str, Any] = {
        "condition": "AND",
        "requiredVersion": "1.0.0.0",
        "Conditions": copy.deepcopy(children),
    }
    if negated:
        c["negated"] = True
    return c


def cond_or(children: list[dict[str, Any]], *, negated: bool = False) -> dict[str, Any]:
    c: dict[str, Any] = {
        "condition": "OR",
        "requiredVersion": "1.0.0.0",
        "Conditions": copy.deepcopy(children),
    }
    if negated:
        c["negated"] = True
    return c


def fp_is_eligible() -> dict[str, Any]:
    return cond_in_faction("Modesty")


def fp_is_bulky_or_heavy() -> dict[str, Any]:
    return cond_or([
        cond_faction_rank("OutfitFit", "==", 3.0),
        cond_and([
            cond_faction_rank("OutfitMaterial", "==", 1.0),
            cond_faction_rank("OutfitFit", ">=", 1.0),
        ]),
    ])


def fp_is_light_fitted() -> dict[str, Any]:
    return cond_and([
        fp_is_eligible(),
        cond_in_faction("OutfitFit"),
        cond_faction_rank("OutfitFit", "<=", 1.0),
        cond_faction_rank("OutfitMaterial", "==", 1.0, negated=True),
    ])


def fp_is_unarmored_cloth_or_skirt() -> dict[str, Any]:
    return cond_or([
        cond_faction_rank("OutfitFit", "==", 2.0),
        cond_in_faction("Skirt"),
        cond_and([
            fp_is_eligible(),
            cond_faction_rank("Modesty", "<=", 1.0),
        ]),
    ])


def fp_is_mage_cloth_or_skirt() -> dict[str, Any]:
    return cond_and([
        cond_or([
            cond_faction_rank("OutfitFit", "==", 2.0),
            cond_in_faction("Skirt"),
        ]),
        cond_faction_rank("OutfitFit", "==", 3.0, negated=True),
        cond_faction_rank("OutfitMaterial", "==", 1.0, negated=True),
        cond_faction_rank("OutfitMaterial", "==", 2.0, negated=True),
    ])


HEEL_TIERS: tuple[tuple[str, int | None], ...] = (
    ("7cm", 7),
    ("11cm", 11),
    ("Any", None),
)


def fp_is_high_heels(min_cm: int | None = 7, *, negated: bool = False) -> dict[str, Any]:
    if min_cm is None:
        return cond_faction_rank("Footwear", "==", 2.0, negated=negated)
    return cond_faction_rank("HeelHeight", ">=", float(min_cm), negated=negated)


def fp_is_wearing_skirt(*, negated: bool = False) -> dict[str, Any]:
    return cond_in_faction("Skirt", negated=negated)


def fp_is_cold_outfit(max_warmth: float = 55.0) -> dict[str, Any]:
    return cond_and([
        fp_is_eligible(),
        cond_faction_rank("Warmth", "<", max_warmth),
    ])


def fp_modesty_tier_at_most(max_tier: int) -> dict[str, Any]:
    return cond_and([
        fp_is_eligible(),
        cond_faction_rank("Modesty", "<=", float(max_tier)),
    ])


def fp_top_exposed(preset: str) -> dict[str, Any]:
    if preset == "explicit":
        return cond_or([
            cond_faction_rank("Modesty", "==", 0.0),
            cond_in_faction("ExposedNipples"),
        ])
    if preset == "strict":
        return cond_or([
            cond_in_faction("ExposedNipples"),
            cond_faction_rank("ExposedBreasts", ">=", 25.0),
            cond_faction_rank("TransparentNipples", ">=", 15.0),
            cond_faction_rank("TransparentBreasts", ">=", 25.0),
            cond_faction_rank("VisibleUnderwear", "==", 1.0),
            cond_faction_rank("VisibleUnderwear", "==", 3.0),
        ])
    return cond_or([
        cond_in_faction("ExposedNipples"),
        cond_faction_rank("ExposedBreasts", ">=", 45.0),
        cond_faction_rank("TransparentNipples", ">=", 30.0),
        cond_faction_rank("VisibleUnderwear", "==", 1.0),
        cond_faction_rank("VisibleUnderwear", "==", 3.0),
    ])


def fp_bottom_exposed(preset: str) -> dict[str, Any]:
    if preset == "explicit":
        return cond_or([
            cond_faction_rank("Modesty", "==", 0.0),
            cond_in_faction("ExposedGenitals"),
        ])
    if preset == "strict":
        return cond_or([
            cond_in_faction("ExposedGenitals"),
            cond_faction_rank("TransparentGenitals", ">=", 15.0),
            cond_faction_rank("VisibleUnderwear", "==", 2.0),
            cond_faction_rank("VisibleUnderwear", "==", 3.0),
        ])
    return cond_or([
        cond_in_faction("ExposedGenitals"),
        cond_faction_rank("TransparentGenitals", ">=", 30.0),
        cond_faction_rank("VisibleUnderwear", "==", 2.0),
        cond_faction_rank("VisibleUnderwear", "==", 3.0),
    ])


def fp_dffma_region_conditions(region: str, preset: str) -> list[dict[str, Any]]:
    top = fp_top_exposed(preset)
    bot = fp_bottom_exposed(preset)
    if region == "both":
        return [
            fp_is_eligible(),
            cond_or([
                cond_faction_rank("Modesty", "==", 0.0),
                cond_and([top, bot]),
            ]),
        ]
    if region == "top":
        bot_neg = copy.deepcopy(bot)
        bot_neg["negated"] = True
        return [fp_is_eligible(), top, bot_neg]
    if region == "bottom":
        top_neg = copy.deepcopy(top)
        top_neg["negated"] = True
        return [fp_is_eligible(), bot, top_neg]
    if region == "simple":
        return [
            fp_is_eligible(),
            cond_or([
                cond_faction_rank("Modesty", "==", 0.0),
                top,
                bot,
            ]),
        ]
    raise ValueError(f"Unknown DFFMA region: {region}")


def make_user_json_from_config(cfg: dict[str, Any], new_conditions: list[dict[str, Any]]) -> dict[str, Any]:
    out = copy.deepcopy(cfg)
    out.pop("name", None)
    out.pop("description", None)
    out["conditions"] = new_conditions
    return out


def collect_leaf_conditions(cond: dict[str, Any]) -> set[str]:
    if "Conditions" in cond:
        res: set[str] = set()
        for child in cond["Conditions"]:
            res |= collect_leaf_conditions(child)
        return res
    return {str(cond.get("condition", ""))}


def write_json(path: Path, payload: dict[str, Any]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as f:
        json.dump(payload, f, indent=4)
        f.write("\n")


def write_text(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def build_dffma(inspect_root: Path, addon_root: Path) -> int:
    src_mod = inspect_root / "Dynamic Feminine Female Modesty Animations 104374 4.30 2026-06-11T19-07Z VMSnJr9Kb"
    groups = [
        ("fomod/f/pc/modular", "KP_nudePC"),
        ("fomod/f/pc/simple", "KP_nudePC"),
        ("fomod/f/pc/gshover", "KP_nudePC"),
        ("fomod/f/pc/gshover_simp", "KP_nudePC"),
        ("fomod/f/npc/modular", "KP_nudeNPC"),
        ("fomod/f/npc/simple", "KP_nudeNPC"),
        ("fomod/f/npc/gshover", "KP_nudeNPC"),
        ("fomod/f/npc/gshover_simp", "KP_nudeNPC"),
    ]
    count = 0
    for preset in ("standard", "strict", "explicit"):
        out_base = addon_root / f"01_DFFMA_{preset.capitalize()}" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer"
        for grp_rel, oar_root_name in groups:
            grp_dir = src_mod / grp_rel / "Meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / oar_root_name
            for cfg_path in sorted(grp_dir.glob("*/config.json")):
                sub_name = cfg_path.parent.name
                if re.fullmatch(r"(npc|nude)_[a-e]", sub_name, re.IGNORECASE):
                    continue
                lower = sub_name.lower()
                if "asimple" in lower or "asimpl" in lower:
                    region = "simple"
                elif "both" in lower:
                    region = "both"
                elif "top" in lower:
                    region = "top"
                elif "bottom" in lower:
                    region = "bottom"
                else:
                    raise RuntimeError(f"Unclassified DFFMA submod: {oar_root_name}/{sub_name}")

                cfg = json.loads(cfg_path.read_text(encoding="utf-8-sig"))
                kept: list[dict[str, Any]] = []
                for c in cfg.get("conditions", []):
                    leaves = collect_leaf_conditions(c)
                    if leaves and leaves.issubset({"IsWornInSlotHasKeyword", "IsWornHasKeyword"}):
                        continue
                    kept.append(copy.deepcopy(c))
                kept.extend(fp_dffma_region_conditions(region, preset))
                write_json(out_base / oar_root_name / sub_name / "user.json", make_user_json_from_config(cfg, kept))
                count += 1
    return count


def is_evg_naked_block(cond: dict[str, Any]) -> bool:
    if cond.get("condition") != "OR" or not cond.get("negated"):
        return False
    children = cond.get("Conditions", [])
    if len(children) != 2:
        return False
    forms = set()
    for ch in children:
        if ch.get("condition") != "IsWornHasKeyword":
            return False
        f = ch.get("Keyword", {}).get("form", {})
        forms.add(str(f.get("formID", "")).upper())
    return forms == {"6C0EC", "A8657"}


def build_evg_modesty(inspect_root: Path, addon_root: Path) -> int:
    evg_root = inspect_root / "EVG Conditional Idles-34006-1-51-1717175145" / "00 Core" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "EVGCI"
    ext_root = inspect_root / "EVG conditionals extended-85691-1-6-1742080971" / "EVG Conditionals extended" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "EVGConditionalsExtended"

    count = 0
    for preset, max_tier in (("Standard", 1), ("Strict", 2)):
        evg_out = addon_root / f"02_EVGCI_Modesty_{preset}" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "EVGCI"
        for sub in ("NPC Modesty F", "NPC Modesty M", "Player Modesty F", "Player Modesty M"):
            cfg = json.loads((evg_root / sub / "config.json").read_text(encoding="utf-8-sig"))
            replaced = False
            new_conds = []
            for c in cfg.get("conditions", []):
                if is_evg_naked_block(c):
                    new_conds.append(fp_modesty_tier_at_most(max_tier))
                    replaced = True
                else:
                    new_conds.append(copy.deepcopy(c))
            if not replaced:
                raise RuntimeError(f"Expected EVG naked block not found in EVGCI/{sub}")
            write_json(evg_out / sub / "user.json", make_user_json_from_config(cfg, new_conds))
            count += 1

        ext_out = addon_root / f"03_EVGExt_Modesty_{preset}" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "EVGConditionalsExtended"
        for cfg_path in sorted(ext_root.glob("*/config.json")):
            sub = cfg_path.parent.name
            if "modesty" not in sub.lower():
                continue
            cfg = json.loads(cfg_path.read_text(encoding="utf-8-sig"))
            replaced = False
            new_conds = []
            for c in cfg.get("conditions", []):
                if is_evg_naked_block(c):
                    new_conds.append(fp_modesty_tier_at_most(max_tier))
                    replaced = True
                else:
                    new_conds.append(copy.deepcopy(c))
            if not replaced:
                raise RuntimeError(f"Expected EVG naked block not found in EVGConditionalsExtended/{sub}")
            write_json(ext_out / sub / "user.json", make_user_json_from_config(cfg, new_conds))
            count += 1

    cold_fp_out = addon_root / "02b_EVGCI_Cold_FPOnly" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "EVGCI"
    cold_surv_out = addon_root / "02b_EVGCI_Cold_Survival" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "EVGCI"
    for sub in ("NPC Cold", "Player Cold"):
        cfg = json.loads((evg_root / sub / "config.json").read_text(encoding="utf-8-sig"))

        # Mode A: Pure Fashion Police Warmth (no FP Survival Integration)
        fp_conds: list[dict[str, Any]] = []
        replaced_fp = False
        for c in cfg.get("conditions", []):
            if not replaced_fp and c.get("condition") == "OR" and c.get("Conditions"):
                first = c["Conditions"][0]
                if first.get("condition") == "AND" and any(
                    ch.get("condition") == "CurrentWeatherHasFlag" for ch in first.get("Conditions", [])
                ):
                    snow_flag = next(
                        copy.deepcopy(ch)
                        for ch in first["Conditions"]
                        if ch.get("condition") == "CurrentWeatherHasFlag"
                    )
                    fp_conds.append(cond_and([snow_flag, fp_is_cold_outfit(55.0)]))
                    replaced_fp = True
                    continue
            fp_conds.append(copy.deepcopy(c))
        if not replaced_fp:
            raise RuntimeError(f"Expected weather/survival OR block not found in EVGCI/{sub}")
        write_json(cold_fp_out / sub / "user.json", make_user_json_from_config(cfg, fp_conds))
        count += 1

        # Mode B: Defer to FP-powered Survival mod (gate only the Snow-weather branch on FP Warmth)
        surv_conds = copy.deepcopy(cfg.get("conditions", []))
        patched_surv = False
        for c in surv_conds:
            if not patched_surv and c.get("condition") == "OR" and c.get("Conditions"):
                first = c["Conditions"][0]
                if first.get("condition") == "AND" and any(
                    ch.get("condition") == "CurrentWeatherHasFlag" for ch in first.get("Conditions", [])
                ):
                    first["Conditions"].append(fp_is_cold_outfit(55.0))
                    patched_surv = True
                    break
        if not patched_surv:
            raise RuntimeError(f"Expected weather/survival OR block not found in EVGCI/{sub}")
        write_json(cold_surv_out / sub / "user.json", make_user_json_from_config(cfg, surv_conds))
        count += 1

    return count


def build_cata(inspect_root: Path, addon_root: Path) -> int:
    cata_root = inspect_root / "Conditional Armor Type Animations-51507-1-3c-1687702364" / "Conditional Armor Type Animations" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "CATA"
    out_root = addon_root / "04_CATA" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "CATA"
    count = 0

    for sub in ("Heavy Armor", "Light Armor", "No armor", "No armor Mage"):
        cfg = json.loads((cata_root / sub / "config.json").read_text(encoding="utf-8-sig"))
        new_conds: list[dict[str, Any]] = []
        inserted_fp = False
        for c in cfg.get("conditions", []):
            leaves = collect_leaf_conditions(c)
            if leaves == {"IsWornInSlotHasKeyword"}:
                if not inserted_fp:
                    if sub == "Heavy Armor":
                        new_conds.append(fp_is_bulky_or_heavy())
                    elif sub == "Light Armor":
                        new_conds.append(fp_is_light_fitted())
                    elif sub == "No armor":
                        new_conds.append(fp_is_unarmored_cloth_or_skirt())
                    elif sub == "No armor Mage":
                        new_conds.append(fp_is_mage_cloth_or_skirt())
                    inserted_fp = True
                continue
            new_conds.append(copy.deepcopy(c))
        if not inserted_fp:
            raise RuntimeError(f"Expected armor keyword condition not found in CATA/{sub}")
        write_json(out_root / sub / "user.json", make_user_json_from_config(cfg, new_conds))
        count += 1
    return count


def build_mfsao(inspect_root: Path, addon_root: Path) -> int:
    src_root = inspect_root / "Modern Female Sitting Overhaul OAR-85599-2-0-1741077172" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB MFSAO"
    count = 0

    for tier_suffix, min_cm in HEEL_TIERS:
        out_root = addon_root / f"05_SDB_MFSAO_{tier_suffix}" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB MFSAO"
        for cfg_path in sorted(src_root.glob("*/config.json")):
            sub = cfg_path.parent.name
            cfg = json.loads(cfg_path.read_text(encoding="utf-8-sig"))
            new_conds: list[dict[str, Any]] = []
            replaced_any = False
            for c in cfg.get("conditions", []):
                if c.get("condition") == "IsWornInSlotHasKeyword":
                    edid = str(c.get("Keyword", {}).get("editorID", ""))
                    neg = bool(c.get("negated", False))
                    if edid.lower() == "highheel":
                        new_conds.append(fp_is_high_heels(min_cm, negated=neg))
                        replaced_any = True
                        continue
                    if edid.lower() == "armorheavy":
                        new_conds.append(fp_is_bulky_or_heavy())
                        replaced_any = True
                        continue
                    if edid.lower() == "armorlight":
                        new_conds.append(fp_is_light_fitted())
                        replaced_any = True
                        continue
                new_conds.append(copy.deepcopy(c))
            if not replaced_any:
                raise RuntimeError(f"No HighHeel/Armor keyword replaced in SDB MFSAO/{sub}")
            write_json(out_root / sub / "user.json", make_user_json_from_config(cfg, new_conds))
            count += 1
    return count


def build_walk_with_elegance(inspect_root: Path, addon_root: Path) -> int:
    src_root = inspect_root / "Walk with elegance - OAR-96044-2-1-1694602715" / "data" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "WalkWithElegance"
    out_root = addon_root / "06_WalkWithElegance" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "WalkWithElegance"

    targets = {
        "LDress": fp_is_wearing_skirt(),
        "LDressF": fp_is_wearing_skirt(),
        "LDressM": fp_is_wearing_skirt(),
        "HeavyArmor": fp_is_bulky_or_heavy(),
        "HeavyArmorF": fp_is_bulky_or_heavy(),
        "HeavyArmorM": fp_is_bulky_or_heavy(),
        "LightArmor": fp_is_light_fitted(),
        "LightArmorF": fp_is_light_fitted(),
        "LightArmorM": fp_is_light_fitted(),
    }
    count = 0
    for sub, fp_cond in targets.items():
        cfg = json.loads((src_root / sub / "config.json").read_text(encoding="utf-8-sig"))
        new_conds: list[dict[str, Any]] = []
        replaced = False
        for c in cfg.get("conditions", []):
            leaves = collect_leaf_conditions(c)
            if leaves == {"IsWornHasKeyword"}:
                if not replaced:
                    new_conds.append(copy.deepcopy(fp_cond))
                    replaced = True
                continue
            new_conds.append(copy.deepcopy(c))
        if not replaced:
            raise RuntimeError(f"Expected ArmorFrameWork keyword block not found in WalkWithElegance/{sub}")
        write_json(out_root / sub / "user.json", make_user_json_from_config(cfg, new_conds))
        count += 1

    heels_cfg = json.loads((src_root / "Heels" / "config.json").read_text(encoding="utf-8-sig"))
    for tier_suffix, min_cm in HEEL_TIERS:
        heels_out = addon_root / f"06b_WalkWithElegance_Heels_{tier_suffix}" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "WalkWithElegance" / "Heels"
        new_conds = []
        replaced = False
        for c in heels_cfg.get("conditions", []):
            leaves = collect_leaf_conditions(c)
            if leaves == {"IsWornHasKeyword"}:
                if not replaced:
                    new_conds.append(fp_is_high_heels(min_cm))
                    replaced = True
                continue
            new_conds.append(copy.deepcopy(c))
        if not replaced:
            raise RuntimeError("Expected ArmorFrameWork keyword block not found in WalkWithElegance/Heels")
        write_json(heels_out / "user.json", make_user_json_from_config(heels_cfg, new_conds))
        count += 1
    return count


def build_regnante_dress(inspect_root: Path, addon_root: Path) -> int:
    src_root = inspect_root / "Regnante Animations Standalone Dress Variants OAR-75454-1-4-1754450097" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB Regnante Dress"
    out_root = addon_root / "07_SDB_Regnante_Dress" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB Regnante Dress"

    sub = "1 Dress Movement All"
    cfg = json.loads((src_root / sub / "config.json").read_text(encoding="utf-8-sig"))
    new_conds: list[dict[str, Any]] = []
    replaced = False
    for c in cfg.get("conditions", []):
        if c.get("condition") == "OR" and "Conditions" in c and not replaced:
            new_conds.append(fp_is_wearing_skirt())
            replaced = True
            continue
        new_conds.append(copy.deepcopy(c))
    if not replaced:
        raise RuntimeError("Expected main OR block in SDB Regnante Dress/1 Dress Movement All")
    write_json(out_root / sub / "user.json", make_user_json_from_config(cfg, new_conds))
    return 1


def build_dfwi(inspect_root: Path, addon_root: Path) -> int:
    src_root = inspect_root / "Dynamic Female Weather Idles - OAR-98493-1-6-1750379519" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB DFWI"
    fp_out = addon_root / "08_SDB_DFWI_FPOnly" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB DFWI"
    surv_out = addon_root / "08_SDB_DFWI_Survival" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "SDB DFWI"
    count = 0

    for cfg_path in sorted(src_root.glob("*/config.json")):
        sub = cfg_path.parent.name
        cfg = json.loads(cfg_path.read_text(encoding="utf-8-sig"))

        if sub.lower().startswith("snow"):
            # Mode A: Pure FP Warmth (strips SunHelm Warm/Cold so unpatched SunHelm never contradicts FP)
            fp_conds: list[dict[str, Any]] = []
            replaced_fp = False
            for c in cfg.get("conditions", []):
                if not replaced_fp and c.get("condition") == "AND":
                    children = c.get("Conditions", [])
                    has_sunhelm_or_snow = any(
                        ch.get("condition") == "OR"
                        and any(g.get("condition") == "CurrentWeatherHasFlag" for g in ch.get("Conditions", []))
                        for ch in children
                    )
                    if has_sunhelm_or_snow:
                        snow_flag = next(
                            copy.deepcopy(g)
                            for ch in children
                            if ch.get("condition") == "OR"
                            for g in ch.get("Conditions", [])
                            if g.get("condition") == "CurrentWeatherHasFlag"
                        )
                        fp_conds.append(cond_and([snow_flag, fp_is_cold_outfit(55.0)]))
                        replaced_fp = True
                        continue
                fp_conds.append(copy.deepcopy(c))
            if not replaced_fp:
                raise RuntimeError(f"Expected Snow/SunHelm block not found in SDB DFWI/{sub}")
            write_json(fp_out / sub / "user.json", make_user_json_from_config(cfg, fp_conds))
            count += 1

            # Mode B: Survival Integration mode (keeps SunHelm Warm/Cold; gates Snow-weather branch on FP Warmth)
            surv_conds = copy.deepcopy(cfg.get("conditions", []))
            patched_surv = False
            for c in surv_conds:
                if not patched_surv and c.get("condition") == "AND":
                    for ch in c.get("Conditions", []):
                        if ch.get("condition") == "OR":
                            or_list = ch.get("Conditions", [])
                            for idx, g in enumerate(or_list):
                                if g.get("condition") == "CurrentWeatherHasFlag":
                                    or_list[idx] = cond_and([copy.deepcopy(g), fp_is_cold_outfit(55.0)])
                                    patched_surv = True
                                    break
                        if patched_surv:
                            break
            if not patched_surv:
                raise RuntimeError(f"Expected Snow/SunHelm block not found in SDB DFWI/{sub}")
            write_json(surv_out / sub / "user.json", make_user_json_from_config(cfg, surv_conds))
            count += 1
        else:
            # Rain / Ash: identical headwear gate in both variants
            base_conds: list[dict[str, Any]] = []
            for c in cfg.get("conditions", []):
                if (
                    c.get("condition") == "IsWornInSlotHasKeyword"
                    and float(c.get("Slot", {}).get("value", -1.0)) == 0.0
                    and str(c.get("Keyword", {}).get("editorID", "")).lower() in ("armorheavy", "armorlight")
                ):
                    continue
                base_conds.append(copy.deepcopy(c))
            base_conds.append(cond_worn_fp_keyword("Part_Head", negated=True))
            write_json(fp_out / sub / "user.json", make_user_json_from_config(cfg, base_conds))
            write_json(surv_out / sub / "user.json", make_user_json_from_config(cfg, base_conds))
            count += 2
    return count


def build_take_a_seat(inspect_root: Path, addon_root: Path) -> int:
    src_root = inspect_root / "Take a Seat - OAR Animations-54193-1-01-1685814645" / "Take_a_Seat_OAR" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "Take a Seat"
    out_root = addon_root / "09_TakeASeat" / "meshes" / "actors" / "character" / "animations" / "OpenAnimationReplacer" / "Take a Seat"
    count = 0

    for i in range(1, 8):
        sub = f"Sitting Animation {i}"
        cfg = json.loads((src_root / sub / "config.json").read_text(encoding="utf-8-sig"))
        new_conds = copy.deepcopy(cfg.get("conditions", []))
        new_conds.append(fp_is_wearing_skirt(negated=True))
        new_conds.append(cond_faction_rank("OutfitFit", "==", 3.0, negated=True))
        write_json(out_root / sub / "user.json", make_user_json_from_config(cfg, new_conds))
        count += 1
    return count


def build_conditional_hh_dar(inspect_root: Path, addon_root: Path) -> int:
    pattern = re.compile(r'IsWornHasKeyword\(\s*"CondHHW\.esp"\s*\|\s*0x0*800\s*\)', re.IGNORECASE)

    specs = [
        ("10_CondHH_Walk_Standard", inspect_root / "Conditional HH Walk-75174-1-1-3-1683007049" / "Conditional HH Walk ver A" / "meshes"),
        ("10b_CondHH_Walk_Mixed", inspect_root / "Conditional HH Walk-75174-1-1-3-1683007049" / "Conditional HH Walk ver mixed" / "meshes"),
        ("11_CondHH_Sitting", inspect_root / "Conditional HH Sitting-76557-1-1-3-1683007341" / "Conditional HH Sitting" / "meshes"),
        ("12_CondHH_Idles_Ver1", inspect_root / "Conditional HH Idles-77666-1-1-3-1683007271" / "Conditional HH Idles ver1" / "Meshes"),
        ("12b_CondHH_Idles_Ver2", inspect_root / "Conditional HH Idles-77666-1-1-3-1683007271" / "Conditional HH Idles ver2" / "Meshes"),
        ("12c_CondHH_Idles_Ver3", inspect_root / "Conditional HH Idles-77666-1-1-3-1683007271" / "Conditional HH Idles ver3" / "Meshes"),
    ]
    count = 0
    for tier_suffix, min_cm in HEEL_TIERS:
        replacement = (
            f'IsInFaction("{FP_PLUGIN}" | 0x00085D)'
            if min_cm is None
            else f'NOT IsFactionRankLessThan({min_cm}, "{FP_PLUGIN}" | 0x00085D)'
        )
        for out_folder, src_meshes in specs:
            for cond_file in sorted(src_meshes.rglob("_conditions.txt")):
                raw = cond_file.read_text(encoding="utf-8-sig")
                updated, n = pattern.subn(replacement, raw)
                if n == 0:
                    raise RuntimeError(f"Expected CondHHW.esp keyword not found in {cond_file}")
                rel = cond_file.relative_to(src_meshes)
                write_text(addon_root / f"{out_folder}_{tier_suffix}" / "meshes" / rel, updated.strip() + "\n")
                count += 1
    return count


def load_valid_fp_form_ids(spriggit_dir: Path) -> dict[str, set[str]]:
    factions: set[str] = set()
    keywords: set[str] = set()
    for p in (spriggit_dir / "Factions").glob("*.yaml"):
        m = re.search(r"FormKey:\s*([0-9A-Fa-f]{6}):TT_FashionPolice\.esp", p.read_text(encoding="utf-8"))
        if m:
            factions.add(f"{int(m.group(1), 16):X}")
    for p in (spriggit_dir / "Keywords").glob("*.yaml"):
        m = re.search(r"FormKey:\s*([0-9A-Fa-f]{6}):TT_FashionPolice\.esp", p.read_text(encoding="utf-8"))
        if m:
            keywords.add(f"{int(m.group(1), 16):X}")
    return {"factions": factions, "keywords": keywords}


def validate_addon(addon_root: Path, spriggit_dir: Path) -> list[str]:
    errors: list[str] = []
    valid = load_valid_fp_form_ids(spriggit_dir)
    if not valid["factions"] or not valid["keywords"]:
        errors.append(f"Failed to load TT_FashionPolice.esp FormIDs from {spriggit_dir}")
        return errors

    # 1. Zero .hkx files anywhere under addon_root
    for hkx in addon_root.rglob("*.hkx"):
        errors.append(f"Forbidden .hkx binary found: {hkx}")

    # 2. Validate FOMOD XML & folder mappings
    info_xml = addon_root / "fomod" / "info.xml"
    mod_xml = addon_root / "fomod" / "ModuleConfig.xml"
    if not info_xml.exists() or not mod_xml.exists():
        errors.append("Missing fomod/info.xml or fomod/ModuleConfig.xml")
    else:
        ET.parse(info_xml)
        tree = ET.parse(mod_xml)
        referenced: set[str] = set()
        for folder in tree.findall(".//folder"):
            src = folder.attrib["source"]
            referenced.add(src)
            fp = addon_root / src
            if not fp.is_dir():
                errors.append(f"ModuleConfig.xml references missing folder: {src}")
            elif not any(fp.rglob("*")):
                errors.append(f"ModuleConfig.xml references empty folder: {src}")
        for child in addon_root.iterdir():
            if child.is_dir() and re.match(r"^\d{2}", child.name) and child.name not in referenced:
                errors.append(f"Orphaned numbered FOMOD folder not referenced in ModuleConfig.xml: {child.name}")

    # 3. Validate every OAR user.json
    removable_factions = {
        v.upper()
        for k, v in FP_FACTIONS.items()
        if k not in ("Modesty", "SkinExposure", "Footwear", "ContourFidelity", "Warmth")
    }

    def check_cond_list(
        conds: list[dict[str, Any]],
        file_label: str,
        parent_in_factions: set[str],
        is_and_scope: bool,
    ) -> None:
        local_in_factions = set(parent_in_factions)
        if is_and_scope:
            for c in conds:
                if c.get("disabled") or c.get("negated"):
                    continue
                if c.get("condition") == "IsInFaction":
                    fac = c.get("Faction", {})
                    if fac.get("pluginName") == FP_PLUGIN:
                        local_in_factions.add(str(fac.get("formID", "")).upper().lstrip("0") or "0")

        for c in conds:
            if c.get("disabled"):
                continue
            ctype = c.get("condition", "")
            if ctype in ("AND", "OR"):
                check_cond_list(c.get("Conditions", []), file_label, local_in_factions, ctype == "AND")
            elif ctype == "IsInFaction":
                fac = c.get("Faction", {})
                if fac.get("pluginName") == FP_PLUGIN:
                    fid = f"{int(str(fac.get('formID', '0')), 16):X}"
                    if fid not in valid["factions"]:
                        errors.append(f"{file_label}: Unknown FP faction FormID 0x{fid}")
            elif ctype == "FactionRank":
                fac = c.get("Faction", {})
                if fac.get("pluginName") == FP_PLUGIN:
                    fid = f"{int(str(fac.get('formID', '0')), 16):X}"
                    if fid not in valid["factions"]:
                        errors.append(f"{file_label}: Unknown FP faction FormID 0x{fid}")
                    comp = c.get("Comparison", "")
                    if comp in ("<", "<="):
                        if "800" not in local_in_factions:
                            errors.append(
                                f"{file_label}: Unguarded FactionRank(0x{fid} {comp}) missing IsInFaction(FP_ModestyFaction)"
                            )
                        if fid in removable_factions and fid not in local_in_factions:
                            errors.append(
                                f"{file_label}: Unguarded removable FactionRank(0x{fid} {comp}) missing IsInFaction(0x{fid})"
                            )
            elif ctype == "IsWornHasKeyword":
                kw = c.get("Keyword", {}).get("form", {})
                if kw.get("pluginName") == FP_PLUGIN:
                    kid = f"{int(str(kw.get('formID', '0')), 16):X}"
                    if kid not in valid["keywords"]:
                        errors.append(f"{file_label}: Unknown FP keyword FormID 0x{kid}")

    user_jsons = sorted(addon_root.rglob("user.json"))
    if not user_jsons:
        errors.append("No OAR user.json files found in Addons/AnimationIntegration")
    for jp in user_jsons:
        if "Build" in jp.parts:
            continue
        data = json.loads(jp.read_text(encoding="utf-8"))
        check_cond_list(data.get("conditions", []), str(jp.relative_to(addon_root)), set(), True)

    # 4. Validate DAR _conditions.txt files
    dar_files = sorted(addon_root.rglob("_conditions.txt"))
    if not dar_files:
        errors.append("No DAR _conditions.txt files found in Addons/AnimationIntegration")
    for dp in dar_files:
        if "Build" in dp.parts:
            continue
        txt = dp.read_text(encoding="utf-8")
        if "CondHHW.esp" in txt:
            errors.append(f"{dp.relative_to(addon_root)}: Residual CondHHW.esp reference")
        for m in re.finditer(r'"TT_FashionPolice\.esp"\s*\|\s*0x([0-9A-Fa-f]+)', txt):
            kid = f"{int(m.group(1), 16):X}"
            if kid not in valid["keywords"] and kid not in valid["factions"]:
                errors.append(f"{dp.relative_to(addon_root)}: Unknown FP FormID 0x{kid}")

    return errors


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--validate-only", action="store_true", help="Only run static validation without regenerating.")
    parser.add_argument("--sources", type=str, default="", help="Path to extracted upstream animation mod folders.")
    args = parser.parse_args()

    addon_root = Path(__file__).resolve().parent.parent
    repo_root = addon_root.parent.parent
    spriggit_dir = repo_root / ".spriggit" / "TT_FashionPolice.esp"

    if not args.validate_only:
        if not args.sources:
            print("ERROR: --sources <dir> is required unless --validate-only is set.", file=sys.stderr)
            return 2
        inspect_root = Path(args.sources)
        for child in addon_root.iterdir():
            if child.is_dir() and re.match(r"^(0[1-9]|1[0-2])", child.name):
                shutil.rmtree(child)

        counts = {
            "DFFMA (3 presets x PC+NPC modular/simple/gshover)": build_dffma(inspect_root, addon_root),
            "EVGCI + EVGExt (Modesty 2 presets + Cold)": build_evg_modesty(inspect_root, addon_root),
            "CATA": build_cata(inspect_root, addon_root),
            "SDB MFSAO": build_mfsao(inspect_root, addon_root),
            "WalkWithElegance": build_walk_with_elegance(inspect_root, addon_root),
            "SDB Regnante Dress": build_regnante_dress(inspect_root, addon_root),
            "SDB DFWI": build_dfwi(inspect_root, addon_root),
            "Take a Seat": build_take_a_seat(inspect_root, addon_root),
            "Conditional HH Walk/Sitting/Idles (DAR)": build_conditional_hh_dar(inspect_root, addon_root),
        }
        print("=== Generated Patch Files ===")
        for k, v in counts.items():
            print(f"  {k}: {v} file(s)")
        print(f"  TOTAL: {sum(counts.values())} patch file(s)")

    errors = validate_addon(addon_root, spriggit_dir)
    if errors:
        print(f"\n[FAIL] Validation failed with {len(errors)} error(s):")
        for e in errors[:30]:
            print("  -", e)
        return 1

    print("\n[OK] Static validation passed (0 errors: all FormIDs verified, zero unguarded < / <= checks, FOMOD XML valid, zero .hkx files).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
