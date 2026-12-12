#pragma once
#include "math.hpp"
#include <algorithm>
#include <cstdint>
namespace ObservationView {
inline bool CenterProjection(float offset[3],float fov[4],const float other[4],float sourceAspect=0){
    for(unsigned a=0;a<4;++a)if(!std::isfinite(fov[a])||!std::isfinite(other[a])||fov[a]<=.01f||other[a]<=.01f)return false;
    float horizontal=std::max({fov[0],fov[1],other[0],other[1]});
    float vertical=std::max({fov[2],fov[3],other[2],other[3]});
    // The existing full-view mono transport crops non-square buffers to the
    // headset aspect. Render the corresponding guard area, so that crop keeps
    // the intended FOV and does not stretch or zoom the observation view.
    if(std::isfinite(sourceAspect)&&sourceAspect>.1f&&sourceAspect<8){
        if(sourceAspect>horizontal/vertical)horizontal=vertical*sourceAspect;
        else vertical=horizontal/sourceAspect;
    }
    fov[0]=fov[1]=horizontal;fov[2]=fov[3]=vertical;
    offset[0]=offset[1]=offset[2]=0;return true;
}

// A fixed peephole/closet eye: bounded angular look, no positional head orbit.
// This is a render limit, not a change to the native observation strategy.
struct Anchor {
    std::uintptr_t player=0,scene=0;unsigned command=0;std::uint32_t calibration=0;
    bool ready=false;float native[12]{};HeadPose reference{};
    void Reset(){*this={};}
    bool Apply(std::uintptr_t who,std::uintptr_t level,unsigned exit,std::uint32_t zero,
               const HeadPose& head,float view[12]){
        if(!who||!zero||!head.valid)return false;
        if(!ready||player!=who||scene!=level||command!=exit||calibration!=zero){
            for(unsigned a=0;a<12;++a)if(!std::isfinite(view[a]))return false;
            player=who;scene=level;command=exit;calibration=zero;reference=head;
            std::memcpy(native,view,sizeof(native));ready=true;
        }
        float relative[3][3]{};RelativeRotation(reference,head,relative);
        const float yawLimit=exit==51?.35f:.61f,pitchLimit=exit==51?.26f:.44f;
        const float yaw=std::clamp(std::atan2(relative[0][2],relative[2][2]),-yawLimit,yawLimit);
        const float pitch=std::clamp(std::atan2(-relative[1][2],std::hypot(relative[0][2],relative[2][2])),-pitchLimit,pitchLimit);
        const float cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
        const float rotation[3][3]{{cy,sy*sp,sy*cp},{0,cp,-sp},{-sy,cy*sp,cy*cp}};
        std::memcpy(view,native,sizeof(native));ApplyHeadRotation(view,rotation);return true;
    }
};
}
