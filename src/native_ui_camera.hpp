#pragma once
#include "game_address.hpp"
#include <cstdint>

namespace NativeUICamera {
// ZOSD::PostInit resolves the named OsdCamera at 6623FA and stores it at +38.
// This base ZCAMERA renders native HUD/XML widgets; it is not the player's
// camera, an optic camera, or InventoryMenu's off-screen ItemViewCamera.
template<class Reader> std::uintptr_t Resolve(std::uintptr_t exe,std::uintptr_t data,Reader read) {
    std::uintptr_t osd=0,camera=0,table=0;
    if(!data||!read(data+0xa4c,osd)||!osd||!read(osd+0x38,camera)||!camera||
       !read(camera,table)||table!=GameAddress::At(exe,0x369a44))return 0;
    return camera;
}
inline bool Matches(std::uintptr_t candidate,std::uintptr_t ui,std::uintptr_t player) {
    return ui&&ui!=player&&candidate==ui;
}
}
