Scriptname _FrostInternal Hidden

Function FrostDebug(int aiSeverity, string asLogMessage) global
EndFunction

int[] Function GetArmorDataFromPrecache(string asName, Keyword akPrecacheKeyword) global
    return None
EndFunction

_Frost_Strings Function GetFrostfallStrings() global
    return None
EndFunction

bool Function PrecacheHasArmorData(string asName, Keyword akPrecacheKeyword) global
    return false
EndFunction

Function TryToAddArmorDataToPrecache(Form akArmor, int[] aiProtectionData, Keyword akPrecacheKeyword) global
EndFunction
