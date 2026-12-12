#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace HostageWalk {
inline constexpr float MoveDeadzone=.12f,TurnDeadzone=.15f;
inline constexpr float FullStickTurnPerFrame=.032f; // About 110 degrees/second at the native 60 Hz reference.
struct Selector {
    bool active=false,side=false;int forwardSign=1,pending=-1;std::uint32_t since=0;
    int Update(float forward,float lateral,std::uint32_t now=0){
        if(!std::isfinite(forward)||!std::isfinite(lateral))return -1;
        if(std::hypot(forward,lateral)<1e-4f){*this={};return -1;}
        const float f=std::fabs(forward),l=std::fabs(lateral);
        // Start the correct gait on the first step. While already walking,
        // keep a short hysteresis around adjacent directions.
        bool next=side;
        if(!side&&l>1.45f*f)next=true;
        else if(side&&l<1.15f*f)next=false;
        if(!active||!now||std::min(f,l)<1e-4f){side=next;pending=-1;}
        else if(next==side)pending=-1;
        else if(pending!=int(next)){pending=int(next);since=now;}
        else if(now-since>=60){side=next;pending=-1;}
        active=true;
        if(f>.15f*l)forwardSign=forward<0?-1:1;
        return side?(lateral<0?3:2):(forwardSign<0?1:0);
    }
};
}
