#pragma once
#include <cstdint>

// Game-thread-only creation of ordinary Silverballer instances. Native dual
// proxies remain in the engine's template cache; these instances never enter it.
namespace IndependentWeapon {
struct Snapshot {
    std::uint32_t sourceRef=0,templateRef=0;
    std::uintptr_t sourceObject=0,templateObject=0;
    int count=0;
    bool chamber=false;
};
struct Instance {std::uint32_t ref=0;std::uintptr_t object=0;};
bool Initialize(std::uintptr_t exeBase);
bool Capture(std::uint32_t sourceRef,Snapshot& output);
// For aggregate pickup conversion, caller supplies an independently verified
// type2 template, then fills count/chamber from its native ammo transaction.
bool CaptureTemplate(std::uintptr_t templateObject,Snapshot& output);
// Creates a hidden, unowned ordinary item with the current native upgrades and
// captured ammo. Caller owns the inventory/aggregate transaction and rollback.
bool Create(const Snapshot& snapshot,Instance& output);
// Only for a fresh instance returned by Create; refuses an owned/recycled item.
bool Destroy(Instance& instance);
}
