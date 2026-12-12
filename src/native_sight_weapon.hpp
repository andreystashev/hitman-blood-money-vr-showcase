#pragma once
#include <atomic>
#include <cstdint>

namespace NativeSightWeapon {
// HandsScope may already own the native right-firearm accessor. Both its
// hook and the standalone accessor serve only the active observer's query.
inline std::atomic<bool> scopeGetterInstalled{false};
struct Query {std::uintptr_t player=0,caller=0,weapon=0;};
inline thread_local Query query;

inline std::uintptr_t Take(std::uintptr_t player,std::uintptr_t caller){
    if(!query.weapon||query.player!=player||query.caller!=caller)return 0;
    const auto weapon=query.weapon;
    query.weapon=0;
    return weapon;
}
}
