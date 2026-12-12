#include "snap_turn.hpp"
#include "body_heading.hpp"
#include "head_locomotion.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
namespace {
bool Close(float a,float b){return std::fabs(a-b)<.0001f;}
void Native(float yaw,float basis[9]){const float v[]{std::sin(yaw),0,std::cos(yaw),0,1,0,std::cos(yaw),0,-std::sin(yaw)};std::memcpy(basis,v,sizeof(v));}
}
int main(){
    SnapTurn::Gesture turn;
    const auto tick=[&](float x,float y=0,bool allowed=true,float degrees=45){return turn.Tick(47,1,1,x,y,allowed,degrees);};
    assert(tick(1)==0);assert(tick(0)==0);
    assert(Close(tick(1),SnapTurn::Pi/4));for(int n=0;n<50;++n)assert(tick(1)==0);
    assert(tick(-1)==0);tick(0);assert(Close(tick(-1),-SnapTurn::Pi/4));
    tick(0);assert(tick(.8f,1)==0);assert(Close(tick(.8f,.2f,true,30),SnapTurn::Pi/6));
    tick(0);assert(tick(0,0,false)==0);assert(tick(1)==0);tick(0);assert(tick(-1)<0);
    tick(0);assert(turn.Tick(48,1,1,1,0,true,45)==0);
    turn.Tick(48,1,1,0,0,true,45);assert(turn.Tick(48,2,1,1,0,true,45)==0);
    turn.Tick(48,2,1,0,0,true,45);assert(turn.Tick(48,2,2,1,0,true,45)==0);
    assert(SnapTurn::Degrees(0)==45&&SnapTurn::Degrees(181)==45&&SnapTurn::Degrees(5)==5&&SnapTurn::Degrees(180)==180);
    assert(SnapTurn::Degrees(std::numeric_limits<float>::quiet_NaN())==45);
    SnapTurn::Gesture paused;
    paused.Tick(47,1,1,0,0,true,45,100);assert(paused.Tick(47,1,1,1,0,true,45,500)==0);
    paused.Tick(47,1,1,0,0,true,45,510);paused.Suspend();assert(paused.Tick(47,1,1,1,0,true,45,520)==0);
    paused.Tick(47,1,1,0,0,true,45,530);assert(paused.Tick(47,1,1,1,0,true,45,540)>0);
    // Shared camera/hand basis rotates exactly by the requested angle. Native
    // visibility/body following must catch up without rotating the view twice.
    for(float angle:{-180.f,-90.f,-45.f,30.f,45.f,90.f,180.f}){
        BodyHeading::Engine engine;BodyHeading::Sample s{};s.player=47;s.calibration=1;s.tick=100;s.valid=s.armed=true;
        TrackingReference::Yaw(0,s.head);TrackingReference::Yaw(0,s.reference);Native(0,s.nativeBasis);
        engine.Tick(s);const float radians=angle*SnapTurn::Pi/180;auto out=engine.Tick(s,radians);
        float view[9];std::memcpy(view,s.nativeBasis,sizeof(view));BodyHeading::Compensate(view,out.consumed);
        assert(Close(view[0],std::sin(radians))&&Close(view[2],std::cos(radians)));
        float move[]{0,1};assert(HeadRelativeMovement(s.reference,s.head,move,out.consumed));
        for(unsigned a:{0u,2u})assert(Close(s.nativeBasis[6+a]*move[0]+s.nativeBasis[a]*move[1],view[a]));
        for(unsigned i=1;i<=12;++i){Native(radians*i/12,s.nativeBasis);s.tick+=20;out=engine.Tick(s);
            std::memcpy(view,s.nativeBasis,sizeof(view));BodyHeading::Compensate(view,out.consumed);
            assert(Close(view[0],std::sin(radians))&&Close(view[2],std::cos(radians)));}
        assert(std::fabs(out.error)<.001f);
        s.valid=false;const float before=out.consumed;assert(Close(engine.Tick(s,radians).consumed,before));
    }
    std::puts("Snap turn: exact angles, stable shared heading, native catch-up, neutral arming, menus/tracking lifecycle and bounds PASS.");
}
