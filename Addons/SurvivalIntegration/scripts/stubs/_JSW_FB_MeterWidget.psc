Scriptname _JSW_FB_MeterWidget extends SKI_WidgetBase

float Property Width Auto
float Property Height Auto
string Property FillDirection Auto

Function SetColors(int a_primaryColor, int a_secondaryColor = -1, int a_flashColor = -1)
EndFunction

Function SetPercent(float a_percent, bool a_force = false)
EndFunction

Function StartFlash(bool a_force = false)
EndFunction
