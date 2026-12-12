#pragma once
#include "reload_logic.hpp"
#include <cstdint>
#include <algorithm>
#include <cmath>
namespace CasingFlight {
inline float Random(std::uint32_t& seed){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return float(seed&0xffffu)/65535.f;}
struct Flight {ReloadLogic::Vec3 velocity{};float spin=0,spinDelay=0;};
inline Flight Launch(const float basis[9],std::uint32_t token,bool rifle=false){
    auto seed=token?token:0x9e3779b9u;
    // Rifle cases leave the port side-and-back. Their first visible pose is
    // aligned with the bore; tumbling starts once clear of the receiver.
    const float forward=rifle?-(.91f+Random(seed)*.65f):(Random(seed)-.5f)*.70f;
    const float side=1.35f+Random(seed)*.80f;
    const float up=.25f+Random(seed)*.45f;
    Flight f;
    f.velocity={basis[0]*forward+basis[6]*side+basis[3]*up,
                basis[1]*forward+basis[7]*side+basis[4]*up,
                basis[2]*forward+basis[8]*side+basis[5]*up};
    f.spin=(Random(seed)>.5f?1.f:-1.f)*((rifle?4.f:6.f)+Random(seed)*(rifle?3.f:7.f));
    f.spinDelay=rifle?.095f:0.f;
    return f;
}
inline unsigned LongAxis(const float half[3]){
    unsigned length=0;
    for(unsigned axis=1;axis<3;++axis)if(half[axis]>half[length])length=axis;
    return length;
}
inline float MeshScale(const float half[3],float targetLength){
    const float length=2*half[LongAxis(half)];
    return std::isfinite(length)&&length>0&&std::isfinite(targetLength)&&targetLength>0?
        std::min(1.f,targetLength/length):1.f;
}
// Automatic charging handles are not ejection ports. Place the port near
// the feed/chamber and offset to the receiver side in the immutable gun frame.
inline void ReceiverPort(const float feed[3],const float basis[9],const float offset[3],float units,float out[3]){
    for(unsigned a=0;a<3;++a)out[a]=feed[a]+units*(basis[6+a]*offset[0]+basis[3+a]*offset[1]+basis[a]*offset[2]);
}
}
