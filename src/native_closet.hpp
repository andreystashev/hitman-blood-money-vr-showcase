#pragma once
#include "game_address.hpp"
#include <cstdint>
namespace NativeCloset {
// HMControl's stock action enum: HideInCloset=25, ExitCloset=52.
// The latter is only a closet lease with its own active observation camera.
template<class Read>bool Owns(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Read read,unsigned exitCommand=52){
    std::uintptr_t table=0,control=0,camera=0,owned=0,owner=0,current=0,expected=0;
    unsigned command=0;int mode=0;unsigned char ready=0,active=0,forced=0,toggle=1;
    if(!data||!player||!read(player+0x81C,table)||table!=GameAddress::At(exe,0x390E5C)||
       !read(player+0x828,command)||command!=exitCommand||!read(player+0x82C,owner)||!owner||
       !read(player+0xB50,control)||!control||!read(control,table)||table!=GameAddress::At(exe,0x38D99C)||
       !read(control+0xD0,mode)||(mode!=1&&mode!=4&&mode!=5)||!read(control+0x21,ready)||ready!=5||
       !read(control+0xC4,active)||!active||!read(data+0x6978,camera)||!camera||
       !read(control+0x24,owned)||owned!=camera||!read(player+0xFF5,forced)||
       !read(player+0x104D,toggle)||(mode==1&&!forced&&toggle))return false;
    return read(control+0x98,current)&&current&&read(control+(mode==1?0xA4:0xA8),expected)&&current==expected;
}
template<class Read>bool Observation(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Read read){
    return Owns(exe,data,player,read)||Owns(exe,data,player,read,51);
}
// Both observation modes own a stock exit verb; never synthesize an exit
// against an unrelated camera or selected action.
template<class Read>unsigned ExitCommand(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,Read read){
    if(Owns(exe,data,player,read))return 52;
    return Owns(exe,data,player,read,51)?51:0;
}

}
