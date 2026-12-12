#pragma once
#include <cmath>
#include <algorithm>

// Third-person movement follows the observer's horizontal frame before HMD
// look rotation. Encode that desired direction in the native camera's WASD
// frame; observing left/right must not mean native camera left/right.
inline bool ObserverMovementYaw(const float native[9],const float observer[9],float& yaw){
    for(unsigned a:{0u,2u})if(!std::isfinite(native[a])||!std::isfinite(observer[a]))return false;
    if(std::hypot(native[0],native[2])<.2f||std::hypot(observer[0],observer[2])<.2f)return false;
    yaw=std::remainder(std::atan2(native[0],native[2])-std::atan2(observer[0],observer[2]),6.28318530718f);return true;
}
inline bool RotateMovement(float stick[2],float yaw){
    if(!std::isfinite(yaw)||!std::isfinite(stick[0])||!std::isfinite(stick[1]))return false;
    const float x=stick[0],y=stick[1],c=std::cos(yaw),s=std::sin(yaw);
    stick[0]=x*c-y*s;stick[1]=y*c+x*s;return true;
}

// Stick movement is encoded as the game's normal WASD input, whose frame is
// native camera yaw. Rotate it by the additional HMD heading used in rendering.
inline bool HeadRelativeMovement(const float reference[9],const float head[9],float stick[2],float bodyYaw=0) {
    for(unsigned i=0;i<9;++i)if(!std::isfinite(reference[i])||!std::isfinite(head[i]))return false;
    if(!std::isfinite(stick[0])||!std::isfinite(stick[1]))return false;
    float right=0,forward=0;
    for(unsigned i=0;i<3;++i){right-=reference[i*3]*head[i*3+2];forward+=reference[i*3+2]*head[i*3+2];}
    const float length=std::hypot(right,forward);if(length<.2f)return false;
    right/=length;forward/=length;
    const float limit=std::max(1.f,std::hypot(stick[0],stick[1]));
    const float x=stick[0]/limit,y=stick[1]/limit;
    const float sx=x*forward+y*right,sy=y*forward-x*right;
    if(!std::isfinite(bodyYaw))return false;
    const float c=std::cos(bodyYaw),s=std::sin(bodyYaw);
    stick[0]=sx*c-sy*s;stick[1]=sy*c+sx*s;return true;
}
