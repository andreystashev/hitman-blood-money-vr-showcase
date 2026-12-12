#include "hands_captive_pose.hpp"
#include "../../src/captive_animation.hpp"
#include <cassert>
#include <cstdio>
using namespace CaptivePose;
bool Near(float a,float b){return std::fabs(a-b)<.001f;}
bool Same(Q a,Q b){return std::fabs(Dot(a,b))>.999f;}
int main(){
    CaptiveAnimation::Raise raise{};
    raise.start=100;
    for(unsigned i=0;i<4;++i){
        auto& key=raise.keys[i];key.count=2;key.q[1][3]=1;key.p[1][1]=10.f*i;
    }
    CaptiveAnimation::Pose raised{};
    assert(raise.Sample(100,raised)&&Near(raised.p[1][1],0));
    assert(raise.Sample(420,raised)&&Near(raised.p[1][1],15));
    assert(raise.Sample(740,raised)&&Near(raised.p[1][1],30));
    raise.Advance(1,1000);assert(raise.elapsed==0);
    raise.Advance(1,1100);assert(raise.elapsed==0); // The second eye sees the same pose.
    raise.Advance(2,1500);assert(raise.elapsed==36); // A slow frame cannot skip the raise.
    raise.Advance(3,1516);assert(raise.elapsed==52);
    raise.alternate=raise.keys[1];raise.firstRestMs=200;
    for(unsigned i=1;i<=75;++i)raise.Advance(3+i,1516+16*i,true);
    assert(raise.alternateWeight>0&&raise.alternateWeight<.60f);
    assert(raise.Sample(100+raise.elapsed,raised)&&raised.p[1][1]<30&&raised.p[1][1]>17);
    const float visibleWeight=raise.alternateWeight;
    raise.Advance(78,2720,false);assert(raise.alternateWeight==visibleWeight);
    for(unsigned i=1;i<=65;++i)raise.Advance(78+i,2720+16*i,false);
    assert(raise.alternateWeight==0&&raise.Sample(100+raise.elapsed,raised)&&Near(raised.p[1][1],30));
    // Deliberately use different local axes in the two arms. A simple
    // quaternion sign flip/swap would fail this fixture.
    unsigned char parents[]{0,0,1,1,2,3};Local bind[6]{},pose[6]{},mirrored[6]{},twice[6]{},world[6]{};
    bind[1].p={0,100,0};bind[2].p={-20,30,0};bind[3].p={20,30,0};
    bind[3].q={0,0,.70710678f,.70710678f};bind[4].p={-25,0,0};bind[5].p={0,-25,0};
    std::memcpy(pose,bind,sizeof(bind));
    assert(Mirror(pose,bind,parents,6,mirrored));
    for(unsigned i=1;i<6;++i){assert(Same(bind[i].q,mirrored[i].q));assert(Near(bind[i].p.x,mirrored[i].p.x)&&Near(bind[i].p.y,mirrored[i].p.y));}
    pose[2].q={0,.38268343f,0,.92387953f};
    assert(Mirror(pose,bind,parents,6,mirrored)&&Mirror(mirrored,bind,parents,6,twice));
    for(unsigned i=1;i<6;++i){assert(Same(pose[i].q,twice[i].q));assert(Near(pose[i].p.x,twice[i].p.x)&&Near(pose[i].p.y,twice[i].p.y));}
    assert(World(mirrored,parents,6,world));Local source[6]{};assert(World(pose,parents,6,source));
    assert(Near(world[5].p.x,-source[4].p.x)&&Near(world[5].p.z,source[4].p.z));
    Local extraBind[7]{},extraPose[7]{},extraOut[7]{};unsigned char extraParents[]{0,0,1,1,2,3,2};
    std::memcpy(extraBind,bind,sizeof(bind));std::memcpy(extraPose,pose,sizeof(pose));
    extraBind[6].p=extraPose[6].p={2,3,7};
    assert(Mirror(extraPose,extraBind,extraParents,7,extraOut,4,5)); // unilateral accessory follows its parent
    assert(Near(extraOut[6].p.x,2)&&Near(extraOut[6].p.z,7));
    parents[4]=4;assert(!Mirror(pose,bind,parents,6,mirrored));parents[4]=2;
    {unsigned char parents[]{0,0,1,2,1};Local walking[5]{},authored[5]{};
        walking[1].p={0,100,0};walking[4].q={.19866933f,0,0,.98006658f};
        authored[2].q={0,0,.38268343f,.92387953f};authored[2].p={0,12,0};authored[3].p={18,26,0};
        const auto pelvis=walking[1],leg=walking[4];
        assert(UpperBody(walking,authored,parents,5,2));
        assert(std::memcmp(&walking[2],&authored[2],sizeof(Local))==0&&std::memcmp(&walking[3],&authored[3],sizeof(Local))==0);
        assert(std::memcmp(&walking[1],&pelvis,sizeof(Local))==0&&std::memcmp(&walking[4],&leg,sizeof(Local))==0);
        parents[3]=3;assert(!UpperBody(walking,authored,parents,5,2));
    }
    Filter filter;Local out[6]{};
    assert(filter.Apply(1,100,0,bind,6,out,true));
    assert(filter.Apply(1,116,0,pose,6,out,true));assert(!Same(out[2].q,pose[2].q));
    assert(filter.Apply(1,316,0,bind,6,out,true));const Q settled=out[2].q;
    assert(filter.Apply(1,332,0,pose,6,out,true)&&Same(settled,out[2].q));
    assert(filter.Apply(1,332,0,bind,6,out,false)&&Same(settled,out[2].q)); // same frame, other eye
    assert(filter.Apply(1,348,0,pose,6,out,false,348,1)&&Same(settled,out[2].q)); // start one gait blend
    assert(filter.Apply(1,380,1,pose,6,out,false,380,1)&&!Same(settled,out[2].q)&&!Same(out[2].q,pose[2].q));
    assert(filter.Apply(1,438,1,pose,6,out,false,438,1)&&Same(pose[2].q,out[2].q));
    assert(filter.Apply(1,454,1,bind,6,out,false,454,1)&&Same(bind[2].q,out[2].q)); // steady feet follow the current native frame
    assert(filter.Apply(1,470,1,pose,6,out,false,470,2)&&Same(bind[2].q,out[2].q)); // direction changes do get a blend
    assert(filter.Apply(1,502,1,pose,6,out,false,502,2)&&!Same(bind[2].q,out[2].q)&&!Same(out[2].q,pose[2].q));
    const Q intermediate=out[2].q;
    assert(filter.Apply(1,502,1,bind,6,out,false,510,2)&&Same(intermediate,out[2].q));
    assert(filter.Apply(1,560,1,pose,6,out,false,560,2)&&Same(pose[2].q,out[2].q));
    Local rootMotion{{0,.70710678f,0,.70710678f},{35,104,-24}},restRoot{{0,0,0,1},{0,100,0}};
    assert(StabilizeRoot(rootMotion,restRoot)&&Same(rootMotion.q,restRoot.q));
    assert(Near(rootMotion.p.x,0)&&Near(rootMotion.p.z,0)&&Near(rootMotion.p.y,104));
    Filter clocked;Local clockPose[6]{},clockResult[6]{};
    std::memcpy(clockPose,bind,sizeof(bind));
    assert(clocked.Apply(3,1,0,clockPose,6,clockResult,true,1000));
    clockPose[1].q={.258819f,0,0,.9659258f};
    assert(clocked.Apply(3,2,0,clockPose,6,clockResult,true,1210)&&Same(clockResult[1].q,bind[1].q));
    assert(clocked.Apply(3,3,0,clockPose,6,clockResult,false,1226)&&Same(clockResult[1].q,bind[1].q));
    assert(clocked.Apply(3,4,0,clockPose,6,clockResult,false,1258)&&std::fabs(clockResult[1].q.x)>.001f);
    pose[2].q.w=0;assert(!filter.Apply(1,370,1,pose,6,out));
    std::puts("Captive pose: calibrated symmetry, reversible whole rig, idle stability and frame/handoff gates PASS");
}
