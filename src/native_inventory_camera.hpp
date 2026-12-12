#pragma once
#include "game_address.hpp"
#include <cstdint>

namespace NativeInventoryCamera {
// Supported EXE: InitInventoryList resolves "ItemViewCamera" at 681A77
// and stores it at navigator+1FC0 (681A8B). Constructor 6829DA installs
// vtable 7A3E9C; its Update slot calls UpdateItemView at 681A01.
constexpr std::uintptr_t InitRva=0x281a10;
constexpr unsigned char InitSignature[]{0x83,0xec,0x48,0x55,0x56,0x8b,0xf1};
template<class Reader> std::uintptr_t Resolve(std::uintptr_t exe,std::uintptr_t navigator,Reader read) {
    std::uintptr_t table=0,camera=0,root=0;
    if(!navigator||!read(navigator,table)||table!=GameAddress::At(exe,0x3a3e9c)||
       !read(navigator+0x1fc0,camera)||!camera||!read(camera,table)||table!=GameAddress::At(exe,0x369a44)||
       !read(camera+4,root)||!root)return 0;
    return camera;
}
inline bool Matches(std::uintptr_t candidate,std::uintptr_t inventory,std::uintptr_t player,std::uintptr_t hud) {
    return inventory&&inventory!=player&&inventory!=hud&&candidate==inventory;
}
}
