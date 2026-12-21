Scriptname HypoPlayerListenerScript extends ReferenceAlias
{Attaches to player alias in Hypothermia Quest and receives OnObjectEquipped events to force applicable armor to reference aliases that assign keywords.}


Hypothermia Property HypoScript auto
HypoFireScan Property HypoFire auto
HypoTentsScript Property HypoTents auto
HypoSkyUIConfig	Property HypoConfig auto
RHSP_MeterUpdate Property RHSP_Meter auto

; ------------------------------------- RHSP

Actor pc
Race akRace

bool RHSP_warm2 = FALSE
bool RHSP_warm3 = FALSE
bool RHSP_warmExtra2 = FALSE
bool RHSP_cloak = FALSE
bool RHSP_hood  = FALSE
bool HYT_IsNord = FALSE
; ------------------------------------- RHSP

Spell Property HYTTrackerSpell auto
Spell Property zHypoWarmClothes2 auto
Spell Property zHypoWarmClothes3 auto
Spell Property zHypoWarmExtra2 auto
Spell Property zHypoWarmExtra3 auto
Spell Property zHypoWarmHood auto
Spell Property zHypoCloak auto

FormList Property HypoWarmApparel2 auto
FormList Property HypoWarmApparel3 auto
FormList Property HypoHoodedApparel auto						; not used

Keyword Property ArmorClothing auto
Keyword Property ClothingNecklace auto

; Foods and Effects
FormList Property HypoWarmingFoods auto
Ingredient Property Snowberry auto
Spell Property zHypoSoup auto
Spell Property zHypoSnowberry auto

; Globals
GlobalVariable Property HypoCaveTempAdjust auto
GlobalVariable Property HypoMineTempAdjust auto
GlobalVariable Property HypoFortTempAdjust auto
GlobalVariable Property HypoIceCaveTempAdjust auto
GlobalVariable Property HypoDwarvenTempAdjust auto
GlobalVariable Property HypoNordicTempAdjust auto
GlobalVariable Property HypoDebug auto

; Location Set Keywords
Keyword Property LocSetCave auto
Keyword Property LocSetCaveIce auto
Keyword Property LocSetDwarvenRuin auto
Keyword Property LocSetMilitaryCamp auto
Keyword Property LocSetMilitaryFort auto
Keyword Property LocSetNordicRuin auto

; Location Type Keywords
Keyword Property LocTypeMilitaryFort auto
Keyword Property LocTypeMine auto
Keyword Property LocTypeAnimalDen auto

; Current Location Variable
Location Property akLoc auto

Furniture campingLiteLog

; insulation values in fraction of protection
float inscloth1 = 0.20	;Base 		insulation of any cuirass / clothing
float inscloth2 = 0.10  ;additional insulation of Tier 2 cuirass / clothing
float inscloth3 = 0.15  ;additional insulation of Tier 3 cuirass / clothing
float insextra2 = 0.10	;not used
float insextra3 = 0.15	;Insulation of cloaks
float insboots 	= 0.05  ;Insulation of boots
float inshood 	= 0.10  ;Insulation of hoods
float RHSP_insu = 0.0


Event OnInit()
	
	GoToState("GETREADY")
	
	LoadCampingLiteLog()
	
	int x = 600
	while ( ( !HypoScript.Ready() || !pc ) && ( x != 0 ) )
		pc = GetReference() as Actor
		utility.wait(0.5)
		x -= 1
	endwhile

	Hyposcript.SetReady(False)
	
	GoToState("")
	
EndEvent


Event OnPlayerLoadGame()
	
	GotoState("GETREADY")
	
	LoadCampingLiteLog()
	
	int x = 600
	while ( !pc  && ( x != 0 ) )
		pc = GetReference() as Actor
		utility.wait(0.5)
		x -= 1
	endwhile
	
	AddSpellToPlayer(HYTTrackerSpell, "tracking spell")
	
	GotoState("")

EndEvent


Event OnRaceSwitchComplete()
  
		akRace = pc.GetRace()
  
		If akRace
			Hyposcript.SetRace(akRace)
			HYT_IsNord = (akRace == "NordRace")
		endif
			
endEvent


Event OnObjectEquipped(Form akBaseObject, ObjectReference akReference)

	Utility.Wait(0.1)
	
	if (akBaseObject as Armor)																											
		if ( HypoWarmApparel2.HasForm(akBaseObject) || akBaseObject.HasKeywordString("WarmClothes2") || akBaseObject.HasKeywordString("Warm"))
			RHSP_warm2 = TRUE
		elseif ( HypoWarmApparel3.HasForm(akBaseObject) || akBaseObject.HasKeywordString("WarmClothes3") || akBaseObject.HasKeywordString("VeryWarm"))
			RHSP_warm3 = TRUE
		endif

		if ( StringUtil.Find(akBaseObject.GetName(), "Hood") > -1 )				; Hoods
			RHSP_hood = TRUE
		endif

		if ( FashionPolice.IsEligibleActor(pc) )
			bool fpCloak = FashionPolice.IsWearingGarment(pc, "cloak")
			if ( fpCloak && !RHSP_cloak )
				pc.AddSpell(zHypoCloak, false)
				HypoScript.SetSaturationWetRate(0.0003)
				RHSP_cloak = TRUE
			elseif ( !fpCloak && RHSP_cloak )
				pc.RemoveSpell(zHypoCloak)
				HypoScript.SetSaturationWetRate(0.003)
				RHSP_cloak = FALSE
			endif
		elseif ( StringUtil.Find(akBaseObject.GetName(), "Cloak") > -1 || StringUtil.Find(akBaseObject.GetName(), "Cape") > -1 )			; Cloaks and Capes
			pc.AddSpell(zHypoCloak, false)
			HypoScript.SetSaturationWetRate(0.0003)
			RHSP_cloak = TRUE
		endif

		RHSP_insu = CalcInsulation(pc)
		HypoScript.SetInsulationFromArmor(RHSP_insu)
		HypoScript.SetPlayerFrostresist(pc.GetActorValue("FrostResist"))

	elseif (akBaseObject as Potion)
		if ( HypoWarmingFoods.HasForm(akBaseObject) )
			zHypoSoup.Cast(pc, pc)
		endif
		HypoScript.SetPlayerFrostresist(pc.GetActorValue("FrostResist"))

	elseif (akBaseObject as Ingredient)
		if ( akBaseObject == (Snowberry as Form) )
			zHypoSnowberry.Cast(pc, pc)
		endif

	elseif (akBaseObject as Light)
		HypoScript.SetPlayerIsWearingTorch(true)
	endif

EndEvent


Event OnObjectUnequipped(Form akBaseObject, ObjectReference akReference)

	if (akBaseObject as Armor)

		if ( HypoWarmApparel2.HasForm(akBaseObject) || akBaseObject.HasKeywordString("WarmClothes2") || akBaseObject.HasKeywordString("Warm") )
			if (!HypoWarmApparel2.HasForm(pc.GetWornForm(0x00000004)))
				RHSP_warm2 = FALSE
			endif
		elseif ( HypoWarmApparel3.HasForm(akBaseObject) || akBaseObject.HasKeywordString("WarmClothes3") || akBaseObject.HasKeywordString("VeryWarm"))
			if (!HypoWarmApparel3.HasForm(pc.GetWornForm(0x00000004)))
				RHSP_warm3 = FALSE
			endif
		endif
		
		if ( StringUtil.Find(akBaseObject.GetName(), "Hood") > -1 )				; Hoods - hooded robes (slot 0x1006) work with english version
			RHSP_hood = FALSE
		endif	
		
		if ( FashionPolice.IsEligibleActor(pc) )
			bool fpCloak = FashionPolice.IsWearingGarment(pc, "cloak")
			if ( fpCloak && !RHSP_cloak )
				pc.AddSpell(zHypoCloak, false)
				HypoScript.SetSaturationWetRate(0.0003)
				RHSP_cloak = TRUE
			elseif ( !fpCloak && RHSP_cloak )
				pc.RemoveSpell(zHypoCloak)
				HypoScript.SetSaturationWetRate(0.003)
				RHSP_cloak = FALSE
			endif
		elseif ( StringUtil.Find(akBaseObject.GetName(), "Cloak") > -1 || StringUtil.Find(akBaseObject.GetName(), "Cape") > -1 )			; Cloaks and Capes
			pc.RemoveSpell(zHypoCloak)
			HypoScript.SetSaturationWetRate(0.003)
			RHSP_cloak = FALSE
		endif

		RHSP_insu = CalcInsulation(pc)
		HypoScript.SetInsulationFromArmor(RHSP_insu)
		HypoScript.SetPlayerFrostresist(pc.GetActorValue("FrostResist"))
		
	elseif (akBaseObject as Light)
		HypoScript.SetPlayerIsWearingTorch(false)
	endif
	
EndEvent


Event OnLocationChange (Location akOldLoc, Location akNewLoc)
	
	akLoc = akNewLoc

	if ( pc.IsInInterior() )
		;Nordic Ruins
		if ( akLoc.HasKeyword(LocSetNordicRuin) )
			HypoScript.ModAmbientTemp(HypoNordicTempAdjust.GetValue())
		
		;Dwemer Ruins
		elseif ( akLoc.HasKeyword(LocSetDwarvenRuin) )
			HypoScript.ModAmbientTemp(HypoDwarvenTempAdjust.GetValue())
	
		;Forts
		elseif ( akLoc.HasKeyword(LocTypeMilitaryFort) || akLoc.HasKeyword(LocSetMilitaryFort) )
			HypoScript.ModAmbientTemp(HypoFortTempAdjust.GetValue())
	
		;Mine
		elseif ( akLoc.HasKeyword(LocTypeMine) )
			HypoScript.ModAmbientTemp(HypoMineTempAdjust.GetValue())

		;Ice Caves
		elseif ( akLoc.HasKeyword(LocSetCaveIce) )
			HypoScript.ModAmbientTemp(HypoIceCaveTempAdjust.GetValue())

		;Caves
		elseif ( akLoc.HasKeyword(LocSetCave) || akLoc.HasKeyword(LocTypeAnimalDen) )
			HypoScript.ModAmbientTemp(HypoCaveTempAdjust.GetValue())

		else
			HypoScript.ModAmbientTemp(0)
		endif
	endif

EndEvent


Event OnCellLoad()

	;Hyposcript.SetCellWasChanged()
	
EndEvent

;added on user request: sitting on the log from camping lite counts as being sheltered
Event OnSit(ObjectReference akFurniture)

	if ( akFurniture.GetBaseObject() == campingLiteLog )
		;Char sat down on McGuff's log
		HypoScript.SetTentType(3)
	endif
	
endEvent

Event OnGetUp(ObjectReference akFurniture)

	if ( akFurniture.GetBaseObject() == campingLiteLog )
		;Char got up from McGuff's log
		HypoScript.SetTentType(0)
	endif
  
endEvent


float Function CalcInsulation(actor akActor)

	; Fashion Police - Survival Integration: map ISO 9920 whole-outfit warmth [0..100]
	; onto Hypothermia Plus clothing insulation [0.0..0.65], preserving Khajiit racial bonus.
	if ( akActor && FashionPolice.IsEligibleActor(akActor) )
		float fpIns = (FashionPolice.GetOutfitWarmth(akActor) / 100.0) * 0.65
		if ( akActor.GetRace() == Hyposcript.KhajiitRace )
			fpIns += 0.10
		endif
		return fpIns
	endif

	float ins = 0.0

	;ARMOR/CLOTHING
	if ( akActor.WornHasKeyword(Hyposcript.ArmorCuirass) || akActor.WornHasKeyword(Hyposcript.ClothingBody) )
		ins += inscloth1
	endif

	;better ARMOR/CLOTHING additional insulation *on top of* inscloth1
	if ( RHSP_warm2 ) 																
		ins += inscloth2
	elseif ( RHSP_warm3 )															
		ins += inscloth3
	endif
	
	;not used
	if ( RHSP_warmExtra2 )															
		ins += insextra2
	endif
	
	;CLOAKS
	if ( RHSP_cloak )																
		ins += insextra3
	endif
	
	;BOOTS
	if ( akActor.WornHasKeyword(Hyposcript.ArmorBoots) || akActor.WornHasKeyword(Hyposcript.ClothingFeet) )
		ins += insboots
	endif
	
	;HOODS
	if ( akActor.WornHasKeyword(Hyposcript.ClothingHead) || RHSP_hood )				
		ins += inshood
	endif
	
	;RACE
	if ( akActor.GetRace() == Hyposcript.KhajiitRace )
		ins += 0.10
	endif
	
	return ins
	
EndFunction

Function AddSpellToPlayer(spell spelltoadd, string spellname)
	
	int iCount = 5
	
	if ( !pc.AddSpell(spelltoadd, false) ) 
	
		int x = iCount
		while ( (!pc.Removespell(spelltoadd)) && ( x != 0) )
			utility.wait(0.1)
			x -= 1
			if x == 0
				Info("HypothermiaPlus: Removing " + spellname + " failed." )
			endif	
		endwhile
	
		x = iCount
		while ( (!pc.AddSpell(spelltoadd, false)) && ( x != 0) )
			utility.wait(0.1)
			x -= 1
			if x == 0
				Info("HypothermiaPlus: Applying " + spellname + " failed." )
			endif	
		endwhile
	
	endif

EndFunction

Function InspectActor()	
	
	; cloaks are expected on biped slot 46, because
	; Winter is coming, Cloaks of Skyrim and Wet & Cold
	; all use slot 46.
	Armor back = pc.GetWornForm(0x00010000) as Armor
	Armor body = pc.GetWornForm(0x00000004) as Armor	; will have to check whether multi-slot-armor (e.g. slot 0x5) is detected
	Armor hood = pc.GetWornForm(0x00000001) as Armor
	Armor robe = pc.GetWornForm(0x00001006) as Armor
	Spell zWarmingFire = Game.GetFormFromFile(0x00005134, "Hypothermia.esp") as Spell
	
	float ins = 0.0
	
	if body
		if ( HypoWarmApparel2.HasForm(body) || body.HasKeywordString("WarmClothes2") || (body).HasKeywordString("Warm"))
			
			RHSP_warm2 = TRUE

		elseif ( HypoWarmApparel3.HasForm(body) || body.HasKeywordString("WarmClothes3") || body.HasKeywordString("VeryWarm"))

			RHSP_warm3 = TRUE

		endif
	endif
	
	if hood
		if ( pc.WornHasKeyword(HypoScript.ClothingHead) || StringUtil.Find( hood.GetName(), "Hood") > -1 || HypoHoodedApparel.HasForm(robe) )
			; should work without HypoHoodedApparel.hasForm
			RHSP_hood = TRUE

		endif
	endif
	
	if ( FashionPolice.IsEligibleActor(pc) )
		if ( FashionPolice.IsWearingGarment(pc, "cloak") )
			pc.AddSpell(zHypoCloak, false)
			RHSP_cloak = TRUE
			HypoScript.SetSaturationWetRate(0.0003)
		else
			pc.RemoveSpell(zHypoCloak)
			RHSP_cloak = FALSE
			HypoScript.SetSaturationWetRate(0.003)
		endif
	elseif back
		if ( StringUtil.Find(back.GetName(), "Cloak") > -1 || StringUtil.Find(back.GetName(), "Cape") > -1 )			; Cloaks and Capes
			pc.AddSpell(zHypoCloak, false)
			RHSP_cloak = TRUE
			HypoScript.SetSaturationWetRate(0.0003) ; the number is a fake, wetrate is now controlled by Hypothermia.psc

		else
			pc.removeSpell(zHypoCloak)
			RHSP_cloak = FALSE
			HypoScript.SetSaturationWetRate(0.003) ; the number is a fake, wetrate is now controlled by Hypothermia.psc
		endif		
	endif
	
	If pc.GetEquippedItemType(0) == 11
		HypoScript.SetPlayerIsWearingTorch(true)
	endif
	
	If ( pc.HasSpell(zWarmingFire) ) 
		HypoScript.SetPlayerIsNearFire(true)
	endif
		
	ins = CalcInsulation(pc)

	HypoScript.SetInsulationFromArmor(ins)
	HypoScript.SetPlayerFrostresist(pc.GetActorValue("FrostResist"))
	
EndFunction	

Function LoadCampingLiteLog()
	
	If Game.GetModByName("mcCampingLite.esp") != 255
		CampingLiteLog = Game.GetFormFromFile(0x0000A45F, "mcCampingLite.esp") as furniture
	endif	

EndFunction

Function Info(string sNote) 
	if HypoDebug.GetValue() == 1
		debug.notification(sNote)
	endif
EndFunction	


STATE GETREADY


	Event OnBeginState()

	EndEvent

	Event OnEndState()

		If !(HypoFire as Quest).IsRunning()
			(HypoFire as Quest).start()
		endif	
		
		If !(HypoTents as Quest).IsRunning()
			(HypoTents as Quest).start()
		endif
		
		InspectActor()
		
		HypoFire.RHSP_Autodetect()
		HypoTents.HypoTents_Autodetect()
		Hyposcript.RHSP_Autodetect()

		Hyposcript.LoadWorldspaces()
		Hyposcript.LocalizeScript()
		Hyposcript.RefreshSettings()
		
		Hyposcript.AnalyseWorldspace()
		HypoFire.StartUpdating()
		HypoTents.StartUpdating()
		HypoConfig.SetPresetVariableNames()

		If !(RHSP_Meter as Quest).IsRunning()
			(RHSP_Meter as Quest).start()
		endif		
		RHSP_Meter.StartUpdating()
		
		HypoConfig.AutoloadDefault()
		Hyposcript.StartUpdating()
		
	EndEvent	


	Event OnRaceSwitchComplete()

	EndEvent


	Event OnObjectEquipped(Form akBaseObject, ObjectReference akReference)

	EndEvent


	Event OnObjectUnequipped(Form akBaseObject, ObjectReference akReference)

	EndEvent


	Event OnLocationChange (Location akOldLoc, Location akNewLoc)			

	EndEvent


	Event OnCellLoad()
		
	EndEvent
	
	
	Event OnSit(ObjectReference akFurniture)
		
	endEvent


	Event OnGetUp(ObjectReference akFurniture)

	endEvent


EndState
