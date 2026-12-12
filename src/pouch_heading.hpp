#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace PouchControls {
// Meta floor-space coordinates, before game yaw / room-scale compensation.
struct HeadingSample {
    float head[3]{},hand[2][3]{},headYaw=0,pitch=0;
    std::uint32_t tick=0,calibration=0;
    bool valid=false,handValid[2]{},support=false;
};
class TorsoHeading {
    struct Posture {
        float x[2]{},z[2]{},y[2]{},angle[2]{},pair=0;
    } base_;
    float yaw_=0,baseYaw_=0;
    std::uint32_t calibration_=0,tick_=0,baseTick_=0,neutralTick_=0;
    float neutralPair_=0,neutralHead_=0;
    bool ready_=false,haveBase_=false,awaitNeutral_=false,neutral_=false;
    unsigned source_=0,turns_=0;
    static float Wrap(float a){return std::remainder(a,6.28318530718f);}
    static bool Read(const HeadingSample& s,Posture& p){
        if(s.support)return false;
        for(unsigned h=0;h<2;++h){
            if(!s.handValid[h])return false;
            p.x[h]=s.hand[h][0]-s.head[0];p.z[h]=s.hand[h][2]-s.head[2];
            p.y[h]=s.hand[h][1]-s.head[1];
            const float r=std::hypot(p.x[h],p.z[h]);
            if(!std::isfinite(r)||!std::isfinite(p.y[h])||r<.08f||r>.85f||p.y[h]>-.25f||p.y[h]<-1.4f)return false;
            p.angle[h]=std::atan2(-p.z[h],p.x[h]);
        }
        const float x=p.x[1]-p.x[0],z=p.z[1]-p.z[0],width=std::hypot(x,z);
        if(width<.24f||width>1.1f||std::fabs(p.y[0]-p.y[1])>.35f)return false;
        p.pair=std::atan2(-z,x);return true;
    }
    void Baseline(const Posture& p,const HeadingSample& s){
        base_=p;baseYaw_=yaw_;baseTick_=s.tick;haveBase_=true;
    }
public:
    bool Tick(const HeadingSample& s){
        if(!s.valid||!std::isfinite(s.headYaw)||!std::isfinite(s.pitch)){
            haveBase_=false;awaitNeutral_=true;neutral_=false;source_=0;return false;
        }
        for(float a:s.head)if(!std::isfinite(a)){haveBase_=false;awaitNeutral_=true;neutral_=false;source_=0;return false;}
        Posture p{};const bool low=Read(s,p);
        if(!ready_||s.calibration!=calibration_){
            *this={};ready_=true;calibration_=s.calibration;tick_=s.tick;
            // Only an uncrossed, low pair reasonably facing the head can
            // establish a new belt. Never use an absolute hand line on reach.
            yaw_=low&&std::fabs(Wrap(p.pair-s.headYaw))<1.3f?p.pair:s.headYaw;
            awaitNeutral_=!low;if(low)Baseline(p,s);return true;
        }
        if(s.tick==tick_)return true;
        const auto elapsed=s.tick-tick_;tick_=s.tick;source_=0;
        if(elapsed>250){haveBase_=false;awaitNeutral_=true;neutral_=false;}
        if(low&&haveBase_){
            const float d=Wrap(p.pair-base_.pair);
            bool coherent=std::fabs(d)>=.055f&&std::fabs(d)<1.2f;
            const float c=std::cos(d),sn=std::sin(d);
            for(unsigned h=0;h<2;++h){
                const float turn=Wrap(p.angle[h]-base_.angle[h]);
                const float x=base_.x[h]*c+base_.z[h]*sn,z=-base_.x[h]*sn+base_.z[h]*c;
                coherent=coherent&&turn*d>0&&std::fabs(turn)>=std::fabs(d)*.3f&&
                    std::fabs(Wrap(turn-d))<.18f&&std::hypot(p.x[h]-x,p.z[h]-z)<.075f&&
                    std::fabs(p.y[h]-base_.y[h])<.10f;
            }
            if(coherent){yaw_=Wrap(baseYaw_+d);source_=1;++turns_;Baseline(p,s);}
            // A new reach/posture never becomes a rotation. Rebase its geometry
            // without moving the belt, rather than integrating its angle later.
            else if(s.tick-baseTick_>350)Baseline(p,s);
        }else if(low)Baseline(p,s);
        else {haveBase_=false;awaitNeutral_=true;neutral_=false;}
        // No torso tracker exists. With raised/lost/paired hands, allow a neck
        // turn before following the HMD; even looking down can never freeze a
        // belt through a full physical turn. No dependence on frame rate.
        const float slack=low?1.65f:(s.pitch>.30f?1.25f:.85f);
        const float neck=Wrap(s.headYaw-yaw_);
        if(std::fabs(neck)>slack){
            const float wanted=neck-std::copysign(slack,neck);
            const float step=std::clamp(wanted,-4.f*std::min(elapsed,100u)/1000.f,4.f*std::min(elapsed,100u)/1000.f);
            yaw_=Wrap(yaw_+step);source_=2;
            // Keep future hand deltas relative to this corrected estimate.
            if(low)Baseline(p,s);
        }
        // Recover the absolute hip line after aiming or tracking loss, only
        // when BOTH hands have returned symmetrically to the sides and the
        // head faces that line. A single reaching hand cannot recenter it.
        if(low&&awaitNeutral_){
            const bool resting=std::hypot((p.x[0]+p.x[1])*.5f,(p.z[0]+p.z[1])*.5f)<.12f&&
                std::hypot(p.x[0],p.z[0])<.55f&&std::hypot(p.x[1],p.z[1])<.55f&&
                std::fabs(Wrap(p.pair-s.headYaw))<.7f;
            if(!resting||!neutral_||std::fabs(Wrap(p.pair-neutralPair_))>.04f||std::fabs(Wrap(s.headYaw-neutralHead_))>.04f){
                neutralTick_=s.tick;neutralPair_=p.pair;neutralHead_=s.headYaw;neutral_=resting;
            }else if(s.tick-neutralTick_>=200){
                const float error=Wrap(p.pair-yaw_);
                const float amount=std::clamp(error,-2.f*std::min(elapsed,100u)/1000.f,2.f*std::min(elapsed,100u)/1000.f);
                yaw_=Wrap(yaw_+amount);source_=3;Baseline(p,s);
                if(std::fabs(error)<.035f){awaitNeutral_=false;neutral_=false;}
            }
        }
        return true;
    }
    float Yaw()const{return yaw_;}
    unsigned Source()const{return source_;} // 0 hold, 1 hands, 2 neck limit, 3 returned hips
    unsigned Turns()const{return turns_;}
};
}
