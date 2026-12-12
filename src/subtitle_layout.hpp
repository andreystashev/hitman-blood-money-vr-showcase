#pragma once
#include "vr_math.hpp"

namespace SubtitleLayout {
struct Placement {
    float x=.5f,y=.69f,scaleX=1.f,scaleY=1.f,maxWidth=.76f;
};

inline constexpr float Distance=2.f;

// Place the original glyphs on a single head-centred plane. Each eye sees
// the same line from its own position and through its own field of view.
inline Placement ForEye(const float (&offset)[2][3],const float (&fov)[2][4],unsigned eye) {
    if(eye>=2)return {};
    float depth[2]{},horizontal[2]{},vertical[2]{};
    float left=-INFINITY,right=INFINITY,bottom=-INFINITY,top=INFINITY;
    for(unsigned i=0;i<2;++i){
        if(!ValidFov(fov[i]))return {};
        for(const float axis:offset[i])if(!std::isfinite(axis)||std::fabs(axis)>.2f)return {};
        depth[i]=Distance+offset[i][2];
        horizontal[i]=fov[i][0]+fov[i][1];
        vertical[i]=fov[i][2]+fov[i][3];
        left=std::max(left,offset[i][0]+depth[i]*(.14f*horizontal[i]-fov[i][0]));
        right=std::min(right,offset[i][0]+depth[i]*(.86f*horizontal[i]-fov[i][0]));
        bottom=std::max(bottom,offset[i][1]+depth[i]*(fov[i][2]-.79f*vertical[i]));
        top=std::min(top,offset[i][1]+depth[i]*(fov[i][2]-.21f*vertical[i]));
    }
    if(left>right||bottom>top)return {};
    const float x=std::clamp(0.f,left,right);
    const float y=std::clamp(-.38f*Distance,bottom,top);
    Placement placement[2]{};
    float width=.76f;
    for(unsigned i=0;i<2;++i){
        auto& p=placement[i];
        p.x=((x-offset[i][0])/depth[i]+fov[i][0])/horizontal[i];
        p.y=(fov[i][2]-(y-offset[i][1])/depth[i])/vertical[i];
        p.scaleX=2.f*Distance/(depth[i]*horizontal[i]);
        p.scaleY=2.f*Distance/(depth[i]*vertical[i]);
        width=std::min(width,2.f*(std::min(p.x,1.f-p.x)-.04f)/p.scaleX);
    }
    placement[eye].maxWidth=width;
    return placement[eye];
}
}
