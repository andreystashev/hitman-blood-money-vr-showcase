#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace CaptiveAnimation {
struct Pose {unsigned count=0;float q[256][4]{},p[256][3]{};};
using Read=bool(*)(std::uintptr_t model,std::uint32_t frame,Pose& pose);
struct Overlay {
    const Pose* from=nullptr;
    const Pose* to=nullptr;
    float fraction=0,weight=0;
};
using ReadOverlay=bool(*)(std::uintptr_t model,Overlay& overlay);
struct Raise {
    static constexpr unsigned DurationMs=640;
    Pose keys[4]{},alternate{};
    std::uint32_t start=0;
    std::uint32_t renderedFrame=0,renderedTick=0;
    unsigned elapsed=0,walkTime=0,restMs=3500,firstRestMs=1050;
    float alternateWeight=0;
    bool visible=false,varied=false;

    void Advance(std::uint32_t frame,std::uint32_t tick,bool walking=false){
        if(!visible){visible=true;renderedFrame=frame;renderedTick=tick;return;}
        if(frame==renderedFrame)return;
        // The scene can spend hundreds of milliseconds committing the first
        // linked pose. Count bounded visible frames and share them across eyes.
        const auto step=std::min(tick-renderedTick,36u);
        elapsed=std::min(DurationMs,elapsed+step);
        renderedFrame=frame;renderedTick=tick;
        if(elapsed<DurationMs||!alternate.count)return;
        const unsigned rest=varied?restMs:firstRestMs;
        if(walking){
            walkTime+=step;
            if(walkTime>=rest+2300){walkTime-=rest+2300;varied=true;}
        }
        const float target=walking&&walkTime>=(varied?restMs:firstRestMs)?.82f:0.f;
        const float change=float(step)/900.f;
        alternateWeight+=std::clamp(target-alternateWeight,-change,change);
    }

    bool Sample(std::uint32_t now,Pose& pose)const{
        if(!start||!keys[0].count)return false;
        const float t=std::min(1.f,float(now-start)/DurationMs);
        if(t>=1){
            if(alternateWeight>0&&Blend(keys[3],alternate,alternateWeight,pose))return true;
            pose=keys[3];return true;
        }
        const float cursor=3*t*t*(3-2*t);
        const unsigned index=std::min(2u,unsigned(cursor));
        return Blend(keys[index],keys[index+1],cursor-index,pose);
    }

    static bool Blend(const Pose& from,const Pose& to,float w,Pose& pose){
        if(!from.count||to.count!=from.count)return false;
        pose.count=from.count;
        for(unsigned i=1;i<pose.count;++i){
            float dot=0,norm=0;
            for(unsigned a=0;a<4;++a)dot+=from.q[i][a]*to.q[i][a];
            const float sign=dot<0?-1.f:1.f;
            for(unsigned a=0;a<4;++a){
                pose.q[i][a]=(1-w)*from.q[i][a]+w*sign*to.q[i][a];
                norm+=pose.q[i][a]*pose.q[i][a];
            }
            if(!std::isfinite(norm)||norm<.01f)return false;
            const float inv=1/std::sqrt(norm);
            for(auto& q:pose.q[i])q*=inv;
            for(unsigned a=0;a<3;++a)pose.p[i][a]=from.p[i][a]+w*(to.p[i][a]-from.p[i][a]);
        }
        return true;
    }
};
}
