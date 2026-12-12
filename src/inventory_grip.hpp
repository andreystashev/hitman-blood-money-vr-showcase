#pragma once
#include <cmath>
#include <cstdint>
namespace InventoryGrip {
struct Edges {
    bool ready[2]{};bool open=false;int confirmed=-1;
    int Tick(bool selecting,const float grips[2],const bool valid[2],float press=.7f,float release=.5f){
        if(!selecting){*this={};return -1;}
        if(!open){*this={};open=true;}
        for(unsigned h=0;h<2;++h){
            if(!valid[h]||!std::isfinite(grips[h])){ready[h]=false;continue;}
            if(grips[h]<=release)ready[h]=true;
            if(confirmed<0&&ready[h]&&grips[h]>=press){confirmed=static_cast<int>(h);ready[h]=false;}
        }
        return confirmed;
    }
};
// The carousel previews two independent choices. Holding a grip pins that
// exact item while scrolling; only a new squeeze chooses the current row.
// An already released grip on entry preserves the old hand until the user
// squeezes/releases it. Missing input invalidates the pending edit, not a
// synthetic release that would hide an item after focus loss.
struct Selection {
    bool down[2]{},ready[2]{},valid=true;unsigned changed=0;
    std::uint32_t refs[2]{};
    void Open(const std::uint32_t held[2],const float grips[2],const bool tracked[2],float press=.7f){
        *this={};valid=true;
        for(unsigned h=0;h<2;++h){const bool fresh=tracked[h]&&std::isfinite(grips[h]);
            if(!fresh)valid=false;refs[h]=held[h];down[h]=fresh&&grips[h]>=press;ready[h]=fresh&&!down[h];}
    }
    void Tick(std::uint32_t selected,bool equippable,const float grips[2],const bool tracked[2],unsigned blocked,float press=.7f,float release=.5f){
        for(unsigned h=0;h<2;++h){
            if(!tracked[h]||!std::isfinite(grips[h])){valid=false;continue;}
            if(blocked&(1u<<h)){ready[h]=false;down[h]=grips[h]>release;continue;}
            if(grips[h]<=release){
                if(down[h]&&refs[h]){refs[h]=0;changed|=1u<<h;}
                down[h]=false;ready[h]=true;
            }else if(grips[h]>=press&&!down[h]){
                down[h]=true;
                if(ready[h]&&equippable&&selected){
                    refs[h]=selected;changed|=1u<<h;
                    // The same native instance cannot be in both hands.
                    if(refs[1-h]==selected){refs[1-h]=0;changed|=1u<<(1-h);}
                }
                ready[h]=false;
            }
        }
    }
};
// Cancel must not turn a grip released inside the paused menu into an item
// drop on its first resumed frame. Resume normal hold/release after a squeeze.
struct Retention {
    std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t serial=0,refs[2]{};
    unsigned Apply(std::uintptr_t who,std::uint64_t epoch,std::uint32_t receipt,const std::uint32_t saved[2],
                   const std::uint32_t held[2],const bool down[2],const bool valid[2]){
        if(player!=who){*this={};player=who;}
        if(generation!=epoch){refs[0]=refs[1]=0;generation=epoch;}
        if(receipt&&receipt!=serial){serial=receipt;for(unsigned h=0;h<2;++h)refs[h]=saved[h];}
        unsigned mask=0;
        for(unsigned h=0;h<2;++h){if(refs[h]!=held[h]||(valid[h]&&down[h]))refs[h]=0;
            if(refs[h])mask|=1u<<h;}
        return mask;
    }
};

}
