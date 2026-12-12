#include "pda_physics.hpp"
#include <cassert>
#include <cstdio>
int main(){
    using namespace PDA;
    auto floor=[](Vec a,Vec b,Hit& hit){hit.hit=a.y>=0&&b.y<0;hit.fraction=hit.hit?a.y/(a.y-b.y):1;hit.normal={0,1,0};return true;};
    Body p;Pose pose;pose.position={0,1,0};
    for(unsigned now=1000;now<=1080;now+=10){pose.position.x=(now-1000)*.002f;p.Follow(pose,now,false);}
    p.Release(1080);assert(p.location==Location::World&&p.velocity.x>1.8f);
    for(unsigned now=1090;now<3100;now+=10)p.Step(now,true,floor);
    assert(p.pose.position.y>=.008f&&p.pose.position.y<.12f&&p.pose.position.x>.25f);
    for(int x:{-1,1})for(int y:{-1,1})for(int z:{-1,1})assert(p.pose.position.y+x*p.pose.right.y*HalfWidth+y*p.pose.up.y*HalfHeight+z*p.pose.normal.y*HalfDepth>=-.001f);
    const auto previous=p.pose.position;p.Step(3110,false,floor);assert(p.pose.position.y==previous.y);
    p.Step(3120,true,[](Vec,Vec,Hit&){return false;});assert(p.pose.position.y==previous.y);
    bool valid[2]{true,true},grip[2]{};Vec hands[2]{p.pose.position,{5,5,5}};
    p.Pickup(true,valid,grip,hands,0);grip[0]=true;assert(p.Pickup(true,valid,grip,hands,0)==0);
    assert(p.Pickup(true,valid,grip,hands,0)==-1); // A new squeeze is required.
    grip[0]=false;p.Pickup(true,valid,grip,hands,0);grip[0]=true;assert(p.Pickup(true,valid,grip,hands,1)==-1);
    p.Follow(pose,4000,true);p.Follow(pose,4249,true);assert(!p.chestReady);p.Follow(pose,4250,true);assert(p.chestReady);
    p.Release(4250);assert(p.location==Location::Stored);
    p.Follow(pose,5000,false);p.Release(5001);assert(p.location==Location::World&&Dot(p.velocity,p.velocity)==0);
    // Fast throws cannot cross a thin wall between updates.
    p.pose.position={0,1,0};p.velocity={10,0,0};p.last=6000;
    auto wall=[](Vec a,Vec b,Hit& hit){hit.hit=a.x<=.5f&&b.x>.5f;hit.fraction=hit.hit?(.5f-a.x)/(b.x-a.x):1;hit.normal={-1,0,0};return true;};
    for(unsigned now=6010;now<=6100;now+=10)p.Step(now,true,wall);
    assert(p.pose.position.x<.46f&&p.velocity.x<=0);
    // The actual Glacier eye basis is reflected. Flight must not mirror a
    // corrected display back again while orthonormalizing the rigid body.
    p={};pose={};pose.position={0,1,0};pose.normal={0,0,-1};p.Follow(pose,7000,false);p.Release(7000);p.spin={1,2,3};
    for(unsigned now=7010;now<8100;now+=10)p.Step(now,true,floor);
    assert(Dot(Cross(p.pose.up,p.pose.normal),p.pose.right)<-.99f);
    // Native physics uses single-sided triangles. A missed short sweep must
    // not let the device cross one; the longer centre support ray still sees it.
    p={};p.Follow(pose,9000,false);p.Release(9000);
    auto sparse=[&](Vec a,Vec b,Hit& hit){if(std::fabs(a.y-b.y)<.25f){hit={};return true;}return floor(a,b,hit);};
    for(unsigned now=9010;now<11500;now+=10)p.Step(now,true,sparse);
    assert(p.pose.position.y>=HalfDepth&&p.pose.position.y<.15f);
    hands[0]=Add(p.pose.position,{0,.48f,0});hands[1]={4,4,4};grip[0]=false;p.Pickup(true,valid,grip,hands,0);grip[0]=true;
    assert(p.Pickup(true,valid,grip,hands,0)==0); // Reach-limited standing VR hand can pick up a floor item.
    // A release slightly intersecting a thin floor is depenetrated upward.
    p={};pose={};pose.position={0,.02f,0};p.Follow(pose,12000,false);p.Release(12000);
    for(unsigned now=12010;now<13000;now+=10)p.Step(now,true,floor);
    assert(p.pose.position.y>=HalfDepth);
    p={};pose.position={0,1,0};p.Follow(pose,14000,false);p.Release(14000);
    for(unsigned now=14010;now<18000&&p.location==Location::World;now+=10)p.Step(now,true,[](Vec,Vec,Hit& hit){hit={};return true;});
    assert(p.location==Location::Stored); // A personal terminal cannot be lost below an unloaded/out-of-bounds map.
    auto step=[](Vec a,Vec b,Hit& hit){
        hit={};const Vec delta=Add(b,Mul(a,-1));
        const auto offer=[&](float t,Vec n){if(t>=0&&t<=1&&t<hit.fraction){hit.hit=true;hit.fraction=t;hit.normal=n;}};
        for(float height:{0.f,.15f})if(a.y>=height&&b.y<height){const float t=(height-a.y)/delta.y,x=a.x+delta.x*t;
            if((height==0&&x<0)||(height>0&&x>=0))offer(t,{0,1,0});}
        if(a.x<0&&b.x>=0){const float t=-a.x/delta.x,y=a.y+delta.y*t;if(y>=0&&y<=.15f)offer(t,{-1,0,0});}
        return true;
    };
    for(unsigned seed=0;seed<8;++seed){p={};pose={};pose.position={-.3f+seed*.015f,1,0};p.Follow(pose,20000,false);p.Release(20000);p.velocity={.7f,0,0};p.spin={float(seed)*1.2f,2,float(seed)*-1.4f};
        for(unsigned now=20010;now<22500;now+=10){p.Step(now,true,step);
            for(int x:{-1,1})for(int y:{-1,1})for(int z:{-1,1}){const auto corner=Add(p.pose.position,Add(Add(Mul(p.pose.right,x*HalfWidth),Mul(p.pose.up,y*HalfHeight)),Mul(p.pose.normal,z*HalfDepth)));
                assert(corner.y>=(corner.x>=0?.15f:0.f)-.003f);}
        }
    }
    std::puts("PDA physics: drop, throw, floor/wall sweeps, pause, query failure, regrip and chest storage PASS");
}
