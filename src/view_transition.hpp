#pragma once
#include "tracking_reference.hpp"
#include <cstdint>

namespace ViewTransition {
// Rebase yaw only. A transition must not change standing height, room-scale
// translation or the controller's physical position relative to the head.
inline bool Align(const HeadPose& head,HeadPose& reference){
    float yaw=0;
    if(!head.valid||!reference.valid||!head.tick||!TrackingReference::Heading(&head.r[0][0],yaw))return false;
    TrackingReference::Yaw(yaw,&reference.r[0][0]);
    reference.tick=head.tick==reference.tick?head.tick+1:head.tick;
    return true;
}
struct Gate {
    std::uintptr_t player=0,scene=0;
    bool traversalSeen=false,blockMove=false,alignPending=false;
    std::uint32_t exitedAt=0;
    template<class Callback> bool Align(std::uintptr_t who,std::uintptr_t level,bool fresh,Callback align){
        if(!alignPending||who!=player||level!=scene||!fresh||!align(who,level))return false;
        alignPending=false;return true;
    }
    // Actual movement ownership decides the exit, independently of the
    // render observer's blend-out lease. One fresh neutral stick rearms it.
    bool Tick(std::uintptr_t who,std::uintptr_t level,bool traversal,bool ordinary,bool fresh,float move,std::uint32_t now){
        if(!who||!level)return blockMove;
        if(player!=who||scene!=level){*this={};player=who;scene=level;}
        if(blockMove){
            // A held stick may already have re-entered native traversal.
            // No timed freeze: fresh raw neutral immediately permits walking.
            if(fresh&&std::isfinite(move)&&move<=.15f)blockMove=false;
            return blockMove;
        }
        if(traversal)traversalSeen=true;
        if(traversalSeen&&!traversal&&ordinary){
            traversalSeen=false;alignPending=true;exitedAt=now;
            blockMove=!(fresh&&std::isfinite(move)&&move<=.15f);
        }
        return blockMove;
    }
};
// Native disposal can switch the input helper to Recovery while the game
// owns movement. Give the helper a fresh neutral stick when controls return,
// so the player's already-held walking direction can resume.
struct ContainerResume {
    std::uintptr_t player=0,scene=0;
    std::uint32_t seen=0,started=0;
    bool waiting=false;
    bool Tick(std::uintptr_t who,std::uintptr_t level,bool disposing,bool gameplay,bool fresh,std::uint32_t now){
        if(player!=who||scene!=level){*this={};player=who;scene=level;}
        if(!who||!level)return false;
        if(disposing){seen=now;waiting=true;started=0;return false;}
        if(!waiting)return false;
        if(now-seen>900){waiting=false;return false;}
        if(!gameplay||!fresh){started=0;return false;}
        if(!started)started=now;
        if(now-started<45)return true;
        waiting=false;return false;
    }
};
}
