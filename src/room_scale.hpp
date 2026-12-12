#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include "body_heading.hpp"

namespace RoomScale {
struct Sample {
    std::uintptr_t player=0;std::uint32_t calibration=0,tick=0;
    bool valid=false,enabled=false,controlsArmed=false,moveApplied=false;
    float referenceRotation[9]{},referencePosition[3]{},headPosition[3]{};
    float cameraBasis[9]{},bodyPosition[3]{},eyePosition[3]{},stick[2]{};
    float unitsPerMeter=100;
    float bodyYaw=0;
};
struct Output {
    float origin[3]{}; // Consumed displacement in raw tracking metres.
    float stick[2]{}; // Native-camera-relative WASD correction.
    float eyeDrop=0; // Native crouch already applied to the eye, game units.
    bool active=false;
};
class Engine {
    std::uintptr_t player_=0;std::uint32_t calibration_=0,tick_=0;
    float origin_[3]{},body_[3]{},basis_[9]{},referenceEyeHeight_=0,lastStep_=0;
    bool previousValid_=false,requested_=false,haveEyeBaseline_=false;
public:
    void Reset(){*this=Engine{};}
    // A traversal exit rebases yaw, while keeping referencePosition. origin_
    // is a vector in raw tracking axes (see native displacement consumption
    // below), not in the old camera/head frame. Keep its components verbatim;
    // Tick projects it through the new referenceRotation exactly once.
    bool RebaseHeading(std::uintptr_t player,std::uint32_t from,std::uint32_t to){
        if(!player||player!=player_||!from||from!=calibration_||!to||to==from)return false;
        calibration_=to;previousValid_=requested_=false;lastStep_=0;
        return true;
    }
    Output Tick(const Sample& s){
        Output out{};
        if(s.player!=player_||s.calibration!=calibration_){Reset();player_=s.player;calibration_=s.calibration;}
        std::memcpy(out.origin,origin_,sizeof(origin_));
        if(haveEyeBaseline_&&std::isfinite(s.eyePosition[1])&&std::isfinite(s.bodyPosition[1]))
            out.eyeDrop=std::clamp(referenceEyeHeight_-(s.eyePosition[1]-s.bodyPosition[1]),0.f,1.3f*s.unitsPerMeter);
        if(!s.valid||!s.player||!s.enabled||!s.tick||!std::isfinite(s.unitsPerMeter)||s.unitsPerMeter<=0){
            previousValid_=requested_=false;return out;
        }
        for(unsigned i=0;i<3;++i)if(!std::isfinite(s.bodyPosition[i])||!std::isfinite(s.eyePosition[i])||
            !std::isfinite(s.headPosition[i])||!std::isfinite(s.referencePosition[i])){previousValid_=requested_=false;return out;}
        for(unsigned i=0;i<9;++i)if(!std::isfinite(s.cameraBasis[i])||!std::isfinite(s.referenceRotation[i])){
            previousValid_=requested_=false;return out;
        }
        const bool manual=std::hypot(s.stick[0],s.stick[1])>.15f;
        const bool continuous=previousValid_&&s.tick-tick_<=150;
        const bool stalled=previousValid_&&!continuous;
        if(!haveEyeBaseline_){referenceEyeHeight_=s.eyePosition[1]-s.bodyPosition[1];haveEyeBaseline_=true;}
        if(continuous&&requested_&&s.moveApplied&&!manual){
            float world[3]={s.bodyPosition[0]-body_[0],0,s.bodyPosition[2]-body_[2]};
            // Scripted teleports are never charged against physical tracking.
            // A blocked native movement consumes zero displacement.
            if(std::hypot(world[0],world[2])<=s.unitsPerMeter*.25f){
                lastStep_=std::hypot(world[0],world[2])/s.unitsPerMeter;
                float local[3]{};
                for(unsigned i=0;i<3;++i){local[0]+=world[i]*basis_[6+i]/s.unitsPerMeter;local[2]-=world[i]*basis_[i]/s.unitsPerMeter;}
                for(unsigned row=0;row<3;++row)origin_[row]+=s.referenceRotation[row*3]*local[0]+s.referenceRotation[row*3+2]*local[2];
            }
        }
        std::memcpy(body_,s.bodyPosition,sizeof(body_));std::memcpy(basis_,s.cameraBasis,sizeof(basis_));
        BodyHeading::Compensate(basis_,s.bodyYaw);
        tick_=s.tick;previousValid_=true;
        float local[3]{};
        for(unsigned col=0;col<3;++col)for(unsigned row=0;row<3;++row)
            local[col]+=s.referenceRotation[row*3+col]*(s.headPosition[row]-s.referencePosition[row]-origin_[row]);
        const float distance=std::hypot(local[0],local[2]);
        out.active=s.controlsArmed&&!manual&&!stalled&&distance>(requested_?std::max(.035f,lastStep_*.8f):.09f);
        if(out.active){
            const float x=local[0]/distance,y=-local[2]/distance,c=std::cos(s.bodyYaw),sn=std::sin(s.bodyYaw);
            out.stick[0]=x*c-y*sn;out.stick[1]=y*c+x*sn;
            if(std::fabs(out.stick[0])<.35f)out.stick[0]=0;
            if(std::fabs(out.stick[1])<.35f)out.stick[1]=0;
        }
        requested_=out.active;
        std::memcpy(out.origin,origin_,sizeof(origin_));
        out.eyeDrop=std::clamp(referenceEyeHeight_-(s.eyePosition[1]-s.bodyPosition[1]),0.f,1.3f*s.unitsPerMeter);
        return out;
    }
};
}
