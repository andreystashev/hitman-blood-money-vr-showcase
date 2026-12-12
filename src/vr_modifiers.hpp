#pragma once
#include <cstdint>

namespace VRModifiers {
// Indices in the launcher settings catalogue shared by the native menu.
enum Index : unsigned {
    AutoReload, RecoverThrownBlades, NativeMeleeFinishers, InventoryEquipAnimations,
    PhysicalCrouch, SprintToggle, WristControlHints, ContextActionHints, ContextHints,
    PickupOutline, PhysicalPunches, PhysicalMelee, PhysicalGunButt, ThrownItemHits,
    SnapTurn, ImmersiveReload, NativeCrosshair, HostageGrab, Count
};
constexpr bool Editable(unsigned index){return index<Count&&index!=AutoReload&&index!=WristControlHints;}
constexpr std::uint32_t Ready=1u<<31;
constexpr bool Enabled(std::uint32_t mask,Index option,bool fallback){
    return mask&Ready?(mask&(1u<<option))!=0:fallback;
}
}
