#pragma once
#include <cmath>
#include <cstdint>

namespace SnapTurn {
constexpr float Pi=3.14159265358979323846f;
inline float Degrees(float value){return std::isfinite(value)&&value>=5&&value<=180?value:45.f;}
// A deflection is one gesture, including across tracking/menu/focus changes.
// A new player, scene or calibration must observe neutral before it can turn.
class Gesture {
    std::uintptr_t player_=0;std::uint64_t scene_=0;std::uint32_t reference_=0;
    std::uint32_t lastTick_=0;
    bool ready_=false;
public:
    void Suspend(){ready_=false;lastTick_=0;}
    float Tick(std::uintptr_t player,std::uint64_t scene,std::uint32_t reference,
               float x,float y,bool allowed,float degrees,std::uint32_t tick=0){
        if(player_!=player||scene_!=scene||reference_!=reference){
            ready_=false;player_=player;scene_=scene;reference_=reference;
        }
        if(!allowed||!player||!scene||!reference||!std::isfinite(x)||!std::isfinite(y)){
            Suspend();return 0;
        }
        if(tick&&lastTick_&&tick-lastTick_>150)ready_=false;
        lastTick_=tick;
        if(std::fabs(x)<=.25f&&std::fabs(y)<=.6f){ready_=true;return 0;}
        if(!ready_||std::fabs(x)<.7f||std::fabs(x)<=std::fabs(y))return 0;
        ready_=false;return std::copysign(Degrees(degrees)*Pi/180.f,x);
    }
};
}
