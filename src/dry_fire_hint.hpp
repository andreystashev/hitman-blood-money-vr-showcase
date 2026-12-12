#pragma once
#include <cstdint>
#include <cmath>
namespace DryFireHint {
enum class Need { None, Reload, Rack };

inline Need FromAmmo(int rounds,bool chambered,bool busy,bool needsChamber){
    if(busy||rounds<0||chambered)return Need::None;
    if(!rounds)return Need::Reload;
    return needsChamber?Need::Rack:Need::None;
}

// Count separate trigger pulls for each ammunition state. Inserting a
// magazine or swapping weapons begins a new gesture.
struct Tracker {
    std::uintptr_t owner=0;
    std::uint32_t ref=0,lastPull=0,shownAt=0;
    Need need=Need::None;
    unsigned pulls=0;
    bool down=false,armed=false,visible=false;

    Need Tick(std::uintptr_t player,std::uint32_t weapon,Need next,bool fresh,float trigger,std::uint32_t now){
        if(!fresh||!std::isfinite(trigger)||!weapon||next==Need::None){
            *this={};
            return Need::None;
        }
        if(owner!=player||ref!=weapon||need!=next){
            *this={};
            owner=player;
            ref=weapon;
            need=next;
        }
        if(trigger<=.45f){armed=true;down=false;}
        if(armed&&trigger>=.65f&&!down){
            down=true;
            if(!pulls||now-lastPull>2000)pulls=0;
            lastPull=now;
            if(++pulls>=2){shownAt=now;visible=true;}
        }
        if(visible&&now-shownAt>4000)visible=false;
        return visible?need:Need::None;
    }
};
}
