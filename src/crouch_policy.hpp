#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace CrouchPolicy {
inline bool Physical(bool enabled,bool valid,float height,bool wasDown) {
    return enabled&&valid&&std::isfinite(height)&&height<(wasDown?-.25f:-.35f);
}
// A native stance animation may finish after the physical crouch request ends.
// Keep that complete cycle out of the floor/HMD camera so standing back up
// cannot briefly apply the avatar's remaining crouch a second time.
class Camera {
    std::uintptr_t player{};std::uint32_t calibration{};
    bool physicalCycle{},nativeCycle{};
public:
    float Tick(std::uintptr_t actor,std::uint32_t epoch,float nativeDrop,bool physical,bool valid,
               bool button=false,float scale=100) {
        if(actor!=player||epoch!=calibration){player=actor;calibration=epoch;physicalCycle=nativeCycle=false;}
        if(!std::isfinite(nativeDrop)||nativeDrop<0)return 0;
        if(valid){
            if(physical){physicalCycle=true;nativeCycle=false;}
            else if(!button&&std::isfinite(scale)&&scale>0&&nativeDrop<=scale*.20f){physicalCycle=nativeCycle=false;}
            // Native keyboard crouch can also enter the stance. Small idle /
            // walking head movements must not reintroduce animation bobbing.
            if(!physicalCycle&&(button||(std::isfinite(scale)&&scale>0&&nativeDrop>scale*.20f)))nativeCycle=true;
        }
        return physicalCycle||!nativeCycle?0:nativeDrop;
    }
};

// Both native crouch animations use the same camera height. Only entering
// or leaving the stance moves the eye, with a short time-based transition.
class ButtonCamera {
    std::uintptr_t player{};
    std::uint64_t scene{};
    std::uint32_t tick{};
    float lowering=0;
public:
    static constexpr float DropMeters=.46f;
    float Tick(std::uintptr_t actor,std::uint64_t level,std::uint32_t now,bool valid,bool crouched,float units){
        if(actor!=player||level!=scene){
            player=actor;scene=level;tick=now;lowering=0;
        }
        const float step=float(std::min(now-tick,50u))*.0023f;
        tick=now;
        if(valid){
            const float target=crouched?DropMeters:0;
            lowering+=std::clamp(target-lowering,-step,step);
        }
        return lowering*units;
    }
};
}
