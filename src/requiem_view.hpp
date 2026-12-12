#pragma once
#include "requiem.hpp"
#include "camera_anchor.hpp"
#include "../hands/src/hands_math.hpp"
#include <algorithm>

namespace Requiem {
// Read only final model-space matrices during rendering. Never invoke native
// skeleton conversion here: the funeral proxy may have no lookup (dump 13796).
template<class Reader> bool Eye(std::uintptr_t player,Reader read,float basis[9],float position[3]) {
    std::uintptr_t model=0,lookup=0,bones=0;int count=0;std::uint8_t head=0;
    HandsMath::Transform bone{};float root[9]{},point[3]{};
    if(!read(player+0x6C,model)||!model||!read(model+0xC,lookup)||!lookup||
       !read(model+0x294,bones)||!bones||!read(model+0x1FC,count)||count<3||count>256||
       !read(lookup+5,head)||head<2||head>=count||!read(bones+head*sizeof(bone),bone)||
       !HandsMath::Detail::ValidTransform(bone,false)||!ReadActorWorldRoot(player,read,root,point,false))return false;
    for(unsigned a=0;a<3;++a){
        position[a]=point[a]+bone.position[0]*root[6+a]+bone.position[1]*root[3+a]+bone.position[2]*root[a];
        for(unsigned row=0;row<3;++row)basis[row*3+a]=bone.rotation[row*3]*root[6+a]+
            bone.rotation[row*3+1]*root[3+a]+bone.rotation[row*3+2]*root[a];
        basis[a]=-basis[a];basis[6+a]=-basis[6+a];
    }
    return HandsMath::Detail::Orthonormal(basis,false)&&HandsMath::Detail::Finite(position,3);
}
struct View {
    std::uintptr_t player=0;std::uint32_t reference=0,riseAt=0;
    float origin[3]{},observer[12]{};bool rising=false,observerReady=false;
    void Reset(){*this={};}
    template<class Reader> bool Apply(Phase phase,std::uintptr_t who,std::uint32_t zero,
        std::uint32_t now,const float head[3],const float neutral[3],Reader read,
        float output[12],float tracking[3],float units=100.f) {
        if(phase==Phase::None||!who||!zero){Reset();return false;}
        if(!std::isfinite(units)||units<=0)return false;
        if(player!=who||reference!=zero){Reset();player=who;reference=zero;
            for(unsigned a=0;a<3;++a)origin[a]=head[a]-neutral[a];}
        if(phase==Phase::Rising&&!rising){riseAt=now;rising=true;}
        float eyes[12]{};
        const bool eye=Eye(who,read,eyes,eyes+9);
        if(phase==Phase::Lying){
            if(!observerReady){
                float root[9]{},point[3]{},horizontal[9]{},target[3]{};
                if(!ReadActorWorldRoot(who,read,root,point,false))return false;
                for(unsigned a=0;a<3;++a){root[a]=-root[a];root[6+a]=-root[6+a];}
                if(!BuildCameraAnchor(root,point,horizontal,target)&&
                   !BuildCameraAnchor(output,point,horizontal,target))return false;
                for(unsigned a=0;a<3;++a){
                    target[a]=eye?eyes[9+a]-.3f*units*horizontal[a]:point[a]+(a==1?.85f*units:0);
                    observer[9+a]=target[a]+units*(1.35f*horizontal[6+a]-.35f*horizontal[a]+(a==1?.65f:0));
                }
                float forward[3]{};for(unsigned a=0;a<3;++a)forward[a]=target[a]-observer[9+a];
                const float length=std::sqrt(forward[0]*forward[0]+forward[1]*forward[1]+forward[2]*forward[2]);
                const float flat=std::hypot(forward[0],forward[2]);
                if(!std::isfinite(length)||length<.01f||flat<.01f)return false;
                const float right[3]{forward[2]/flat,0,-forward[0]/flat};
                for(unsigned a=0;a<3;++a){observer[a]=forward[a]/length;observer[6+a]=right[a];}
                observer[3]=observer[1]*right[2];observer[4]=observer[2]*right[0]-observer[0]*right[2];observer[5]=-observer[1]*right[0];
                observerReady=true;
            }
            std::memcpy(output,observer,sizeof(observer));std::memcpy(tracking,origin,sizeof(origin));return true;
        }
        if(!eye){
            // Native camera position is the fallback while the funeral proxy
            // lacks bones. Keep rendering fresh HMD frames instead of waiting
            // for the suspended arm-IK bridge and freezing the last gun view.
            float root[9]{},point[3]{};
            if(!ReadActorWorldRoot(who,read,root,point,false))return false;
            for(unsigned a=0;a<3;++a){root[a]=-root[a];root[6+a]=-root[6+a];}
            if(!BuildCameraAnchor(root,output+9,eyes,eyes+9))return false;
        }
        if(!eye){
            float horizontal[9]{},point[3]{};
            if(!BuildCameraAnchor(eyes,eyes+9,horizontal,point))return false;
            const float t=rising?std::clamp((now-riseAt)/2000.f,0.f,1.f):0.f;
            const float pitch=1.48353f*(1-t*t*(3-2*t));
            const float c=std::cos(pitch),s=std::sin(pitch);
            for(unsigned a=0;a<3;++a){eyes[a]=horizontal[a]*c+horizontal[3+a]*s;
                eyes[3+a]=horizontal[3+a]*c-horizontal[a]*s;eyes[6+a]=horizontal[6+a];}
        }
        std::memcpy(output,eyes,sizeof(eyes));std::memcpy(tracking,origin,sizeof(origin));return true;
    }
};
}
