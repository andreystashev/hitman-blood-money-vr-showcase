#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include "tracking_origin.hpp"
namespace PouchControls {
struct ButtonOutput {bool reload=false,stow=false;};
class Button {
    std::uint64_t identity_=0;std::uint32_t calibration_=0,pressed_=0,pulse_=0,tick_=0;
    bool ready_=false,down_=false,stored_=false,pulsing_=false;
public:
    ButtonOutput Tick(bool valid,std::uint64_t identity,std::uint32_t calibration,bool down,
                      bool canStow,std::uint32_t now,std::uint32_t hold=400,bool releaseOnly=false){
        if(!valid||!identity){*this={};return {};}
        if(identity!=identity_||calibration!=calibration_||(tick_&&now-tick_>250)){
            *this={};identity_=identity;calibration_=calibration;
        }
        tick_=now;
        if(!ready_){if(!down)ready_=true;return {};}
        if(down&&!down_){pressed_=now;stored_=false;pulsing_=false;}
        if(!releaseOnly&&down&&now-pressed_>=hold&&canStow)stored_=true;
        if(!down&&down_){
            if(!stored_&&(releaseOnly||now-pressed_<hold)){pulse_=now+120;pulsing_=true;}
            stored_=false;
        }
        down_=down;
        if(pulsing_&&static_cast<std::int32_t>(pulse_-now)<=0)pulsing_=false;
        return {pulsing_,down&&stored_};
    }
};
// Input basis is already the human-facing world frame used by the hands.
// Use floor height and yaw only; head pitch, lean and controller calibration
// cannot change where an attached pocket exists in the game world.
template<class Pose>bool BodyFrame(const float human[9],const float floor[3],float units,Pose& pose){
    if(!std::isfinite(units)||units<=0)return false;
    for(unsigned a=0;a<3;++a)if(!std::isfinite(floor[a]))return false;
    float x=human[0],z=human[2],n=std::hypot(x,z);
    if(!std::isfinite(n)||n<.01f){x=-human[8];z=human[6];n=std::hypot(x,z);}
    if(!std::isfinite(n)||n<.01f)return false;
    pose.position={floor[0]/units,floor[1]/units+1.70f,floor[2]/units};
    pose.forward={x/n,0,z/n};pose.up={0,1,0};return true;
}
// Stabilize height and consumed lean independently of the torso heading.
// The caller supplies its estimated heading already mapped into game space.
class InspectionAnchor {
    std::uint64_t player_=0,scene_=0;std::uint32_t calibration_=0;
    float height_=1.7f,origin_[3]{},correction_[3]{};
    bool ready_=false,inspect_=false,room_=false;
public:
    template<class Pose>void Apply(Pose& pose,std::uint64_t player,std::uint64_t scene,std::uint32_t calibration,
        float pitch,float headHeight,const float consumed[3],const float mapping[9],const float reference[9],bool haveRoom){
        if(!ready_||player_!=player||scene_!=scene||calibration_!=calibration){
            *this={};ready_=true;player_=player;scene_=scene;calibration_=calibration;
            height_=std::isfinite(headHeight)&&headHeight>=.7f&&headHeight<=2.3f?headHeight:1.7f;
        }
        inspect_=std::isfinite(pitch)&&pitch>(inspect_?.15f:.30f);
        float world[3]{};
        if(haveRoom&&room_&&!HeadDisplacement(mapping,reference,origin_,consumed,1,world))
            for(float& a:world)a=0;
        if(haveRoom){for(unsigned a=0;a<3;++a)origin_[a]=consumed[a];}
        room_=haveRoom;
        if(!inspect_){correction_[0]=correction_[2]=0;}
        else {
            correction_[0]+=world[0];correction_[2]+=world[2];
            // A lean can be compensated, but a walk while looking down must
            // never leave the pockets behind in another part of the level.
            const float distance=std::hypot(correction_[0],correction_[2]);
            if(distance>.30f){correction_[0]*=.30f/distance;correction_[2]*=.30f/distance;}
        }
        pose.position.x-=correction_[0];pose.position.z-=correction_[2];
        pose.position.y+=height_-1.7f;
    }
};
}
