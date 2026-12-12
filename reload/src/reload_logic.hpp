#pragma once
#include "../../src/pocket_zones.hpp"

#include <cstdint>

// Pure reload simulation. All poses use ONE world space in metres. Pose.forward
// points along the interaction axis: into the magazine well / backwards for
// the slide. No Win32, engine pointers, renderer or tracking-runtime ownership.
namespace ReloadLogic {

enum class Mechanism : std::uint8_t { Magazine, Revolver, Internal };

struct Vec3 { float x=0, y=0, z=0; };
struct Pose {
    Vec3 position{};
    Vec3 forward{0,0,1};
    Vec3 up{0,1,0};
};

struct Snapshot {
    std::uint64_t generation=0, weaponId=0;
    bool valid=false, supported=false, gameplay=false;
    // Original game's loaded count INCLUDES the chambered round.
    int nativeCount=0, reserve=0, capacity=0;
    bool chambered=false;
    Mechanism mechanism=Mechanism::Magazine;
    // Manual/pump/bolt operation: firing must not feed the next round.
    bool manualCycle=false;
    // Tube-fed shotguns use an explicit A-toggle loading action. Their
    // ordinary firing cycle feeds the next existing shell automatically.
    bool shellLoading=false;
    bool magazinePresent=true;
    bool pairedMagazine=false; // Verified native double-clip upgrade only.
    bool installedPaired=true;int parkedMagazineRounds=0;unsigned installedMagazineSide=0;
};

enum class State : std::uint8_t {
    Unavailable, Ready, MagazineOut, HoldingMagazine, InsertingMagazine,
    NeedsChamber, HoldingSlide, CylinderOpen, HoldingRound, InsertingRound, HoldingCylinder, RemovingMagazine
};
enum class DebugAction : std::uint8_t {
    None, Eject, TakeMagazine, InsertMagazine, PullSlide, ReleaseSlide, Cancel,
    CloseAction
};

struct Input {
    std::uint64_t frameId=0, timeMs=0;
    std::uint64_t poseAgeMs=0;
    bool trackingValid=false;
    bool gripDown=false, gripPressed=false, gripReleased=false, gripEdgesValid=false;
    bool confirmedGripUp=false; // fresh controller input, independent of its rendered pose
    bool magReleasePressed=false;
    bool receiverButton=false; // fresh button with a usable detachable-magazine receiver
    // A held reload key temporarily lends a support grip to the mechanism.
    bool mechanismMode=true;
    bool ammoStorePressed=false;
    bool supplyConfirm=false,supplyBlocked=false;
    bool testInsertPressed=false,testButtonsValid=false;
    // Validated by the world adapter, consumed once per armed grip gesture.
    std::uint32_t worldMagazine=0;
    float worldMagazineDistance=1000;
    int worldRounds=0;
    bool worldPaired=false,worldReusablePair=false;int worldBanks[2]{};unsigned worldSide=0;
    Pose head{}, offhand{}, magWell{}, slideGrip{}, magazineHand{};
    Vec3 trackedOffhand{},slideOutward{};bool trackedOffhandValid=false;
    // Gravity-aligned tracker coordinates: right, up, behind the head.
    Vec3 supplyRelative{};bool supplyRelativeValid=false;
    Vec3 beltSupplyRelative{};bool beltSupplyRelativeValid=false;
    float eyeAboveFloor=0;
    bool prioritySupply=false;
    bool beltContactHeld=false;
    Vec3 triggerGrip{};bool triggerGripValid=false;
    bool allowSlidePoseGap=false,allowMagazinePoseGap=false;
    Vec3 magazineContact{};bool magazineContactValid=false;
    Vec3 cartridgeContact{};bool cartridgeContactValid=false;
    bool magazineHandValid=false;
    Vec3 dockControllerOffset{},dockControllerForward{};bool dockControllerValid=false;
    // Actual loose magazine, which may be longer than the inserted one.
    bool magazineTipOverride=false;
    Vec3 magazineTipOffset{};
    Vec3 alternateMagazineTipOffset{};bool alternateMagazineTipValid=false;
    Pose pocketFrame{};bool pocketFrameValid=false;
    Vec3 storageHand{};bool storageHandValid=false;
    // Explicit offline commands bypass pose/tracking checks, never gameplay
    // readiness. Distinct nonzero IDs are consumed once even if held/repeated.
    bool debugMode=false;
    DebugAction debugAction=DebugAction::None;
    std::uint64_t debugCommandId=0;
};
inline const Pose& StorageFrame(const Input& input){return input.pocketFrameValid?input.pocketFrame:input.head;}
inline Vec3 StoragePoint(const Input& input){return input.storageHandValid?input.storageHand:input.magazineHandValid?input.magazineHand.position:input.offhand.position;}
inline unsigned NextMagazineBank(unsigned current,int otherRounds){return otherRounds>0?1-current:current;}

// An empty chamber must remain reachable without first discovering an
// invisible button mode. A can still deliberately borrow a loaded support
// grip; only that explicit gesture is cancelled when A is released.
inline bool MechanismAvailable(bool holdMode,bool button,bool chambered,bool holding=false){
    return !holdMode||button||!chambered||holding;
}

struct Config {
    PocketZones::Config pockets{};
    bool physicalMagazines=false;
    bool requireSeatedMagazine=false;
    bool testAutoMagazine=false;
    bool testFloorMagazine=false;
    bool testButtonInsert=false;
    bool supplyConfirmation=false;
    bool bodyPouches=true;
    bool beltAmmoSupply=false;
    bool refundEjectedMagazines=false;
    bool testInfiniteMagazines=false;
    bool guidedMagazineInsertion=false;
    bool releaseToSeat=false,gripInstalledMagazine=true,reloadSlidePriority=false,confirmMagazineStow=false;
    bool holdMechanismMode=false;
    bool holdGripForMagazine=false;
    bool trackedSlideGrip=false,chargingHandle=false,rearChargingHandle=false,wideSideHandle=false,topSlide=false,rackLoadedInternal=false,tubeLoading=false;
    float magazineCatchRadius=.18f;
    // Head-local right/up/forward, adjustable for standing/seated users.
    Vec3 pouchOffset{-0.23f,-0.32f,0.08f};
    float pouchRadius=0.14f;
    // Magazine tip relative to offhand right/up/forward grip frame.
    Vec3 magazineTipOffset{0,0,0.06f};
    Vec3 magazineGripOffset{};
    float magazineGripPitchDegrees=0,magazineGripRollDegrees=0;
    float wellEnterRadius=0.09f, wellExitRadius=0.14f;
    float insertionDistance=0.035f;
    float insertionAngleDegrees=30;
    float guidedInsertionAngleDegrees=100;
    float insertionSnapRadius=.03f;
    std::uint32_t insertionSnapMs=120;
    float slideRadius=0.10f, slidePullDistance=0.07f;
    std::uint64_t maxFrameAgeMs=100;
};

Vec3 SupplyCenter(const Input& input,const Config& config);
enum class SupplyZone { None, Belt=2 };
struct BeltHeading {
    float yaw=0,height=0;
    Vec3 origin{},contact{};
    std::uint64_t tick=0,contactAt=0;
    void Observe(float headYaw,Vec3 head,Vec3 wrist,Input& input,const Config& config,std::uint64_t now);
};
SupplyZone InventorySupplyZone(const Input& input,const Config& config);
inline bool TrackedInventory(const Config& config){return config.beltAmmoSupply;}
bool SupplyContact(const Input& input,const Config& config,bool respectBlocks=true);
bool SlideContact(const Input& input,const Config& config);
inline Vec3 SupplyHand(const Input& input){return input.trackedOffhandValid?input.trackedOffhand:input.offhand.position;}
inline Vec3 SlideHand(const Input& input,const Config& config){
    return config.trackedSlideGrip?SupplyHand(input):input.offhand.position;
}

struct AmmoCommand {
    bool valid=false;
    std::uint64_t id=0, generation=0, weaponId=0;
    int expectedCount=0, expectedReserve=0;
    bool expectedChamber=false;
    int count=0, reserve=0;
    bool chamber=false;
    // Positive: rounds moved from native inventory into a persistent magazine.
    // Negative: rounds returned from a magazine to the native inventory.
    int worldDelta=0;
    bool pairedTransaction=false;int parkedBefore=0,parkedAfter=0;
    bool resourcesReady=true;
    std::uint32_t worldMagazine=0;
    bool stowMagazine=false;
    bool floorMagazine=false;
    bool cosmeticEjection=false;
    int floorRounds=0,ejectedRounds=0;
    int testGrantedRounds=0;
};

struct Output {
    bool valid=false, paused=true, armed=false, fireAllowed=false;
    bool magInserted=false, holdingMagazine=false, slidePulled=false;
    bool magazineLatched=false,chargingApproach=false;
    bool autoMagazinePending=false,autoMagazineAttached=false;
    float slideTravel=0;
    Mechanism mechanism=Mechanism::Magazine;
    bool actionOpen=false, shellLoading=false, canTakeAmmo=false, canCycle=false, canCloseAction=false;
    State state=State::Unavailable;
    int magRounds=0, chamberRounds=0, reserve=0, heldMagRounds=0;
    int magCapacity=0;
    bool pairedMagazine=false,heldPaired=false,heldFromReserve=false;
    unsigned magazineSide=0,heldSide=0;
    int magazineBanks[2]{},heldBanks[2]{};
    int otherBankRounds=0;
    int nativeCountWanted=0, nativeReserveWanted=0;
    Vec3 pouchCenter{};
    Pose magazineTip{};
    AmmoCommand command{};
};

// The prior output is supplied only for the current native weapon identity.
bool PriorityBeltSupply(const Snapshot&,const Output* current,const Config&,bool detachable);

class Engine {
    bool supplyWasDown_=true;
public:
    explicit Engine(const Config& config=Config{});
    Output Tick(const Snapshot& snapshot, const Input& input);
    // Native adapter applies a command synchronously on the game thread and
    // acknowledges exactly its ID. Rejection rolls the tentative transition
    // back; old/repeated acknowledgements have no effect.
    bool Acknowledge(std::uint64_t commandId, bool accepted);
    void Reset();
private:
    struct Simulation {
        bool inserted=true, held=false, slideHeld=false, pulled=false;
        bool loadingOpen=false;
        bool inserting=false, extracting=false, captureNeedsPull=false;
        bool latched=false;
        Vec3 captureStart{};
        bool autoMagazinePending=false,autoMagazineAttached=false;
        bool buttonInsertPending=false;
        int mag=0, chamber=0, reserve=0, heldRounds=0;
        int otherBank=0,heldBanks[2]{};unsigned activeBank=0,heldSide=0;
        bool paired=false,heldPaired=false,heldFromReserve=false;
        float insertionStart=0;
        std::uint64_t snapSince=0;
        Vec3 slideStart{};
        float slideTravel=0;
        bool returned=false;
        bool slideRequiresButton=false;
    } sim_{}, beforeCommand_{};
    Config config_{};
    Snapshot observed_{};
    AmmoCommand pending_{};
    bool initialized_=false, armed_=false, gripWasDown_=false, releaseWasPressed_=false;
    bool awaitingObservation_=false;
    bool gestureConsumed_=false;
    bool supplyHoldArmed_=false;
    std::uint64_t supplyHoldSince_=0,slidePauseSince_=0,magazinePauseSince_=0;
    std::uint64_t chargingGripAt_=0;
    std::uint64_t lastFrame_=0, lastDebugId_=0, nextCommand_=1;
    std::uint32_t pickedMagazine_=0;
    bool stowMagazine_=false;
    int floorSpawnRounds_=-1,ejectedRounds_=0;
    int testGrantedRounds_=0;
    void Initialize(const Snapshot& snapshot);
    void CancelGesture();
    bool Eject();
    bool CanCatchMagazine() const;
    void HoldEjectedMagazine(const Simulation& ejected);
    bool TakeMagazine();
    bool InsertMagazine();
    bool Rack();
    bool PullSlide();
    bool CloseAction();
    bool ChargingApproach(std::uint64_t now) const;
    bool CanTake() const;
    bool CanCycle() const;
    int Loaded() const;
    int MagazineTotal() const;
    bool ReadyFlag() const;
    void Reconcile(const Snapshot& snapshot);
    void CommandIfNeeded(const Simulation& before, const Snapshot& snapshot);
    Output Result(const Input& input, bool paused) const;
};

} // namespace ReloadLogic
