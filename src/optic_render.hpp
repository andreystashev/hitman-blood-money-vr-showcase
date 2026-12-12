#pragma once
#include "game_address.hpp"
#include <cstdint>

// Native ZHM3CameraScope uses controller+C0 for the render-to-texture lens
// when its +39 flag is set. This camera need not have the main-view bit26.
namespace OpticRender {
// The native scope-resume flag stays set through ReloadStart/ReloadEnd,
// even while ordinary mode2 owns the projection. Only real optical modes
// should select the VR mono/magnified render path. Ammo is irrelevant.
inline bool MagnifiedView(std::uint32_t mode) { return mode==3||mode==9; }
struct Camera {
    std::uintptr_t geometry=0,root=0;
    bool Matches(std::uintptr_t copying,std::uintptr_t base,std::uintptr_t mainRoot=0) const {
        return geometry&&root&&base==root&&(copying==geometry||(!copying&&mainRoot&&root!=mainRoot));
    }
};
template<class Reader> Camera Resolve(std::uintptr_t exe,Reader read) {
    std::uintptr_t data=0,player=0,controller=0,table=0,main=0,owned=0,strategy=0,scope=0;
    unsigned char ready=0,active=0,textured=0;int mode=0;std::uint32_t flags=1;
    Camera result{};
    if(!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,player)||!player||
       !read(player+0xB50,controller)||!controller||!read(controller,table)||table!=GameAddress::At(exe,0x38D99C)||
       !read(controller+0x21,ready)||ready!=5||!read(controller+0xC4,active)||!active||
       !read(controller+0xD0,mode)||mode!=3||!read(data+0x6978,main)||!main||
       !read(controller+0x24,owned)||owned!=main||!read(controller+0x98,strategy)||!strategy||
       !read(controller+0x9C,scope)||scope!=strategy||!read(scope,table)||table!=GameAddress::At(exe,0x38EB50)||
       !read(scope+0x39,textured)||!textured||!read(controller+0xC0,result.geometry)||!result.geometry||
       result.geometry==main||!read(result.geometry+4,result.root)||!result.root||
       !read(result.geometry+0x2C,flags)||(flags&1u))return {};
    return result;
}
}
