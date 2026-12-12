#pragma once
#include "camera_anchor.hpp"

// The native arm solve can pause when the player model is culled. Save the
// normal gameplay eye relative to the actor so a live root can move it even
// when the model has no fresh pose. Authored cameras keep their own anchors.
class GameplayEyeAnchor {
    NativeActionView view{};
    std::uintptr_t scene=0,geometry=0;
    float eyeOffset[3]{};
    bool crouched=false;
public:
    void Remember(const NativeActionView& tracked,std::uintptr_t level,std::uintptr_t root,bool crouch,float units){
        if(!tracked.liveTick||!level||!root||!std::isfinite(units)||units<=0)return;
        float offset[3]{};
        for(unsigned axis=0;axis<3;++axis)offset[axis]=tracked.position[axis]-tracked.rootPosition[axis];
        // A delayed hands pose can still describe the room on the other side
        // of a scripted relocation. Reject eye offsets outside the avatar.
        const float maxHorizontal=.85f*units;
        if(!(offset[0]*offset[0]+offset[2]*offset[2]<=maxHorizontal*maxHorizontal&&
             offset[1]>=.15f*units&&offset[1]<=2.5f*units))return;
        view=tracked;scene=level;geometry=root;crouched=crouch;
        std::memcpy(eyeOffset,offset,sizeof(eyeOffset));
    }
    template<class Reader> bool Follow(std::uintptr_t player,std::uintptr_t level,std::uint32_t reference,
                                      std::uintptr_t root,bool crouch,Reader read,
                                      float output[12],float tracking[3],float& drop)const{
        if(!view.liveTick||player!=view.player||level!=scene||reference!=view.reference||
           root!=geometry||crouch!=crouched)return false;
        float basis[9]{},point[3]{};
        if(!ReadActorWorldRoot(player,read,basis,point))return false;
        const float turn=std::atan2(basis[0],basis[2])-view.rootYaw;
        const float c=std::cos(turn),s=std::sin(turn);
        const auto rotate=[=](const float* in,float* out){
            out[0]=c*in[0]+s*in[2];out[1]=in[1];out[2]=c*in[2]-s*in[0];
        };
        for(unsigned row=0;row<9;row+=3)rotate(view.basis+row,output+row);
        rotate(eyeOffset,output+9);
        for(unsigned axis=0;axis<3;++axis)output[9+axis]+=point[axis];
        std::memcpy(tracking,view.origin,sizeof(view.origin));drop=view.eyeDrop;
        return true;
    }
};
