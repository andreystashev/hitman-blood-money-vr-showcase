#pragma once
#include "profile.hpp"
#include "steam_address_map.hpp"
#include "retail10_address_map.hpp"
#include "eidos12_address_map.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace GameAddress {
namespace Detail {
// Each DLL owns its selection. Set it during startup, before enabling hooks.
// Legacy is the default so synthetic native-adapter fixtures retain their
// existing in-process image addresses without a production bypass switch.
inline std::atomic<GameProfile::Kind> kind{GameProfile::Kind::Legacy};
inline std::atomic<std::uintptr_t> imageBase{0};
}
inline void Select(GameProfile::Kind kind,std::uintptr_t imageBase) {
    Detail::imageBase.store(imageBase,std::memory_order_relaxed);
    Detail::kind.store(kind,std::memory_order_release);
}
inline GameProfile::Kind SelectedKind() { return Detail::kind.load(std::memory_order_acquire); }
inline std::uintptr_t SelectedBase() { return Detail::imageBase.load(std::memory_order_acquire); }
inline bool IsSteam() { return SelectedKind()==GameProfile::Kind::SteamPacked; }
inline bool IsRetail10() { return SelectedKind()==GameProfile::Kind::Retail10; }
inline bool IsEidos12() { return SelectedKind()==GameProfile::Kind::Eidos12; }
inline bool IsRemapped() { return IsSteam()||IsRetail10()||IsEidos12(); }

namespace Detail {
template<class Points,class Intervals,class Target>
std::uintptr_t Lookup(std::uint32_t rva,const Points& points,const Intervals& intervals,Target target) {
    std::size_t first=0,last=sizeof(points)/sizeof(points[0]);
    while(first<last){
        const auto middle=first+(last-first)/2;
        const auto& point=points[middle];
        if(point.legacyRva<rva)first=middle+1;
        else if(point.legacyRva>rva)last=middle;
        else return target(point);
    }
    first=0;last=sizeof(intervals)/sizeof(intervals[0]);
    while(first<last){
        const auto middle=first+(last-first)/2;
        if(intervals[middle].begin<=rva)first=middle+1;
        else last=middle;
    }
    if(!first)return 0;
    const auto& interval=intervals[first-1];
    if(rva>=interval.end)return 0;
    const auto translated=std::int64_t(rva)+interval.delta;
    return translated>0&&translated<=UINT32_MAX?static_cast<std::uintptr_t>(translated):0;
}
}

// The argument is always a legacy RVA. Live absolute addresses and object
// member offsets must never be passed here for automatic reinterpretation.
inline std::uintptr_t Translate(GameProfile::Kind kind,std::uintptr_t legacyRva) {
    if(kind==GameProfile::Kind::Legacy)return legacyRva;
    if(legacyRva>UINT32_MAX)return 0;
    const auto rva=static_cast<std::uint32_t>(legacyRva);
    if(kind==GameProfile::Kind::SteamPacked)
        return Detail::Lookup(rva,SteamAddressMap::Points,SteamAddressMap::Intervals,
            [](const auto& point){return point.steamRva;});
    if(kind==GameProfile::Kind::Retail10)
        return Detail::Lookup(rva,Retail10AddressMap::Points,Retail10AddressMap::Intervals,
            [](const auto& point){return point.targetRva;});
    if(kind==GameProfile::Kind::Eidos12)
        return Detail::Lookup(rva,Eidos12AddressMap::Points,Eidos12AddressMap::Intervals,
            [](const auto& point){return point.targetRva;});
    return 0;
}

inline std::uintptr_t At(std::uintptr_t base,std::uintptr_t legacyRva) {
    auto rva=legacyRva;
    if(IsRemapped()&&base==SelectedBase()){
        rva=Translate(SelectedKind(),legacyRva);
        if(!rva)return 0;
    }
    const auto address=base+rva;
    return address>=base?address:0;
}

// Verify the caller's required native addresses before installing hooks.
// Returning the first missing legacy RVA makes refusal actionable without
// guessing an address in an unmatched gap.
inline bool ReadyInventory(GameProfile::Kind kind,const std::uintptr_t* legacyRvas,
                           std::size_t count,std::uintptr_t* firstMissing=nullptr) {
    if(firstMissing)*firstMissing=0;
    if((count&&!legacyRvas)||(kind!=GameProfile::Kind::Legacy&&kind!=GameProfile::Kind::SteamPacked&&kind!=GameProfile::Kind::Retail10&&kind!=GameProfile::Kind::Eidos12))return false;
    if(kind==GameProfile::Kind::Legacy)return true;
    for(std::size_t i=0;i<count;++i)if(!Translate(kind,legacyRvas[i])){
        if(firstMissing)*firstMissing=legacyRvas[i];
        return false;
    }
    return true;
}
inline bool ReadyInventory(const std::uintptr_t* legacyRvas,std::size_t count,
                           std::uintptr_t* firstMissing=nullptr) {
    return ReadyInventory(SelectedKind(),legacyRvas,count,firstMissing);
}
} // namespace GameAddress
