#pragma once
#include <cstdint>
#include <cstddef>
namespace BinkCapture {
struct Region {std::size_t offset=0;std::uint32_t width=0,height=0,stride=0;};
inline bool Layout(std::uint32_t width,std::uint32_t height,int pitch,std::uint32_t rows,
                   std::uint32_t x,std::uint32_t y,std::uint32_t flags,Region& result){
    result={};
    // Native video player 59A871 uses 80000005 and a 32-bit renderer buffer.
    // Preserve all other Bink formats rather than guessing their channel order.
    if((flags&0x7fffffffu)!=5||width<160||width>8192||height<90||height>8192||
       pitch<=0||pitch>65536||pitch%4||rows>16384||x>16384||y>rows||height>rows-y||
       x>unsigned(pitch)/4||width>unsigned(pitch)/4-x)return false;
    result={std::size_t(y)*unsigned(pitch)+std::size_t(x)*4,width,height,unsigned(pitch)};return true;
}
inline bool UseFrame(bool enabled,bool ready,std::uint32_t now,std::uint32_t lastD3D,bool fullscreen=false){
    return enabled&&ready&&(fullscreen||std::uint32_t(now-lastD3D)>250);
}
}
