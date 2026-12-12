#pragma once
#include <cstdint>
#include "reload_logic.hpp"
#include "../../src/player_tick.hpp"
#include "../../src/interaction_bridge.hpp"

namespace ReloadGame {
// Original Glacier units and forward/up/right matrix rows. The module never
// applies HMD rotation or converts these world transforms to tracking space.
struct Transform { float basis[9]{}; float position[3]{}; bool valid = false; };
enum class Availability {
    NoPlayer, Disabled, NotFocused, GamePaused, Menu, Cutscene, Ragdoll,
    InvalidRuntime, NoRightWeapon, DualWeapons, InvalidWeapon,
    UnsupportedWeapon, UnsupportedAmmo, InvalidAmmo, Busy, Ready
};
const char* AvailabilityName(Availability availability);
struct Context {
    std::uint64_t generation = 0, weaponId = 0;
    std::uintptr_t player = 0, weapon = 0;
    std::uint32_t weaponRef = 0, gameFrame = 0, gameThread = 0;
    int count = 0, reserve = 0, capacity = 0, observedShots = 0;
    int weaponType = -1;
    int weaponHand = 1;
    int operation = 0;
    Availability availability = Availability::NoPlayer;
    bool chamber = false, gameplay = false, supported = false, busy = false;
    bool detachableUpgrade=false;
    bool dualMagazineEject=false,holdingShield=false;
    Transform weaponWorld{}, clipWorld{}, slideWorld{}, bodyWorld{}, headWorld{}, wristWorld[2]{};
    std::uintptr_t weaponGeometry=0;
    std::uintptr_t magazineDonor=0,magazineDonorGeometry=0;
    std::uint32_t magazineDonorRef=0;
    Transform weaponLocal{};
    float barrelLocal[3]{};bool barrelValid=false;
};
// Return true to own/suppress native Reload and Chamber for this one weapon.
// The command is synchronously verified and applied before CommitFn is called.
// Both callbacks run exclusively on the game's native player update thread.
using FrameFn = bool (*)(const Context&, ReloadLogic::AmmoCommand&, void*);
using CommitFn = void (*)(std::uint64_t commandId, bool applied, void*);
using KnownMagazineFn = bool (*)(std::uintptr_t player,std::uintptr_t weapon,std::uint32_t ref);
using RecycleFn = void (*)(std::uintptr_t player);
struct Stats {
    bool installed = false, managed = false;
    unsigned long frames = 0, playerFrames = 0, rejected = 0, committed = 0;
    unsigned long blockedReload = 0, blockedChamber = 0, shots = 0;
    std::uintptr_t player = 0, weapon = 0;
    std::uint64_t generation = 0;
    unsigned long gameThread = 0;
};
// MinHook must already be initialized. Install independently checks the
// supported EXE SHA256 and all used native function prefixes before mutation.
bool Install(std::uintptr_t exeBase, FrameFn frame, CommitFn commit, void* user,
             KnownMagazineFn knownMagazine=nullptr,RecycleFn recycle=nullptr);
// Accept returned physical rounds for their original ammo template on the game thread.
bool ReturnCartridges(std::uintptr_t player,std::uint32_t ammoTemplate,int rounds);
// Disabling releases interception immediately; no worker-thread game calls.
void SetEnabled(bool enabled);
void SetAutoReload(bool enabled);
// Optional worker-side notice before the filtered A gesture injects native R.
// One matching held-item reload may pass the empty-magazine guard; physical
// reload ownership stays authoritative. No native action runs on this caller.
bool AuthorizeManualReload(std::uint32_t version,std::uintptr_t player,std::uint32_t weaponRef);
void SetTestMagazineSupply(bool enabled);
// Legacy selector retained for component compatibility; button reload never
// suppresses actor animations. Only physical reload owns native Reload.
void SetButtonReload(bool enabled,InteractionBridge::ReadState tracking);
bool RequestNativeReload(const Context& context);
bool RequestDualReload(std::uintptr_t player,std::uint32_t ref,unsigned hand);
bool RegisterHandsTick(std::uint32_t version, PlayerTick::Callback callback);
// Called by FrameFn (or CommitFn), on the native game thread only. Uses the
// verified model HideBone(index,bool) API for the Silverballer's clip bone.
bool SetMagazinePresent(bool present);
Stats Snapshot();
} // namespace ReloadGame
