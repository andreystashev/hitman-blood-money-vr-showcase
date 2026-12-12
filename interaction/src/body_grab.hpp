#pragma once
#include <cstdint>
#include "../../src/stereo_pose.hpp"

// Game-thread-only adapter. Uses the native ragdoll pin API, without entering
// Hitman's drag action or changing the player/camera animation state.
namespace BodyGrab {
struct Hand {
    bool valid=false,down=false,available=false;
    float position[3]{}; // Physical palm centre, in Glacier world units.
    float aim[3]{};
};
struct Frame {
    std::uintptr_t player=0;
    std::uint32_t generation=0,calibration=0,tick=0;
    bool enabled=false,gameplay=false,focused=false;
    bool hidePressed=false;
    bool disableNativeDrag=true;
    float unitsPerMeter=100, radiusMeters=.60f;
    Hand hands[2]{};
};
struct Stats {
    std::uint32_t grabs=0,releases=0,rejected=0,updates=0,ownedMask=0;
    std::uint32_t actorRefs[2]{};
    std::uint32_t wakeAttempts=0,wakeFailures=0,noCandidate=0;
    std::uint32_t lastReleaseReason=0,poseHolds=0,leadLimited=0;
    std::uint32_t releaseReasons[16]{};
    std::uint32_t pinFailures[4]{},solverRefreshes=0,disposals=0,disposalRejected=0;
    bool disposalAvailable=false;
    std::uint32_t physicsRecoveries=0,leaseCleanups=0;
    std::uint32_t acquisitionActors=0,previewActors=0,physicsInspections=0,previewReuses=0;
    std::uintptr_t actorObjects[2]{};
};
// Caller has already checked the supported EXE hash. Verifies native entries.
bool Initialize(std::uintptr_t exeBase);
// Call every player tick, including gated frames, so held pins are released.
// available must remain true while holding a body; clear it on a competing
// weapon/support/native action. Both hands require grip-up before first grab.
void Tick(const Frame& frame);
std::uint32_t OwnedMask();
struct Hint {std::uint32_t ref=0;float position[3]{};bool clothes=false;};
// Same reach/eligibility as grip acquisition; never wakes or pins a body.
// Discovery is bounded and shared by both hands; a hint is not acquisition.
bool Preview(const Frame&,Hint&);
// Game-thread activity adapter: only an exact, fresh, still-owned constraint.
bool IsBodyHeld(std::uintptr_t player,std::uint32_t ref,std::uint32_t now);
// Exact current solver endpoint, never the requested pin destination. Used
// only for the visible palm; the physical controller still drives Tick.
// Does not wake/re-pin bodies and leaves output unchanged on failure.
bool GripPoint(std::uintptr_t player,unsigned hand,std::uint32_t now,float point[3]);
// Use the exact endpoint of the rendered corpse. Reuse it only across two
// draws of the same simulation; sequential eyes each render their own corpse.
bool RenderGripPoint(std::uintptr_t player,unsigned hand,std::uint32_t now,
                     StereoPose::Frame stereo,float point[3]);
Stats Snapshot();
bool Dispose(std::uintptr_t player,std::uint32_t ref);
}
