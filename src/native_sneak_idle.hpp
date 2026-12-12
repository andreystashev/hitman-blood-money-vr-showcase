#pragma once
#include "game_address.hpp"
#include <cstdint>
#include <cmath>

namespace NativeSneakIdle {
// 62743F is the stance query immediately selecting /Sneak/Ambient (A84)
// versus /Crouch/Ambient (A64). Other IsSneaking users retain native answers.
constexpr std::uintptr_t IdleCallerRva=0x22743F;
constexpr std::uintptr_t UpperCallerRva=0x22AE96;
inline bool Selector(std::uintptr_t exe,std::uintptr_t caller) {
    return caller==GameAddress::At(exe,IdleCallerRva)||caller==GameAddress::At(exe,UpperCallerRva);
}
enum class Zone { Native, Half, Deep };
class HeightZones {
    Zone zone=Zone::Native;
public:
    Zone Tick(float height,bool valid,float threshold=.70f,float hysteresis=.10f) {
        if(!valid||!std::isfinite(height)||height<=0||height>3||
           !std::isfinite(threshold)||threshold<.25f||threshold>1.20f||
           !std::isfinite(hysteresis)||hysteresis<0||hysteresis>.30f)return zone=Zone::Native;
        if(zone==Zone::Deep) {if(height>=threshold+hysteresis)zone=Zone::Half;}
        else zone=height<=threshold?Zone::Deep:Zone::Half;
        return zone;
    }
};
inline bool Crouching(std::uint32_t flags) {
    // Exact native IsCrouching(true), 5ED070. Includes the ordinary 800h stance.
    return (flags&0x180800u)!=0;
}
inline bool Query(bool native,bool active,bool crouched,bool gameplay,bool idle,
                  std::uintptr_t exe,std::uintptr_t player,std::uintptr_t actor,
                  std::uintptr_t caller,bool includeForced,Zone zone=Zone::Half) {
    if(active&&crouched&&gameplay&&idle&&includeForced&&player&&actor==player&&Selector(exe,caller)&&zone!=Zone::Native)
        return zone==Zone::Half;
    return native;
}
}
