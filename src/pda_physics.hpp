#pragma once
#include "../interaction/src/throw_motion.hpp"
#include "pda_dimensions.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace PDA {
using Vec=ThrowMotion::Vec;
inline Vec Add(Vec a,Vec b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
inline Vec Mul(Vec a,float s){return {a.x*s,a.y*s,a.z*s};}
inline float Dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline Vec Cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline Vec Unit(Vec a){const float l=std::sqrt(Dot(a,a));return l>.00001f?Mul(a,1/l):Vec{};}
struct Pose {Vec position{},right{1,0,0},up{0,1,0},normal{0,0,1};};
struct Hit {bool hit=false;float fraction=1;Vec normal{};};
enum class Location:unsigned {Stored,Held,World};
// A single persistent body per mission. Coordinates and velocities are metres.
// The sweep callback returns false when the native scene is unavailable.
struct Body {
    Location location=Location::Stored;Pose pose{};Vec velocity{},spin{},dropOrigin{};
    ThrowMotion::History history;std::uint32_t last=0,chestSince=0;bool chestReady=false;
    unsigned queries=0,hits=0,floorHits=0,queryFailures=0,recoveries=0;
    bool down[2]{};bool rearm[2]{true,true};
    void Follow(const Pose& p,std::uint32_t now,bool chest){
        if(location!=Location::Held){history.Reset();chestSince=0;spin={};}
        else if(last&&now>last&&now-last<100){
            const float inv=1000.f/float(now-last);
            spin=Mul(Add(Add(Cross(pose.right,p.right),Cross(pose.up,p.up)),Cross(pose.normal,p.normal)),.5f*inv);
            const float speed=std::sqrt(Dot(spin,spin));if(speed>16)spin=Mul(spin,16/speed);
        }
        location=Location::Held;pose=p;last=now;history.Add(now*.001,p.position);
        if(!chest)chestSince=0;else if(!chestSince)chestSince=now;
        chestReady=chest&&now-chestSince>=250;
    }
    void Release(std::uint32_t now){
        if(location!=Location::Held)return;
        location=chestReady?Location::Stored:Location::World;
        velocity=history.Velocity(now*.001);dropOrigin=pose.position;history.Reset();chestReady=false;chestSince=0;last=now;
    }
    int Pickup(bool active,const bool valid[2],const bool grip[2],const Vec hand[2],unsigned occupied,float radius=.60f){
        int result=-1;float best=radius*radius;
        for(int h=0;h<2;++h){
            if(!active||!valid[h]){rearm[h]=false;continue;}
            if(!grip[h])rearm[h]=true;
            if(location==Location::World&&rearm[h]&&grip[h]&&!down[h]&&!(occupied&(1u<<h))){
                const auto d=Add(hand[h],Mul(pose.position,-1));const float d2=Dot(d,d);
                if(d2<best){best=d2;result=h;}
            }
            down[h]=grip[h];
        }
        return result;
    }
    template<class Sweep>void Step(std::uint32_t now,bool active,Sweep nativeSweep){
        if(location!=Location::World||!active){last=now;return;}
        const auto sweep=[&](Vec a,Vec b,Hit& hit){++queries;const bool okay=nativeSweep(a,b,hit);if(!okay)++queryFailures;else if(hit.hit)++hits;return okay;};
        const float elapsed=last?std::min(.05f,float(now-last)*.001f):0;last=now;
        const unsigned steps=std::max(1u,unsigned(std::ceil(elapsed/.01f)));const float dt=elapsed/steps;
        for(unsigned step=0;step<steps;++step){
            const Pose original=pose;const Vec originalVelocity=velocity,originalSpin=spin;
            velocity.y-=9.81f*dt;
            Pose next=pose;next.position=Add(pose.position,Mul(velocity,dt));
            next.up=Unit(Add(pose.up,Mul(Cross(spin,pose.up),dt)));
            next.normal=Unit(Add(pose.normal,Mul(Cross(spin,pose.normal),dt)));
            const float handedness=Dot(Cross(pose.up,pose.normal),pose.right)<0?-1.f:1.f;
            next.right=Mul(Unit(Cross(next.up,next.normal)),handedness);next.normal=Mul(Unit(Cross(next.right,next.up)),handedness);
            const auto extent=[](const Pose& p,Vec n){return std::fabs(Dot(p.right,n))*HalfWidth+std::fabs(Dot(p.up,n))*HalfHeight+std::fabs(Dot(p.normal,n))*HalfDepth;};
            Hit contact{};Vec contactPoint{};
            // Query a long downward segment independently of tiny per-frame
            // corner motion. It also covers the interior of a thin device.
            const Vec above{next.position.x,std::max(pose.position.y,next.position.y)+.02f,next.position.z};
            const Vec below{next.position.x,std::min(pose.position.y,next.position.y)-20.f,next.position.z};
            Hit floor{};if(!sweep(above,below,floor)){velocity=originalVelocity;spin=originalSpin;return;}
            const auto ground=Add(above,Mul(Add(below,Mul(above,-1)),floor.fraction));
            const bool floorValid=floor.hit&&floor.normal.y>.5f&&ground.y<=std::max(pose.position.y,next.position.y)+.005f;
            if(floorValid){
                ++floorHits;
                const auto n=Unit(floor.normal);
                const float oldHeight=Dot(Add(pose.position,Mul(ground,-1)),n)-extent(pose,n);
                const float newHeight=Dot(Add(next.position,Mul(ground,-1)),n)-extent(next,n);
                if(oldHeight>=.001f&&oldHeight<=.004f&&Dot(originalVelocity,originalVelocity)<.0001f&&Dot(originalSpin,originalSpin)<.0009f){velocity=spin={};return;}
                if(newHeight<.002f&&oldHeight>=-.15f){
                    contact.hit=true;contact.normal=n;
                    contact.fraction=oldHeight>.002f?std::clamp((oldHeight-.002f)/(oldHeight-newHeight),0.f,1.f):0;
                    contactPoint=ground;
                }
            }else if(pose.position.y<dropOrigin.y-8.f){
                // A personal UI device must remain recoverable outside a map.
                ++recoveries;location=Location::Stored;velocity=spin={};return;
            }
            for(int x:{-1,0,1})for(int y:{-1,0,1})for(int z:{-1,0,1}){
                // Corners, face centres and centre; cover a floor triangle
                // beneath the device even when all four face corners miss it.
                if((x==0)+(y==0)+(z==0)==1)continue;
                const auto corner=[&](const Pose& p){return Add(p.position,Add(Add(Mul(p.right,x*HalfWidth),Mul(p.up,y*HalfHeight)),Mul(p.normal,z*HalfDepth)));};
                Hit hit{};if(!sweep(corner(pose),corner(next),hit)){pose=original;velocity=originalVelocity;spin=originalSpin;return;}
                if(hit.hit&&hit.fraction<=contact.fraction){contact=hit;contactPoint=Add(corner(pose),Mul(Add(corner(next),Mul(corner(pose),-1)),hit.fraction));}
            }
            if(!contact.hit){pose=next;spin=Mul(spin,std::exp(-.2f*dt));continue;}
            const auto n=Unit(contact.normal);if(Dot(n,n)<.9f){velocity={};spin={};return;}
            const float f=std::max(0.f,contact.fraction-.002f);
            pose.position=Add(Add(pose.position,Mul(velocity,dt*f)),Mul(n,.002f));
            pose.up=Unit(Add(original.up,Mul(Add(next.up,Mul(original.up,-1)),f)));
            pose.normal=Unit(Add(original.normal,Mul(Add(next.normal,Mul(original.normal,-1)),f)));
            pose.right=Mul(Unit(Cross(pose.up,pose.normal)),handedness);pose.normal=Mul(Unit(Cross(pose.right,pose.up)),handedness);
            // Rotate around the contacting support plane instead of leaving an
            // edge-balanced body permanently upright at fraction zero.
            if(contact.normal.y>.5f){
                Pose rolled=next;rolled.position=pose.position;
                const float gap=Dot(Add(rolled.position,Mul(contactPoint,-1)),n)-extent(next,n);
                rolled.position=Add(rolled.position,Mul(n,.002f-gap));
                bool clear=true;
                for(int x:{-1,1})for(int y:{-1,1})for(int z:{-1,1}){
                    const auto corner=[&](const Pose& p){return Add(p.position,Add(Add(Mul(p.right,x*HalfWidth),Mul(p.up,y*HalfHeight)),Mul(p.normal,z*HalfDepth)));};
                    Hit check{};if(!sweep(corner(original),corner(rolled),check)){clear=false;continue;}
                    const auto point=Add(corner(original),Mul(Add(corner(rolled),Mul(corner(original),-1)),check.fraction));
                    // Matching normals do not imply matching surfaces: an
                    // adjacent step can face up and still be higher. Never
                    // accept rotation through that second floor plane.
                    if(check.hit&&(Dot(check.normal,n)<.999f||std::fabs(Dot(Add(point,Mul(contactPoint,-1)),n))>.001f))clear=false;
                }
                if(clear)pose=rolled;
            }
            const float vn=Dot(velocity,n);
            if(vn<0)velocity=Add(velocity,Mul(n,-vn*(vn<-.8f?1.22f:1.f)));
            const auto tangent=Add(velocity,Mul(n,-Dot(velocity,n)));velocity=Add(velocity,Mul(tangent,-.32f));
            spin=Mul(spin,.72f);
            // Let gravity roll a device balanced on its narrow edge onto a face.
            Vec lowest{};float height=1e9f;unsigned supports=0;
            for(int x:{-1,1})for(int y:{-1,1})for(int z:{-1,1}){
                const auto r=Add(Add(Mul(pose.right,x*HalfWidth),Mul(pose.up,y*HalfHeight)),Mul(pose.normal,z*HalfDepth));
                const float h=Dot(r,n);
                if(h<height-.0003f){height=h;lowest=r;supports=1;}
                else if(std::fabs(h-height)<=.0003f){lowest=Add(lowest,r);++supports;}
            }
            if(supports)lowest=Mul(lowest,1.f/supports);
            spin=Add(spin,Mul(Cross(lowest,n),std::clamp(-vn,0.f,2.f)*40.f));
            if(std::sqrt(Dot(velocity,velocity))<.04f)velocity={};
        }
    }
};
}
