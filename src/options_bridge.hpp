#pragma once
#include "vr_options.hpp"
#include "vr_modifiers.hpp"
#include <atomic>
#include <windows.h>
namespace OptionsBridge {
inline std::uint32_t ModifierMask(){
    using Read=std::uint32_t(__cdecl*)();
    static std::atomic<Read> cached{nullptr};
    auto read=cached.load();
    if(!read){
        const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
        if(module){read=reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyCamera_GetModifiers"));if(read)cached=read;}
    }
    return read?read():0;
}
inline bool TraversalStick(std::uint32_t player,std::uint32_t scene,std::uint32_t reference,unsigned movement,const float stick[2]){
    using Write=BOOL(__cdecl*)(std::uint32_t,std::uint32_t,std::uint32_t,unsigned,const float*);
    static Write write=nullptr;
    if(!write)if(const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll"))
        write=reinterpret_cast<Write>(GetProcAddress(module,"BloodMoneyCamera_SetTraversalStick"));
    return write&&write(player,scene,reference,movement,stick);
}
inline bool ObserverYaw(std::uint32_t player,std::uint32_t scene,std::uint32_t reference,float* yaw){
    using Read=BOOL(__cdecl*)(std::uint32_t,std::uint32_t,std::uint32_t,float*);
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto read=module?reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyCamera_GetObserverYaw")):nullptr;
    return read&&read(player,scene,reference,yaw);
}
inline unsigned TraversalMovement(std::uint32_t player,std::uint32_t scene){
    using Read=unsigned(__cdecl*)(std::uint32_t,std::uint32_t);
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto read=module?reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyCamera_GetTraversalMovement")):nullptr;
    return read?read(player,scene):0;
}
inline bool AlignHeading(std::uintptr_t player,std::uintptr_t scene){
    using Align=BOOL(__cdecl*)(std::uint32_t,std::uint32_t);
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto align=module?reinterpret_cast<Align>(GetProcAddress(module,"BloodMoneyCamera_AlignHeading")):nullptr;
    return align&&align(static_cast<std::uint32_t>(player),static_cast<std::uint32_t>(scene));
}
inline bool ActionView(bool next=false){
    using Input=BOOL(__cdecl*)(std::uint32_t,std::uint32_t);
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto input=module?reinterpret_cast<Input>(GetProcAddress(module,"BloodMoneyCamera_ActionViewInput")):nullptr;
    return input&&input(1,next?1u:0u);
}
using Read=BOOL (__cdecl*)(VROptions::State*);
using Send=BOOL (__cdecl*)(std::uint32_t,std::uint32_t);
inline VROptions::State Current() {
    VROptions::State out{};out.showCrosshair=1;out.immersiveReload=0; // Native UI; safe button reload without an options provider.
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto read=module?reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyCamera_GetVROptions")):nullptr;
    if(read) { VROptions::State copy{};if(read(&copy)&&copy.bytes==sizeof(copy)&&copy.version==VROptions::Version)out=copy; }
    return out;
}
inline bool Command(std::uint32_t commands) {
    const auto module=GetModuleHandleW(L"BloodMoneyCamera.dll");
    const auto send=module?reinterpret_cast<Send>(GetProcAddress(module,"BloodMoneyCamera_VRCommand")):nullptr;
    return send&&send(VROptions::Version,commands);
}
}
