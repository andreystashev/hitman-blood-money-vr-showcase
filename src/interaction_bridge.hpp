#pragma once
#include <windows.h>
#include <cstdint>
#include <cmath>

// Pointer-free, read-only in-process arbitration. A hand has one physical
// owner: an item/support grip in Hands, or a magazine/slide in Reload.
namespace InteractionBridge {
constexpr std::uint32_t Version=2;
constexpr std::uint32_t PrioritySupply=1u<<2; // Optional flag in Zone::handMask.
struct WeaponPose {
    std::uint32_t ref=0,tick=0;
    float position[3]{},forward[3]{},up[3]{}; // metres, actual solved wrist/barrel frame
};
struct Zone {
    float center[3]{},radius=0; // metres, independently checked against CURRENT controller
    std::uint32_t handMask=0;
};
struct State {
    std::uint32_t bytes=sizeof(State),version=Version,tick=0;
    std::uint32_t ownedMask=0; // bit 0 left, bit 1 right
    std::uint32_t candidateMask=0; // local reload gesture regions
    std::uint32_t enabled=0;
    std::uint32_t supportMask=0;
    WeaponPose weapon[2]{};
    Zone zones[2]{};
    std::uint32_t rawTick=0,rawValidMask=0;
    std::uint32_t player=0;
    float grip[2]{};
    std::uint32_t buttons[2]{};
};
static_assert(sizeof(State)==184,"Interaction ownership bridge ABI changed");
inline bool InZone(const Zone& zone,unsigned hand,const float position[3]) {
    if(hand>1||!(zone.handMask&(1u<<hand))||!std::isfinite(zone.radius)||zone.radius<=0||zone.radius>1)return false;
    float distance=0;
    for(unsigned a=0;a<3;++a){const float d=position[a]-zone.center[a];distance+=d*d;}
    return std::isfinite(distance)&&distance<=zone.radius*zone.radius;
}
inline bool PriorityMagazine(const State& state,unsigned hand,const float position[3],std::uint32_t now) {
    return state.enabled&&now-state.tick<=100&&(state.zones[0].handMask&PrioritySupply)&&InZone(state.zones[0],hand,position);
}
inline bool Reserved(const State& state,unsigned hand,const float position[3],std::uint32_t now) {
    if(!state.enabled||now-state.tick>100||hand>1)return false;
    if(state.ownedMask&(1u<<hand))return true;
    for(const auto& zone:state.zones)if(InZone(zone,hand,position))return true;
    return false;
}
using ReadState=BOOL (__cdecl*)(State*);
}
