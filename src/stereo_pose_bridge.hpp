#pragma once
#include <windows.h>
#include "stereo_pose.hpp"
namespace StereoPoseBridge {
constexpr std::uint32_t Version=1;
constexpr std::uint32_t Enabled=1, SameSimulation=2;
struct State {std::uint32_t bytes=sizeof(State),version=Version,tick=0,enabled=0,pair=0,eye=0;};
static_assert(sizeof(State)==24);
using Read=BOOL(__cdecl*)(State*);
inline StereoPose::Frame Current(std::uint32_t now){
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto read=module?reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyCamera_GetStereoPose")):nullptr;
    State state{};
    if(read&&read(&state)&&state.bytes==sizeof(state)&&state.version==Version&&now-state.tick<=100)
        return {state.pair,state.eye,(state.enabled&Enabled)!=0,(state.enabled&SameSimulation)!=0};
    return {};
}
}
