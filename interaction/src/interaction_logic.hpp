#pragma once
#include "../../src/pocket_zones.hpp"

#include <cstddef>
#include <cstdint>

// Pure gesture/ownership logic. Positions and distances are metres in one
// game-world frame. No engine pointers, native calls, Win32 or VR session owner.
namespace InteractionLogic {

constexpr int Left = 0, Right = 1;
constexpr std::size_t MaxCandidates = 64;
struct Vec3 { float x=0, y=0, z=0; };
struct Pose {
    Vec3 position{};
    Vec3 forward{0,0,1};
    Vec3 up{0,1,0};
};
struct Item {
    std::uint32_t ref=0;
    Vec3 position{};
    bool pickable=false, stowable=false, twoHanded=false;
    bool consumable=false; // Native ammo/key/document pickup enters inventory, never an equipped hand.
    bool ammunition=false;
    bool embedded=false;
    std::uint32_t pickableHandsMask=3; // bit 0: left, bit 1: right
    Vec3 grabEnd{}; // Barrel/stock extent in the same world frame.
    bool extended=false;
    bool gripSockets=false; // Only the two endpoints, never the intervening receiver/barrel.
    float gripRadius=0.12f,otherGripRadius=0;
    float pickupRadius=0; // Stored items use their small holster zone, not floor reach.
    bool weaponPickup=false;
    float weaponPickupScore[2]{-1,-1};
    bool stored=false;
    bool weapon=false;
    int preferredPrimary=-1; // Authored two-hand tools can choose their native primary socket.
    bool shoulderItem=false;
};
inline bool ShoulderStowable(const Item& item,int slot){
    return item.stowable||(item.shoulderItem&&slot>=0&&slot<2);
}
struct Snapshot {
    // Generation follows the player/mission lifecycle, not equipped weapon.
    std::uint64_t generation=0, playerId=0;
    bool valid=false, gameplay=false, busy=false;
    Item hand[2]{},holstered[2]{};
    std::size_t candidateCount=0;
    Item candidates[MaxCandidates]{};
    // Stable native player/scene identity. Command generation may change at
    // action/menu boundaries without releasing an already owned item.
    std::uint64_t sceneGeneration=0;
};
// Distance to the usable grip segment, shared by item/body input arbitration.
float ItemDistanceSquared(const Item& item,Vec3 point);
bool HeldForegripContact(const Item& item,Vec3 point,Vec3 aim,bool aimValid);
struct Input {
    std::uint64_t frameId=0, poseAgeMs=0, calibrationGeneration=0, sampleTimeMs=0;
    bool enabled=true, focused=false, trackingValid=false;
    bool handValid[2]{true,true};
    bool gripDown[2]{false,false};
    bool claimEquipped[2]{}; // Exact item drawn from the live wrist wheel.
    bool forceDrop[2]{false,false}; // Explicit native reload release bypasses storage.
    bool behindHead[2]{},freshGrip[2]{};
    int earSlot[2]{-1,-1};
    bool legacyStorageFull=false;
    bool storageConfirm=false;
    unsigned storageConfirmMask=0; // A on right / X on left, one owner per press.
    unsigned storageDrawMask=0;
    // Runtime arbitrates reload zones before allowing an EMPTY hand to grab.
    // Existing ownership still receives its release even when this is false.
    bool grabAllowed[2]{true,true};
    bool foregripAllowed[2]{true,true};
    // Verified return from a temporary reload mechanism lease, never a pickup.
    std::uint32_t supportResumeRef[2]{};
    Pose hand[2]{};
    Vec3 aim[2]{};bool aimValid[2]{};
    // Position: current character head. Axes: character body, without adding
    // HMD yaw a second time. Config.chestOffset calibrates the storage zone.
    Pose chest{};
    Pose pocketFrame{};bool pocketFrameValid=false;
    Vec3 pocketHand[2]{};bool pocketHandValid[2]{};
};
inline const Pose& StorageFrame(const Input& input){return input.pocketFrameValid?input.pocketFrame:input.chest;}
inline Vec3 StoragePoint(const Input& input,unsigned hand){return input.pocketHandValid[hand]?input.pocketHand[hand]:input.hand[hand].position;}
struct Config {
    PocketZones::Config pockets{};
    bool requireEquippedGrip=false;
    bool chestStorageEnabled=false; // Temporarily disabled: grip release always drops into the world.
    float pickupRadius=0.25f, supportRadius=0.25f;
    Vec3 chestOffset{0,-0.25f,0.08f};
    float chestEnterRadius=0.20f, chestExitRadius=0.25f;
    std::uint64_t maxPoseAgeMs=100;
};
enum class State : std::uint8_t { Empty, Held, Support, Receive };
enum class CommandKind : std::uint8_t { None, Pickup, Drop, Stow, Transfer };
struct Command {
    bool valid=false;
    CommandKind kind=CommandKind::None;
    std::uint64_t id=0, generation=0, playerId=0;
    int hand=Left;
    std::uint32_t ref=0, expectedHandRef[2]{};
    int storagePocket=-1,holsterSlot=-1;
    bool animateStow=false;
};
struct HandState {
    State state=State::Empty;
    std::uint32_t ref=0;
    // Fresh gameplay follows the actual grip level for native equipment too.
    // Invalid tracking never synthesizes release.
    bool controlled=false, armed=false, stowReady=false;
    int primaryHand=-1;
};
struct Output {
    bool valid=false, paused=true, pending=false;
    HandState hand[2]{};
    Vec3 chestCenter{};
    // Command is emitted once. Ack its exact ID; subsequent ticks never emit
    // that ID again, even while waiting for native completion/observation.
    Command command{};
};

class Engine {
    bool confirmWasDown_=true;
    unsigned confirmMaskWasDown_=3;
public:
    explicit Engine(const Config& config=Config{});
    Output Tick(const Snapshot& snapshot, const Input& input);
    // A positive acknowledgement means the native adapter verified the real
    // change. Until the next matching snapshot, cached old refs are ignored.
    // A negative ack keeps ownership. Release gets two spaced retries;
    // permanent refusal and other commands require a new grip cycle.
    // Only successful non-consumable pickups may replace an aggregate ref.
    bool Acknowledge(std::uint64_t commandId, bool accepted, std::uint32_t pickedRef=0);
    // Exact, revalidated native-menu selection. Uses the normal pickup/ack/drop lifecycle.
    Command PickupFromMenu(const Snapshot&,const Input&,const Item&,int hand);
    void Reset();
    // Same selection as the next pickup, without creating a command.
    std::uint32_t Preview(int hand,const Snapshot& snapshot,const Input& input) const;
private:
    struct Hand {
        HandState state{};
        Item item{};
        bool wasDown=false;
        bool storageExited=false;
        std::uint64_t storageSampleAt=0,storageEnteredAt=0;
        Vec3 storagePosition{};
        bool releaseRejected=false;
        unsigned releaseFailures=0;
        std::uint64_t releaseFailureFrame=0,receiveUntil=0,lastReleaseAt=0;
    } hands_[2]{};
    struct Intent {
        CommandKind kind=CommandKind::None;
        Item item{};
        bool animateStow=false;
        int holsterSlot=-1;
    } queued_[2]{};
    Config config_{};
    Command pending_{};
    Item pendingItem_{};
    bool initialized_=false, awaitingObservation_=false;
    std::uint64_t generation_=0, playerId_=0, calibration_=0;
    std::uint64_t sceneGeneration_=0;
    std::uint32_t interruptedRef_[2]{};
    std::uint64_t lastFrame_=0, nextCommand_=1;
    std::uint64_t observationFrame_=0;
    void Initialize(const Snapshot& snapshot, const Input& input);
    void Reconcile(const Snapshot& snapshot);
    void PauseHand(int hand);
    void ClearOwnership(int hand);
    void ClearSupport(std::uint32_t ref);
    bool ObserveAcknowledged(const Snapshot& snapshot,std::uint64_t frame);
    void UpdateStorage(int hand, const Input& input, bool chestValid);
    bool Select(int hand, const Snapshot& snapshot, const Input& input, bool press, Item& item) const;
    bool CanSupport(int hand, const Input& input) const;
    bool Support(int hand, const Input& input, bool directContactOnly=false);
    Command Dispatch(const Snapshot& snapshot, const Input& input);
    Output Result(const Input& input, bool paused, const Command& command={}) const;
};

} // namespace InteractionLogic
