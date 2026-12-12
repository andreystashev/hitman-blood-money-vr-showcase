#pragma once
#include <cstdint>
#include <cmath>
#include <algorithm>
#include "../../interaction/src/throw_motion.hpp"
namespace MagazineMotion {
// Use the same hand-speed assistance as the player's ordinary VR items.
// Still-hand placement remains an ordinary drop, not a forced upward toss.
struct ThrowConfig {bool enabled=true;float minimum=.12f,maximum=14.f,gain=2.2f,upwardGain=1.05f;};
inline ThrowMotion::Vec Launch(const ThrowMotion::History& history,double now,const ThrowConfig& config){
    return config.enabled?ThrowMotion::Assist(history.Velocity(now,config.minimum,config.maximum,config.gain,.10),config.upwardGain,config.maximum):ThrowMotion::Vec{};
}
struct Landing {
    std::uint64_t tick=0;float y=0,speed=0,fall=0;bool armed=false;
    float Tick(std::uint64_t now,float height,bool active){
        if(!active||!std::isfinite(height)||!tick||now<=tick||now-tick>200){tick=active?now:0;y=height;speed=fall=0;armed=false;return 0;}
        const float dt=float(now-tick)*.001f;const float velocity=(height-y)/dt;
        float hit=0;
        if(velocity<-.18f){fall+=std::max(0.f,y-height);if(fall>.012f)armed=true;}
        if(armed&&speed<-.18f&&velocity>speed*.25f){hit=std::clamp(-speed/2.f,.15f,1.f);armed=false;fall=0;}
        if(velocity>.3f){fall=0;armed=false;}
        speed=velocity;y=height;tick=now;return hit;
    }
};
}
