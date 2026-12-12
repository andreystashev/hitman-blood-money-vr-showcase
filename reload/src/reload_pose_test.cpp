#include "reload_pose.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>

namespace {
using ReloadLogic::Vec3;
bool Near(float a,float b) { return std::fabs(a-b)<2e-5f; }
void Same(Vec3 a,Vec3 b) { assert(Near(a.x,b.x)&&Near(a.y,b.y)&&Near(a.z,b.z)); }
ReloadLogic::Pose Map(const ReloadPose::Input& input) {
    ReloadLogic::Pose result{};assert(ReloadPose::Map(input,result));return result;
}
void FramesAndUnits() {
    ReloadPose::Input in{};
    in.headWorld[0]=200;in.headWorld[1]=170;in.headWorld[2]=300;
    in.controllerPosition[0]=.2f;in.controllerPosition[1]=-.3f;in.controllerPosition[2]=-.4f;
    auto out=Map(in);
    Same(out.position,{2.2f,1.4f,3.4f});Same(out.forward,{0,1,0});Same(out.up,{0,0,1});
    in.headOffsetUp=.1f;in.headOffsetForward=.2f;
    out=Map(in);Same(out.position,{2.2f,1.5f,3.6f});
    in.bodyBasis[2]=-1;in.bodyBasis[6]=-1;
    out=Map(in);Same(out.position,{1.8f,1.5f,2.4f});Same(out.forward,{0,1,0});Same(out.up,{0,0,-1});
    // Units only scale the native head; the tracking offset is already metres.
    in.unitsPerMeter=1000;in.headWorld[0]=2000;in.headWorld[1]=1700;in.headWorld[2]=3000;
    Same(Map(in).position,out.position);
}
void CalibratedYawAndOrigin() {
    ReloadPose::Input in{};
    const float yaw90[9]{0,0,1, 0,1,0, -1,0,0};
    std::memcpy(in.neutralHeadRotation,yaw90,sizeof(yaw90));
    std::memcpy(in.controllerRotation,yaw90,sizeof(yaw90));
    in.controllerPosition[0]=-.4f;in.controllerPosition[1]=-.3f;in.controllerPosition[2]=-.2f;
    auto out=Map(in);Same(out.position,{.2f,-.3f,.4f});Same(out.forward,{0,1,0});Same(out.up,{0,0,1});
    // Moving the Link origin and BOTH tracked devices does not change gestures.
    for (unsigned i=0;i<3;++i) {
        in.currentHeadPosition[i]+=float(i+1)*10;
        in.controllerPosition[i]+=float(i+1)*10;
    }
    Same(Map(in).position,out.position);
    in.currentHeadPosition[0]+=.1f;
    Same(Map(in).position,{.2f,-.3f,.5f});
    in.headWorld[0]=300;in.headWorld[1]=100;in.headWorld[2]=200;
    Same(Map(in).position,{3.2f,.7f,2.5f});
}
void PhysicalAxesAndReach() {
    ReloadPose::Input in{};
    // A physical 90-degree controller roll rotates the magazine's +Y to -X.
    const float roll90[9]{0,-1,0, 1,0,0, 0,0,1};
    std::memcpy(in.controllerRotation,roll90,sizeof(roll90));
    auto out=Map(in);Same(out.forward,{-1,0,0});Same(out.up,{0,0,1});
    in.magazineAxis=0;out=Map(in);Same(out.forward,{0,1,0});Same(out.up,{-1,0,0});
    in.magazineAxis=2;out=Map(in);Same(out.forward,{0,0,-1});Same(out.up,{-1,0,0});
    in.controllerPosition[0]=3;in.controllerPosition[1]=4;in.headWorld[0]=100;
    out=Map(in);Same(out.position,{1.75f,1,0});
    in.controllerPosition[0]=in.controllerPosition[1]=0;
    Same(Map(in).position,{1,0,0});
}
void InvalidInputs() {
    auto reject=[](ReloadPose::Input in) {
        ReloadLogic::Pose out{{12,34,56},{1,0,0},{0,0,1}};
        const auto before=out;
        assert(!ReloadPose::Map(in,out));
        Same(out.position,before.position);Same(out.forward,before.forward);Same(out.up,before.up);
    };
    const float nan=std::numeric_limits<float>::quiet_NaN();
    const float inf=std::numeric_limits<float>::infinity();
    auto in=ReloadPose::Input{};in.bodyBasis[0]=nan;reject(in);
    in={};in.bodyBasis[4]=2;reject(in);
    in={};in.bodyBasis[0]=.1f;reject(in);
    in={};in.neutralHeadRotation[0]=-1;reject(in);
    in={};in.controllerRotation[0]=-1;reject(in);
    in={};in.controllerRotation[4]=0;reject(in);
    in={};in.currentHeadPosition[0]=nan;reject(in);
    in={};in.controllerPosition[1]=inf;reject(in);
    in={};in.headWorld[2]=nan;reject(in);
    for (float bad:{0.f,-1.f,nan,inf,100001.f}) {in={};in.unitsPerMeter=bad;reject(in);}
    for (float bad:{0.f,-1.f,nan,inf,10.1f}) {in={};in.maxReachMeters=bad;reject(in);}
    in={};in.headOffsetUp=nan;reject(in);
    in={};in.headOffsetForward=inf;reject(in);
    in={};in.magazineAxis=3;reject(in);
    in={};in.unitsPerMeter=.001f;in.headWorld[0]=std::numeric_limits<float>::max();reject(in);
    // Body reflection is permitted; a proper rotation is also accepted.
    in={};in.bodyBasis[6]=-1;ReloadLogic::Pose reflected{};assert(ReloadPose::Map(in,reflected));
}
void PouchAndInsertion() {
    ReloadLogic::Engine engine;
    ReloadLogic::Snapshot s{};s.generation=1;s.weaponId=42;s.valid=s.supported=s.gameplay=true;
    s.capacity=7;s.reserve=14;s.nativeCount=0;s.chambered=false;
    ReloadLogic::Input in{};in.trackingValid=true;in.head.position={0,1.7f,0};
    in.magWell.position={.12f,1.43f,.3f};in.magWell.forward={0,1,0};in.magWell.up={0,0,1};
    ReloadPose::Input raw{};raw.headWorld[1]=170;raw.currentHeadPosition[1]=1.7f;
    raw.controllerPosition[0]=-.23f;raw.controllerPosition[1]=1.38f;raw.controllerPosition[2]=-.08f;
    std::uint64_t frame=0;
    auto tick=[&] {
        in.frameId=++frame;in.timeMs=frame*10;in.offhand=Map(raw);
        const auto out=engine.Tick(s,in);
        if (out.command.valid) {
            assert(out.command.count+out.command.reserve==s.nativeCount+s.reserve);
            s.nativeCount=out.command.count;s.reserve=out.command.reserve;s.chambered=out.command.chamber;
            assert(engine.Acknowledge(out.command.id,true));
        }
        return out;
    };
    auto out=tick();assert(out.armed);
    in.magReleasePressed=true;out=tick();assert(!out.magInserted);
    in.magReleasePressed=false;tick();
    in.gripDown=true;out=tick();assert(out.holdingMagazine&&out.heldMagRounds==7);
    assert(s.nativeCount+s.reserve==14);
    // Tip begins 2cm below the well; a real 4cm +Y approach qualifies.
    raw.controllerPosition[0]=.12f;raw.controllerPosition[1]=1.35f;raw.controllerPosition[2]=-.3f;
    const float roll90[9]{0,-1,0, 1,0,0, 0,0,1};
    std::memcpy(raw.controllerRotation,roll90,sizeof(roll90));
    out=tick();assert(out.state==ReloadLogic::State::HoldingMagazine);
    const float identity[9]{1,0,0, 0,1,0, 0,0,1};
    std::memcpy(raw.controllerRotation,identity,sizeof(identity));
    out=tick();assert(out.state==ReloadLogic::State::InsertingMagazine);
    raw.controllerPosition[1]+=.04f;out=tick();assert(!out.holdingMagazine&&out.magInserted);
    out=tick();assert(out.state==ReloadLogic::State::NeedsChamber); // Held grab cannot also seize the slide.
    in.gripDown=false;out=tick();assert(out.magInserted&&!out.holdingMagazine);
    assert(s.nativeCount==7&&s.reserve==7&&!s.chambered&&!out.fireAllowed);
}
} // namespace

int main() {
    FramesAndUnits();CalibratedYawAndOrigin();PhysicalAxesAndReach();InvalidInputs();PouchAndInsertion();
    std::puts("reload_pose_test: PASS (physical mapping, calibration, grip axes, range and reload gestures)");
}
