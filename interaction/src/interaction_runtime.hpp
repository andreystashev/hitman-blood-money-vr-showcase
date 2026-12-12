#pragma once
#include "../../src/vr_context_ui.hpp"
#include "../../src/scene_ammo_bridge.hpp"
#include "../../src/pickup_outline_bridge.hpp"
#include "../../src/vr_options.hpp"
#include <windows.h>
#include <cstdint>
#include "../../src/runtime_cost.hpp"
#include "../../src/stereo_pose.hpp"
#include "../../hands/src/hands_game.hpp"
#include "../../hands/src/hands_aim.hpp"
#include "../../hands/src/hands_tracking.hpp"
#include "../../src/interaction_bridge.hpp"
#include "../../src/physical_hand_bridge.hpp"

namespace InteractionRuntime {
enum CostSection:unsigned {GameplayCost,NativeAdapterCost,ProduceCost,LootCost,BodyTickCost,BodyPreviewCost,ActionsCost,TargetsCost,ContactCost,TickIntervalCost,CostSections};
constexpr const char* CostNames[]{"gameplay","nativeAdapter","produce","loot","bodyTick","bodyPreview","actions","targets","handContact","tickInterval"};
#ifdef INTERACTION_RUNTIME_TEST
using MechanismReaderForTests=std::uint32_t(__cdecl*)(std::uint32_t);
void SetReloadReadersForTests(InteractionBridge::ReadState,MechanismReaderForTests);
using ManualReloadAuthorizeForTests=BOOL(__cdecl*)(std::uint32_t,std::uintptr_t,std::uint32_t);
void SetManualReloadAuthorizeForTests(ManualReloadAuthorizeForTests);
using DualReloadRequestForTests=BOOL(__cdecl*)(std::uint32_t,std::uint32_t,unsigned);
void SetDualReloadRequestForTests(DualReloadRequestForTests);
#endif
bool QueuePDA(std::uintptr_t player,int hand);
bool ReadContextUI(VRContextUI::Frame*);
bool ReadPlayerView(VROptions::PlayerView* output);
// Native reload suspends the ordinary eye/IK view, but walking still needs
// the body yaw already consumed before the animation. No render-view lease.
bool ReadMovementYaw(std::uintptr_t player,std::uint32_t reference,float* yaw);
// Worker-side native-view observation. Authored cameras can suspend the
// entire skeletal callback; retain the last room heading before it resumes.
bool SuspendCameraReference(std::uintptr_t player);
// Worker queues a yaw-only calibration migration. Consumed on the gameplay
// thread for this player/scene/reference; ordinary F7 recenter still resets.
bool PreserveRoomScaleHeading(std::uintptr_t player,std::uint32_t previousCalibration,
                              std::uint32_t calibration,std::uint32_t reference);
bool BodyGrabActive(std::uintptr_t player);
bool ReadDraggedBodies(std::uintptr_t player,std::uint32_t* refs,std::uintptr_t* objects=nullptr);
struct ReferenceDiagnostics {unsigned actionRebases=0,clothesRequests=0,clothesSelected=0,clothesDispatched=0;bool actionPending=false;};
ReferenceDiagnostics CameraReferenceDiagnostics();
bool ReadPhysicalHands(PhysicalHandBridge::State* output);
bool ReadTrackingForHand(std::uintptr_t player,unsigned hand,Hands::TrackingFrame* output);
bool Install(std::uintptr_t exeBase,const wchar_t* iniPath,float unitsPerMeter);
bool Enabled();
bool RightGunSupported();
// Fresh exact foregrip relation; -1 for independent hands or suspended input.
int ReadSupportOwner(std::uintptr_t player,unsigned long now);
// Raw controller input stays separate from the input helper's filtered sample.
enum class UtilityScreen { Gameplay, Other, Active };
void Observe(const Hands::TrackingFrame&,bool enabled,bool focused,bool calibrated,
             std::uint32_t calibrationGeneration,const Hands::Pose* neutralHead=nullptr,
             bool controlsArmed=false,bool roomMoveApplied=false,bool turnArmed=false,
             bool physicalCrouch=false,bool inventorySelecting=false,bool positionalTracking=true,
             UtilityScreen utilityScreen=UtilityScreen::Gameplay);
// Copies solved geometry only. No game events or item operations in this hook.
void AfterPose(const HandsGame::Context&,void*);
bool ApplyReloadDock(const HandsGame::Context&,HandsMath::Transform targets[2],const bool active[2],unsigned long now);
// Shared player-update hook, after the native update has returned.
void __cdecl GameplayTick(std::uintptr_t player);
// Worker-thread handshake with the owner of the one player-update hook.
bool ConnectPlayerTick();
void AdjustTargets(const HandsGame::Context&,HandsMath::Transform targets[2],
                   const bool active[2],HandsAim::Ray rays[2],const float aimUp[2][3],unsigned long now,
                   const float* trackingHead=nullptr,const float* trackingBasis=nullptr,const float* trackingHeadRotation=nullptr,
                   StereoPose::Frame stereo={},unsigned* bodyContactMask=nullptr);
void FilterInput(Hands::TrackingFrame&,bool menu,unsigned long now,bool nativeContext=false);
unsigned FireMask(unsigned long now,unsigned* dryMask=nullptr);
unsigned FirearmMask(unsigned long now);
bool NativeThrowActive(unsigned long now);
// Retain the contact point when a supporting hand becomes the item's owner.
bool ReadAttachmentOffset(std::uintptr_t player,int hand,std::uint32_t ref,float localOffset[3],void*);
bool ReadOwnership(InteractionBridge::State*);
struct Stats {
    RuntimeCost::Values cost[CostSections]{};
    bool installed=false,enabled=false,playerTickConnected=false;
    bool snapTurnEnabled=false;float snapTurnDegrees=45,snapTurnLastDegrees=0;
    std::uint32_t snapTurns=0;
    bool bodyGrabInstalled=false,bodyGrabEnabled=false;
    unsigned bodyOwnedMask=0,pdaOwnedMask=0;
    unsigned pdaLocation=0,pdaQueries=0,pdaHits=0,pdaFloorHits=0,pdaQueryFailures=0,pdaRecoveries=0;
    float pdaPosition[3]{};
    std::uint32_t bodyGrabs=0,bodyReleases=0,bodyRejected=0;
    std::uint32_t bodyWakeAttempts=0,bodyWakeFailures=0,bodyNoCandidate=0;
    std::uint32_t bodyReleaseReason=0,bodyPoseHolds=0,bodyLeadLimited=0;
    std::uint32_t bodyReleaseReasons[16]{};
    std::uint32_t bodyPinFailures[4]{},bodySolverRefreshes=0,bodyDisposals=0,bodyDisposalRejected=0;
    bool bodyDisposalAvailable=false;
    std::uint32_t bodyPhysicsRecoveries=0,bodyLeaseCleanups=0;
    unsigned long ticks=0,accepted=0,rejected=0,supportTicks=0;
    float foregripErrorCm=-1;
    std::uint32_t held[2]{},owner[2]{};
    bool gameplay=false,supported=false,busy=true,trackingFresh=false,paused=true;
    bool pocketHeadingMapped=false;
    unsigned pocketHeadingSource=0,pocketHeadingTurns=0;
    float pocketTrackingYaw=0;
    unsigned candidateCount=0;
    bool handFresh[2]{},armed[2]{},gripDown[2]{},grabAllowed[2]{},nativeHandValid[2]{};
    float nearestMeters[2]{-1,-1};
    unsigned long guardedReferences=0;
    std::uint32_t lastGuardedReference=0;
    int heldType[2]{-1,-1};unsigned nativeFlags[2]{};
    unsigned long dropAttempts=0,dropAccepted=0,throwApplied=0,throwExpired=0;
    unsigned long renderReleases=0,releaseBodiesSynced=0,releaseBodiesExpired=0;
    unsigned long dartPickupNotifications=0;
    unsigned long knifeStarted=0,knifeRejected=0,knifeUpdates=0,knifeCaught=0;
    unsigned lastDropFailure=0;float lastThrowSpeed=0;
    unsigned long pairSplitAttempts=0,pairSplitAccepted=0,pairSplitFailed=0;
    unsigned lastPairSplitFailure=0;
    bool discardActionHookReady=false;
    unsigned long blockedDiscardActions[2]{};
    unsigned lastBlockedDiscard[2]{};
    bool nativeDropHookReady[2]{};
    unsigned long blockedNativeDrops[2]{};
    unsigned lastNativeDropCaller[2]{};
    bool performDropHookReady=false;
    unsigned long performDropCalls=0,blockedPerformDrops[2]{},dropTraceEvents=0;
};
RuntimeCost::Counter& HandContactCost();
void ReadCostSpikes(CostSection section,RuntimeCost::Spikes& output);
Stats Snapshot();
bool ReadSceneAmmo(SceneAmmoBridge::Frame* output);
bool SceneItemStow(std::uintptr_t player,unsigned hand);
int SceneItemStowSlot(std::uintptr_t player,unsigned hand);
bool ReadPickupOutline(PickupOutlineBridge::Frame* output);
}
