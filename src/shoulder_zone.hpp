#pragma once
#include <cmath>
#include <cstdint>

namespace ShoulderZone {
struct ReachHeading {
    float yaw=0;
    bool valid=false;
    template<class Vec> void Update(float headYaw,const Vec (&hands)[2],const bool (&tracked)[2]){
        // A glance over one shoulder during the reach must not rotate either
        // storage zone away from the hand which is already approaching it.
        bool reaching=false;
        for(unsigned h=0;h<2;++h)if(tracked[h]){
            const auto& p=hands[h];
            reaching|=p.y>-.24f&&p.z>-.025f&&(std::fabs(p.x)>.14f||p.y>.08f);
        }
        if(!valid||!reaching)yaw=headYaw;
        valid=true;
    }
};
// Tracking coordinates use +Z behind the player, independent of world yaw.
template<class Vec> bool Relative(const float* head,const float* hand,float yaw,Vec& out){
    const float x=hand[0]-head[0],y=hand[1]-head[1],z=hand[2]-head[2];
    if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(z)||!std::isfinite(yaw))return false;
    const float c=std::cos(yaw),s=std::sin(yaw);
    out={c*x-s*z,y,s*x+c*z};return true;
}
template<class Vec> bool StowReach(const Vec& delta,bool retaining=false){
    const float side=(std::fabs(delta.x)-.19f)/(retaining?.28f:.25f);
    const float vertical=(delta.y-.035f)/(retaining?.28f:.24f);
    const float depth=(delta.z-.21f)/(retaining?.23f:.19f);
    return delta.z>=(retaining?.055f:.09f)&&side*side+vertical*vertical+depth*depth<=1;
}
struct EarContact {
    int slot=-1;
    bool ready=false,inside=false,moved=false;
    float wrist[3]{};
    std::uint32_t movedAt=0,trackedAt=0;
    bool Update(const float hand[3],std::uint32_t now,bool inReach,int side=-1){
        trackedAt=now;
        // Turning or translating the headset must not start a stow with a
        // still controller. Once reached, the hand may rest by the ear.
        const float distance=std::hypot(hand[0]-wrist[0],hand[1]-wrist[1],hand[2]-wrist[2]);
        if(!ready||distance>=.032f){
            if(ready){moved=true;movedAt=now;}
            for(unsigned a=0;a<3;++a)wrist[a]=hand[a];
            ready=true;
        }
        const bool reached=inReach&&(inside||(moved&&now-movedAt<=230));
        if(!reached)slot=-1;
        else if(!inside)slot=side;
        inside=reached;
        return inside;
    }
};
struct StowContact {
    std::uint32_t ref=0,tick=0;bool inside=false;
    bool Resolve(std::uint32_t item,std::uint32_t now,bool tracked,bool behind){
        if(!item||ref!=item)*this={item,0,false};
        if(!item)return false;
        if(tracked){inside=behind;tick=now;}
        return inside&&now-tick<=240;
    }
};

struct ReachCue {
    int slot=-1;
    bool played=false;

    void Consume(int side){slot=side;played=true;}

    bool Update(int side,bool observed,std::uint32_t ready){
        if(observed&&slot!=side){*this={};slot=side;}
        if(!observed||slot<0||played||!ready)return false;
        played=true;return true;
    }
};

struct BladeStow {
    std::uint32_t ref=0,since=0,sample=0;
    float anchor[3]{},previous[3]{};

    bool Update(std::uint32_t item,bool inReach,const float position[3],std::uint32_t tick){
        if(!item||!inReach){*this={};return false;}
        if(ref!=item||tick-sample>100){
            ref=item;since=sample=tick;
            for(unsigned a=0;a<3;++a)anchor[a]=previous[a]=position[a];
            return false;
        }
        if(tick!=sample){
            const float travel=std::hypot(position[0]-anchor[0],position[1]-anchor[1],position[2]-anchor[2]);
            const float step=std::hypot(position[0]-previous[0],position[1]-previous[1],position[2]-previous[2]);
            if(travel>.027f||(step>.008f&&step>.00065f*(tick-sample))){
                since=tick;
                for(unsigned a=0;a<3;++a)anchor[a]=position[a];
            }
            for(unsigned a=0;a<3;++a)previous[a]=position[a];
            sample=tick;
        }
        return tick-since>=140;
    }
};
}
