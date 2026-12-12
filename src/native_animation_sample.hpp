#pragma once
#include <windows.h>
#include <cmath>
#include <cstring>
#include "captive_animation.hpp"

namespace NativeAnimationSample {
using Init=void(__thiscall*)(void*);
using Decode=void(__thiscall*)(void*,void*,float,void*,unsigned);
using Fit=void(__thiscall*)(void*,void*);

template<class Reader>
bool Pose(std::uintptr_t instance,std::uintptr_t clip,float frame,std::uintptr_t resource,
          Init init,Decode decode,Fit fit,Reader read,CaptiveAnimation::Pose& pose,bool allowPartial=false){
    if(!init||!fit||(clip&&(!decode||!resource)))return false;
    std::uintptr_t state=0,bones=0,bind=0;
    unsigned count=0;
    if(!read(instance+0x1FC,count)||count<2||count>256||
       !read(instance+4,bind)||!bind||!read(instance+0x298,state)||!state||
       !read(instance+0x294,bones)||!bones)return false;

    // Preserve native channels absent from this clip. Model-space matrices
    // can already occupy the live palette, so seed local bones from bind data.
    alignas(16) unsigned char model[0x2A4]{},channels[0x1A0]{},sampleBones[256*0x30]{};
    float rest[256][7]{};
    const auto copy=[](std::uintptr_t from,void* to,SIZE_T bytes){
        SIZE_T copied=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(from),to,bytes,&copied)&&copied==bytes;
    };
    if(!read(instance,model)||!copy(bones,sampleBones,count*0x30)||!copy(bind,rest,count*0x1C))return false;
    for(unsigned i=1;i<count;++i){
        std::memcpy(sampleBones+i*0x30,rest[i],16);
        std::memcpy(sampleBones+i*0x30+0x24,rest[i]+4,12);
    }
    const auto privateBones=reinterpret_cast<std::uintptr_t>(sampleBones);
    const auto privateChannels=reinterpret_cast<std::uintptr_t>(channels);
    std::memcpy(model+0x294,&privateBones,4);
    std::memcpy(model+0x298,&privateChannels,4);
    constexpr unsigned disabled=0xC0000000u;
    std::memcpy(model+0x260,&disabled,4);
    std::memcpy(model+0x270,&disabled,4);
    init(channels);
    if(!read(state,channels))return false;
    if(clip)decode(reinterpret_cast<void*>(clip),channels,frame,reinterpret_cast<void*>(resource),count>=50?0x4Au:0x22u);
    float root[7]{0,0,0,1,0,0,0};
    fit(model,root);
    for(unsigned i=1;i<count;++i){
        std::memcpy(pose.q[i],sampleBones+i*0x30,16);
        std::memcpy(pose.p[i],sampleBones+i*0x30+0x24,12);
        float norm=0;
        for(float q:pose.q[i])norm+=q*q;
        bool valid=std::isfinite(norm)&&norm>=.5f&&norm<=1.5f;
        for(float p:pose.p[i])valid=valid&&std::isfinite(p);
        if(!valid){
            if(!allowPartial){pose.count=0;return false;}
            // Some compact civilian rigs have inactive accessory bones.
            std::memset(pose.q[i],0,16);
            continue;
        }
        const float inverse=1/std::sqrt(norm);
        for(auto& q:pose.q[i])q*=inverse;
    }
    pose.count=count;
    return true;
}
}
