Scriptname _Frost_ArmorProtectionDatastoreHandler extends Quest

int Property GEARTYPE_IGNORE = 0 AutoReadOnly
int Property GEARTYPE_BODY = 1 AutoReadOnly
int Property GEARTYPE_HEAD = 2 AutoReadOnly
int Property GEARTYPE_HANDS = 3 AutoReadOnly
int Property GEARTYPE_FEET = 4 AutoReadOnly
int Property GEARTYPE_CLOAK = 5 AutoReadOnly
int Property GEARTYPE_MISC = 6 AutoReadOnly

int[] Function GetArmorProtectionData(Armor akArmor)
    return None
EndFunction

int[] Function GetArmorProtectionData_Vanilla(Armor akArmor, int aiGearType)
    return None
EndFunction

string Function GetDatastoreKeyFromForm(Armor akArmor)
    return ""
EndFunction

int Function GetGearType(Armor akArmor, int aiSlotMask)
    return 0
EndFunction

int Function GetGearType_Vanilla(Armor akArmor)
    return 0
EndFunction

int[] Function GetTotalArmorProtectionValues(Armor akArmor, string asName = "")
    return None
EndFunction
