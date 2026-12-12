#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace HostageBackGrip {
inline bool Finite(const float* p,unsigned n){for(unsigned i=0;i<n;++i)if(!std::isfinite(p[i]))return false;return true;}
inline bool Upright(float basis[9]){
    const float length=std::hypot(basis[0],basis[2]);
    if(!std::isfinite(length)||length<.25f)return false;
    const float x=basis[0]/length,z=basis[2]/length;
    const float frame[]{x,0,z,0,1,0,z,0,-x};
    for(unsigned i=0;i<9;++i)basis[i]=frame[i];
    return true;
}
struct Contact {
    float height=1.44f,depth=.30f;
    std::uint32_t tick=0;
    float floor=0,verticalCorrection=0;
    std::uint32_t floorTick=0;

    void FollowFloor(std::uint32_t now,float rootHeight){
        if(!std::isfinite(rootHeight))return;
        const auto elapsed=now-floorTick;
        const float step=rootHeight-floor;
        if(!floorTick||elapsed>150||std::fabs(step)>.25f)verticalCorrection=0;
        else verticalCorrection=std::clamp(verticalCorrection*std::exp(-.020f*elapsed)-step,-.115f,.115f);
        floor=rootHeight;floorTick=now;
    }

    void FollowUpperSpine(std::uint32_t now,float spineHeight,float spineDepth){
        if(!std::isfinite(spineHeight)||spineHeight<.58f||spineHeight>1.68f||
           !std::isfinite(spineDepth)||std::fabs(spineDepth)>.30f)return;
        const auto seconds=(tick?std::min(now-tick,33u):16u)*.001f;
        const auto targetHeight=std::clamp(spineHeight+.16f,.78f,1.58f);
        // The native raised-shoulder pose puts the spine itself behind the
        // root. Place the palm outside the skinned back, not at that bone.
        const auto targetDepth=std::clamp(spineDepth+.17f,.24f,.37f);
        const float adjustment=1.4f*seconds;
        height+=std::clamp(targetHeight-height,-adjustment,adjustment);
        depth+=std::clamp(targetDepth-depth,-adjustment,adjustment);
        tick=now;
    }
    bool World(const float basis[9],const float root[3],float units,float out[3])const{
        if(!Finite(basis,9)||!Finite(root,3)||!std::isfinite(units)||units<=0)return false;
        // The palm center stays on the captive's centerline. The aligned
        // basis places it at the back of the chest for either gripping hand.
        for(unsigned a=0;a<3;++a)out[a]=root[a]+depth*units*basis[a];
        out[1]+=(height+verticalCorrection)*units;
        return true;
    }
};
}
