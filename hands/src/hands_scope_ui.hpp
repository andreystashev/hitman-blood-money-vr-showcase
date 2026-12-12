#pragma once
#include <windows.h>
#include <cstdint>

// Native optical overlays are non-pausing GUI windows. They must not turn
// physical hands, firearm rays or Touch fire into menu input while scoped.
namespace HandsScopeUI {
inline bool Read(std::uintptr_t address, void* output, SIZE_T bytes) {
    SIZE_T copied=0;
    return address && ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),
        output,bytes,&copied) && copied==bytes;
}
template<class T> inline bool Read(std::uintptr_t address,T& value) {
    return Read(address,&value,sizeof(value));
}
inline bool OpticalOverlay(std::uintptr_t player,std::uintptr_t gui,unsigned long windows) {
    std::uintptr_t camera=0,top=0; int mode=0; unsigned char pauses=1;
    return windows>0 && windows<=32 && player &&
        Read(player+0xB50,camera) && camera && Read(camera+0xD0,mode) &&
        (mode==3||mode==9) &&
        Read(gui+0x320+4*windows,top) && top && Read(top+0x8E,pauses) && pauses==0;
}
}
