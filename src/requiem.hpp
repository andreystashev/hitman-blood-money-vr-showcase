#pragma once
#include "game_address.hpp"
#include <cstdint>
#include <cmath>

namespace Requiem {
enum class Phase { None, Lying, Rising };
// The funeral observer sees the full third-person body; the get-up eye view
// hides the player's geometry until ordinary first-person rendering resumes.
inline bool HidePrimitive(Phase phase,unsigned flags,bool part){
    return phase==Phase::Rising||(phase==Phase::Lying&&part&&!(flags&1u));
}
// Supported PC EXE: M13 vtable 7B074C, FrameUpdate 6C9CA0.
// +5E5 is set at 6CA116 after heartbeat recovery; +5E6 starts the
// get-up at 6CA1D5. +61C remains set until action state 24 finishes
// (6CA2AC). Podium +641 clears at the beginning, not end, of get-up.
template<class Reader> Phase Read(std::uintptr_t exe,std::uintptr_t data,Reader read) {
    std::uintptr_t level=0,table=0;std::uint8_t revived=0,pending=0,started=0;
    if(!data||!read(data+0xA48,level)||!level||!read(level,table)||table!=GameAddress::At(exe,0x3B074C)||
       !read(level+0x5E5,revived)||revived>1||!read(level+0x61C,pending)||pending>1||
       !read(level+0x5E6,started)||started>1)return Phase::None;
    return !revived?Phase::Lying:(!started||pending)?Phase::Rising:Phase::None;
}
// Native FrameUpdate 6C9F33 scales HP by .995, then on movement
// 6CA0C7 adds 5 and clamps to maxHP. At maxHP it runs the existing
// credits dismissal, control restore and get-up action (6CA116..6CA23F).
// Complete that threshold once; never patch animation flags or player position.
template<class Reader,class Writer> bool Wake(std::uintptr_t exe,std::uintptr_t data,
    std::uintptr_t player,Reader read,Writer write){
    std::uintptr_t current=0,level=0;float maximum=0,position[3]{};
    if(!player||!read(data+0xA40,current)||current!=player||Read(exe,data,read)!=Phase::Lying||
       !read(data+0xA48,level)||!read(player+0xFA8,maximum)||!std::isfinite(maximum)||maximum<=0||maximum>1000||
       !read(player+0x79C,position))return false;
    for(float v:position)if(!std::isfinite(v))return false;
    // Only the script's previous-motion sample changes, not the real actor.
    const float previousX=position[0]+2.f;
    if(!std::isfinite(previousX)||std::fabs(previousX-position[0])<=.5f)return false;
    return write(level+0x5F8,previousX)&&write(player+0xFA4,maximum);
}
struct WakeButton {
    bool armed=false,previous=false;
    bool Tick(bool active,bool fresh,bool down){
        if(!active||!fresh){armed=previous=false;return false;}
        if(!armed){if(!down)armed=true;previous=down;return false;}
        const bool fire=down&&!previous;previous=down;return fire;
    }
};

}
