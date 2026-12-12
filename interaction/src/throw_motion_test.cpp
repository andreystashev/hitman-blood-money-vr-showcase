#include "throw_motion.hpp"
#include "item_policy.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace ThrowMotion;
bool Near(float a,float b){return std::fabs(a-b)<.001f;}
int main(){
    assert(GentleRelease({})&&GentleRelease({.1f,-.12f,.1f})&&!GentleRelease({0,.4f,0})&&!GentleRelease({std::numeric_limits<float>::quiet_NaN(),0,0}));
    static_assert(ItemPolicy::Coin==0x12C&&ItemPolicy::Bomb==8,"Supported EXE item enum values");
    static_assert(ItemPolicy::Binocular(0x10A)&&ItemPolicy::PhysicalReleaseException(0x10A),"EXE type 10A is a physically releasable binocular, not a coin");
    static_assert(ItemPolicy::PhysicalReleaseException(9)&&ItemPolicy::PhysicalReleaseException(0x26),"Explicit VR grip release drops essential tools rather than silently holstering them");
    static_assert(!ItemPolicy::Firearm(1)&&!ItemPolicy::Firearm(8)&&!ItemPolicy::Firearm(9)&&!ItemPolicy::Firearm(0x25)&&
        !ItemPolicy::Firearm(0x2B)&&ItemPolicy::Firearm(2)&&ItemPolicy::Firearm(3)&&ItemPolicy::Firearm(0xA)&&
        ItemPolicy::Firearm(0x24)&&ItemPolicy::Firearm(0xBA),"EXE firearm boundaries include Silverballers/Browning, exclude bomb and baseball bat");
    History h;for(int i=0;i<=8;++i)h.Add(10+i*.01,{float(i)*.04f,0,0});
    History run,relativeSwing;
    for(unsigned i=0;i<=8;++i){const float x=float(i)*.03f;run.Add(1+i*.01,{x,0,0});relativeSwing.Add(1+i*.01,Relative({x,1.5f,0},{x,0,0}));}
    const auto runningDrop=CarrierVelocity(Assist(relativeSwing.Velocity(1.08,0,14,2.2f),1.05f,14),run.Velocity(1.08,0,10,1),false);
    assert(Near(runningDrop.x,3)&&GentleRelease(relativeSwing.Velocity(1.08,0,14,1))); // Run never receives swing gain or upward assistance.
    auto v=h.Velocity(10.08);assert(Near(v.x,4)&&v.y==0&&v.z==0);
    h.Add(10.09,{.32f,0,0});v=h.Velocity(10.09);assert(v.x>3); // Latest sample stopped; swing survives.
    assert(h.Velocity(10.2).x==0); // Old motion cannot become a deferred throw.
    History shortFlick,stoppedFlick,resting;
    for(unsigned i=0;i<=5;++i){
        shortFlick.Add(i*.02,{0,0,i>=3?.018f:0.f});
        stoppedFlick.Add(i*.02,{0,0,i==3?.018f:0.f});
        resting.Add(i*.02,{0,0,i%2?.004f:0.f});
    }
    assert(GentleRelease(shortFlick.Velocity(.10,0,14,1,.10))&&Near(shortFlick.ShortSwing(.10,14).z,.9f));
    assert(GentleRelease(shortFlick.ShortSwing(.10,14,1.2f))&&GentleRelease(shortFlick.ShortSwing(.17,14)));
    assert(GentleRelease(stoppedFlick.ShortSwing(.10,14))&&GentleRelease(resting.ShortSwing(.10,14)));
    h.Reset();for(int i=0;i<=6;++i)h.Add(i*.012,{0,float(i)*.06f,0});
    v=h.Velocity(.072);assert(Near(v.y,5)&&v.x==0); // Underhand/upward throw.
    auto assisted=Assist(h.Velocity(.072,.12f,14,2.2f),1.6f,14);
    assert(Near(assisted.y,14)&&assisted.x==0); // More airtime, bounded speed.
    assisted=Assist({2,-1,0},1.6f,14);assert(Near(assisted.x,2)&&Near(assisted.y,-1));
    assisted=Assist({},1.6f,14);assert(assisted.x==0&&assisted.y==0); // Still drop.
    assert(Near(GravityCorrection(2000,.01f,.55f),.09f));
    assert(GravityCorrection(2000,.2f,.55f)==0&&GravityCorrection(2000,.01f,1)==0);
    // Lower upward boost and native gravity fraction give a lower apex with
    // longer catch time, instead of compensating fast falls with higher throws.
    const float oldSpeed=2*2.2f*1.6f,newSpeed=Assist({0,2*2.2f,0},1.05f,14).y;
    const float oldGravity=20,newGravity=20*.55f;
    assert(newSpeed*newSpeed/(2*newGravity)<oldSpeed*oldSpeed/(2*oldGravity));
    assert(2*newSpeed/newGravity>2*oldSpeed/oldGravity);
    h.Reset();h.Add(1,{});h.Add(1.02,{});assert(h.Velocity(1.02).x==0);
    h.Reset();h.Add(1,{});h.Add(1.01,{.2f,0,0});assert(Near(h.Velocity(1.01,0,8).x,8));
    h.Add(1.02,{50,0,0});assert(h.Velocity(1.02).x==0); // Recenter/teleport resets history.
    h.Reset();h.Add(1,{});h.Add(1.1,{.1f,0,0});h.Add(1.09,{.2f,0,0});assert(h.Velocity(1.09).x==0);
    h.Add(1.10,{std::numeric_limits<float>::quiet_NaN(),0,0});assert(h.Velocity(1.10).x==0);
    h.Add(2,{});h.Add(2, {1,0,0});assert(h.Velocity(2).x==0); // Repeated tracking timestamp is not velocity.
    h.Add(2.2,{.2f,0,0});assert(h.Velocity(2.2).x==0); // Tracking gap.
    RotationHistory spin;float basis[9]{};
    for(unsigned i=0;i<=5;++i){const float a=i*.04f;const float m[9]{std::cos(a),std::sin(a),0,-std::sin(a),std::cos(a),0,0,0,1};
        std::copy(m,m+9,basis);spin.Add(3+i*.01,m,true);}
    const auto angular=spin.Velocity(3.05,basis);assert(angular.z>3.8f&&angular.z<4.1f);
    float old[9]{};PreviousRotation(basis,angular,.01f,old);assert(old[1]<basis[1]);
    for(unsigned i=0;i<3;++i){float length=0;for(unsigned a=0;a<3;++a)length+=old[i*3+a]*old[i*3+a];assert(std::fabs(length-1)<.001f);}
    spin.Reset();assert(spin.Velocity(3.05,basis).z==0);
    std::puts("Throw history: swing/release, spin, upward motion, deadzone, limits, stale tracking, teleport and item classification PASS");
}
