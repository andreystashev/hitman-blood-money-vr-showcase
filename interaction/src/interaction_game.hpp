#pragma once
#include <cstdint>
#include "../../src/pickup_outline_bridge.hpp"
#include "../../src/vr_inventory_ui.hpp"
#include <cstddef>
#include <vector>
namespace HandContact {struct Hit;struct CaptiveBody;}
namespace ElevatorTransport {struct Carrier;}
#if defined(INTERACTION_GAME_TEST)
#include "../../src/scene_ammo_bridge.hpp"
#endif

#include "../../src/runtime_cost.hpp"

namespace InteractionGame {
constexpr std::size_t MaxCandidates = 64;
// Native Glacier units. Matrix rows are forward/up/right, as in hands_game.
struct Transform { float basis[9]{}; float position[3]{}; bool valid = false; };
struct Geometry {
    Transform bodyWorld{}, headWorld{}, wristWorld[2]{};
    Transform pickupWorld[2]{}; // Fresh controller targets before anatomical reach clamping.
    float pickupDirection[2][3]{};
    Transform heldWorld[2]{}; // Final rendered item roots, including native attachment offsets.
    std::uint32_t heldRef[2]{};
    bool inventorySelecting=false,retainLeftInventoryItem=false;
    bool retainIndependentLeftWeapon=false;
    bool actionBusy=false; // Authored pose/native reload currently owns the arms.
    bool resumeGripTracking=false;
    unsigned knownGrips=0,pressedGrips=0;
    bool utilityOpen=false;
    std::uint32_t utilitySequence=0;
    unsigned utilityKnownGrips=0,utilityPressedGrips=0;
    std::uint32_t calibration=0;
};
struct Item {
    std::uint32_t ref = 0;
    std::uintptr_t object = 0;
    int hands = 0, size = 0; // native ITEMHANDS 1/2, ITEMSIZE 0/1
    bool valid = false, weapon = false, twoHanded = false;
    bool ammo = false;
    bool inventoryOnly = false; // Keys/documents: collect without occupying a hand.
    bool carryToInventory = false; // Physical world grip before native collection.
    bool embedded = false; // Exact recoverable blade attached to an NPC.
    int type = -1;
    unsigned nativeFlags=0;
    float grabEnd[3]{};
    bool extended = false;
    bool gripSockets = false;
    bool pickable = false, stowable = false, inInventory = false;
    unsigned pickupHands = 0; // bit 0 left, bit 1 right
    float pickupReach=0; // metres, filled when the candidate is admitted
    float weaponPickupScore[2]{-1,-1}; // palm contact or pointing from each hand
    float pickupRank=0; // Candidate ordering when the native scene list is full.
    Transform pickupMesh{};
    float pickupCenter[3]{},pickupHalf[3]{};
    Transform world{};
};
struct Context {
    std::uint64_t generation = 0;
    std::uint64_t sceneGeneration = 0; // Actual scene identity; stable through menus/focus changes.
    std::uintptr_t player = 0;
    std::uint32_t playerRef = 0, gameFrame = 0, gameThread = 0;
    bool gameplay = false, busy = true, supported = false;
    std::uint32_t inventoryCancelSerial=0,inventoryCancelHeld[2]{};
    unsigned quickGripHands=0;
    unsigned resumeProtectedHands=0; // Native stow refused. Keep the exact item until regripped.
    std::uint32_t calibration=0;
    Transform bodyWorld{}, headWorld{}, wristWorld[2]{};
    Transform pickupWorld[2]{};
    float pickupDirection[2][3]{};
    Transform heldWorld[2]{};
    std::uint32_t heldRef[2]{};
    Item hand[2]{}, stored[2]{}, holstered[2]{}, candidates[MaxCandidates]{};
    std::size_t candidateCount = 0;
};
// True only while native active handle/wire parts own the prepared visual.
bool UpdateWireVisual(const Context&,bool ready);
enum class Kind { None, Pickup, Drop, Stow, Transfer, Reload, PlaceMine, UseDetonator, UseDose };
struct Command {
    Kind kind = Kind::None;
    std::uint64_t id = 0, generation = 0;
    std::uintptr_t player = 0;
    std::uint32_t ref = 0, expectedHeld[2]{};
    int hand = -1;
    bool throwMotion=true;
    float releaseBasis[9]{};bool releaseBasisValid=false;
    float releaseOffset[3]{}; // World-space retained foregrip offset, game units.
    int storagePocket=-1,holsterSlot=-1;
    bool animateStow=false;
};
using FrameFn = void (*)(const Context&, Command&, void*);
using CommitFn = void (*)(std::uint64_t commandId, bool applied, void*);
enum NativeCostSection:unsigned {NativeSetup,NativeLoadout,NativeNearby,NativeSceneRefresh,NativeMotion,NativeCommand,NativeHookSetup,NativeCostCount};
constexpr const char* NativeCostNames[]{"setup","loadout","nearby","sceneRefresh","motion","command","hookSetup"};
void ReadCostSpikes(NativeCostSection section,RuntimeCost::Spikes& output);
struct Stats {
    bool installed = false, enabled = false;
    unsigned long ticks = 0, rejected = 0, committed = 0, gameThread = 0;
    std::uintptr_t player = 0;
    std::uint64_t generation = 0;
    unsigned long guardedReferences=0;
    std::uint32_t lastGuardedReference=0;
    unsigned long dropAttempts=0,dropAccepted=0,throwApplied=0,throwExpired=0;
    unsigned long renderReleases=0,releaseBodiesSynced=0,releaseBodiesExpired=0;
    unsigned long dartPickupNotifications=0;
    unsigned lastDropFailure=0; // 1 gates, 2 denial, 3 detach, 4 completion, 5 released but native mine registration failed.
    float lastThrowSpeed=0;
    unsigned long knifeStarted=0,knifeRejected=0,knifeUpdates=0,knifeCaught=0;
    unsigned long pairSplitAttempts=0,pairSplitAccepted=0,pairSplitFailed=0;
    unsigned lastPairSplitFailure=0;
    bool discardActionHookReady=false;
    unsigned long blockedDiscardActions[2]{};
    unsigned lastBlockedDiscard[2]{};
    bool nativeDropHookReady[2]{};
    unsigned long blockedNativeDrops[2]{};
    unsigned lastNativeDropCaller[2]{}; // RVA of the direct native discard caller.
    bool performDropHookReady=false;
    unsigned long performDropCalls=0,blockedPerformDrops[2]{},dropTraceEvents=0;
    unsigned long sceneScanSlices=0,sceneScanCompleted=0,sceneScanLastUs=0,sceneScanMaxUs=0,sceneScanLastSteps=0,sceneScanItems=0;
    bool sceneScanActive=false;
    RuntimeCost::Values nativeCost[NativeCostCount]{};
};
// Validates the EXE SHA256, native prefixes and ABI. Owns the script REF guard,
// installed after Reload validates its own prefixes. Owns no player update hook:
// The shared PlayerTick bridge calls Tick after native player Update returns,
// consuming geometry captured by HandsGame after the post-IK skeleton solve.
bool Install(std::uintptr_t exeBase);
void SetEnabled(bool enabled);
void ConfigureThrows(bool enabled,float unitsPerMeter,float minimumSpeed,float maximumSpeed,float gain,float upwardGain=1.05f);
void ConfigureThrowGravity(float scale);
void ConfigureThrowDamage(bool enabled);
void ConfigureNativeImpactThrows(bool enabled);
void ConfigureBladeRecovery(bool enabled);
// Detached magazine geometries share the native per-instance throw integrator.
// Only the established game thread and current scene may enroll an active body.
bool RegisterThrownGeometry(std::uintptr_t player,std::uint32_t ref,std::uintptr_t object);
void ConfigurePickup(float radiusMeters);
void ConfigureInventoryAnimations(bool enabled);
// Game-thread UI mutation gate, including the native queue's pre-dispatch gap.
bool InventoryAnimationPending(std::uintptr_t player);
// Game-thread read-only proximity query. Placement repeats the query before
// detaching, so a missed/invalid surface leaves native ownership untouched.
bool CanPlaceMine(const Context& context,int hand);
// Called by the native UI close hook on the established game thread. Captures
// exact hand/scene receipts; actual ownership changes wait for gameplay resume.
bool QueueInventoryEquip(std::uintptr_t player,std::uint32_t ref,int hand);
bool QueueInventoryToggle(std::uintptr_t player,std::uint32_t ref,int hand);
bool QueueInventoryHands(std::uintptr_t player,const std::uint32_t refs[2],unsigned changedMask);
bool ReadInventoryItem(std::uintptr_t player,std::uint32_t ref,VRInventoryUI::Item& item);
void PrepareBriefingPhone(std::uintptr_t player);
bool BriefingPhoneAllowsUtilities(std::uintptr_t player);
struct QuickInventory {
    struct Entry {VRInventoryUI::Item item{};std::uintptr_t object=0;bool dropsToWorld=false;int loaded=-1,reserve=-1;};
    std::uintptr_t player=0,scene=0;
    std::uint64_t sceneEpoch=0;
    std::uint32_t held[2]{};
    unsigned blockedMask=0;
    std::vector<Entry> entries;
};
bool ReadQuickInventory(std::uintptr_t player,QuickInventory& inventory);
bool QueueQuickInventory(std::uintptr_t player,const QuickInventory& snapshot,const std::uint32_t refs[2],unsigned changedMask,unsigned returnMask=0);
// UI queues an exact world-item receipt; acquisition uses the ordinary frame transaction.
bool QueueMenuPickup(std::uintptr_t player,std::uintptr_t owner,std::uintptr_t event,int hand);
bool ReadMenuPickup(const Context&,Item&,int& hand);
// A native case transfer may attach on a later frame. Grip claims the item
// only once the exact dispatched instance reaches an actual player hand.
void TrackCaseTake(std::uintptr_t player,std::uintptr_t object,bool animated=false);
void TrackCaseTransfer(std::uintptr_t player,std::uintptr_t box,std::uintptr_t rifle,bool pack);
void InventoryPreview(std::uintptr_t player,bool restore);
void CancelInventory(std::uintptr_t player);
// Read-only synchronous visual segment query on the established game thread.
// Physical grip targets remain unmodified; skips the player's equipped items.
bool ConstrainVisual(std::uintptr_t player,const float shoulder[3],float wrist[3],const float direction[3],float reach,float units,std::uint32_t ignoredRef=0);
// Valid native collision query; hit is separate from query availability.
bool SweepPDA(const Context& context,const float start[3],const float end[3],bool& hit,float& fraction,float normal[3]);
// Controller-motion contact; no shoulder rays. The caller keeps a supporting
// wrist rigidly attached when the owning firearm receives a correction.
bool TraceHandContact(std::uintptr_t player,const float start[3],const float end[3],HandContact::Hit& hit,std::uint32_t ignoredRef=0);
bool ConstrainHandContact(std::uintptr_t player,int hand,float wrist[3],float rotation[9],float forward[3],float up[3],float reach,float units,std::uint32_t now,float* pitchDegrees=nullptr,const float* shoulder=nullptr,std::uint32_t pairedRef=0,const HandContact::CaptiveBody* body=nullptr);
// Never call from a worker or a skeletal/render callback. Reentrant calls,
// second threads and repeated updates in the same gameFrame cannot mutate items.
// A supplied Geometry must describe this player's freshly solved skeleton.
void Tick(std::uintptr_t player, FrameFn frame, CommitFn commit, void* user,
          const Geometry* geometry = nullptr);
// Game-thread result of this Tick's successful command, read synchronously
// from CommitFn. A split pickup may equip a different ref than its aggregate.
bool CollectSceneAmmo(std::uintptr_t player,std::uint32_t ref,int holsterSlot=-1);
void ForgetScenePickup(std::uintptr_t player,std::uint32_t ref);
bool GripOnlyWorldPickup(std::uintptr_t object);
bool ReadCommittedHands(std::uint64_t commandId, Item (&hands)[2]);
struct DisplayItem {int type=-1,ammo=-1,reserve=-1;wchar_t name[64]{};};
// Read only, synchronous game-thread query for an exact currently held REF.
bool ReadDisplayItem(const Context&,unsigned hand,DisplayItem&);
bool ReadItemName(const Context&,std::uint32_t ref,wchar_t (&name)[64]);
bool ReadHolsterName(const Context&,unsigned side,wchar_t (&name)[64]);
bool ReadPlayerCarrier(std::uintptr_t player,ElevatorTransport::Carrier& carrier);
Stats Snapshot();
bool ReadOutline(std::uint32_t ref,PickupOutlineBridge::Item& output);
#if defined(INTERACTION_GAME_TEST)
void SetSceneAmmoOfferForTests(SceneAmmoBridge::Offer offer);
void ResetForTests();
void ObserveThrownHitsForTests();
void ApplyThrowGravityForTests(std::uintptr_t particleSystem,float elapsed);
bool SuppressNativeLeftDropForTests(std::uintptr_t player);
bool SuppressNativeLeftActionForTests(std::uintptr_t player,int action,std::uint32_t ref);
#if defined(INTERACTION_DROP_GUARD_TEST)
bool InstallNativeDiscardHooksForTests();
bool InstallCarriedWeaponSightForTests();
#endif
#endif
} // namespace InteractionGame
