#pragma once
#include <cstdint>
#include <cmath>
namespace PocketZones {
// Room-scale locomotion can move the native actor while only the head leans.
// Keep the physical belt offset during a reach; ordinary locomotion still
// translates its game-world floor origin. Rebase after leaving the gesture.
class Anchor {
    std::uint64_t player_=0,generation_=0,calibration_=0;
    float origin_[3]{};
public:
    void Correction(std::uint64_t player,std::uint64_t generation,std::uint64_t calibration,
                    const float consumed[3],bool freeze,float delta[3]){
        const bool reset=player_!=player||generation_!=generation||calibration_!=calibration;
        player_=player;generation_=generation;calibration_=calibration;
        for(unsigned a=0;a<3;++a){if(reset||!freeze)origin_[a]=consumed[a];delta[a]=consumed[a]-origin_[a];}
    }
};
// A head turn used to inspect a belt is not a turn of the belt. Keep the
// last body yaw during a reach; explicit stick turning still moves it.
class BeltHeading {
    std::uint64_t player_=0,generation_=0,calibration_=0;
    float yaw_=0,native_=0;bool ready_=false;
public:
    template<class Vec> void Direction(std::uint64_t player,std::uint64_t generation,std::uint64_t calibration,
                                      bool reaching,bool manual,Vec& forward){
        if(!std::isfinite(forward.x)||!std::isfinite(forward.z)||std::hypot(forward.x,forward.z)<.01f)return;
        const float current=std::atan2(forward.x,forward.z);
        if(!ready_||player_!=player||generation_!=generation||calibration_!=calibration||!reaching)yaw_=current;
        else if(manual)yaw_+=std::remainder(current-native_,6.28318530718f);
        player_=player;generation_=generation;calibration_=calibration;ready_=true;native_=current;
        forward={std::sin(yaw_),0,std::cos(yaw_)};
    }
};
}
