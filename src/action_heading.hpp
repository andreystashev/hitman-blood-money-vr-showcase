#pragma once
#include "body_heading.hpp"
#include <cstring>
// Preserve the room reference across authored camera/actor animations. Only
// the actor root's net turn changes the saved view; orbit-camera turns do not.
namespace ActionHeading {
struct Reference {
    std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t calibration=0;
    bool ready=false,pending=false;float view[9]{},rootYaw=0;
    void Identity(std::uintptr_t who,std::uint64_t scene,std::uint32_t zero){
        if(player!=who||generation!=scene||calibration!=zero){*this={};player=who;generation=scene;calibration=zero;}
    }
    static bool Yaw(const float root[9],float& yaw){
        for(unsigned i=0;i<9;++i)if(!std::isfinite(root[i]))return false;
        if(std::hypot(root[0],root[2])<.5f)return false;
        yaw=std::atan2(root[0],root[2]);return true;
    }
    bool Remember(const float clean[9],const float root[9]){
        if(pending)return false;float yaw=0;
        if(!Yaw(clean,yaw)||!Yaw(root,yaw))return false;
        std::memcpy(view,clean,sizeof(view));rootYaw=yaw;ready=true;return true;
    }
    void Suspend(){pending=ready;}
    bool Resume(const float root[9],float output[9]){
        float yaw=0;if(!ready||!pending||!Yaw(root,yaw))return false;
        const float delta=BodyHeading::Wrap(yaw-rootYaw),c=std::cos(delta),s=std::sin(delta);
        std::memcpy(output,view,sizeof(view));
        for(unsigned row=0;row<3;++row){const float x=view[row*3],z=view[row*3+2];
            output[row*3]=c*x+s*z;output[row*3+2]=-s*x+c*z;}
        pending=false;return true;
    }
};
}
