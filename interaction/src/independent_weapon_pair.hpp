#pragma once
#include <cstdint>

namespace IndependentWeaponPair {
enum class Result { NoPair, Accepted, Failed, RecoveryFailed };
// After failed recovery, only a real observed attachment change permits a
// retry. A failed hand read must not be mistaken for two empty hands.
struct RecoveryGate {
    bool blocked=false,observed=false;
    std::uint32_t held[2]{};
    void Block(){blocked=true;observed=false;}
    bool Observe(const std::uint32_t refs[2]){
        if(!blocked)return true;
        if(!observed){held[0]=refs[0];held[1]=refs[1];observed=true;return false;}
        if(held[0]!=refs[0]||held[1]!=refs[1]){blocked=false;return true;}
        return false;
    }
};
bool Initialize(std::uintptr_t exeBase);
// Game thread, idle gameplay only. refs are left/right actual native hand refs;
// Accepted replaces cached native proxies with independent inventory weapons.
// The caller must reread hands after failure and throttle transient retries.
// RecoveryFailed means native cleanup refused or scene identity changed; do not
// keep allocating copies for that unchanged scene/hand state.
Result Normalize(std::uintptr_t player,std::uint32_t playerRef,
                 std::uintptr_t inventory,std::uintptr_t sceneRoot,std::uint32_t refs[2]);
// Prepare an undrawn loadout through vanilla's magazine/reserve allocator,
// split its proxies, and leave both ordinary instances hidden in inventory.
Result NormalizeStored(std::uintptr_t player,std::uint32_t playerRef,
                       std::uintptr_t inventory,std::uintptr_t sceneRoot,std::uint32_t aggregateRef);
}
