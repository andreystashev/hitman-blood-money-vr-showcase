#pragma once
#include "../hands/src/weapon_grip_profile.hpp"
#include <windows.h>
namespace GripBridge {
constexpr std::uint32_t Version=3;
enum Command:std::uint32_t {Toggle=1,Previous=2,Next=4,Decrease=8,Increase=16,Accept=32,Close=64,Direct=128,SwitchHand=256};
struct State {
    std::uint32_t bytes=sizeof(State),version=Version,tick=0,open=0,valid=0;
    std::int32_t type=-1,owner=-1;
    std::uint32_t row=0,socket=1,hand=0,fine=0,dirty=0,status=0,ref=0,showZones=1;
    WeaponGrip::Profile profile{};
    WeaponGrip::Frame weapon{};
    float units=100;
    std::uint32_t direct=0,directReady=0,directValid=0;
    std::uint32_t legacyUI=0;
};
static_assert(sizeof(State)==344,"Grip editor bridge ABI changed");
using Reader=BOOL (__cdecl*)(State*);
using Sender=BOOL (__cdecl*)(std::uint32_t,std::uint32_t);
inline bool Read(State& out){const auto m=GetModuleHandleW(L"BloodMoneyHands.dll");const auto fn=m?reinterpret_cast<Reader>(GetProcAddress(m,"BloodMoneyHands_GetGripEditor")):nullptr;return fn&&fn(&out)&&out.bytes==sizeof(State)&&out.version==Version;}
inline bool Send(std::uint32_t command){const auto m=GetModuleHandleW(L"BloodMoneyHands.dll");const auto fn=m?reinterpret_cast<Sender>(GetProcAddress(m,"BloodMoneyHands_GripEditorCommand")):nullptr;return fn&&fn(Version,command);}
}
