#pragma once
#include "body_heading.hpp"
#include <cstring>
namespace HostageView {
inline void Setback(float position[3],const float human[9],float distance) {
    const float length=std::hypot(human[0],human[2]);
    if(!std::isfinite(distance)||distance<0||!std::isfinite(length)||length<.25f)return;
    position[0]-=human[0]/length*distance;position[2]-=human[2]/length*distance;
}

inline void SideSpace(float position[3],const float human[9],float distance,unsigned hand){
    const float length=std::hypot(human[6],human[8]);
    if(hand>1||!std::isfinite(distance)||distance<0||!std::isfinite(length)||length<.25f)return;
    const float sign=hand? -1.f:1.f;
    position[0]+=human[6]/length*distance*sign;position[2]+=human[8]/length*distance*sign;
}
// Updated once per simulation pose; rendering and controller mapping read the
// same value. Exit fades in 300 ms instead of jumping the eye and both hands.
// Retain the ordinary first-person eye relative to the player root. A paired
// clip's animated head must not invent a different camera/hand origin.
struct RootEye {
    std::uintptr_t player=0;std::uint32_t reference=0;bool ready=false;float local[3]{};
    void Remember(std::uintptr_t who,std::uint32_t zero,const float basis[9],const float root[3],const float eye[3]){
        player=who;reference=zero;ready=true;
        for(unsigned row=0;row<3;++row){local[row]=0;for(unsigned a=0;a<3;++a)local[row]+=(eye[a]-root[a])*basis[row*3+a];}
    }
    bool Apply(std::uintptr_t who,std::uint32_t zero,const float basis[9],const float root[3],float eye[3],
               bool preserveHeight=false)const{
        if(!ready||player!=who||reference!=zero)return false;
        for(unsigned a=0;a<3;++a){
            if(a==1&&!preserveHeight)continue;
            eye[a]=root[a];
            for(unsigned row=0;row<3;++row)eye[a]+=local[row]*basis[row*3+a];
        }
        return true;
    }
};
struct EyeBlend {
    std::uintptr_t player=0;std::uint32_t reference=0,tick=0;float weight=0;
    void Update(std::uintptr_t who,std::uint32_t zero,std::uint32_t now,bool held){
        if(player!=who||(reference!=zero&&!held)){*this={};player=who;}
        reference=zero;
        if(held)weight=1;
        else if(tick)weight=std::max(0.f,weight-float(std::min(now-tick,100u))/300.f);
        tick=now;
    }
};
struct ExitHold {
    std::uintptr_t player=0;std::uint32_t reference=0,tick=0;bool active=false;unsigned hand=0;
    bool Update(std::uintptr_t who,std::uint32_t zero,std::uint32_t now,bool held,int mode,unsigned mask){
        if(player!=who||(reference!=zero&&!held)){*this={};player=who;}
        reference=zero;
        if(held){active=true;tick=now;if(mask)hand=(mask&1)?0:1;return true;}
        if(!active||mode==2||now-tick>2000||(mode!=1&&mode!=4)){active=false;return false;}
        return true;
    }
};
struct Heading {
    std::uintptr_t player=0;std::uint32_t reference=0,tick=0;
    bool ready=false,active=false,manual=false,pairYawValid=false;
    float basis[9]{},pairYaw=0,compensation=0;
    // Native human-shield locomotion consumes actor-relative WASD, while its
    // orbit camera and the retained VR view can face different directions.
    float MovementYaw(const float actor[9]) const {
        return BodyHeading::Wrap(std::atan2(actor[0],actor[2])-std::atan2(basis[0],basis[2]));
    }
    bool Update(std::uintptr_t who,std::uint32_t zero,std::uint32_t now,bool held,
                const float native[9],float consumed,bool turning,const float* pairedActor=nullptr){
        if(player!=who||(reference!=zero&&(!held||!active))){*this={};player=who;}
        else if(reference!=zero){manual=false;pairYawValid=false;}
        reference=zero;
        if(!who||!zero||!now||!std::isfinite(consumed))return false;
        for(unsigned a=0;a<9;++a)if(!std::isfinite(native[a]))return false;
        if(std::hypot(native[0],native[2])<.5f)return false;
        const float yaw=std::atan2(native[0],native[2]);
        const bool havePairYaw=held&&pairedActor&&std::isfinite(pairedActor[0])&&
            std::isfinite(pairedActor[2])&&std::hypot(pairedActor[0],pairedActor[2])>.5f;
        const float actorYaw=havePairYaw?std::atan2(pairedActor[0],pairedActor[2]):0;
        if(!held||!ready){std::memcpy(basis,native,sizeof(basis));BodyHeading::Compensate(basis,consumed);ready=true;}
        else if(active&&havePairYaw&&pairYawValid&&(turning||manual)&&now-tick<=150){
            // The native orbit camera can turn on its own. Follow only the
            // actor's completed movement while the right stick owns the turn.
            const float delta=BodyHeading::Wrap(actorYaw-pairYaw);
            if(std::fabs(delta)<1.2f)BodyHeading::Compensate(basis,-delta);
        }
        compensation=BodyHeading::Wrap(yaw-std::atan2(basis[0],basis[2]));
        pairYaw=actorYaw;pairYawValid=havePairYaw;
        tick=now;manual=turning;active=held;return true;
    }
};
}
