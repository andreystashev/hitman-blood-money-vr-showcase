#pragma once
#include "../../src/weapon_grip_bridge.hpp"
namespace GripEditor {
void Initialize(const wchar_t* folder);
bool Read(GripBridge::State*);
bool Command(std::uint32_t version,std::uint32_t commands);
void Tick(); // Worker only: commands and atomic file writes, never animation IO.
bool Open();
bool LegacyUI();
bool Profile(int type,WeaponGrip::Profile& result,std::uint32_t variant=0,bool* exactVariant=nullptr);
void Observe(int type,std::uint32_t ref,int owner,const WeaponGrip::Profile& seed,const WeaponGrip::Frame&,float units,std::uint32_t tick,bool valid,std::uint32_t variant=0);
void Input(float x,float y,unsigned buttons,bool ready,std::uint32_t now);
struct DirectSample {
    std::uintptr_t player=0;std::uint32_t calibration=0,tick=0,ref=0;
    int type=-1,owner=-1,contact=0;bool supporting=false,allowed=false;
    WeaponGrip::Frame weapon{};float units=100;
    HandsMath::Transform hands[2]{};float axes[2][9]{};bool active[2]{};
};
bool DirectPose(const DirectSample&,WeaponGrip::Profile&,WeaponGrip::Frame& frozen,int& hand,int& socket);
void SuspendDirect();
// Worker loads grip-tuning.ini; animation reads a validated in-memory snapshot.
bool TuneForegrip(int type,int hand,const WeaponGrip::Frame&,float units,HandsMath::Transform&,std::uint32_t variant=0);
}
