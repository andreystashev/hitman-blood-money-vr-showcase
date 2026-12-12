#include "../../src/room_scale.hpp"
#include "../../src/tracking_origin.hpp"
#include <cassert>
#include <cstdio>
#include <limits>
namespace {
bool Close(float a,float b){return std::fabs(a-b)<.0001f;}
RoomScale::Sample Start(){
    RoomScale::Sample s{};s.player=47;s.calibration=1;s.tick=100;s.valid=s.enabled=s.controlsArmed=true;
    s.referenceRotation[0]=s.referenceRotation[4]=s.referenceRotation[8]=1;
    s.cameraBasis[2]=s.cameraBasis[4]=s.cameraBasis[6]=1;
    s.headPosition[1]=s.referencePosition[1]=1.7f;s.eyePosition[1]=170;return s;
}
float CameraX(const RoomScale::Sample& s,const RoomScale::Output& out){
    float origin[3],delta[3];for(unsigned a=0;a<3;++a)origin[a]=s.referencePosition[a]+out.origin[a];
    assert(HeadDisplacement(s.cameraBasis,s.referenceRotation,origin,s.headPosition,100,delta,out.eyeDrop));
    return s.eyePosition[0]+delta[0];
}
}
int main(){
    RoomScale::Engine engine;auto s=Start();auto out=engine.Tick(s);assert(!out.active);
    s.tick+=20;s.headPosition[0]=.4f;out=engine.Tick(s);assert(out.active&&Close(out.stick[0],1)&&Close(CameraX(s,out),40));
    for(int step=1;step<=8;++step){
        s.tick+=20;s.moveApplied=true;s.bodyPosition[0]=s.eyePosition[0]=step*5.f;
        out=engine.Tick(s);assert(Close(CameraX(s,out),40));
    }
    assert(!out.active&&Close(out.origin[0],.4f));
    for(int i=0;i<40;++i){s.tick+=20;out=engine.Tick(s);assert(!out.active&&Close(out.origin[0],.4f));}
    s.headPosition[0]=.7f;s.tick+=20;out=engine.Tick(s);assert(out.active);
    for(int i=0;i<20;++i){s.tick+=20;out=engine.Tick(s);assert(out.active&&Close(out.origin[0],.4f));}
    // Collision blocks native walking: never invent a body displacement.
    s.stick[1]=1;s.tick+=20;s.bodyPosition[2]+=10;out=engine.Tick(s);assert(!out.active&&Close(out.origin[0],.4f)&&Close(out.origin[2],0));
    s.stick[1]=0;s.tick+=20;out=engine.Tick(s);assert(out.active);
    s.valid=false;s.tick+=20;out=engine.Tick(s);assert(!out.active&&Close(out.origin[0],.4f));
    s.valid=true;s.tick+=20;s.bodyPosition[0]+=1000;s.eyePosition[0]+=1000;out=engine.Tick(s);
    assert(Close(out.origin[0],.4f)); // Pause/script teleport is not physical movement.
    s.tick+=200;s.bodyPosition[0]+=20;out=engine.Tick(s);assert(!out.active&&Close(out.origin[0],.4f));
    s.calibration=2;s.headPosition[0]=s.referencePosition[0]=.7f;s.tick+=20;out=engine.Tick(s);assert(!out.active&&Close(out.origin[0],0));
    // The same crouch produces one eye lowering, with or without native crouch.
    engine.Reset();s=Start();engine.Tick(s);s.tick+=20;s.headPosition[1]=1;s.eyePosition[1]=100;out=engine.Tick(s);
    float delta[3];assert(HeadDisplacement(s.cameraBasis,s.referenceRotation,s.referencePosition,s.headPosition,100,delta,out.eyeDrop));
    assert(Close(out.eyeDrop,70)&&Close(s.eyePosition[1]+delta[1],100));
    s.eyePosition[1]=170;s.tick+=20;out=engine.Tick(s);
    assert(HeadDisplacement(s.cameraBasis,s.referenceRotation,s.referencePosition,s.headPosition,100,delta,out.eyeDrop)&&Close(s.eyePosition[1]+delta[1],100));
    s.headPosition[1]=1.7f;s.bodyPosition[1]=50;s.eyePosition[1]=220;s.tick+=20;out=engine.Tick(s);assert(Close(out.eyeDrop,0));
    // Native turn and calibrated tracking yaw map actual body motion back once.
    engine.Reset();s=Start();const float yaw[9]={0,0,1,0,1,0,-1,0,0};std::memcpy(s.referenceRotation,yaw,sizeof(yaw));
    engine.Tick(s);s.headPosition[2]=-.4f;s.tick+=20;out=engine.Tick(s);assert(out.active&&Close(out.stick[0],1));
    s.bodyPosition[0]=s.eyePosition[0]=10;s.moveApplied=true;s.tick+=20;out=engine.Tick(s);assert(Close(out.origin[2],-.1f)&&Close(CameraX(s,out),40));
    s.headPosition[0]=std::numeric_limits<float>::quiet_NaN();s.tick+=20;out=engine.Tick(s);assert(!out.active&&Close(out.origin[2],-.1f));
    // Look backwards on a pipe, then return to native FPS. A yaw-only heading
    // rebase must retain room motion already consumed into character walking.
    engine.Reset();s=Start();engine.Tick(s);
    s.headPosition[0]=.4f;s.headPosition[2]=.3f;s.tick+=20;out=engine.Tick(s);assert(out.active);
    for(int step=1;step<=8;++step){
        s.tick+=20;s.moveApplied=true;s.bodyPosition[0]=s.eyePosition[0]=step*5.f;
        s.bodyPosition[2]=s.eyePosition[2]=-step*3.75f;out=engine.Tick(s);
    }
    assert(Close(out.origin[0],.4f)&&Close(out.origin[2],.3f));
    assert(!engine.RebaseHeading(48,1,2)&&!engine.RebaseHeading(47,9,2)&&!engine.RebaseHeading(47,1,1));
    assert(engine.RebaseHeading(47,1,2));s.calibration=2;
    const float backwards[9]{-1,0,0,0,1,0,0,0,-1};std::memcpy(s.referenceRotation,backwards,sizeof(backwards));
    s.tick+=20;out=engine.Tick(s);
    assert(!out.active&&Close(out.origin[0],.4f)&&Close(out.origin[2],.3f)&&Close(CameraX(s,out),40));
    assert(engine.RebaseHeading(47,2,3));s.calibration=3;std::memcpy(s.referenceRotation,yaw,sizeof(yaw));
    s.tick+=20;out=engine.Tick(s);
    assert(!out.active&&Close(out.origin[0],.4f)&&Close(out.origin[2],.3f)&&Close(CameraX(s,out),40));
    // Normal F7 has no migration request, even if its height/position happen
    // to match the previous calibration. It must clear the old consumed origin.
    s.calibration=4;s.tick+=20;out=engine.Tick(s);assert(Close(out.origin[0],0)&&Close(out.origin[2],0));
    std::puts("Room-scale tests PASS: native consumption, collision/manual/pause, explicit yaw-only migration, full recenter, yaw and single crouch lowering.");
}
