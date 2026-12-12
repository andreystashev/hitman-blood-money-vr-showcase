#pragma once
#include <windows.h>
#include <cmath>
#include <cwchar>

// One launcher-local policy file, read once by each component at startup.
namespace ModFeatures {
struct State {
    bool wristHUD=false,contextHints=true,pda=false,weaponAmmoCards=true;
    bool wristControlHints=true,contextActionHints=true,nativeWristHud=true;
    bool buttonReload=true, immersiveReload=true, crouch=false;
    bool autoReload=true,inventoryEquipAnimations=false;
    bool physicalCrouch=true;
    bool seatedMode=false;
    bool sprintToggle=true,crouchToggle=true,snapTurn=false;
    bool bodyPouches=true;
    bool nativeSupportGrip=false;
    bool buttonThrow=true,nativeActionFirstPerson=false;
    bool firstPersonTraversal=false,scriptedScenesInVr=false,dialogScenesOnScreen=false;
    bool firstPersonDialogue=true,firstPersonRifleCases=true;
    bool crosshair=false, aimMarkers=false, fullBody=false, strictFrames=true;
    bool firstPersonTorso=true;
    bool trackedArmVisibility=false;
    bool torsoHideCrouch=false;
    bool nativeSneakIdle=true;
    bool uprightCrouchTorso=true;
    bool nativeListsInVr=true;
    bool nativeListStereoDepth=true;
    bool uprightWorldSprites=true;
    bool pickupOutline=false;
    bool recoverThrownBlades=false,observerCollision=false,nativeActionHints=true;
    bool nativeImpactThrows=true;
    bool thrownItemDamage=false,thrownItemKnockout=false,thrownItemHits=false,nativeMeleeFinishers=true,finisherView=true,thirdPersonTraversal=true;
    float finisherBackMeters=.75f,finisherRightMeters=.35f,finisherUpMeters=.12f;
    float traversalBackMeters=1.6f,traversalRightMeters=1.f,traversalUpMeters=.15f;
    float nativeListWidthMeters=2.4f,nativeListDistanceMeters=2.2f;
    // Preserve the original outline's invalid-value fallback; absent keys
    // still use the documented 2.5px / .65 defaults in Load.
    float pickupOutlineWidthPixels=1.25f,pickupOutlineOpacity=80.f/255.f;
    float fullCrouchHeightMeters=.40f,crouchZoneHysteresisMeters=.10f;
    float cameraForwardMeters=.10f;
    float hostageBackMeters=0,hostageSideMeters=0;
};
inline State Load(const wchar_t* folder) {
    wchar_t path[MAX_PATH]{};swprintf(path,MAX_PATH,L"%ls\\mod.ini",folder);
    State s;
    s.seatedMode=GetPrivateProfileIntW(L"Camera",L"SeatedMode",0,path)!=0;
    s.sprintToggle=GetPrivateProfileIntW(L"Controls",L"SprintToggle",1,path)!=0;
    s.crouchToggle=GetPrivateProfileIntW(L"Controls",L"CrouchToggle",1,path)!=0;
    s.snapTurn=GetPrivateProfileIntW(L"Controls",L"SnapTurn",0,path)!=0;
    const auto flag=[&](const wchar_t* key,bool fallback){return GetPrivateProfileIntW(L"Features",key,fallback,path)!=0;};
    s.buttonReload=flag(L"ButtonReload",s.buttonReload);
    s.autoReload=flag(L"AutoReload",s.autoReload);
    s.inventoryEquipAnimations=flag(L"InventoryEquipAnimations",s.inventoryEquipAnimations);
    s.bodyPouches=flag(L"BodyPouches",s.bodyPouches);
    s.nativeSupportGrip=flag(L"NativeSupportGrip",s.nativeSupportGrip);
    s.immersiveReload=flag(L"ImmersiveReload",s.immersiveReload);
    // SeatedMode is a legacy fallback, not a second gate over the explicit
    // preference. Recentring already works at any supported physical height.
    s.physicalCrouch=flag(L"PhysicalCrouch",!s.seatedMode&&s.physicalCrouch);
    s.crouch=flag(L"ButtonCrouch",flag(L"Crouch",s.seatedMode||!s.physicalCrouch||s.crouch));
    s.buttonThrow=flag(L"ButtonThrow",s.buttonThrow);
    s.nativeActionFirstPerson=flag(L"FirstPersonNativeActions",s.nativeActionFirstPerson);
    s.firstPersonTraversal=flag(L"FirstPersonTraversal",s.firstPersonTraversal);
    s.scriptedScenesInVr=flag(L"ScriptedScenesInVR",s.scriptedScenesInVr);
    s.crosshair=flag(L"ShowCrosshair",s.crosshair);
    s.aimMarkers=flag(L"ShowAimMarkers",s.aimMarkers);
    s.fullBody=flag(L"FullBody",s.fullBody);
    s.firstPersonTorso=flag(L"FirstPersonTorso",s.firstPersonTorso);
    s.trackedArmVisibility=flag(L"TrackedArmVisibility",s.trackedArmVisibility);
    s.torsoHideCrouch=flag(L"FirstPersonTorsoHideCrouch",s.torsoHideCrouch);
    s.nativeSneakIdle=flag(L"PreferSneakIdle",s.nativeSneakIdle);
    s.uprightCrouchTorso=flag(L"UprightCrouchTorso",s.uprightCrouchTorso);
    s.nativeListsInVr=flag(L"NativeListsInVR",s.nativeListsInVr);
    s.nativeListStereoDepth=flag(L"NativeListStereoDepth",s.nativeListStereoDepth);
    s.strictFrames=flag(L"StrictGameplayFrames",s.strictFrames);
    s.uprightWorldSprites=flag(L"UprightWorldSprites",s.uprightWorldSprites);
    s.nativeActionHints=GetPrivateProfileIntW(L"UI",L"NativeActionHints",1,path)!=0;
    s.observerCollision=flag(L"ObserverCameraCollision",s.observerCollision);
    s.recoverThrownBlades=flag(L"RecoverThrownBlades",s.recoverThrownBlades);
    s.nativeImpactThrows=flag(L"NativeImpactThrows",s.nativeImpactThrows);
    s.thrownItemDamage=flag(L"ThrownItemDamage",s.thrownItemDamage);
    s.thrownItemKnockout=flag(L"ThrownItemKnockout",s.thrownItemKnockout);
    s.thrownItemHits=flag(L"ThrownItemHits",s.thrownItemDamage||s.thrownItemKnockout);
    s.nativeMeleeFinishers=flag(L"NativeMeleeFinishers",s.nativeMeleeFinishers);
    s.finisherView=flag(L"ThirdPersonFinishers",s.finisherView);
    s.thirdPersonTraversal=flag(L"ThirdPersonTraversal",s.thirdPersonTraversal);
    s.dialogScenesOnScreen=flag(L"DialogScenesOnScreen",s.dialogScenesOnScreen);
    s.firstPersonDialogue=flag(L"FirstPersonDialogue",s.firstPersonDialogue);
    s.firstPersonRifleCases=flag(L"FirstPersonRifleCases",s.firstPersonRifleCases);
    s.pda=false; // Retired: status is part of inventory, never a held item.
    s.wristHUD=GetPrivateProfileIntW(L"UI",L"WristHUD",0,path)!=0;
    s.contextHints=GetPrivateProfileIntW(L"UI",L"ContextHints",1,path)!=0;
    s.wristControlHints=GetPrivateProfileIntW(L"UI",L"WristControlHints",1,path)!=0;
    s.nativeWristHud=GetPrivateProfileIntW(L"UI",L"NativeWristHUD",1,path)!=0;
    s.contextActionHints=GetPrivateProfileIntW(L"UI",L"ContextActionHints",1,path)!=0;
    s.weaponAmmoCards=GetPrivateProfileIntW(L"UI",L"WeaponAmmoCards",1,path)!=0;
    wchar_t text[64]{};GetPrivateProfileStringW(L"Camera",L"ForwardOffsetMeters",L"",text,64,path);
    wchar_t* end=nullptr;const float offset=std::wcstof(text,&end);
    if(end!=text&&!*end&&std::isfinite(offset)&&offset>=0&&offset<=.30f)s.cameraForwardMeters=offset;
    GetPrivateProfileStringW(L"Camera",L"HostageBackOffsetMeters",L"0",text,64,path);
    end=nullptr;const float hostageOffset=std::wcstof(text,&end);
    if(end!=text&&!*end&&std::isfinite(hostageOffset)&&hostageOffset>=0&&hostageOffset<=.75f)s.hostageBackMeters=hostageOffset;
    GetPrivateProfileStringW(L"Camera",L"HostageSideOffsetMeters",L"0",text,64,path);
    end=nullptr;const float sideOffset=std::wcstof(text,&end);
    if(end!=text&&!*end&&std::isfinite(sideOffset)&&sideOffset>=0&&sideOffset<=.25f)s.hostageSideMeters=sideOffset;
    const auto finisherValue=[&](const wchar_t* key,const wchar_t* fallback,float low,float high,float& output){
        GetPrivateProfileStringW(L"Camera",key,fallback,text,64,path);
        wchar_t* tail=nullptr;const float value=std::wcstof(text,&tail);
        if(tail!=text&&!*tail&&std::isfinite(value)&&value>=low&&value<=high)output=value;
    };
    finisherValue(L"FinisherBackMeters",L"0.75",0,.8f,s.finisherBackMeters);
    finisherValue(L"FinisherRightMeters",L"0.35",-.4f,.4f,s.finisherRightMeters);
    finisherValue(L"FinisherUpMeters",L"0.12",-.3f,.3f,s.finisherUpMeters);
    finisherValue(L"TraversalBackMeters",L"1.6",.2f,3.f,s.traversalBackMeters);
    finisherValue(L"TraversalRightMeters",L"1.0",-2.f,2.f,s.traversalRightMeters);
    finisherValue(L"TraversalUpMeters",L"0.15",-1.f,1.f,s.traversalUpMeters);
    const auto bodyValue=[&](const wchar_t* key,const wchar_t* fallback,float low,float high,float& output){
        GetPrivateProfileStringW(L"Body",key,fallback,text,64,path);
        wchar_t* tail=nullptr;const float value=std::wcstof(text,&tail);
        if(tail!=text&&!*tail&&std::isfinite(value)&&value>=low&&value<=high)output=value;
    };
    bodyValue(L"FullCrouchHeightMeters",L"0.40",.25f,1.20f,s.fullCrouchHeightMeters);
    bodyValue(L"CrouchZoneHysteresisMeters",L"0.10",0,.30f,s.crouchZoneHysteresisMeters);
    const auto uiValue=[&](const wchar_t* key,const wchar_t* fallback,float low,float high,float& output){
        GetPrivateProfileStringW(L"UI",key,fallback,text,64,path);
        wchar_t* tail=nullptr;const float value=std::wcstof(text,&tail);
        if(tail!=text&&!*tail&&std::isfinite(value)&&value>=low&&value<=high)output=value;
    };
    uiValue(L"NativeListWidthMeters",L"2.4",.5f,5,s.nativeListWidthMeters);
    uiValue(L"NativeListDistanceMeters",L"2.2",1,5,s.nativeListDistanceMeters);
    s.pickupOutline=GetPrivateProfileIntW(L"UI",L"PickupOutline",0,path)!=0;
    uiValue(L"PickupOutlineWidthPixels",L"2.5",.5f,16,s.pickupOutlineWidthPixels);
    uiValue(L"PickupOutlineOpacity",L"0.65",0,.7f,s.pickupOutlineOpacity);
    return s;
}
inline State LoadBeside(const wchar_t* iniPath) {
    wchar_t folder[MAX_PATH]{};wcsncpy(folder,iniPath,MAX_PATH-1);
    if(auto* slash=wcsrchr(folder,L'\\'))*slash=0;
    else if(auto* slash=wcsrchr(folder,L'/'))*slash=0;
    else wcscpy(folder,L".");
    return Load(folder);
}
}
