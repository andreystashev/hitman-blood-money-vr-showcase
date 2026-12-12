#pragma once
#include <cstdint>
#include "../../src/native_context_actions.hpp"
namespace BodyDisposal {
constexpr unsigned LidAction=0x10000; // Native context command, not a ZAction type.
constexpr unsigned CrouchedDoorOpenAction=0x10001; // Companion to a native keyhole command.
using ReleaseFn=bool (*)(std::uint32_t);
bool SetMenuPreview(bool);
bool SetExplicitUse(bool);
bool Initialize(std::uintptr_t base);
void Configure(bool enabled,std::uintptr_t player);
// Keep automatic traversal disabled while VR owns interaction. Actual X
// starts run synchronously through UseNearby on the verified player thread.
void ObserveUse(bool enabled,bool down,std::uint32_t tick);
struct Target {std::uint32_t ref=0;float position[3]{};bool close=false;float height=.9f;unsigned action=0,nativeAction=0;float score=1e30f;std::uintptr_t event=0;};
bool DestinationHint(std::uintptr_t player,std::uint32_t bodyRef,Target&,NativeContextActions::Entry* entry=nullptr);
// Caption and availability belong to the game's current command. Preview
// only chooses a visible point on that geometry; X/Y retain native dispatch.
bool ContextHint(std::uintptr_t player,const float point[3],float radius,Target&,NativeContextActions::Entry&);
bool Caption(std::uintptr_t player,const Target&,NativeContextActions::Entry&);
// Only an unlocked ordinary closed door whose live native command is Keyhole.
// No stance changes, lock bypasses or alternate-target lookup.
bool CrouchedDoorOpen(std::uintptr_t player,std::uintptr_t owner,std::uintptr_t event,Target&);
bool ClothesAvailable(std::uintptr_t player,std::uint32_t bodyRef);
bool Nearby(std::uintptr_t player,const float hand[3],Target&,float radius=65.f,unsigned onlyType=0,const float* direction=nullptr);
bool UseNearby(std::uintptr_t player,std::uint32_t playerRef,const float hand[3],float radius=65.f,unsigned onlyType=0,const float* direction=nullptr);
bool UseTarget(std::uintptr_t player,std::uint32_t playerRef,const Target&);
bool ExecuteEventFallback(std::uintptr_t player,std::uintptr_t owner,std::uintptr_t event,unsigned command);
bool TargetAvailable(std::uintptr_t player,std::uint32_t playerRef,const Target&);
bool StorageAvailable(std::uintptr_t player,std::uintptr_t event,unsigned hand);
bool StoreWeapon(std::uintptr_t player,std::uintptr_t event,unsigned hand);
bool Available(std::uintptr_t player,std::uint32_t bodyRef);
bool MenuAction(std::uintptr_t player,std::uint32_t bodyRef,NativeContextActions::Entry&);
bool Execute(std::uintptr_t player,std::uint32_t bodyRef,ReleaseFn release);
struct CrimeStats {bool installed=false;std::uint32_t calls=0,signals=0,bodyRef=0,nativeMatches=0;};
CrimeStats CrimeSnapshot();
// Cumulative discovery work. Availability and commit checks are never cached.
struct DiscoveryStats {std::uint32_t nearbyCalls=0,owners=0,eventLists=0,events=0,nativeLookups=0,fallbacks=0,usabilityChecks=0;
    std::uint32_t generatedLists=0,generatedEvents=0,generatedFailures=0;};
DiscoveryStats DiscoverySnapshot();
}
