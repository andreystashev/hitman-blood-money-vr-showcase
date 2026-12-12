#pragma once
#include "pocket_zones.hpp"
#include <windows.h>
#include <cwchar>
namespace PocketZones {
inline Config Load(const wchar_t* handsIni){
    Config c{};c.enabled=GetPrivateProfileIntW(L"Interaction",L"PocketStorage",1,handsIni)!=0;
    auto number=[&](const wchar_t* key,float fallback){wchar_t text[40]{};GetPrivateProfileStringW(L"Interaction",key,L"",text,40,handsIni);
        if(!text[0])return fallback;wchar_t* end=nullptr;const float v=std::wcstof(text,&end);return end!=text&&!*end&&std::isfinite(v)?v:fallback;};
    c.right=number(L"PocketSideMeters",c.right);c.up=number(L"PocketUpMeters",c.up);
    c.forward=number(L"PocketForwardMeters",c.forward);c.radius=number(L"PocketRadiusMeters",c.radius);
    c.hints=GetPrivateProfileIntW(L"Interaction",L"PocketHints",1,handsIni)!=0;
    c.markerRadius=number(L"PocketMarkerRadiusMeters",c.markerRadius);
    c.confirmation=GetPrivateProfileIntW(L"Interaction",L"ChestStorageConfirmation",1,handsIni)!=0;
    if(c.confirmation){
        c.right=number(L"ChestStorageSideMeters",0.f);c.up=number(L"ChestStorageUpMeters",-.32f);
        c.forward=number(L"ChestStorageForwardMeters",.22f);c.radius=number(L"ChestStorageRadiusMeters",.22f);
        // Visual size must not change the forgiving physical contact volume.
        c.markerRadius=number(L"ChestStorageMarkerRadiusMeters",.055f);
        c.hints=GetPrivateProfileIntW(L"Interaction",L"ChestStorageHints",1,handsIni)!=0;
    }
    c.sidePouches=GetPrivateProfileIntW(L"Interaction",L"SidePouches",1,handsIni)!=0;
    if(c.sidePouches){
        c.confirmation=true;
        c.right=number(L"SidePouchSideMeters",.28f);c.up=number(L"SidePouchUpMeters",-.52f);
        c.forward=number(L"SidePouchForwardMeters",.06f);c.radius=number(L"SidePouchRadiusMeters",.20f);
        c.markerRadius=.045f;c.hints=GetPrivateProfileIntW(L"Interaction",L"SidePouchHints",1,handsIni)!=0;
    }
    c.sharedPouch=GetPrivateProfileIntW(L"Interaction",L"SharedPouch",1,handsIni)!=0;
    if(c.sharedPouch){
        c.confirmation=true;c.sidePouches=true;
        c.right=number(L"SharedPouchRightMeters",0.f);c.up=number(L"SharedPouchUpMeters",-.62f);
        c.forward=number(L"SharedPouchForwardMeters",.16f);c.radius=number(L"SharedPouchRadiusMeters",.14f);
        c.markerRadius=.045f;c.hints=GetPrivateProfileIntW(L"Interaction",L"SharedPouchHints",1,handsIni)!=0;
    }
    // Physical pockets use grip release. Legacy button confirmation remains
    // available explicitly, without stealing A/X in the default profile.
    if(GetPrivateProfileIntW(L"Interaction",L"PocketReleaseStorage",1,handsIni)!=0)c.confirmation=false;
    if(c.markerRadius<.02f||c.markerRadius>.35f)c.markerRadius=.055f;
    if(!Valid(c)){const bool enabled=c.enabled,confirmation=c.confirmation,hints=c.hints,side=c.sidePouches,shared=c.sharedPouch;c=Config{};
        c.enabled=enabled;c.confirmation=confirmation;c.hints=hints;c.sidePouches=side;c.sharedPouch=shared;
        if(shared){c.right=0;c.up=-.62f;c.forward=.16f;c.radius=.14f;c.markerRadius=.045f;}
        else if(side){c.right=.28f;c.up=-.52f;c.forward=.06f;c.radius=.20f;c.markerRadius=.045f;}
        else if(confirmation){c.right=0;c.up=-.32f;c.forward=.22f;c.radius=.22f;}}
    return c;
}
}
