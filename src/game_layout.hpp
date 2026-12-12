#pragma once
#include "game_address.hpp"
#include <cstddef>

// Object members are not image RVAs. Keep the verified per-build System fields
// separate from GameAddress translation and from similarly numbered members of
// cameras, engines, vtables and other objects. Retail 1.0's ZSysInterface omits
// four bytes before these fields. RTTI methods and native load instructions
// independently agree on all three offsets; legacy and Steam retain the layout.
namespace GameLayout {
inline std::size_t SystemEngineOffset() { return GameAddress::IsRetail10()?0xB4:0xB8; }
inline std::size_t SystemRendererOffset() { return GameAddress::IsRetail10()?0x978:0x97C; }
inline std::size_t SystemSoundOffset() { return GameAddress::IsRetail10()?0xB08:0xB0C; }
// The camera opcode copies an inverse basis and a winding flag for
// the active view. The normal Glacier view has negative handedness.
template<class Reader>
bool ReflectedDraw(std::uintptr_t renderer,Reader read){
    unsigned flags=0;
    std::uintptr_t context=0;
    float basis[9]{};
    if(!renderer||!read(renderer+0x1330,flags))return false;
    if(flags&1u)return true;
    if(!read(renderer+0x134c,context)||!context||!read(context+0x5c,basis))return false;
    const float determinant=basis[0]*(basis[4]*basis[8]-basis[5]*basis[7])+
        basis[1]*(basis[5]*basis[6]-basis[3]*basis[8])+
        basis[2]*(basis[3]*basis[7]-basis[4]*basis[6]);
    return determinant>.95f&&determinant<1.05f;
}
} // namespace GameLayout
