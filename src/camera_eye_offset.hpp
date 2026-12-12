#pragma once
#include "tracking_reference.hpp"
namespace CameraEyeOffset {
inline bool HorizontalForward(const float anchor[9],const float reference[9],const float head[9],float forward[3]) {
    float referenceYaw=0,headYaw=0;
    if(!TrackingReference::Heading(reference,referenceYaw)||!TrackingReference::Heading(head,headYaw))return false;
    float r[3][3]{},heading[9];TrackingReference::Yaw(headYaw-referenceYaw,&r[0][0]);
    std::memcpy(heading,anchor,sizeof(heading));ApplyHeadRotation(heading,r);
    const float horizontal=std::hypot(heading[0],heading[2]);
    if(!std::isfinite(horizontal)||horizontal<.01f)return false;
    forward[0]=heading[0]/horizontal;forward[1]=0;forward[2]=heading[2]/horizontal;
    return true;
}
inline bool Apply(float position[3],const float forward[3],float distance) {
    const float horizontal=std::hypot(forward[0],forward[2]);
    if(!std::isfinite(distance)||distance<0||!std::isfinite(horizontal)||horizontal<.25f)return false;
    position[0]+=forward[0]/horizontal*distance;position[2]+=forward[2]/horizontal*distance;
    return true;
}
}
