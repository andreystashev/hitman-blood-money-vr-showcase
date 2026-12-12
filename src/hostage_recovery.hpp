#pragma once
#include "game_address.hpp"
#include <cstdint>
namespace HostageRecovery {
// Only a completed shield release with no victim, queued action or cinematic
// can relinquish the forced third-person/observation strategy.
template<class Reader> bool Released(std::uintptr_t exe,std::uintptr_t hero,Reader read){
    std::uintptr_t victim=0,manager=0,action=0,controller=0,table=0;unsigned flags=0,id=0;int mode=0,stack=0;
    unsigned char cinematic=0,ready=0;
    return hero&&read(hero+0x1050,victim)&&!victim&&read(hero+0x17C,manager)&&manager&&read(manager+4,action)&&
       (!action||(read(action+4,id)&&id==0))&&read(hero+0xB64,flags)&&!(flags&0x2000u)&&
       read(hero+0x88,cinematic)&&!cinematic&&read(hero+0xB50,controller)&&controller&&
       read(controller,table)&&table==GameAddress::At(exe,0x38D99C)&&read(controller+0xD0,mode)&&(mode==1||mode==2||mode==4)&&
       read(controller+0xD4,stack)&&!stack&&read(controller+0x21,ready)&&ready==5;
}
template<class Reader,class Writer> bool ClearForced(std::uintptr_t exe,std::uintptr_t hero,Reader read,Writer write){
    unsigned char forced=0;
    return Released(exe,hero,read)&&read(hero+0xFF5,forced)&&forced==1&&write(hero+0xFF5,static_cast<unsigned char>(0));
}
struct ViewGrace {
    std::uintptr_t player=0,scene=0;std::uint32_t tick=0;bool ready=false;
    bool Update(std::uintptr_t who,std::uintptr_t level,std::uint32_t now,bool held,bool forced,
                bool pendingConsoleCleanup=false,bool resumedFirstPerson=false){
        if(who!=player||level!=scene){*this={};player=who;scene=level;}
        if(!who||!level)return false;
        if(held){ready=true;tick=now;return true;}
        // The resumed FPS strategy can briefly expose its old observer pose.
        // Keep the same tracked anchor until that private handoff finishes.
        if(ready&&resumedFirstPerson&&now-tick<=440)return true;
        // Ownership can clear before the native strategy is restored. Keep
        // the same player view while the exact idle console is still locked.
        if(!forced||!ready||(!pendingConsoleCleanup&&now-tick>2000)){ready=false;return false;}
        return true;
    }
};
}
