#pragma once
#include <cstdint>
#include <cmath>
namespace PDA {
struct DrawGesture {
    bool armed[2]{},holding[2]{};std::uint32_t since[2]{};unsigned mask=0;
    int Tick(bool active,const bool valid[2],const bool grip[2],const float trigger[2],unsigned occupied,unsigned held,std::uint32_t now){
        mask=0;int request=-1;
        for(unsigned h=0;h<2;++h){
            if(!active||!valid[h]||((occupied|held)&(1u<<h))||!std::isfinite(trigger[h])||trigger[h]<0||trigger[h]>1.05f){armed[h]=holding[h]=false;continue;}
            if(!grip[h]&&trigger[h]<=.25f){armed[h]=true;holding[h]=false;continue;}
            if(!grip[h]||trigger[h]<.75f){holding[h]=false;continue;}
            if(!armed[h])continue;
            if(!holding[h]){holding[h]=true;since[h]=now;}
            mask|=1u<<h;
            if(now-since[h]>=400){if(request<0)request=h;armed[h]=holding[h]=false;}
        }
        return request;
    }
};
struct State {
    std::uintptr_t player=0;std::uint64_t scene=0;int hand=-1;
    unsigned Tick(std::uintptr_t who,std::uint64_t epoch,bool active,const bool valid[2],const bool down[2],unsigned occupied,int request=-1){
        if(player!=who||scene!=epoch){*this={};player=who;scene=epoch;}
        if(!who){hand=-1;return 0;}
        if(active&&request>=0&&request<2&&!(occupied&(1u<<request))&&valid[request]&&down[request])hand=request;
        if(hand>=0&&((occupied&(1u<<hand))||(active&&valid[hand]&&!down[hand])))hand=-1;
        return hand<0?0u:1u<<hand;
    }
};
}
