#pragma once
#include "throw_motion.hpp"
#include "../../src/elevator_transport.hpp"
#include <cstdint>
#include <cstring>
#include <cmath>

namespace PropGrip {
struct Pose {float basis[9]{1,0,0,0,1,0,0,0,1},position[3]{};};
inline bool Good(const Pose& p){
    for(float x:p.position)if(!std::isfinite(x)||std::fabs(x)>1e7f)return false;
    for(int r=0;r<3;++r)for(int s=0;s<=r;++s){float dot=0;
        for(int a=0;a<3;++a)dot+=p.basis[r*3+a]*p.basis[s*3+a];
        if(!std::isfinite(dot)||std::fabs(dot-(r==s?1.f:0.f))>.025f)return false;}
    return true;
}
inline float Distance(const Pose& a,const Pose& b){float d=0;for(int i=0;i<3;++i){const float v=a.position[i]-b.position[i];d+=v*v;}return d;}
inline Pose Relative(const Pose& object,const Pose& hand){Pose local{};
    for(int r=0;r<3;++r){local.position[r]=0;for(int a=0;a<3;++a)local.position[r]+=(object.position[a]-hand.position[a])*hand.basis[r*3+a];
        for(int s=0;s<3;++s){local.basis[r*3+s]=0;for(int a=0;a<3;++a)local.basis[r*3+s]+=object.basis[r*3+a]*hand.basis[s*3+a];}}
    return local;
}
inline Pose Place(const Pose& local,const Pose& hand){Pose object{};
    for(int a=0;a<3;++a){object.position[a]=hand.position[a];for(int r=0;r<3;++r)object.position[a]+=local.position[r]*hand.basis[r*3+a];
        for(int s=0;s<3;++s){object.basis[s*3+a]=0;for(int r=0;r<3;++r)object.basis[s*3+a]+=local.basis[s*3+r]*hand.basis[r*3+a];}}
    return object;
}
struct Token {std::uint32_t ref=0;std::uintptr_t object=0,body=0,scene=0;};
struct Hand {Pose pose{};bool valid=false,down=false,available=false;};
struct Frame {std::uintptr_t player=0;std::uint32_t generation=0,calibration=0,tick=0;
    bool enabled=false,gameplay=false,focused=false;float scale=100,radius=.35f;Hand hands[2]{};ElevatorTransport::Motion carrier{};};
struct Stats {unsigned ownedMask=0,grabs=0,releases=0,transfers=0,rejected=0,lost=0;std::uint32_t refs[2]{};};
struct Adapter {
    virtual ~Adapter()=default;
    virtual bool Find(const Frame&,int,Token&,Pose&)=0;
    virtual bool Hold(const Token&)=0;
    virtual bool Read(const Token&,Pose&)=0;
    virtual bool Move(const Token&,const Pose&)=0;
    virtual bool Release(const Token&,const Pose&,const Pose&,ThrowMotion::Vec,float)=0;
};
class Engine {
    struct Held {Token token{};Pose local{},pose{},previous{};ThrowMotion::History motion{};std::uint32_t tick=0,carrierRef=0;} held_[2];
    bool armed_[2]{},down_[2]{};
    std::uintptr_t player_=0;std::uint32_t generation_=0,calibration_=0,tick_=0;
    Stats stats_{};
    void Drop(int h,Adapter& adapter,bool toss,const Frame& f){auto& item=held_[h];if(!item.token.ref)return;
        const auto relative=toss?item.motion.Velocity(f.tick*.001,.12f,8.f,1.4f,.10):ThrowMotion::Vec{};
        const auto velocity=ThrowMotion::CarrierVelocity(relative,{f.carrier.velocity[0],f.carrier.velocity[1],f.carrier.velocity[2]},false);
        const float dt=std::clamp((f.tick-item.tick)*.001f,.005f,.033f);
        const Pose old=toss&&f.tick-item.tick<=60?item.previous:item.pose;
        if(!adapter.Release(item.token,item.pose,old,velocity,dt))++stats_.lost;
        item={};++stats_.releases;
    }
public:
    Stats Snapshot()const{return stats_;}
    std::uintptr_t HeldObject(unsigned hand)const{return hand<2?held_[hand].token.object:0;}
    void Tick(const Frame& f,Adapter& adapter){
        const bool changed=player_!=f.player||generation_!=f.generation||calibration_!=f.calibration;
        const bool gap=tick_&&f.tick-tick_>100;
        const bool ready=f.enabled&&f.gameplay&&f.focused&&f.player&&std::isfinite(f.scale)&&f.scale>=10&&f.scale<=1000&&
            std::isfinite(f.radius)&&f.radius>=.05f&&f.radius<=.85f;
        if(changed||gap||!ready){for(int h=0;h<2;++h){Drop(h,adapter,false,f);armed_[h]=down_[h]=false;}}
        player_=f.player;generation_=f.generation;calibration_=f.calibration;tick_=f.tick;
        if(ready)for(int h=0;h<2;++h){const auto& hand=f.hands[h];auto& item=held_[h];
            const bool pressed=hand.down&&!down_[h]&&armed_[h];down_[h]=hand.down;
            if(!hand.down)armed_[h]=true;
            if(item.token.ref){
                if(!hand.valid||!hand.available||!Good(hand.pose)){Drop(h,adapter,false,f);armed_[h]=false;continue;}
                Pose current{};const Pose pose=Place(item.local,hand.pose);
                if(!adapter.Read(item.token,current)||!Good(pose)||!adapter.Move(item.token,pose)){
                    Drop(h,adapter,false,f);armed_[h]=false;continue;}
                item.previous=item.pose;item.pose=pose;
                if(item.carrierRef!=f.carrier.previous.ref){item.motion.Reset();item.carrierRef=f.carrier.previous.ref;}
                float relative[]{pose.position[0]/f.scale,pose.position[1]/f.scale,pose.position[2]/f.scale};f.carrier.Relative(relative,f.scale);
                item.motion.Add(f.tick*.001,{relative[0],relative[1],relative[2]});
                if(!hand.down)Drop(h,adapter,true,f);else item.tick=f.tick;
            }else if(pressed&&hand.valid&&hand.available&&Good(hand.pose)){
                auto& other=held_[1-h];
                if(other.token.ref&&Distance(other.pose,hand.pose)<=f.radius*f.radius*f.scale*f.scale){
                    Pose current{};
                    if(!adapter.Read(other.token,current)||!Good(current)){Drop(1-h,adapter,false,f);armed_[1-h]=false;++stats_.rejected;continue;}
                    item=other;other={};item.pose=current;item.local=Relative(current,hand.pose);item.motion.Reset();item.tick=f.tick;
                    armed_[1-h]=false;++stats_.transfers;
                }else{
                    Token token{};Pose pose{};
                    if(!adapter.Find(f,h,token,pose)||!token.ref||!Good(pose)||!adapter.Hold(token)){++stats_.rejected;continue;}
                    item.token=token;item.pose=item.previous=pose;item.local=Relative(pose,hand.pose);item.tick=f.tick;++stats_.grabs;
                }
                item.carrierRef=f.carrier.previous.ref;
                float relative[]{item.pose.position[0]/f.scale,item.pose.position[1]/f.scale,item.pose.position[2]/f.scale};f.carrier.Relative(relative,f.scale);
                item.motion.Add(f.tick*.001,{relative[0],relative[1],relative[2]});
            }
        }
        stats_.ownedMask=0;for(int h=0;h<2;++h){stats_.refs[h]=held_[h].token.ref;if(stats_.refs[h])stats_.ownedMask|=1u<<h;}
    }
};
}
