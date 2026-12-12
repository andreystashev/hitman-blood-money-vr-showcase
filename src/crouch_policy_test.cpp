#include "crouch_policy.hpp"
#include "tracking_origin.hpp"
#include "tracking_reference.hpp"
#include <cassert>
#include <cstdio>
#include <limits>

float Eye(float physicalHeight,float offset){
    const float basis[9]={0,0,1,0,1,0,1,0,0},reference[9]={1,0,0,0,1,0,0,0,1};
    const float neutral[3]={0,1.7f,0},live[3]={0,physicalHeight,0};float delta[3]{};
    assert(HeadDisplacement(basis,reference,neutral,live,100,delta,offset));
    return 170-offset+delta[1];
}
int main(){
    assert(!CrouchPolicy::Physical(false,true,-.7f,false));
    assert(!CrouchPolicy::Physical(true,false,-.7f,false));
    assert(!CrouchPolicy::Physical(true,true,-.30f,false));
    assert(CrouchPolicy::Physical(true,true,-.40f,false));
    assert(CrouchPolicy::Physical(true,true,-.30f,true));
    assert(!CrouchPolicy::Physical(true,true,-.20f,true));
    assert(!CrouchPolicy::Physical(true,true,std::numeric_limits<float>::quiet_NaN(),true));
    CrouchPolicy::Camera camera;
    assert(camera.Tick(47,1,0,false,true)==0);
    assert(camera.Tick(47,1,5,false,true)==0); // idle animation is not a stance
    assert(camera.Tick(47,1,5,false,true,true)==5); // button follows from first animation step
    assert(Eye(1.7f,camera.Tick(47,1,70,false,true))==100); // button lowers eye
    assert(Eye(1.5f,camera.Tick(47,1,70,false,true))==100); // not 80: no double lowering
    assert(std::fabs(Eye(1.f,camera.Tick(47,1,70,true,true))-100)<.001f);
    assert(std::fabs(Eye(1.6f,camera.Tick(47,1,50,false,true))-160)<.001f); // physical recovery
    assert(camera.Tick(47,1,0,false,true)==0); // native animation completed
    assert(camera.Tick(47,1,60,false,true)==60); // subsequent button crouch
    assert(camera.Tick(48,2,40,false,true)==40); // lifecycle clears physical latch
    assert(camera.Tick(48,2,40,true,false)==40); // invalid input cannot start a physical cycle
    assert(camera.Tick(48,2,12,false,true)==0); // standing idle may not return to the original exact baseline
    for(unsigned i=0;i<100;++i)assert(camera.Tick(48,2,9,false,true)==0); // no residual lowering after an action
    assert(camera.Tick(48,2,12,false,true,true)==12); // button starts lowering immediately, even below threshold
    assert(camera.Tick(48,2,70,false,true)==70);
    CrouchPolicy::ButtonCamera button;
    assert(button.Tick(48,2,100,true,false,100)==0);
    const float firstStep=button.Tick(48,2,120,true,true,100);
    assert(firstStep>0&&firstStep<10);
    for(unsigned t=135;t<=450;t+=15)button.Tick(48,2,t,true,true,100);
    assert(std::fabs(button.Tick(48,2,470,true,true,100)-46)<.001f);
    assert(std::fabs(button.Tick(48,2,490,false,false,100)-46)<.001f); // Focus/pose gap.
    assert(button.Tick(48,2,510,true,false,100)<46);
    for(unsigned t=525;t<=800;t+=15)button.Tick(48,2,t,true,false,100);
    assert(button.Tick(48,2,810,true,false,100)==0);
    assert(button.Tick(49,3,830,true,false,100)==0);
    std::puts("Crouch policy PASS: independent enable, hysteresis, native camera lowering and physical recovery.");
}
