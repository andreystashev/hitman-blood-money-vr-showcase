#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
namespace TorsoPose {
inline float ShoulderDepthShift(const float left[3],const float right[3]){
    const float width=std::fabs(left[0]-right[0]),depth=left[2]-right[2];
    if(!std::isfinite(width)||!std::isfinite(depth)||width<.01f||std::fabs(depth)>width)return 0;
    // Correct the standing gun-side lead without changing the chest center
    // or moving either shoulder sideways. Larger skews may be authored poses.
    return std::clamp(.5f*depth,-.14f*width,.14f*width);
}
inline bool Unit(const float q[4]) {
    float n=0;for(int i=0;i<4;++i){if(!std::isfinite(q[i]))return false;n+=q[i]*q[i];}
    return std::fabs(n-1)<.005f;
}
inline void Multiply(const float a[4],const float b[4],float out[4]) {
    const float q[4]={a[3]*b[0]+a[0]*b[3]+a[1]*b[2]-a[2]*b[1],
        a[3]*b[1]-a[0]*b[2]+a[1]*b[3]+a[2]*b[0],
        a[3]*b[2]+a[0]*b[1]-a[1]*b[0]+a[2]*b[3],
        a[3]*b[3]-a[0]*b[0]-a[1]*b[1]-a[2]*b[2]};
    std::memcpy(out,q,sizeof(q));
}
inline void Inverse(const float q[4],float out[4]) {
    const float v[4]={-q[0],-q[1],-q[2],q[3]};std::memcpy(out,v,sizeof(v));
}
// Keep model-space yaw relative to the bind pose, remove pitch/roll, then
// compensate the animated parent's tilt through this spine joint alone.
inline bool Upright(const float current[4],const float rest[4],const float parent[4],float local[4]) {
    if(!Unit(current)||!Unit(rest)||!Unit(parent))return false;
    float inverse[4]{},relative[4]{},goal[4]{},yawQ[4]{};
    Inverse(rest,inverse);Multiply(current,inverse,relative);
    const float x=2*(relative[0]*relative[2]+relative[3]*relative[1]);
    const float z=1-2*(relative[0]*relative[0]+relative[1]*relative[1]);
    float angle=0;
    if(std::hypot(x,z)>=.1f)angle=std::atan2(x,z);
    else {
        const float rightX=1-2*(relative[1]*relative[1]+relative[2]*relative[2]);
        const float rightZ=2*(relative[0]*relative[2]-relative[3]*relative[1]);
        if(std::hypot(rightX,rightZ)<.1f)return false;
        angle=std::atan2(-rightZ,rightX);
    }
    const float yaw=angle*.5f;
    yawQ[1]=std::sin(yaw);yawQ[3]=std::cos(yaw);
    Multiply(yawQ,rest,goal);Inverse(parent,inverse);Multiply(inverse,goal,local);
    return Unit(local);
}
}
