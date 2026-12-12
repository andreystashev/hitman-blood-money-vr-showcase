#pragma once
#include <cstdint>
#include "../../src/camera_aim.hpp"
namespace HandsNativeLaser {struct Frame;}

namespace HandsAim {
// World-space rays use the exact absolute controller aim mapping used for the
// visual weapon grip. The backend replaces the origin with the current muzzle.
struct Ray { float origin[3]; float direction[3]; bool active; };
struct Stats {
    bool installed;
    unsigned long targets, rays, shots, rejected;
    unsigned long handShots[2];
    unsigned long triggerStarts[2]{},triggerEnds[2]{};
    // Last controller trigger attempt, retained after holstering for diagnosis.
    int triggerType[2]{-1,-1},triggerCount[2]{-1,-1},triggerState[2]{-1,-1};
    int triggerChamber[2]{-1,-1},triggerReason[2]{};
    unsigned fireMask=0;
    unsigned long scopeAimRefreshes[2]{};
};
// Caller initializes MinHook and verifies the supported executable hash first.
// Rechecks all native signatures before changing any code.
bool Install(uintptr_t exeBase);
// Atomically replace both hands. An inactive/expired hand blocks its VR shots.
// Clear only when controller aiming is explicitly disabled.
void Publish(uintptr_t player, const Ray rays[2], bool enabled,
             unsigned long capturedTick,unsigned fireMask=3,unsigned firearmMask=3,unsigned shotgunMask=0);
void Clear();
// Input worker may publish the already validated per-hand permission before
// injecting native LMB. This changes no native state and does not refresh the
// player/ray/tracking snapshot; native hooks still recheck all freshness gates.
void PublishTriggerMask(unsigned fireMask);
// Native scope can suspend arm animation. Refresh only the owned optic hand
// from fresh tracked optics; never grant trigger permission or age other rays.
bool PublishScopeAim(uintptr_t player,uintptr_t weapon,unsigned hand,const Ray& ray,unsigned long capturedTick);
// Filter an already authorized trigger mask during native paired holds.
unsigned SuppressEmptyShieldTrigger(uintptr_t player,unsigned fireMask);
// Game/animation thread only. Starts/stops either firearm using the normal
// native burst/ammunition path. The input adapter must also pass the safely
// gated right trigger as sustained LMB, so the native player update does not
// end its automatic burst on the next tick. Already firing native weapons are
// adopted without another SetState call; never restart a held trigger each
// tick, which would turn semiauto into automatic.
void UpdateTriggers(unsigned fireMask,unsigned dryMask=0,unsigned releasedMask=0);
bool Ready(unsigned hand);
// Live optic proves this exact native hand is still aiming despite suspended IK.
bool ScopedReady(uintptr_t player,unsigned hand);
// Game thread: the exact muzzle and direction used by the controller shot.
bool ReadScopeRay(uintptr_t player,uintptr_t weapon,Ray& output);
// Read on the native render thread, after model/attachment updates. Resolves
// current ownership and muzzle positions; stale/scope/menu states yield no rays.
bool ReadNativeLaserFrame(HandsNativeLaser::Frame&);
BOOL __cdecl ReadReticles(CameraAim::Targets* output);
struct GripStats { int barrelAxis[2]; unsigned long resolved[2],rejected[2]; };
GripStats SnapshotGrip();
Stats Snapshot();
// Read native firearm ownership/animation flags without attachment geometry.
bool ReadReloadAnimation(uintptr_t player,bool& active);
struct ForegripModel {
    enum class Kind { None,Frame,Handguard,Vertical } kind=Kind::None;
    // Game units, relative to the native trigger attacher, in weapon right/up/forward axes.
    float center[3]{},halfSize[3]{};
};
// Must be called on the game's animation thread. This derives the muzzle's
// local forward/up from native attachment and projectile-align transforms;
// it never reads a previously overridden wrist pose.
bool WeaponGrip(uintptr_t player, unsigned hand, float forward[3],
                float up[3], uintptr_t* weapon = nullptr,
                unsigned* attachmentBoneId = nullptr,float* modelBasis=nullptr,float* modelGrip=nullptr,
                std::uint32_t* variant=nullptr,float* reach=nullptr,ForegripModel* foregrip=nullptr,
                float* triggerGripOffset=nullptr,int* weaponType=nullptr);
#if defined(HANDS_AIM_TEST)
void SetCasingGuardForTests(BOOL (__cdecl*)(std::uint32_t,std::uint32_t));
#endif
} // namespace HandsAim
