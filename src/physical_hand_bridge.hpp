#pragma once
#include <windows.h>
#include <cstdint>
#include <cmath>
namespace PhysicalHandBridge {
constexpr std::uint32_t Version=1;
// The exact targets used by Hands IK and physical pickup, in world metres.
struct State {std::uint32_t bytes=sizeof(State),version=Version,tick=0,player=0,activeMask=0;float position[2][3]{};};
static_assert(sizeof(State)==44);
using Read=BOOL(__cdecl*)(State*);
inline bool Position(const State& s,std::uint32_t player,unsigned hand,std::uint32_t now,float out[3]){
    if(s.bytes!=sizeof(State)||s.version!=Version||s.player!=player||hand>1||now-s.tick>100||!(s.activeMask&(1u<<hand)))return false;
    for(float v:s.position[hand])if(!std::isfinite(v)||std::fabs(v)>1e6f)return false;
    for(unsigned a=0;a<3;++a)out[a]=s.position[hand][a];return true;
}
}
