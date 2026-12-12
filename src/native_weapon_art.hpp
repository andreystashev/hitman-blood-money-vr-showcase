#pragma once
#include "game_address.hpp"
#include <cstdint>

namespace NativeWeaponArt {
template<class Reader> std::uint32_t Ground(std::uintptr_t exe,std::uintptr_t object,Reader read){
    std::uintptr_t geometry=0,locator=0,primitive=0;
    std::uint32_t handle=0;
    if(!read(object+0x124,geometry)||!geometry||!read(geometry+4,locator)||!locator||!read(locator+0x68,handle)||!handle)return 0;
    if(handle&0x80000000u)primitive=handle&0x7fffffffu;
    else if(const auto table=GameAddress::At(exe,0x4C3E08);table&&handle<=0x100000)read(table+handle*4,primitive);
    std::uint16_t kind=0;
    return primitive&&read(primitive+2,kind)&&(kind==1||kind==7)?handle:0;
}
}
