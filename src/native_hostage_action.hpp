#pragma once
#include "game_address.hpp"
#include <cstdint>

namespace NativeHostageAction {
constexpr unsigned Grab=0x1000000Au,Release=0x10000012u;
// Native constructors 609C10 / 609E00 have DIFFERENT owner/victim fields.
// Entry/release actions are temporary. After entry the queue is empty, while
// SetHumanShield (5EEE90) retains +1050 and the victim shield bit at +9D9.
template<class Reader> std::uintptr_t HeldActor(std::uintptr_t exe,std::uintptr_t player,Reader read){
    if(!exe||!player)return 0;
    std::uint32_t held=0,actorTable=0,message=0;unsigned char flags=0;
    if(read(player+0x1050,held)&&held&&held!=player&&read(held,actorTable)&&actorTable&&
       read(actorTable+0x120,message)&&message==GameAddress::At(exe,0xE7770)&&
       read(held+0x9D9,flags)&&(flags&4u))return held;
    return 0;
}
template<class Reader> bool Owns(std::uintptr_t exe,std::uintptr_t player,Reader read){
    if(HeldActor(exe,player,read))return true;
    std::uint32_t manager=0,action=0,table=0,owner=0,victim=0;unsigned id=0;
    if(!exe||!player||!read(player+0x17C,manager)||!manager||!read(manager+4,action)||!action||
       !read(action,table)||!read(action+4,id))return false;
    const bool grab=table==GameAddress::At(exe,0x3923E0)&&id==Grab;
    const bool release=table==GameAddress::At(exe,0x392438)&&id==Release;
    return (grab||release)&&read(action+(grab?0x10:0x0C),owner)&&owner==player&&
        read(action+(grab?8:0x10),victim)&&victim&&victim!=player;
}
}
