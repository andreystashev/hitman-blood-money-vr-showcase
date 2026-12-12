#include "vr_settings.hpp"
#include "mod_features.hpp"
#include "throw_config.hpp"
#include "../interaction/src/physical_melee_settings.hpp"
#include "gameplay_frame_policy.hpp"
#include "camera_eye_offset.hpp"
#include <cassert>
#include <cstdio>
int main(){
    wchar_t temp[MAX_PATH],folder[MAX_PATH],ini[MAX_PATH],mod[MAX_PATH];GetTempPathW(MAX_PATH,temp);
    swprintf(folder,MAX_PATH,L"%lsBloodMoneyVR-settings-%lu",temp,GetCurrentProcessId());assert(CreateDirectoryW(folder,nullptr));
    swprintf(ini,MAX_PATH,L"%ls\\vr.ini",folder);
    swprintf(mod,MAX_PATH,L"%ls\\mod.ini",folder);
    const auto defaultThrows=ThrowConfig::Load(ini);
    assert(defaultThrows.enabled&&defaultThrows.minimum==.12f&&defaultThrows.maximum==14.f&&
        defaultThrows.gain==2.2f&&defaultThrows.upwardGain==1.05f);
    WritePrivateProfileStringW(L"Interaction",L"ImmersiveThrow",L"0",ini);
    WritePrivateProfileStringW(L"Interaction",L"ThrowMinimumSpeedMeters",L"0",ini);
    WritePrivateProfileStringW(L"Interaction",L"ThrowMaximumSpeedMeters",L"20",ini);
    WritePrivateProfileStringW(L"Interaction",L"ThrowVelocityGain",L"4",ini);
    WritePrivateProfileStringW(L"Interaction",L"ThrowUpwardGain",L"3",ini);
    const auto configuredThrows=ThrowConfig::Load(ini);
    assert(!configuredThrows.enabled&&configuredThrows.minimum==0&&configuredThrows.maximum==20&&
        configuredThrows.gain==4&&configuredThrows.upwardGain==3);
    for(const auto* invalid:{L"nan",L"inf",L"-1",L"999",L"1garbage"}){
        for(const auto* key:{L"ThrowMinimumSpeedMeters",L"ThrowMaximumSpeedMeters",L"ThrowVelocityGain",L"ThrowUpwardGain"})
            WritePrivateProfileStringW(L"Interaction",key,invalid,ini);
        const auto rejected=ThrowConfig::Load(ini);
        assert(rejected.minimum==defaultThrows.minimum&&rejected.maximum==defaultThrows.maximum&&
            rejected.gain==defaultThrows.gain&&rejected.upwardGain==defaultThrows.upwardGain);
    }
    const auto defaults=ModFeatures::Load(folder);
    assert(!defaults.pickupOutline&&defaults.pickupOutlineWidthPixels==2.5f&&defaults.pickupOutlineOpacity==.65f);
    WritePrivateProfileStringW(L"UI",L"PickupOutline",L"1",mod);
    WritePrivateProfileStringW(L"UI",L"PickupOutlineWidthPixels",L"16",mod);
    WritePrivateProfileStringW(L"UI",L"PickupOutlineOpacity",L"0.7",mod);
    const auto outline=ModFeatures::Load(folder);
    assert(outline.pickupOutline&&outline.pickupOutlineWidthPixels==16&&outline.pickupOutlineOpacity==.7f);
    WritePrivateProfileStringW(L"UI",L"PickupOutlineWidthPixels",L"nan",mod);
    WritePrivateProfileStringW(L"UI",L"PickupOutlineOpacity",L"99",mod);
    const auto invalidOutline=ModFeatures::Load(folder);
    assert(invalidOutline.pickupOutlineWidthPixels==1.25f&&invalidOutline.pickupOutlineOpacity==80.f/255.f);
    assert(defaults.autoReload&&!defaults.inventoryEquipAnimations);
    WritePrivateProfileStringW(L"Features",L"AutoReload",L"0",mod);
    WritePrivateProfileStringW(L"Features",L"InventoryEquipAnimations",L"1",mod);
    const auto equipment=ModFeatures::Load(folder);assert(!equipment.autoReload&&equipment.inventoryEquipAnimations&&equipment.buttonReload);
    assert(!defaults.seatedMode);
    assert(defaults.wristControlHints&&defaults.contextActionHints);
    WritePrivateProfileStringW(L"UI",L"WristControlHints",L"0",mod);
    WritePrivateProfileStringW(L"UI",L"ContextActionHints",L"0",mod);
    const auto helpOff=ModFeatures::Load(folder);assert(!helpOff.wristControlHints&&!helpOff.contextActionHints);
    assert(defaults.bodyPouches);
    WritePrivateProfileStringW(L"Features",L"BodyPouches",L"0",mod);
    assert(!ModFeatures::Load(folder).bodyPouches);
    assert(defaults.buttonReload&&defaults.immersiveReload&&!defaults.crouch&&defaults.physicalCrouch&&!defaults.crosshair&&!defaults.aimMarkers&&!defaults.fullBody&&defaults.strictFrames);
    assert(!defaults.thrownItemDamage&&!defaults.thrownItemKnockout&&!defaults.thrownItemHits&&defaults.nativeMeleeFinishers&&defaults.finisherView);
    assert(!defaults.recoverThrownBlades&&defaults.nativeImpactThrows);
    auto strikes=PhysicalMeleeSettings::Load(ini);assert(!strikes.weapons&&!strikes.punches&&!strikes.gunButt);
    WritePrivateProfileStringW(L"Interaction",L"PhysicalPunches",L"1",ini);
    strikes=PhysicalMeleeSettings::Load(ini);assert(!strikes.weapons&&strikes.punches&&!strikes.gunButt);
    WritePrivateProfileStringW(L"Interaction",L"PhysicalPunches",L"0",ini);
    WritePrivateProfileStringW(L"Interaction",L"PhysicalGunButt",L"1",ini);
    strikes=PhysicalMeleeSettings::Load(ini);assert(!strikes.weapons&&!strikes.punches&&strikes.gunButt);
    WritePrivateProfileStringW(L"Interaction",L"PhysicalGunButt",L"0",ini);
    WritePrivateProfileStringW(L"Interaction",L"PhysicalMelee",L"1",ini);
    strikes=PhysicalMeleeSettings::Load(ini);assert(strikes.weapons&&!strikes.punches&&!strikes.gunButt);
    WritePrivateProfileStringW(L"Interaction",L"PhysicalMelee",L"0",ini);
    assert(defaults.finisherBackMeters==.75f&&defaults.thirdPersonTraversal&&!defaults.dialogScenesOnScreen&&defaults.nativeImpactThrows);
    WritePrivateProfileStringW(L"Features",L"ThrownItemDamage",L"1",mod);
    WritePrivateProfileStringW(L"Features",L"ThrownItemKnockout",L"1",mod);
    WritePrivateProfileStringW(L"Features",L"NativeMeleeFinishers",L"0",mod);
    WritePrivateProfileStringW(L"Features",L"ThirdPersonFinishers",L"0",mod);
    WritePrivateProfileStringW(L"Features",L"ThirdPersonTraversal",L"0",mod);
    WritePrivateProfileStringW(L"Features",L"DialogScenesOnScreen",L"0",mod);
    WritePrivateProfileStringW(L"Features",L"RecoverThrownBlades",L"0",mod);
    WritePrivateProfileStringW(L"Features",L"NativeImpactThrows",L"0",mod);
    WritePrivateProfileStringW(L"UI",L"NativeActionHints",L"0",mod);
    const auto experimental=ModFeatures::Load(folder);
    assert(experimental.thrownItemDamage&&experimental.thrownItemKnockout&&experimental.thrownItemHits&&!experimental.nativeMeleeFinishers&&!experimental.finisherView);
    WritePrivateProfileStringW(L"Features",L"ThrownItemHits",L"0",mod);
    assert(!ModFeatures::Load(folder).thrownItemHits);
    assert(!experimental.thirdPersonTraversal&&!experimental.dialogScenesOnScreen);
    assert(!experimental.recoverThrownBlades&&!experimental.nativeActionHints&&!experimental.nativeImpactThrows);
    WritePrivateProfileStringW(L"Camera",L"FinisherBackMeters",L"nan",mod);
    assert(ModFeatures::Load(folder).finisherBackMeters==.75f);
    assert(defaults.hostageBackMeters==0);
    WritePrivateProfileStringW(L"Camera",L"HostageBackOffsetMeters",L"0.50",mod);
    assert(ModFeatures::Load(folder).hostageBackMeters==.50f);
    for(const auto* invalid:{L"nan",L"-0.1",L"1.0"}){
        WritePrivateProfileStringW(L"Camera",L"HostageBackOffsetMeters",invalid,mod);
        assert(ModFeatures::Load(folder).hostageBackMeters==0);
    }
    WritePrivateProfileStringW(L"Camera",L"HostageBackOffsetMeters",L"0",mod);
    assert(ModFeatures::Load(folder).hostageBackMeters==0);
    WritePrivateProfileStringW(L"Features",L"ImmersiveReload",L"1",mod);
    WritePrivateProfileStringW(L"Features",L"Crouch",L"1",mod);
    WritePrivateProfileStringW(L"Camera",L"ForwardOffsetMeters",L"nan",mod);
    assert(ModFeatures::Load(folder).crouch&&ModFeatures::Load(folder).cameraForwardMeters==.10f);
    WritePrivateProfileStringW(L"Features",L"ButtonCrouch",L"0",mod);
    assert(!ModFeatures::Load(folder).crouch&&ModFeatures::Load(folder).physicalCrouch);
    WritePrivateProfileStringW(L"Features",L"PhysicalCrouch",L"0",mod);
    assert(!ModFeatures::Load(folder).crouch&&!ModFeatures::Load(folder).physicalCrouch);
    WritePrivateProfileStringW(L"Camera",L"SeatedMode",L"1",mod);
    WritePrivateProfileStringW(L"Features",L"PhysicalCrouch",L"1",mod);
    auto seated=ModFeatures::Load(folder);
    assert(seated.seatedMode&&seated.physicalCrouch&&!seated.crouch); // Explicit preferences override legacy seated mode.
    WritePrivateProfileStringW(L"Features",L"ButtonCrouch",nullptr,mod);
    WritePrivateProfileStringW(L"Features",L"Crouch",nullptr,mod);
    seated=ModFeatures::Load(folder);
    assert(seated.seatedMode&&seated.physicalCrouch&&seated.crouch);
    WritePrivateProfileStringW(L"Features",L"PhysicalCrouch",nullptr,mod);
    seated=ModFeatures::Load(folder);
    assert(seated.seatedMode&&!seated.physicalCrouch&&seated.crouch); // Legacy seated-only config preserves button crouch.
    WritePrivateProfileStringW(L"Camera",L"SeatedMode",L"0",mod);
    const auto standing=ModFeatures::Load(folder);
    assert(!standing.seatedMode&&standing.physicalCrouch&&!standing.crouch);
    WritePrivateProfileStringW(L"Features",L"PhysicalCrouch",L"0",mod);
    const auto buttonOnly=ModFeatures::Load(folder);
    assert(!buttonOnly.physicalCrouch&&buttonOnly.crouch); // Disabling height crouch never removes the default B input.
    assert(ModFeatures::LoadBeside(ini).immersiveReload);
    WritePrivateProfileStringW(L"VR",L"PanelWidthMm",L"99999",ini);
    VRSettings::Initialize(folder);assert(VRSettings::Snapshot().panelWidthMm==6000);
    assert(!VRSettings::Command(512));assert(VRSettings::Command(VROptions::TogglePanel));VRSettings::Tick();assert(VRSettings::Snapshot().panelOpen);
    for(unsigned i=0;i<4;++i){VRSettings::Command(VROptions::Next);VRSettings::Tick();}
    VRSettings::Command(VROptions::Decrease);VRSettings::Tick();assert(VRSettings::Snapshot().immersiveReload);
    VRSettings::Command(VROptions::Accept);VRSettings::Tick();assert(!VRSettings::Snapshot().immersiveReload);
    // The crosshair/markers/reload trio is owned by mod.ini [Features] alone;
    // the vr.ini [VR] copies are retired and must stay untouched by the menu.
    assert(GetPrivateProfileIntW(L"VR",L"ImmersiveReload",1,ini)==1);
    assert(GetPrivateProfileIntW(L"Features",L"ImmersiveReload",1,mod)==0);
    VRSettings::Command(VROptions::Recenter);VRSettings::Tick();assert(VRSettings::ConsumeRecenter());assert(!VRSettings::ConsumeRecenter());
    for(unsigned i=4;i<9;++i){VRSettings::Command(VROptions::Next);VRSettings::Tick();}
    VRSettings::Command(VROptions::Next);VRSettings::Tick();assert(VRSettings::Snapshot().selected==0);
    VRSettings::Command(VROptions::Previous);VRSettings::Tick();assert(VRSettings::Snapshot().selected==9); // Legacy editor row is absent.
    VRSettings::Command(VROptions::Accept);VRSettings::Tick();assert(VRSettings::ConsumeRecenter());
    VRSettings::Command(VROptions::Close);VRSettings::Tick();assert(!VRSettings::Snapshot().panelOpen);
    VRSettings::Initialize(folder);assert(!VRSettings::Snapshot().immersiveReload);assert(!VRSettings::Snapshot().panelOpen);
    wchar_t hands[MAX_PATH]{};
    swprintf(hands,MAX_PATH,L"%ls\\hands.ini",folder);
    assert(WritePrivateProfileStringW(L"Interaction",L"PhysicalPunches",L"0",hands));
    VRSettings::Initialize(folder);
    assert(VRSettings::ModifierMask()&VRModifiers::Ready);
    assert(VRSettings::SetModifier(VRModifiers::ImmersiveReload,true)&&VRSettings::Snapshot().immersiveReload);
    assert(GetPrivateProfileIntW(L"Features",L"ImmersiveReload",0,mod)==1);
    assert(VRSettings::SetModifier(VRModifiers::NativeCrosshair,true)&&VRSettings::Snapshot().showCrosshair);
    assert(GetPrivateProfileIntW(L"Features",L"ShowCrosshair",0,mod)==1);
    assert(VRSettings::SetModifier(VRModifiers::NativeCrosshair,false)&&!VRSettings::Snapshot().showCrosshair);
    assert(VRSettings::SetModifier(VRModifiers::PhysicalCrouch,true)&&ModFeatures::Load(folder).physicalCrouch);
    assert(VRSettings::SetModifier(VRModifiers::PhysicalPunches,true)&&GetPrivateProfileIntW(L"Interaction",L"PhysicalPunches",0,hands)==1);
    assert(VRModifiers::Enabled(VRSettings::ModifierMask(),VRModifiers::PhysicalPunches,false));
    for(unsigned i=0;i<VRModifiers::Count;++i){
        const auto option=static_cast<VRModifiers::Index>(i);
        if(!VRModifiers::Editable(i)){assert(!VRSettings::SetModifier(option,true));continue;}
        for(const bool enabled:{false,true}){
            assert(VRSettings::SetModifier(option,enabled));
            assert(VRModifiers::Enabled(VRSettings::ModifierMask(),option,!enabled)==enabled);
            VRSettings::Initialize(folder);
            assert(VRModifiers::Enabled(VRSettings::ModifierMask(),option,!enabled)==enabled);
        }
    }
    assert(!VRSettings::SetModifier(VRModifiers::Count,true));
    DeleteFileW(hands);
    using O=GameplayFramePolicy::Output;
    for(int bits=0;bits<8;++bits){
        const bool stereo=bits&1,root=bits&2,projection=bits&4;
        assert(GameplayFramePolicy::Choose(false,stereo,root,projection,true)==(bits==7?O::Stereo:O::Drop));
        assert(GameplayFramePolicy::Choose(true,stereo,root,projection,true)==O::Flat);
    }
    assert(GameplayFramePolicy::Choose(false,true,true,false,false)==O::Flat);
    const float anchor[9]{0,0,1,0,1,0,1,0,0},neutral[9]{1,0,0,0,1,0,0,0,1};
    for(float pitch:{0.f,1.56f,1.58f,-1.56f}){
        const float c=std::cos(pitch),s=std::sin(pitch);
        const float head[9]{1,0,0,0,c,-s,0,s,c};float eye[3]{0,170,0};
        float forward[3]{};
        assert(CameraEyeOffset::HorizontalForward(anchor,neutral,head,forward));
        assert(CameraEyeOffset::Apply(eye,forward,10));
        assert(std::fabs(eye[0])<.001f&&eye[1]==170&&std::fabs(eye[2]-10)<.001f);
    }
    DeleteFileW(ini);DeleteFileW(mod);assert(RemoveDirectoryW(folder));
    std::puts("VR settings persistence, modal input and feature-page tests passed.");
}
