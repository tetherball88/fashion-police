; MIT License - Public API Interop File (see LICENSE Section 4)
; Copyright (c) 2026 tetherball88
; Permission is granted to use, copy, compile against, and distribute this API
; script in third-party mods subject to retaining this notice.

ScriptName FashionPolice Hidden

; ============================================================================
; Native SKSE Bindings (tasklet-safe / non-delayed)
; ============================================================================

; Returns overall perceptual skin exposure in [0.0 .. 100.0] (100.0 = fully unclothed).
float Function GetOverallSkinExposure(Actor akActor) global native

; Returns overall perceptual contour fidelity in [0.0 .. 100.0] (100.0 = all curves visible/outlined).
float Function GetOverallContourFidelity(Actor akActor) global native

; Returns the 9-state ZoneState enum integer (0 .. 8) for the given zone (0 .. 15).
int Function GetZoneState(Actor akActor, int aiZone) global native

; Returns per-zone effective skin visibility V_z in [0.0 .. 1.0] (Bare + Transparent).
float Function GetZoneSkinVisibility(Actor akActor, int aiZone) global native

; Returns per-zone physically bare (uncovered) fraction (1 - C_z) in [0.0 .. 1.0].
float Function GetZoneBareExposure(Actor akActor, int aiZone) global native

; Returns per-zone transparency of the covering clothing (1 - O_z) in [0.0 .. 1.0] (0.0 if bare or opaque).
float Function GetZoneTransparency(Actor akActor, int aiZone) global native

; Returns per-zone continuous contour fidelity F_z in [0.0 .. 1.0].
float Function GetZoneContourFidelity(Actor akActor, int aiZone) global native

; Batch-returns all 16 zone skin visibilities (index 0 .. 15).
float[] Function GetAllZoneSkinVisibilities(Actor akActor) global native

; Batch-returns all 16 zone contour fidelities (index 0 .. 15).
float[] Function GetAllZoneContourFidelities(Actor akActor) global native

; Returns the dominant material name ("none", "soft", "hard", or "transparent") in aiZone.
string Function GetZoneMaterial(Actor akActor, int aiZone) global native

; Returns the dominant body part name ("none", "head", "cloak", "torso", "full_body", "arms", "pelvis", "legs", "feet") in aiZone.
string Function GetZoneGarment(Actor akActor, int aiZone) global native

; Returns true if the actor is currently wearing a visible garment covering asGarment (e.g. "torso", "FP_Part_Torso", "heels", "skirt", or "FP_Cut_Skirt").
bool Function IsWearingGarment(Actor akActor, string asGarment) global native

; Returns true if the actor is currently wearing any visible garment of material asMaterial (e.g. "transparent" or "FP_Mat_Transparent").
bool Function IsWearingMaterial(Actor akActor, string asMaterial) global native

; Returns the actor's ModestyTier integer (0=Naked, 1=Explicit, 2=Skimpy, 3=SemiCovered, 4=Covered).
int Function GetModestyTier(Actor akActor) global native

; Returns true if the actor is completely unclothed across torso and pelvic zones.
bool Function IsNaked(Actor akActor) global native

; Returns true if cleavage is physically bare (>= 5% uncovered).
bool Function HasCleavageExposed(Actor akActor) global native

; Returns true if breasts are physically bare (>= 5% uncovered or nipples bare).
bool Function HasBreastsExposed(Actor akActor) global native

; Returns true if nipple apexes specifically are physically bare.
bool Function HasNipplesExposed(Actor akActor) global native

; Returns true if genital apexes specifically are physically bare.
bool Function HasGenitalsExposed(Actor akActor) global native

; Returns true if buttocks are physically bare (>= 5% uncovered or apex bare).
bool Function HasButtocksExposed(Actor akActor) global native

; Returns true if cleavage skin is visible through translucent cloth (>= 5%).
bool Function HasCleavageTransparent(Actor akActor) global native

; Returns true if breast skin is visible through translucent cloth (>= 5%).
bool Function HasBreastsTransparent(Actor akActor) global native

; Returns true if nipple apexes are visible through translucent cloth (>= 5%).
bool Function HasNipplesTransparent(Actor akActor) global native

; Returns true if genital apexes are visible through translucent cloth (>= 5%).
bool Function HasGenitalsTransparent(Actor akActor) global native

; Returns true if buttocks skin is visible through translucent cloth (>= 5%).
bool Function HasButtocksTransparent(Actor akActor) global native

; Returns the actor's overall clothing fit tier (0=Tight, 1=Fitted, 2=Loose, 3=Bulky, 4=None/Naked).
int Function GetOutfitFit(Actor akActor) global native

; Returns per-zone clothing fit tier (0=Tight, 1=Fitted, 2=Loose, 3=Bulky, 4=None/Bare) for aiZone (0 .. 15).
int Function GetZoneFit(Actor akActor, int aiZone) global native

; Returns combined legs (thighs + calves) clothing fit tier (0=Tight, 1=Fitted, 2=Loose, 3=Bulky, 4=None/Bare).
int Function GetLegsFit(Actor akActor) global native

; Returns the actor's overall outfit material (0=Soft, 1=Hard, 2=Mixed, 3=Transparent, 4=None/Naked).
int Function GetOutfitMaterial(Actor akActor) global native

; Returns the actor's footwear style (0=Barefoot, 1=Flat, 2=HighHeels).
int Function GetFootwearStyle(Actor akActor) global native

; Returns true if the actor is currently wearing pitched high heels.
bool Function IsWearingHighHeels(Actor akActor) global native

; Returns the actor's effective heel height in centimeters (0 when barefoot/flat, 1..30 when wearing heels).
int Function GetHeelHeightCm(Actor akActor) global native

; Returns true if the actor is currently wearing a visible skirt, dress, or robe enclosing the inter-leg midline.
bool Function IsWearingSkirt(Actor akActor) global native

; Returns visible underwear state (0=None, 1=Top/Bra only, 2=Bottom/Panties only, 3=Both visible).
int Function GetVisibleUnderwear(Actor akActor) global native

; Returns true if akArmor is currently visible on the outside of akActor (not hidden under opaque layers).
bool Function IsArmorVisible(Actor akActor, Armor akArmor) global native

; Returns estimated thermal warmth / cold-weather protection in [0.0 .. 100.0].
float Function GetOutfitWarmth(Actor akActor) global native

; Returns true if akActor is an eligible non-excluded adult humanoid actor evaluated by Fashion Police
; (returns false for None, children, creatures, transformed beast forms, mannequins, or ExcludedNPCs).
bool Function IsEligibleActor(Actor akActor) global native

; Invalidates the cached outfit report for an actor and schedules recomputation.
Function InvalidateActor(Actor akActor) global native

; ============================================================================
; Anatomical Zone Indices (0 .. 15)
; ============================================================================
int Function ZONE_NECK() global
    return 0
EndFunction

int Function ZONE_UPPER_CHEST() global
    return 1
EndFunction

int Function ZONE_BREASTS() global
    return 2
EndFunction

int Function ZONE_CLEAVAGE() global
    return 3
EndFunction

int Function ZONE_MIDRIFF() global
    return 4
EndFunction

int Function ZONE_BACK_UPPER() global
    return 5
EndFunction

int Function ZONE_BACK_LOWER() global
    return 6
EndFunction

int Function ZONE_SHOULDERS() global
    return 7
EndFunction

int Function ZONE_UPPER_ARMS() global
    return 8
EndFunction

int Function ZONE_FOREARMS() global
    return 9
EndFunction

int Function ZONE_HANDS() global
    return 10
EndFunction

int Function ZONE_GROIN() global
    return 11
EndFunction

int Function ZONE_BUTTOCKS() global
    return 12
EndFunction

int Function ZONE_THIGHS() global
    return 13
EndFunction

int Function ZONE_CALVES() global
    return 14
EndFunction

int Function ZONE_FEET() global
    return 15
EndFunction

; ============================================================================
; Per-Zone State Constants (0 .. 8)
; ============================================================================
int Function STATE_BARE() global
    return 0
EndFunction

int Function STATE_EXPLICITLY_UNCOVERED() global
    return 1
EndFunction

int Function STATE_SHEER_SECOND_SKIN() global
    return 2
EndFunction

int Function STATE_SHEER_DRAPED() global
    return 3
EndFunction

int Function STATE_MICRO_SKIMPY() global
    return 4
EndFunction

int Function STATE_PARTIAL_REVEALING() global
    return 5
EndFunction

int Function STATE_OPAQUE_SECOND_SKIN() global
    return 6
EndFunction

int Function STATE_OPAQUE_FITTED() global
    return 7
EndFunction

int Function STATE_OPAQUE_BULKY() global
    return 8
EndFunction

; ============================================================================
; Modesty Tier Constants (0 .. 4, matches FP_ModestyFaction rank)
; ============================================================================
int Function MODESTY_NAKED() global
    return 0
EndFunction

int Function MODESTY_EXPLICIT() global
    return 1
EndFunction

int Function MODESTY_SKIMPY() global
    return 2
EndFunction

int Function MODESTY_SEMI_COVERED() global
    return 3
EndFunction

int Function MODESTY_COVERED() global
    return 4
EndFunction
