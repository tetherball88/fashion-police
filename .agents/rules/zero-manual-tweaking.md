# Hard Rule: Zero Manual Number Tweaking, Per-Armor Overrides, or ML Calibration

This rule is mandatory and always active across `Fashion Police Dev`. Breaking any item below is strictly forbidden.

1. **NEVER Add Per-Armor Overrides or Ad-Hoc Hacks**
   - Never add or adjust per-armor special cases, FormID exceptions, or `if/else` patches to chase individual armors, `samples/` failures, or synthetic unit-test edge cases.
   - Zero offline training, calibration sweeps, or generated prototype headers: all classification must run deterministically at runtime (`< 5-15 ms` per cold NIF+DDS piece) directly from 3D NIF geometry and decoded DDS textures.

2. **Exact Skyrim GPU Shader Math & Physics**
   - `MaterialPhysics` must evaluate Skyrim's actual shader rules strictly and uniformly (`Lighting.hlsl` sampling `Normal.a` when Slot 5 `envMaskPath` is unbound while distinguishing BC1/non-alpha normal maps, TruePBR `RMAOS`, ENB Complex Material, `BSEffectShaderProperty`, and `NiAlphaProperty` blend/cutout modes) without ad-hoc overrides.

3. **Zero Runtime String, Slot, FormID, or ArmorType Cheats**
   - Never use EditorID, FormID, `.nif`/`.dds` path tokens, biped-slot masks, or `BGSBipedObjectForm::GetArmorType()` to infer material, rigidity, or garment category.
