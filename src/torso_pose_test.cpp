#include "torso_pose.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
int main() {
    using namespace TorsoPose;
    const float identity[4]={0,0,0,1};
    const float rest[4]={.70710678f,.70710678f,0,0}; // Native pelvis bind frame.
    const float bend[4]={std::sin(.5f),0,0,std::cos(.5f)};
    const float yaw[4]={0,std::sin(.4f),0,std::cos(.4f)};
    float tilted[4]{},current[4]{},parent[4]{},local[4]{},result[4]{},expected[4]{};
    Multiply(bend,rest,tilted);Multiply(yaw,tilted,current);Multiply(yaw,bend,parent);
    assert(Upright(current,rest,parent,local));Multiply(parent,local,result);Multiply(yaw,rest,expected);
    for(int i=0;i<4;++i)assert(std::fabs(result[i]-expected[i])<.0001f);
    const float vertical[4]={.70710678f,0,0,.70710678f};
    Multiply(vertical,rest,tilted);Multiply(yaw,tilted,current);
    assert(Upright(current,rest,parent,local));Multiply(parent,local,result);
    for(int i=0;i<4;++i)assert(std::fabs(result[i]-expected[i])<.0001f);
    assert(Upright(identity,identity,identity,local)&&Unit(local));
    float invalid[4]={0,0,0,2};assert(!Upright(invalid,rest,parent,local));
    invalid[3]=std::numeric_limits<float>::quiet_NaN();assert(!Upright(current,invalid,parent,local));
    const float left[]{18.f,145.f,-2.f},right[]{-18.f,145.f,6.f};
    const auto shift=ShoulderDepthShift(left,right);
    assert(shift==-4.f&&left[2]-shift==right[2]+shift);
    assert(ShoulderDepthShift(right,left)==-shift&&ShoulderDepthShift(left,left)==0);
    std::puts("Torso pose: pelvis tilt compensation, bind-frame preservation, yaw preservation, invalid pose rejection PASS");
}
