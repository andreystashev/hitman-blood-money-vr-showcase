#pragma once
#include <cmath>
#include <cstdint>
namespace SeatedEye {
// Pose-local eye heights survive recenter and authored animations. World
// translation (stairs/elevators) is supplied separately by the actor root.
struct Anchor {
    std::uintptr_t player=0;std::uint64_t scene=0;
    float height[2]{},candidate=0;bool ready[2]{},pending=false,lastCrouch=false;
    std::uint32_t since=0;
    float Tick(std::uintptr_t who,std::uint64_t level,bool ordinary,bool crouch,float native,std::uint32_t now,float units){
        if(player!=who||scene!=level){*this={};player=who;scene=level;}
        const unsigned slot=crouch?1:0;
        if(!ordinary||!std::isfinite(native)||!std::isfinite(units)||units<=0||native<units*.4f||native>units*2.3f)
            return ready[slot]?height[slot]:(pending&&lastCrouch==crouch?candidate:0);
        if(ready[slot])return height[slot];
        // Neither a mission-load pose nor the first frame of a stance
        // transition is a height reference. Wait for a settled native pose.
        if(!pending||lastCrouch!=crouch||std::fabs(native-candidate)>units*.015f){candidate=native;since=now;pending=true;lastCrouch=crouch;}
        else if(now-since>=120){height[slot]=native;ready[slot]=true;pending=false;}
        return native;
    }
};
}
