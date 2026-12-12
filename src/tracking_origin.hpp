#pragma once
#include <array>
#include <cmath>
#include <algorithm>

// The same bounded physical displacement is used by the eye camera, wrists
// and magazine pose. It is relative to calibration, never integrated per tick.
inline bool HeadDisplacement(const float body[9],const float reference[9],
                             const float neutral[3],const float live[3],float scale,float world[3],float nativeEyeDrop=0) {
    if(!std::isfinite(scale)||scale<=0)return false;
    float local[3]{};
    for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j) {
        if(!std::isfinite(reference[j*3+i])||!std::isfinite(live[j])||!std::isfinite(neutral[j]))return false;
        local[i]+=reference[j*3+i]*(live[j]-neutral[j]);
    }
    const float horizontal=std::sqrt(local[0]*local[0]+local[2]*local[2]);
    if(horizontal>.6f){local[0]*=.6f/horizontal;local[2]*=.6f/horizontal;}
    if(local[1]<-1.3f)local[1]=-1.3f;
    if(local[1]>.5f)local[1]=.5f;
    // Physical crouching also lowers the native character. Subtract only the
    // lowering not already represented by its current eye; avoid applying it twice.
    if(local[1]<0&&std::isfinite(nativeEyeDrop)&&nativeEyeDrop>0)
        local[1]=std::min(0.f,local[1]+nativeEyeDrop/scale);
    for(unsigned i=0;i<3;++i) {
        world[i]=scale*(body[6+i]*local[0]+body[3+i]*local[1]-body[i]*local[2]);
        if(!std::isfinite(world[i]))return false;
    }
    return true;
}

inline std::array<float,3> TrackingHeadAtHeight(const float head[3],float referenceHeight) {
    return {head[0],referenceHeight,head[2]};
}

// Keep locomotion and native stance height in the game anchor. Move the
// camera horizontally from the tracking reference without vertical HMD motion.
inline bool HorizontalHeadDisplacement(const float body[9],const float reference[9],
                                       const float neutral[3],const float live[3],float scale,float world[3]) {
    const auto head=TrackingHeadAtHeight(live,neutral[1]);
    if(!std::isfinite(live[1])||!HeadDisplacement(body,reference,neutral,head.data(),scale,world))return false;
    world[1]=0;
    return true;
}
