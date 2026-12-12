#pragma once
#include <algorithm>
#include <cstdint>
namespace WeaponGrip {
// Native m_VisibleBones (20 entries at weapon+15C/160), not pointers or REFs.
// Normalise order so the same visible upgrade configuration survives reloads.
inline std::uint32_t Variant(const std::uint32_t* bones,unsigned count){
    if(count>20||(!bones&&count))return 0;std::uint32_t sorted[20]{};
    for(unsigned i=0;i<count;++i){if(bones[i]>255)return 0;sorted[i]=bones[i];}
    std::sort(sorted,sorted+count);std::uint32_t hash=2166136261u;
    for(unsigned i=0;i<count;++i){if(i&&sorted[i]==sorted[i-1])continue;hash=(hash^sorted[i])*16777619u;}
    return hash?hash:1;
}
}
