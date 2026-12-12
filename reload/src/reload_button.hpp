#pragma once
#include <cstdint>
namespace ReloadButton {
constexpr unsigned Mask(unsigned weaponHand){return weaponHand?1u:0x100u;}
struct Output {bool eject=false,mechanism=false;};
// A tap releases the clip; holding the same button operates the bolt/pump.
// Both intents belong to one gesture, so entering mechanism mode cannot eject
// the newly inserted magazine. Missing tracking never manufactures an edge.
class Gesture {
    std::uint64_t weapon_=0,generation_=0;
    std::uint32_t started_=0;
    bool initialized_=false,mode_=false,armed_=false,down_=false,blocked_=false;
public:
    static constexpr std::uint32_t HoldMs=180;
    Output Tick(std::uint64_t weapon,std::uint64_t generation,bool mode,
                bool fresh,bool down,bool blocked,std::uint32_t now){
        if(!initialized_||weapon_!=weapon||generation_!=generation||mode_!=mode){
            *this={};initialized_=true;weapon_=weapon;generation_=generation;mode_=mode;
        }
        if(!fresh||!weapon){armed_=false;down_=down;blocked_=true;return {};}
        if(!down){
            const bool tap=mode_&&armed_&&down_&&!blocked_&&!blocked&&std::uint32_t(now-started_)<HoldMs;
            armed_=true;down_=false;blocked_=false;return {tap,false};
        }
        if(!armed_){down_=true;return {};}
        const bool pressed=!down_;
        if(pressed){started_=now;blocked_=blocked;}
        else blocked_=blocked_||blocked;
        down_=true;
        if(blocked_)return {};
        return {!mode_&&pressed,mode_&&std::uint32_t(now-started_)>=HoldMs};
    }
};
}
