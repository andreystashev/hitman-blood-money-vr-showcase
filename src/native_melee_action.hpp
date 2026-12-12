#pragma once
#include "game_address.hpp"
#include <cstdint>

namespace NativeMeleeAction {
// RTTI-verified ZHitmanActionCloseCombatHit and its ChargeHit subclasses in
// the supported Blood Money EXE. Constructors share 606ED0 (owner at +0C).
// Knife, hedge cutter, pickaxe, extinguisher, bat, pitchfork, stungun, hammer,
// screwdriver, shovel and cane sword follow the base table in 0xC0 strides.
constexpr std::uintptr_t Tables[]={
    0x3918A4,0x391964,0x391A24,0x391AE4,0x391BA4,0x391C64,
    0x391D24,0x391DE4,0x391EA4,0x391F64,0x392024,0x3920E4
};
constexpr std::uintptr_t GarroteTable=0x3921A0,SyringeTable=0x39227C;
template<class Reader>
bool Owned(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t action,Reader read){
    std::uintptr_t table=0,owner=0;
    if(!player||!action||!read(action,table))return false;
    // Both classes use action ID 10000007, but different actor layouts.
    // Strangulate ctor 608560: +08 attacker, +0C victim (caller 60254D).
    // Syringe ctors 608950/6089F0: +0C attacker for both injection modes.
    if(table==GameAddress::At(exe,GarroteTable)||table==GameAddress::At(exe,SyringeTable)){
        std::uint32_t id=0;
        return read(action+4,id)&&id==0x10000007u&&
            read(action+(table==GameAddress::At(exe,GarroteTable)?0x08:0x0C),owner)&&owner==player;
    }
    for(const auto rva:Tables)if(table==GameAddress::At(exe,rva))return read(action+0x0C,owner)&&owner==player;
    return false;
}
// ChargeHit classes also own wind-up, misses and ordinary strikes. Only a
// successful paired activation (607760 -> 626A60 -> 615E69 state5) is a
// finisher. State3/4 are independent strike animations, not paired takedowns.
template<class Reader>
bool Finisher(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t action,Reader read){
    std::uintptr_t table=0,target=0;std::uint32_t stage=0;
    if(!Owned(exe,player,action,read)||!read(action,table))return false;
    if(table==GameAddress::At(exe,GarroteTable))return read(action+0x0C,target)&&target&&target!=player;
    if(table==GameAddress::At(exe,SyringeTable)){
        // +08==1 is poisoning an object; +08==0 is injecting an actor.
        return read(action+8,stage)&&stage==0&&read(action+0x10,target)&&target&&target!=player;
    }
    return table!=GameAddress::At(exe,Tables[0])&&read(action+0x50,stage)&&stage==5&&
        read(action+0x14,target)&&target&&target!=player;
}
template<class Reader>
bool Ordinary(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t action,Reader read){
    return Owned(exe,player,action,read)&&!Finisher(exe,player,action,read);
}
}
