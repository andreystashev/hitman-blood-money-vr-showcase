#pragma once
#include "tracking_reference.hpp"
#include <algorithm>
#include <cstdint>

namespace BodyHeading {
inline float Wrap(float a){return std::remainder(a,6.28318530718f);}
// Remove only the native rotation caused by HMD following. Stick turning stays
// in the world frame. Camera, wrists and reload consume this same basis.
inline void Compensate(float basis[9],float nativeTurn) {
    const float c=std::cos(nativeTurn),s=std::sin(nativeTurn);
    for(unsigned row=0;row<3;++row) {
        const float x=basis[row*3],z=basis[row*3+2];
        basis[row*3]=x*c-z*s;basis[row*3+2]=z*c+x*s;
    }
}
struct Sample {
    std::uintptr_t player=0;std::uint32_t calibration=0,tick=0;
    bool valid=false,armed=false,enabled=true;
    float reference[9]{},head[9]{},nativeBasis[9]{},stick=0,nativePitch=0;
};
struct Output {float consumed=0,turn=0,error=0,pitchTurn=0,snapRadians=0;};
class Engine {
    std::uintptr_t player_=0;std::uint32_t calibration_=0,tick_=0,requestedAt_=0;
    float heading_=0,consumed_=0;
    bool previous_=false,manual_=false,requested_=false;
public:
    // Resume after paired movement in the same rendered reference frame.
    // This is a heading rebase, never a new HMD calibration.
    bool Rebase(std::uintptr_t player,std::uint32_t calibration,const float native[9],const float view[9]){
        if(!player||!std::isfinite(native[0])||!std::isfinite(native[2])||!std::isfinite(view[0])||!std::isfinite(view[2])||
           std::hypot(native[0],native[2])<.5f||std::hypot(view[0],view[2])<.5f)return false;
        *this=Engine{};player_=player;calibration_=calibration;
        consumed_=Wrap(std::atan2(native[0],native[2])-std::atan2(view[0],view[2]));return true;
    }
    Output Tick(const Sample& s,float snapRadians=0) {
        if(player_!=s.player||calibration_!=s.calibration){*this=Engine{};player_=s.player;calibration_=s.calibration;}
        Output out{};out.consumed=consumed_;
        float head=0,reference=0;
        if(!s.valid||!s.player||!s.tick||!TrackingReference::Heading(s.head,head)||
           !TrackingReference::Heading(s.reference,reference)||!std::isfinite(s.stick)||
           !std::isfinite(s.nativeBasis[0])||!std::isfinite(s.nativeBasis[2])||
           std::hypot(s.nativeBasis[0],s.nativeBasis[2])<.5f){previous_=requested_=false;return out;}
        const float heading=std::atan2(s.nativeBasis[0],s.nativeBasis[2]);
        const bool manual=std::fabs(s.stick)>.15f;
        if(previous_&&s.tick-tick_<=150&&requested_&&s.tick-requestedAt_<=150&&s.armed&&!manual&&!manual_) {
            const float change=Wrap(heading-heading_);
            // Never interpret a scripted camera jump as completed physical turning.
            if(std::fabs(change)<1.2f)consumed_=Wrap(consumed_+change);
        }
        // Turn the shared camera/hand reference immediately. Native following
        // then catches up while compensation keeps that new world view fixed.
        // This is an angle, independent of mouse sensitivity and frame time.
        if(s.enabled&&s.armed&&std::isfinite(snapRadians)&&std::fabs(snapRadians)<=3.141593f){
            consumed_=Wrap(consumed_-snapRadians);out.snapRadians=snapRadians;
        }
        heading_=heading;tick_=s.tick;previous_=true;manual_=manual;
        out.consumed=consumed_;out.error=Wrap(-(head-reference)-consumed_);
        // The original camera also drives visibility/culling. Follow HMD
        // pitch through native input; the rendered anchor discards native
        // recoil/pitch and applies the tracked orientation exactly once.
        if(s.enabled&&s.armed&&std::isfinite(s.nativePitch)) {
            const float pitch=std::clamp(std::atan2(-s.head[5],std::hypot(s.head[2],s.head[8])),-1.35f,1.35f);
            // Pitch has stops, unlike yaw: returning from recoil past vertical
            // must not choose a wrapped path through the opposite pitch stop.
            const float error=s.nativePitch-pitch;
            if(std::fabs(error)>.018f)out.pitchTurn=std::clamp(error*2.f,-.85f,.85f);
        }
        if(s.enabled&&s.armed&&!manual&&std::fabs(out.error)>.018f) {
            out.turn=std::clamp(out.error*6.f,-2.5f,2.5f);requested_=true;requestedAt_=s.tick;
        }else if(manual||!s.armed||!s.enabled)requested_=false;
        return out;
    }
};
}
