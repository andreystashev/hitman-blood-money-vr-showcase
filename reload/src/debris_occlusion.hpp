#pragma once
#include <algorithm>
#include <cmath>
namespace DebrisOcclusion {
// Read-only eye-to-debris segment against current world-space model volumes.
// This supplements world rays for owner-drawn weapons and the player's body,
// which native static-scene rays deliberately exclude.
template<class Box>bool Covered(const float eye[3],const float point[3],const Box& box){
    if(!box.visible)return false;
    float enter=0,leave=1;bool inside=true;
    for(unsigned axis=0;axis<3;++axis){
        float p=0,d=0;for(unsigned a=0;a<3;++a){
            p+=(eye[a]-box.center[a])*box.basis[axis*3+a];d+=(point[a]-eye[a])*box.basis[axis*3+a];}
        const float half=box.halfExtents[axis]+.3f;
        if(!std::isfinite(p)||!std::isfinite(d)||!std::isfinite(half)||half<=0)return false;
        inside=inside&&std::fabs(p)<=half;
        if(std::fabs(d)<1e-6f){if(std::fabs(p)>half)return false;continue;}
        float low=(-half-p)/d,high=(half-p)/d;if(low>high)std::swap(low,high);
        enter=std::max(enter,low);leave=std::min(leave,high);if(enter>leave)return false;
    }
    return !inside&&enter<.995f&&leave>.001f;
}
template<class Box,unsigned N>bool Covered(const float eye[3],const float point[3],const Box (&boxes)[N]){
    for(const auto& box:boxes)if(Covered(eye,point,box))return true;return false;
}
}
