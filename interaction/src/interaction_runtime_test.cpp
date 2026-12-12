#include "../../src/vr_context_ui_logic.hpp"
#define WIN32_LEAN_AND_MEAN
#include "interaction_runtime.hpp"
#include "interaction_game.hpp"
#include "interaction_logic.hpp"
#include "interaction_math.hpp"
#include "body_grab.hpp"
#include "native_body_disposal.hpp"
#include "prop_grab.hpp"
#include "physical_melee.hpp"
#include "native_hostage.hpp"
#include "native_context_menu.hpp"
#include "item_policy.hpp"
#include "../../hands/src/weapon_grip_editor.hpp"
#include "../../src/hand_palm.hpp"
#include "../../src/tracking_reference.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// Exercise the real orchestration with observed native references and solved
// skeletons. The only fake is the native adapter; no VR runtime, game process,
// hooks, keyboard/mouse injection or firearm engine methods are invoked.
namespace FixtureNative {
int assertions=0;
void Check(bool value,const char* message){
    ++assertions;
    if(!value){std::fprintf(stderr,"FAIL: %s\n",message);std::exit(1);}
}
bool Near(float a,float b,float epsilon=.0001f){return std::fabs(a-b)<=epsilon;}
InteractionGame::Context context{};
InteractionGame::Geometry geometry{};
InteractionGame::Stats stats{};
unsigned scopedReadyMask=0;
bool reloadReaderEnabled=false,bladeRecoveryEnabled=true;unsigned reloadReservedMask=0,reloadMechanismMask=0;
InteractionBridge::Zone reloadSupplyZone{};
BOOL __cdecl ReadReload(InteractionBridge::State* out){
    if(!reloadReaderEnabled||!out)return FALSE;*out={};out->enabled=1;out->tick=GetTickCount();
    out->player=static_cast<std::uint32_t>(context.player);out->ownedMask=reloadReservedMask;
    out->zones[0]=reloadSupplyZone;return TRUE;
}
std::uint32_t __cdecl ReadMechanism(std::uint32_t player){return reloadReaderEnabled&&player==context.player?reloadMechanismMask:0u;}
unsigned manualReloadNotices=0;std::uintptr_t manualReloadPlayer=0;std::uint32_t manualReloadRef=0;
BOOL __cdecl AuthorizeManualReload(std::uint32_t version,std::uintptr_t player,std::uint32_t ref){
    Check(version==1&&player==context.player&&ref==context.hand[Hands::Right].ref,
        "filtered manual reload notice uses the exact current player and right-hand item");
    ++manualReloadNotices;manualReloadPlayer=player;manualReloadRef=ref;return TRUE;
}

std::vector<InteractionGame::Command> commands;
std::vector<unsigned> triggerMasks;
bool refuseNext=false;
bool surfaceAvailable=false;
unsigned placementQueries=0;
unsigned detonations=0;
std::uint32_t pickupReplacement=0;
std::uint64_t committedId=0;
bool committedResultAvailable=true;
unsigned requestedBodyMask=0;
unsigned requestedPropMask=0;PropGrab::Stats propStats{};PropGrip::Frame propFrame{};
unsigned requestedHostageMask=0;NativeHostage::Stats hostageStats{};HostageLogic::Frame hostageFrame{};
BodyGrab::Frame bodyFrame{};
BodyGrab::Stats bodyStats{};
bool bodyContactValid=false;float bodyContact[2][3]{};
bool bodyPreviewAvailable=false;std::vector<std::uint32_t> outlineRequests;
bool meleeAllowed=false;unsigned meleeTicks=0;float meleeRawTrigger=0;
bool allowClothes=false;unsigned clothesCalls=0;
HandsMath::Transform renderedHeld[2]{};std::uint32_t renderedRef[2]{};
std::uint64_t lastGeneration=0;
std::uint32_t lastFrame=0;

InteractionGame::Item* Find(std::uint32_t ref,bool& stored){
    stored=false;
    for(auto& item:context.stored)if(item.valid&&item.ref==ref){stored=true;return &item;}
    for(std::size_t i=0;i<context.candidateCount;++i)
        if(context.candidates[i].valid&&context.candidates[i].ref==ref)return &context.candidates[i];
    return nullptr;
}
bool Apply(const InteractionGame::Command& command){
    using namespace InteractionGame;
    Check(command.id&&command.player==context.player&&command.generation==context.generation,"command uses live player and lifecycle");
    Check(command.hand==0||command.hand==1,"command hand is valid");
    Check(command.expectedHeld[0]==context.hand[0].ref&&command.expectedHeld[1]==context.hand[1].ref,"native command compares both actual hand refs");
    for(const auto& old:commands)Check(old.id!=command.id,"a native command ID is never replayed");
    commands.push_back(command);
    if(refuseNext){refuseNext=false;return false;}
    const int h=command.hand,other=1-h;
    if(command.kind==Kind::Pickup){
        Check(!context.hand[h].ref,"pickup never overwrites an occupied hand");
        bool stored=false;Item* item=Find(command.ref,stored);
        Check(item&&item->valid,"pickup references an existing world or storage instance");
        Check(stored||item->pickable,"world pickup is permitted by its descriptor");
        Check(item->pickupHands&(1u<<h),"native pickup respects hand mask");
        const Item original=*item;
        context.hand[h]=original;context.hand[h].inInventory=false;
        if(stored)*item={};else item->pickable=false;
        if(pickupReplacement){
            Check(!stored&&original.type==3,"replacement fixture splits a world pair aggregate");
            context.hand[h].ref=pickupReplacement;context.hand[h].object=0x200000+pickupReplacement;
            context.hand[h].type=2;context.hand[h].inInventory=true;
            *item=context.hand[h];pickupReplacement=0;
        }
    }else if(command.kind==Kind::UseDetonator){
        Check(context.hand[h].valid&&context.hand[h].type==ItemPolicy::Detonator&&
            context.hand[h].ref==command.ref,"activation selects the actual detonator without moving it to the other hand");
        ++detonations;
    }else if(command.kind==Kind::Reload){
        Check(context.hand[h].valid&&context.hand[h].weapon&&context.hand[h].ref==command.ref,"reload selects this hand's actual gun");
        // Ammo setters are exercised separately by the native ABI fixture.
    }else if(command.kind==Kind::Transfer){
        Check(!context.hand[h].ref&&context.hand[other].ref==command.ref,"handoff receives the other hand's exact item");
        Check(!triggerMasks.empty()&&triggerMasks.back()==0,"handoff ends both weapon triggers before native attachment changes");
        context.hand[h]=context.hand[other];context.hand[other]={};
    }else{
        Check(context.hand[h].valid&&context.hand[h].ref==command.ref,"release acts on the actual held reference");
        const auto original=context.hand[h];
        Check(!triggerMasks.empty()&&!(triggerMasks.back()&(1u<<h)),"firearm trigger is ended before detaching an item");
        if(command.kind==Kind::Stow){
            Check(original.stowable&&!original.twoHanded,"storage only accepts a supported small item");
            Check(!context.stored[h].ref,"fixture storage slot is empty");
            context.stored[h]=original;context.stored[h].inInventory=true;
        }else{
            Check(command.kind==Kind::Drop||command.kind==Kind::PlaceMine,"release kind is drop, placement or stow");
            if(command.kind==Kind::PlaceMine)Check(original.type==ItemPolicy::Bomb&&!command.throwMotion,"only a mine can be placed, without a throw impulse");
            bool stored=false;Item* item=Find(command.ref,stored);
            Check(item&&!stored,"drop returns the same instance to the world");
            *item=original;item->pickable=true;item->inInventory=false;
            item->world=context.wristWorld[h];
            for(int a=0;a<3;++a)item->world.position[a]+=command.releaseOffset[a];
            if(context.heldRef[h]==command.ref&&context.heldWorld[h].valid)item->world=context.heldWorld[h];
        }
        context.hand[h]={};
    }
    return true;
}
}

namespace InteractionGame {
bool wireVisualReady=false;
bool UpdateWireVisual(const Context&,bool ready){wireVisualReady=ready;return false;}
bool ReadItemName(const Context&,std::uint32_t,wchar_t (&)[64]){return false;}
bool ReadDisplayItem(const Context&,unsigned,DisplayItem&){return false;}
bool ReadHolsterName(const Context& context,unsigned side,wchar_t (&name)[64]){
    if(!context.holstered[side].ref||context.hand[side].ref)return false;
    lstrcpyW(name,L"Silverballer");return true;
}
bool ReadOutline(std::uint32_t ref,PickupOutlineBridge::Item&){FixtureNative::outlineRequests.push_back(ref);return false;}
bool ReadPlayerCarrier(std::uintptr_t,ElevatorTransport::Carrier&){return false;}

void ConfigureThrows(bool,float,float,float,float,float){}
void ConfigureThrowGravity(float){}
void ConfigureThrowDamage(bool){}
void ConfigureNativeImpactThrows(bool){}
void ConfigureBladeRecovery(bool enabled){FixtureNative::bladeRecoveryEnabled=enabled;}
void ConfigurePickup(float){}
void ConfigureInventoryAnimations(bool){}
bool SweepPDA(const Context&,const float a[3],const float b[3],bool& hit,float& fraction,float normal[3]){
    hit=a[1]>=0&&b[1]<0;fraction=hit?a[1]/(a[1]-b[1]):1;normal[0]=normal[2]=0;normal[1]=1;return true;
}
bool CanPlaceMine(const Context& context,int hand){
    FixtureNative::Check(hand>=0&&hand<2&&context.hand[hand].type==ItemPolicy::Bomb,"surface preflight selects the actual held mine");
    ++FixtureNative::placementQueries;return FixtureNative::surfaceAvailable;
}
bool Install(std::uintptr_t executable){FixtureNative::stats.installed=executable==0x400000;return FixtureNative::stats.installed;}
void SetEnabled(bool enabled){FixtureNative::stats.enabled=enabled;}
void Tick(std::uintptr_t player,FrameFn frame,CommitFn commit,void* user,const Geometry* supplied){
    using namespace FixtureNative;
    Check(stats.enabled&&player==context.player&&frame&&commit&&supplied,"player update invokes native adapter with this player's geometry");
    geometry=*supplied;
    if(lastGeneration==context.generation&&lastFrame==context.gameFrame)return;
    lastGeneration=context.generation;lastFrame=context.gameFrame;
    committedId=0;
    context.bodyWorld=geometry.bodyWorld;context.headWorld=geometry.headWorld;
    context.wristWorld[0]=geometry.wristWorld[0];context.wristWorld[1]=geometry.wristWorld[1];
    for(unsigned h=0;h<2;++h){context.heldWorld[h]=geometry.heldWorld[h];context.heldRef[h]=geometry.heldRef[h];}
    const bool supported=context.supported;
    const bool busy=context.busy;
    context.busy=busy||geometry.actionBusy;
    context.supported=supported&&geometry.bodyWorld.valid&&geometry.headWorld.valid&&geometry.wristWorld[0].valid&&geometry.wristWorld[1].valid;
    ++stats.ticks;stats.player=context.player;stats.generation=context.generation;
    Command command{};frame(context,command,user);
    if(command.kind!=Kind::None){
        const bool accepted=Apply(command);
        if(accepted)++stats.committed;else ++stats.rejected;
        if(accepted)committedId=command.id;
        commit(command.id,accepted,user);
    }
    context.supported=supported;
    context.busy=busy;
}
Stats Snapshot(){return FixtureNative::stats;}
bool ReadCommittedHands(std::uint64_t id,Item (&hands)[2]){
    if(!id||id!=FixtureNative::committedId||!FixtureNative::committedResultAvailable)return false;
    hands[0]=FixtureNative::context.hand[0];hands[1]=FixtureNative::context.hand[1];return true;
}
}
namespace InteractionGame {bool ReadMenuPickup(const Context&,Item&,int&){return false;}}
namespace NpcLoot {
bool Initialize(std::uintptr_t,const wchar_t*,float){return true;}
void Tick(const InteractionGame::Context&,bool){}
}
namespace NativeInventory {bool PdaPreview(){return false;}}
#include "melee_audio.hpp"
namespace MeleeAudio {
unsigned cueCount[2][unsigned(InventoryCue::Count)]{};
void LoadInventoryAssets(){}
void PlayInventoryCue(unsigned hand,InventoryCue cue){++cueCount[hand][unsigned(cue)];}
}
namespace NativeContextMenu {
bool selecting=false,quickSelecting=false,observedEnabled=false,observedDown=false,observedMovement=false;
GripClaim gripClaim{};
ContextMenuLogic::GripSample observedGrip{};
BodyDisposal::Target offeredTarget{};NativeContextActions::Entry offeredEntry{};std::uintptr_t offeredPlayer=0;std::uint64_t offeredGeneration=0;
bool Initialize(std::uintptr_t){return true;}
bool RifleCaseHint(std::uintptr_t,VRContextUI::Hint&,const VRContextUI::Hint*){return false;}
bool ClosetExitHint(std::uintptr_t,VRContextUI::Hint&){return false;}
void Pump(){}
void Offer(std::uintptr_t player,std::uint32_t,std::uint64_t generation,const BodyDisposal::Target* target,const NativeContextActions::Entry* entry,std::uint32_t,const VRContextUI::Hint*){
    offeredPlayer=player;offeredGeneration=generation;offeredTarget=target?*target:BodyDisposal::Target{};offeredEntry=entry?*entry:NativeContextActions::Entry{};
}
void Observe(bool enabled,bool down,bool movement,float,std::uint32_t,int,bool,const ContextMenuLogic::GripSample* grip,bool yValid){
    if(enabled&&!yValid)return;
    observedEnabled=enabled;observedDown=down;observedMovement=movement;observedGrip=grip?*grip:ContextMenuLogic::GripSample{};
}
bool Active(){return selecting;}
GripClaim ClaimedGrips(){return gripClaim;}
bool QuickInventoryActive(){return quickSelecting;}
bool Read(VRContextUI::Menu& menu,VRContextUI::Hint*){if(selecting)menu.open=1;return selecting;}
}

namespace BodyDisposal {
bool SetMenuPreview(bool){return false;}bool SetExplicitUse(bool){return false;}
bool nativeAvailable=false;NativeContextActions::Entry nativeEntry{};float nativeHintOffset=60,nativePoint[3]{};
bool handAvailable=false;Target handTarget{};NativeContextActions::Entry handEntry{};
bool Caption(std::uintptr_t,const Target& target,NativeContextActions::Entry& entry){if((handAvailable||(target.action==4&&FixtureNative::allowClothes))&&target.ref==handTarget.ref){entry=handEntry;return true;}return false;}
bool ContextHint(std::uintptr_t,const float point[3],float,Target& target,NativeContextActions::Entry& entry){
    target={};entry={};if(!nativeAvailable)return false;entry=nativeEntry;target.ref=static_cast<unsigned>(entry.owner);
    std::memcpy(nativePoint,point,sizeof(nativePoint));std::memcpy(target.position,point,sizeof(target.position));target.position[0]+=nativeHintOffset;return true;
}
bool DestinationHint(std::uintptr_t,std::uint32_t,Target&,NativeContextActions::Entry*){return false;}
bool TargetAvailable(std::uintptr_t,unsigned,const Target& target){return target.ref!=0;}
bool Nearby(std::uintptr_t,const float*,Target& target,float,unsigned type,const float*){
    if(!type&&handAvailable){target=handTarget;return true;}
    if(type==4&&FixtureNative::allowClothes){target.ref=990;target.nativeAction=target.action=4;target.score=.1f;return true;}return false;}
void ObserveUse(bool,bool,std::uint32_t){}
bool UseNearby(std::uintptr_t,std::uint32_t,const float*,float,unsigned type,const float*){
    if(type==4&&FixtureNative::allowClothes){++FixtureNative::clothesCalls;return true;}return false;}
bool UseTarget(std::uintptr_t,std::uint32_t,const Target& target){if(target.nativeAction==4&&FixtureNative::allowClothes){++FixtureNative::clothesCalls;return true;}return false;}
}
namespace BodyGrab {
bool Preview(const Frame&,Hint& hint){if(!FixtureNative::bodyPreviewAvailable)return false;hint.ref=991;hint.position[1]=50;return true;}
bool Initialize(std::uintptr_t executable){return executable==0x400000;}
void Tick(const Frame& frame){
    FixtureNative::bodyFrame=frame;
    auto& stats=FixtureNative::bodyStats;stats.ownedMask=0;
    if(frame.enabled&&frame.gameplay&&frame.focused)
        for(unsigned h=0;h<2;++h)if((FixtureNative::requestedBodyMask&(1u<<h))&&
            frame.hands[h].valid&&frame.hands[h].down&&frame.hands[h].available)stats.ownedMask|=1u<<h;
}
std::uint32_t OwnedMask(){return FixtureNative::bodyStats.ownedMask;}
bool RenderGripPoint(std::uintptr_t player,unsigned hand,std::uint32_t now,StereoPose::Frame,float point[3]){
    if(!point||hand>1||!FixtureNative::bodyContactValid||player!=FixtureNative::bodyFrame.player||
       now-FixtureNative::bodyFrame.tick>100||!(FixtureNative::bodyStats.ownedMask&(1u<<hand)))return false;
    std::memcpy(point,FixtureNative::bodyContact[hand],12);return true;
}
Stats Snapshot(){return FixtureNative::bodyStats;}
}
namespace HandsGame {
bool ReadHeldRenderPose(const Context&,unsigned hand,std::uint32_t& ref,HandsMath::Transform& pose){
    ref=FixtureNative::renderedRef[hand];pose=FixtureNative::renderedHeld[hand];return ref!=0;
}
AttachmentPoseFn testCalibrationAttachment=nullptr;GripPoseFn testCalibrationPose=nullptr;
void SetAttachmentOffsetCallback(AttachmentOffsetFn,void*){}
void SetGripCalibrationCallbacks(AttachmentPoseFn a,GripPoseFn p,void*){testCalibrationAttachment=a;testCalibrationPose=p;}
}
namespace PropGrab {
bool Initialize(std::uintptr_t,const wchar_t*){return true;}
void Tick(const PropGrip::Frame& f){FixtureNative::propFrame=f;auto& s=FixtureNative::propStats;s.grip.ownedMask=0;
    if(f.enabled&&f.gameplay&&f.focused)for(int h=0;h<2;++h)
        if((FixtureNative::requestedPropMask&(1u<<h))&&f.hands[h].available&&f.hands[h].valid&&f.hands[h].down)s.grip.ownedMask|=1u<<h;}
Stats Snapshot(){return FixtureNative::propStats;}
}
namespace PhysicalMelee {
unsigned Disarm(const InteractionGame::Context&,bool,const bool (&)[2],const bool (&)[2]){return 0;}
bool Initialize(std::uintptr_t,const wchar_t*,float){return true;}
bool Handles(int type){return type==0x2A||type==ItemPolicy::StunGun;}
void Capture(const HandsGame::Context&,std::uint32_t,const std::uint32_t (&)[2],const HandsMath::Transform (&)[2]){}
void Tick(const InteractionGame::Context&,const Hands::TrackingFrame& raw,const Hands::Pose&,bool allowed,const bool (&)[2],const bool (&)[2]){
    ++FixtureNative::meleeTicks;FixtureNative::meleeAllowed=allowed;FixtureNative::meleeRawTrigger=raw.hands[1].trigger;}
Stats Snapshot(){return {};}
}
namespace NativeElevator {bool Initialize(std::uintptr_t,float){return true;}}
namespace NativeHostage {
bool Initialize(std::uintptr_t,const wchar_t*,float){return true;}
void Tick(const HostageLogic::Frame& f){FixtureNative::hostageFrame=f;auto& s=FixtureNative::hostageStats;s.grip.ownedMask=0;
    if(f.enabled&&(f.gameplay||f.suspended)&&f.focused)for(int h=0;h<2;++h)
        if((FixtureNative::requestedHostageMask&(1u<<h))&&f.hands[h].available&&f.hands[h].valid&&f.hands[h].down)s.grip.ownedMask|=1u<<h;}
Stats Snapshot(){return FixtureNative::hostageStats;}
}
namespace HandsAim {
bool ScopedReady(uintptr_t player,unsigned hand){return player==FixtureNative::context.player&&hand<2&&(FixtureNative::scopedReadyMask&(1u<<hand));}
void PublishTriggerMask(unsigned mask){FixtureNative::Check((mask&~3u)==0,"published native trigger authorization is bounded");}
unsigned SuppressEmptyShieldTrigger(uintptr_t,unsigned mask){return mask;}
void UpdateTriggers(unsigned mask,unsigned,unsigned){
    FixtureNative::Check((mask&~3u)==0,"native per-hand trigger mask is bounded");
    FixtureNative::triggerMasks.push_back(mask);
}
}

namespace {
using FixtureNative::Check;
using FixtureNative::Near;
constexpr int Left=0,Right=1;
const float Glacier[9]{0,0,1,0,1,0,1,0,0};
const float TrackingIdentity[9]{1,0,0,0,1,0,0,0,1};
std::uint64_t nextLifecycle=1;

struct Fixture {
    HandsGame::Context pose{};
    Hands::TrackingFrame raw{};
    bool enabled=true,focused=true,calibrated=true,controlsArmed=true,turnArmed=false;
    bool physicalTargets=false,physicalLeftActive=true,inventorySelecting=false,roomMoveApplied=false,positionalTracking=true;
    const Hands::Pose* roomReference=nullptr;
    std::uint32_t calibration=1;
    Fixture(){
        FixtureNative::reloadReaderEnabled=false;FixtureNative::reloadReservedMask=FixtureNative::reloadMechanismMask=0;
        FixtureNative::reloadSupplyZone={};
        BodyDisposal::nativeAvailable=false;BodyDisposal::nativeEntry={};BodyDisposal::nativeHintOffset=60;BodyDisposal::handAvailable=false;
        FixtureNative::allowClothes=false;FixtureNative::clothesCalls=0;
        for(unsigned h=0;h<2;++h){FixtureNative::renderedHeld[h]={};FixtureNative::renderedRef[h]=0;}
        FixtureNative::pickupReplacement=0;FixtureNative::committedId=0;
        FixtureNative::committedResultAvailable=true;
        FixtureNative::surfaceAvailable=false;
        FixtureNative::requestedBodyMask=0;FixtureNative::bodyStats={};
        FixtureNative::bodyContactValid=false;
        FixtureNative::bodyPreviewAvailable=false;FixtureNative::outlineRequests.clear();
        FixtureNative::requestedPropMask=0;FixtureNative::propStats={};
        FixtureNative::requestedHostageMask=0;FixtureNative::hostageStats={};
        FixtureNative::context={};auto& native=FixtureNative::context;
        native.sceneGeneration=native.generation=++nextLifecycle;native.player=0x100000+native.generation*0x100;
        native.supported=native.gameplay=true;native.busy=false;
        pose.player=native.player;pose.cameraMode=2;std::memcpy(pose.bodyBasis,Glacier,sizeof(Glacier));
        std::memcpy(pose.cameraBasis,Glacier,sizeof(Glacier));pose.headPosition[1]=170;
        for(int h=0;h<2;++h){
            std::memcpy(pose.wrist[h].rotation,Glacier,sizeof(Glacier));
            pose.wrist[h].position[0]=h==Left?-35.f:35.f;
            pose.wrist[h].position[1]=140;pose.wrist[h].position[2]=40;
            const float grip[9]{0,0,-1,0,1,0,1,0,0};std::memcpy(pose.gripAxes[h],grip,sizeof(grip));
            std::memcpy(raw.hands[h].pose.rotation,TrackingIdentity,sizeof(TrackingIdentity));
            raw.hands[h].pose.orientationValid=raw.hands[h].pose.positionValid=raw.hands[h].inputValid=true;
        }
        std::memcpy(raw.head.rotation,TrackingIdentity,sizeof(TrackingIdentity));
        raw.head.orientationValid=raw.head.positionValid=raw.present=raw.mounted=true;
        Step();
    }
    void Stamp(){
        const DWORD now=GetTickCount();raw.tick=raw.head.tick=now;
        for(auto& hand:raw.hands)hand.pose.tick=now;
    }
    void Step(){
        Stamp();InteractionRuntime::Observe(raw,enabled,focused,calibrated,calibration,roomReference,controlsArmed,
            roomMoveApplied,turnArmed,false,inventorySelecting,positionalTracking);
        if(physicalTargets){
            HandsMath::Transform targets[2]{pose.wrist[0],pose.wrist[1]};
            const bool active[2]{physicalLeftActive,true};HandsAim::Ray rays[2]{};
            const float up[2][3]{{0,1,0},{0,1,0}};
            InteractionRuntime::AdjustTargets(pose,targets,active,rays,up,GetTickCount());
        }
        ++FixtureNative::context.gameFrame;
        const auto count=FixtureNative::commands.size();
        const auto ticks=FixtureNative::stats.ticks;
        const auto triggers=FixtureNative::triggerMasks.size();
        InteractionRuntime::AfterPose(pose,nullptr);
        Check(FixtureNative::stats.ticks==ticks&&FixtureNative::commands.size()==count&&FixtureNative::triggerMasks.size()==triggers,
            "skeletal callback only captures pose; no native tick, item action or firing");
        InteractionRuntime::GameplayTick(pose.player);
        Check(FixtureNative::commands.size()<=count+1,"at most one native item action runs per solved frame");
        Check(std::memcmp(FixtureNative::geometry.headWorld.position,pose.headPosition,sizeof(pose.headPosition))==0,"interaction uses solved character head, not HMD tracking-space position");
        Check(std::memcmp(FixtureNative::geometry.bodyWorld.basis,pose.bodyBasis,sizeof(pose.bodyBasis))==0,"storage axes use the character body frame");
        for(int h=0;h<2;++h){
            Check(FixtureNative::geometry.wristWorld[h].valid,"post-IK wrist geometry is valid");
            Check(std::memcmp(FixtureNative::geometry.wristWorld[h].position,pose.wrist[h].position,sizeof(pose.wrist[h].position))==0,"interaction receives the actual post-IK wrist position");
        }
    }
    InteractionGame::Item& Add(std::uint32_t ref,int hand,bool twoHanded=false){
        auto& native=FixtureNative::context;
        Check(native.candidateCount<InteractionGame::MaxCandidates,"fixture candidate bound");
        auto& item=native.candidates[native.candidateCount++];item={};
        item.ref=ref;item.object=0x200000+ref;item.valid=item.pickable=item.weapon=true;
        item.type=twoHanded?4:2;
        pose.weaponGrip[hand]=true;
        item.pickupHands=3;item.twoHanded=twoHanded;item.stowable=!twoHanded;
        item.hands=twoHanded?2:1;item.size=twoHanded?1:0;
        std::memcpy(item.world.basis,Glacier,sizeof(Glacier));
        std::memcpy(item.world.position,pose.wrist[hand].position,sizeof(item.world.position));item.world.valid=true;
        return item;
    }
    void Pick(int hand,std::uint32_t ref,bool twoHanded=false){
        Add(ref,hand,twoHanded);raw.hands[hand].grip=1;Step();
        if(FixtureNative::context.hand[hand].ref!=ref)
            std::fprintf(stderr,"pickup fixture requested ref=%u hand=%d actual ref=%u other ref=%u\n",
                ref,hand,FixtureNative::context.hand[hand].ref,FixtureNative::context.hand[1-hand].ref);
        Check(FixtureNative::context.hand[hand].ref==ref,"grip pickup attaches the exact selected native instance");
        Step();
    }
    void Grip(int hand,float grip){raw.hands[hand].grip=grip;Step();}
    unsigned Fire(){return InteractionRuntime::FireMask(GetTickCount());}
    InteractionBridge::State Owners(){
        InteractionBridge::State state{};
        Check(InteractionRuntime::ReadOwnership(&state)&&state.enabled,"ownership export uses current enabled ABI");
        return state;
    }
    void SettlePocket(int hand){
        // A scheduler delay above the production freshness limit correctly
        // restarts dwell. Wait for an observed ready state, not four sleeps
        // that can span such a gap during parallel release tests.
        const DWORD start=GetTickCount();
        do {Sleep(15);Step();}while(!(Owners().candidateMask&(1u<<hand))&&GetTickCount()-start<1000);
    }
    void AtChest(int hand){
        pose.wrist[hand].position[0]=pose.headPosition[0]+22;
        pose.wrist[hand].position[1]=pose.headPosition[1]-32;
        pose.wrist[hand].position[2]=pose.headPosition[2]+8;
    }
};

void BothHandsAndRawFilteredInput(){
    Fixture f;f.Add(1001,Left).type=2;f.Add(1002,Right).type=2;
    const auto before=FixtureNative::commands.size();
    f.raw.hands[Left].grip=f.raw.hands[Right].grip=1;f.Step();f.Step();
    Check(FixtureNative::commands.size()==before+2,"simultaneous two-hand pickup is serialized across frames");
    Check(FixtureNative::context.hand[Left].ref==1001&&FixtureNative::context.hand[Right].ref==1002,"both native hands own their selected references");
    const auto stats=InteractionRuntime::Snapshot();
    Check(stats.held[Left]==1001&&stats.held[Right]==1002&&f.Owners().ownedMask==3,"committed ownership is exported for both hands");
    auto filtered=f.raw;filtered.hands[Left].trigger=filtered.hands[Right].trigger=1;
    InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].grip==0&&f.raw.hands[Right].grip==1,"legacy RMB holster is filtered without altering raw grip gestures");
    Check(filtered.hands[Left].grip==1,"left physical grip remains available to reload integration");
    Check(filtered.hands[0].trigger==0&&filtered.hands[1].trigger==0,"native per-hand firing does not also inject LMB");
    auto menu=f.raw;InteractionRuntime::FilterInput(menu,true,GetTickCount());
    Check(std::memcmp(&menu,&f.raw,sizeof(menu))==0,"menu input sample remains available to menu controls");
    f.raw.hands[Left].grip=f.raw.hands[Right].grip=0;f.Step();f.Step();
    Check(!FixtureNative::context.hand[0].ref&&!FixtureNative::context.hand[1].ref&&!f.Owners().ownedMask,"both grip releases detach and clear exported ownership");
}
void LoadoutSilverballersRequireGrip(){
    for(int h:{Left,Right}){
        Fixture f;auto item=f.Add(2350+h,h);item.type=2;item.inInventory=true;
        FixtureNative::context.hand[h]=item;
        f.Step();f.Step();
        Check(!FixtureNative::context.hand[h].ref,"loadout Silverballer drops with open grip without inventory cycling");
    }
    Fixture f;auto item=f.Add(2360,Right);item.type=2;item.inInventory=true;
    FixtureNative::context.hand[Right]=item;f.raw.hands[Right].grip=1;f.Step();
    Check(FixtureNative::context.hand[Right].ref==2360,"closed grip retains loadout Silverballer");
    f.Grip(Right,0);
    Check(!FixtureNative::context.hand[Right].ref,"loadout Silverballer releases when grip opens");
}
void SplitPickupPublishesActualWeapon(){
    for(int h:{Left,Right}){
        Fixture f;f.Add(2300,h).type=3;
        FixtureNative::pickupReplacement=2301;
        f.Grip(h,1);
        const auto status=InteractionRuntime::Snapshot();
        Check(status.held[h]==2301&&status.heldType[h]==2&&status.held[1-h]==0,
            "split pickup publishes the actual single Silverballer immediately without claiming the other hand");
        Check(f.Owners().weapon[h].ref==2301,"ownership bridge exports the committed child rather than the aggregate");
        f.Step();f.raw.hands[h].trigger=1;f.Step();
        Check(f.Fire()==(1u<<h),"new single Silverballer fires in its selected hand without inventory redraw");
        f.raw.hands[h].trigger=0;f.Grip(h,0);
        Check(FixtureNative::commands.back().kind==InteractionGame::Kind::Drop&&
            FixtureNative::commands.back().ref==2301&&!f.Owners().ownedMask,
            "release drops the new single reference and leaves no aggregate ownership behind");
    }
    Fixture missing;missing.Add(2400,Right).type=3;
    FixtureNative::pickupReplacement=2401;FixtureNative::committedResultAvailable=false;
    missing.Grip(Right,1);
    Check(InteractionRuntime::Snapshot().held[Right]!=2400&&missing.Owners().weapon[Right].ref!=2400,
        "a missing post-callback result never publishes ownership of the consumed aggregate");
    missing.Step();
    Check(InteractionRuntime::Snapshot().held[Right]==2401&&missing.Owners().weapon[Right].ref==2401,
        "the next native snapshot recovers the actual single weapon without repeating pickup");
}
void ChestStowAndOppositeHandDraw(){
    Fixture f;f.Pick(Right,1101);f.AtChest(Right);
    const auto before=FixtureNative::commands.size();f.Step();
    Sleep(300);f.Step();Sleep(16);f.Step();Sleep(300);f.Step();
    Check(FixtureNative::commands.size()==before&&FixtureNative::context.hand[Right].ref==1101,"holding at chest cannot stow while storage is disabled");
    f.Grip(Right,0);
    Check(FixtureNative::commands.back().kind==InteractionGame::Kind::Drop&&
        !FixtureNative::context.stored[Right].ref&&!FixtureNative::context.hand[Right].ref,
        "chest grip release drops original item into world without an inventory slot");
}

void ShoulderCueKeepsOneVisit(){
    Fixture f;f.Pick(Right,1102);
    const auto& reach=MeleeAudio::cueCount[Right][unsigned(MeleeAudio::InventoryCue::AmmoReach)];
    const auto& put=MeleeAudio::cueCount[Right][unsigned(MeleeAudio::InventoryCue::Take)];
    const auto initialReach=reach,initialPut=put;
    auto& wrist=f.raw.hands[Right].pose.position;
    const auto approach=[&](bool inside){wrist[0]=.21f;wrist[1]=inside?.035f:-.25f;wrist[2]=inside?.21f:-.3f;f.Step();};
    approach(false);approach(true);
    Check(reach==initialReach+1,"holster reach cue plays on entry");
    approach(true);
    Check(reach==initialReach+1,"holding the wrist inside stays quiet");
    const auto beforeStow=FixtureNative::commands.size();
    f.Grip(Right,0);
    Check(FixtureNative::commands.size()==beforeStow+1&&
        FixtureNative::commands.back().kind==InteractionGame::Kind::Stow&&
        FixtureNative::commands.back().holsterSlot==Right&&put==initialPut+1,
        "release stores the weapon immediately and plays the success cue");
    FixtureNative::context.holstered[Right]=FixtureNative::context.stored[Right];
    f.Step();
    Check(reach==initialReach+1,"empty hand in the same holster stays quiet after storage");
    approach(false);approach(true);
    Check(reach==initialReach+2,"the next holster visit plays one new cue");
}

#ifdef INTERACTION_RUNTIME_TEST
void EmptyReceiverBeltBeatsPointedPickup(){
    for(const bool empty:{false,true}){
        Fixture f;f.Pick(Right,1103);
        auto& floorGun=f.Add(1104,Left);
        floorGun.pickupReach=.9f;floorGun.weaponPickupScore[Left]=0.f;
        FixtureNative::reloadReaderEnabled=true;
        auto& zone=FixtureNative::reloadSupplyZone;
        zone.radius=.10f;zone.handMask=1u|(empty?InteractionBridge::PrioritySupply:0u);
        for(unsigned a=0;a<3;++a)zone.center[a]=f.pose.wrist[Left].position[a]*.01f;
        f.Step();
        f.Grip(Left,1);
        Check(FixtureNative::context.hand[Left].ref==(empty?0u:1104u),
            "only an empty receiver belt reach wins over a pointed weapon");
    }
}

#endif

void TrackingGapAndNeutralRearm(){
    Fixture f;f.Pick(Left,1201);
    const auto before=FixtureNative::commands.size();
    f.raw.hands[Left].pose.positionValid=f.raw.hands[Left].inputValid=false;f.raw.hands[Left].grip=0;f.Step();
    Check(FixtureNative::commands.size()==before&&FixtureNative::context.hand[Left].ref==1201,"cleared input during lost tracking cannot drop an item");
    Check(f.Owners().ownedMask&1,"lost tracking preserves physical hand ownership for arbitration");
    f.raw.hands[Left].pose.positionValid=f.raw.hands[Left].inputValid=true;f.Grip(Left,1);
    Check(FixtureNative::commands.size()==before,"recovery with grip held does not perform a new action");
    f.Grip(Left,0);
    Check(FixtureNative::commands.size()==before+1&&FixtureNative::commands.back().kind==InteractionGame::Kind::Drop,"a fresh valid grip cycle can drop after tracking recovery");

    for(int hand:{Left,Right})for(bool fromWheel:{false,true}){
        Fixture hidden;
        hidden.Pick(1-hand,1211);
        if(fromWheel){
            auto item=hidden.Add(1212,hand);item.inInventory=true;
            FixtureNative::context.hand[hand]=item;
            FixtureNative::context.quickGripHands=1u<<hand;
        }else hidden.Pick(hand,1212);
        auto& controller=hidden.raw.hands[hand];
        controller.pose.positionValid=false;
        controller.grip=0;
        const auto commands=FixtureNative::commands.size();
        hidden.Step();
        Check(FixtureNative::commands.size()==commands+1,"a current open grip releases while the hand position is occluded");
        const auto& release=FixtureNative::commands.back();
        Check(release.kind==InteractionGame::Kind::Drop&&release.hand==hand&&release.ref==1212&&!release.throwMotion&&
            !release.releaseBasisValid&&!FixtureNative::context.hand[hand].ref&&FixtureNative::context.hand[1-hand].ref==1211,
            "occluded release drops the exact weapon gently and leaves the other hand alone");
        hidden.Step();
        Check(FixtureNative::commands.size()==commands+1,"the release is sent only once");
    }

    Fixture refusal;refusal.Add(1202,Right);FixtureNative::refuseNext=true;refusal.Grip(Right,1);
    Check(!FixtureNative::context.hand[Right].ref&&!refusal.Owners().ownedMask,"native refusal creates no ghost runtime owner");
    const auto denied=FixtureNative::commands.size();refusal.Step();
    Check(FixtureNative::commands.size()==denied,"held grip does not retry a denied native pickup");
    refusal.Grip(Right,0);refusal.Grip(Right,1);
    Check(FixtureNative::context.hand[Right].ref==1202,"a fresh grip cycle retries the denied item safely");
}
void FireUsesActualRefsAndNeutralTriggers(){
    Fixture f;f.Add(1301,Left);f.raw.hands[Left].trigger=1;f.Grip(Left,1);
    Check(f.Fire()==0,"already-held index trigger does not fire a newly acquired weapon");
    f.Step();Check(f.Fire()==0,"reference change requires a fresh index-trigger neutral");
    f.raw.hands[Left].trigger=0;f.Step();f.raw.hands[Left].trigger=1;f.Step();
    Check(f.Fire()==1&&FixtureNative::triggerMasks.back()==1,"left index trigger dispatches the actual left held firearm");
    f.raw.hands[Right].trigger=1;f.Step();Check(f.Fire()==1,"empty right hand cannot fire from its trigger");

    FixtureNative::context.gameplay=false;f.Step();Check(f.Fire()==0,"native menu/gameplay pause ends active firearm dispatch");
    FixtureNative::context.gameplay=true;f.Step();Check(f.Fire()==0,"held trigger does not resume firing when gameplay returns");
    f.raw.hands[Left].trigger=0;f.Step();f.raw.hands[Left].trigger=1;f.Step();Check(f.Fire()==1,"fresh trigger cycle rearms after gameplay pause");

    ++f.calibration;f.Step();Check(f.Fire()==0,"recenter pauses active trigger dispatch");
    f.Step();Check(f.Fire()==0,"held trigger does not resume after recenter");
    f.raw.hands[Left].trigger=0;f.Step();f.raw.hands[Left].trigger=1;f.Step();Check(f.Fire()==1,"fresh trigger cycle rearms after recenter");
    f.focused=false;f.Step();Check(f.Fire()==0&&f.Owners().ownedMask==1,"focus loss stops firing while retaining item owner");
    f.focused=true;f.Step();Check(f.Fire()==0,"held trigger does not fire on focus recovery");
    f.raw.hands[Left].trigger=0;f.Step();
    f.raw.hands[Left].trigger=1;f.Step();Check(f.Fire()==1,"fresh firing after focus recovery uses held ref");
    // If another weapon appears in the native slot, the previous trigger must
    // not fire that new instance, even when the native hand remains occupied.
    auto replacement=f.Add(1302,Left);FixtureNative::context.hand[Left]=replacement;f.Step();f.Step();
    Check(f.Fire()==0,"native item replacement invalidates a previously armed trigger");
    f.raw.hands[Left].trigger=0;f.Step();f.raw.hands[Left].trigger=1;f.Step();Check(f.Fire()==1,"new actual reference can be armed deliberately");
}
void TransferredRifleKeepsPhysicalForegripAndNativeEditorSeed(){
    Fixture f;f.Pick(Right,1397,true);
    f.pose.wrist[Left].position[0]=f.pose.wrist[Right].position[0]+6;
    f.pose.wrist[Left].position[1]=f.pose.wrist[Right].position[1]-4;
    f.pose.wrist[Left].position[2]=f.pose.wrist[Right].position[2]+32;
    f.pose.nativeSupportRef=1397;f.pose.nativeSupportOwner=f.pose.wrist[Right];f.pose.nativeSupportWrist=f.pose.wrist[Left];f.Step();
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
    HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
    const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    // Later solved/animated wrist samples must not redefine the physical
    // fore-end socket while this same weapon remains equipped.
    f.pose.wrist[Left].position[0]+=4;f.pose.wrist[Left].position[2]+=25;
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    // A native hand-slot change retains the exact reference and lifecycle.
    // Its new animation deliberately leaves the right wrist far to the side.
    FixtureNative::context.hand[Left]=FixtureNative::context.hand[Right];FixtureNative::context.hand[Right]={};
    f.pose.weaponGrip[Left]=true;f.pose.weaponGrip[Right]=false;
    f.raw.hands[Left].grip=1;f.raw.hands[Right].grip=0;
    f.pose.wrist[Left].position[0]=-35;f.pose.wrist[Left].position[1]=140;f.pose.wrist[Left].position[2]=40;
    f.pose.wrist[Right].position[0]=35;f.pose.wrist[Right].position[1]=140;f.pose.wrist[Right].position[2]=40;
    f.Step();f.Step();
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    targets[Right].position[0]=targets[Left].position[0]-6;
    targets[Right].position[1]=targets[Left].position[1]-4;
    targets[Right].position[2]=targets[Left].position[2]+36;
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    f.Grip(Right,1);
    Check(InteractionRuntime::Snapshot().owner[Right]==static_cast<unsigned>(InteractionLogic::State::Support),
        "transferred rifle accepts supporting right grip");
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    Check(Near(targets[Right].position[0]-targets[Left].position[0],-6,.002f)&&
        Near(targets[Right].position[1]-targets[Left].position[1],-4,.002f)&&
        Near(targets[Right].position[2]-targets[Left].position[2],36,.002f),
        "left rifle retains the acquired physical fore-end while keeping native anatomy as editor seed");
    GripBridge::State nativeSeed;Check(GripEditor::Read(&nativeSeed)&&nativeSeed.valid,"native fore-end seed is published");
    WeaponGrip::Frame frame{};HandsMath::Transform seeded{};
    Check(WeaponGrip::Wrist(nativeSeed.profile,1,Right,frame,100,seeded)&&Near(seeded.position[0],-6)&&Near(seeded.position[2],32),"direct editor starts with the mirrored right wrist instead of the left wrist position");
    const float expected[9]{0,0,1,0,1,0,1,0,0};
    for(int axis=0;axis<9;++axis)Check(Near(targets[Right].rotation[axis],expected[axis],.002f),
        "support palm preserves the captured physical rotation");
}
void PhysicalSupportAcquisitionNeverSnaps(){
    for(int primary:{Left,Right}){
        const int support=1-primary;Fixture f;f.Pick(primary,1390+primary,true);
        HandsMath::Transform targets[2]{f.pose.wrist[0],f.pose.wrist[1]};
        targets[support]=targets[primary];targets[support].position[0]+=3.455976f;
        targets[support].position[1]-=.975555f;targets[support].position[2]+=22.427721f;
        const HandsMath::Transform before[2]{targets[0],targets[1]};
        HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
        const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());f.Grip(support,1);
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"physical contact fixture acquires support");
        targets[0]=before[0];targets[1]=before[1];const auto now=GetTickCount();
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,now+16);
        for(int h=0;h<2;++h){
            for(int a=0;a<3;++a)Check(Near(targets[h].position[a],before[h].position[a],.002f),"acquisition preserves physical wrist position for either supporting hand");
            for(int a=0;a<9;++a)Check(Near(targets[h].rotation[a],before[h].rotation[a],.002f),"acquisition preserves physical wrist rotation for either supporting hand");}
        Check(Near(rays[primary].direction[0],0,.001f)&&Near(rays[primary].direction[2],1,.001f),"acquisition does not steer the barrel toward an invented support point");
        targets[0]=before[0];targets[1]=before[1];targets[support].position[0]+=10;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,now+32);
        Check(rays[primary].direction[0]>.01f,"moving the acquired physical fore-end still provides two-hand aiming");
    }
}
void NativeSupportGripUsesAuthoredWrist(){
    wchar_t temporary[MAX_PATH]{},directory[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"nsg",0,directory)!=0,"unique native support profile");
    DeleteFileW(directory);CreateDirectoryW(directory,nullptr);
    const std::wstring hands=std::wstring(directory)+L"\\hands.ini",mod=std::wstring(directory)+L"\\mod.ini";
    WritePrivateProfileStringW(L"Features",L"NativeSupportGrip",L"1",mod.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"enable native support pose");
    const std::wstring profiles=std::wstring(directory)+L"\\weapon-grips.ini";
    const std::wstring tuning=std::wstring(directory)+L"\\grip-tuning.ini";
    WritePrivateProfileStringW(L"Live",L"Enabled",L"1",tuning.c_str());
    WritePrivateProfileStringW(L"LeftForegrip",L"RightCm",L"-12",tuning.c_str());
    WritePrivateProfileStringW(L"LeftForegrip",L"RotateYDeg",L"40",tuning.c_str());
    WritePrivateProfileStringW(L"RightForegrip",L"RightCm",L"8",tuning.c_str());
    WritePrivateProfileStringW(L"RightForegrip",L"RotateYDeg",L"-30",tuning.c_str());
    for(bool profiled:{false,true}){
    if(profiled){WeaponGrip::Profile p;p.enabled=1;p.sockets[1].position[2]=.65f;
        FILE* file=_wfopen(profiles.c_str(),L"wb");Check(file!=nullptr,"old manual support profile fixture");
        const auto text=WeaponGrip::Serialize({{25,p}});std::fwrite(text.data(),1,text.size(),file);std::fclose(file);}
    GripEditor::Initialize(directory);
    for(int primary:{Right,Left}){
        Fixture f;const int support=1-primary;const unsigned ref=7500+primary;
        f.Add(ref,Right,true).type=25;f.Grip(Right,1);f.Step();
        Check(FixtureNative::context.hand[Right].ref==ref,"native M14 fixture attaches to the right");
        f.pose.nativeSupportRef=ref;f.pose.nativeSupportOwner=f.pose.wrist[Right];
        f.pose.nativeSupportWrist=f.pose.wrist[Right];f.pose.nativeSupportWrist.position[0]+=6;
        f.pose.nativeSupportWrist.position[1]-=4;f.pose.nativeSupportWrist.position[2]+=32;
        // StateFit's plausible intermediate wrist is not the final native
        // holding pose. AfterPose separately carries the pre-VR late sample.
        f.pose.wrist[Left]=f.pose.wrist[Right];f.pose.wrist[Left].position[0]-=8;
        f.pose.wrist[Left].position[1]+=9;f.pose.wrist[Left].position[2]+=17;
        f.Step();
        HandsMath::Transform targets[2]{f.pose.wrist[0],f.pose.wrist[1]};
        HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
        const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        if(primary==Left){
            FixtureNative::context.hand[Left]=FixtureNative::context.hand[Right];FixtureNative::context.hand[Right]={};
            f.pose.weaponGrip[Left]=true;f.pose.weaponGrip[Right]=false;
            f.raw.hands[Left].grip=1;f.raw.hands[Right].grip=0;f.Step();f.Step();
        }
        targets[primary]=f.pose.wrist[primary];targets[support]=targets[primary];
        targets[support].position[0]+=3;targets[support].position[1]-=1;targets[support].position[2]+=25;
        const auto owner=targets[primary];
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        // AfterPose reports the rendered owner wrist, including an enabled
        // profile's rotation, rather than its untouched animation reference.
        f.pose.wrist[primary]=targets[primary];f.Grip(support,1);
        if(InteractionRuntime::Snapshot().owner[support]!=static_cast<unsigned>(InteractionLogic::State::Support))
            std::fprintf(stderr,"native support case profile=%u primary=%d owner=%u\n",unsigned(profiled),primary,InteractionRuntime::Snapshot().owner[support]);
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"authored pose fixture acquires support");
        targets[primary]=owner;targets[support]=owner;
        targets[support].position[0]+=3;targets[support].position[1]-=1;targets[support].position[2]+=25;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        Check(Near(targets[support].position[0]-targets[primary].position[0],primary==Right?-6.f:2.f,.003f)&&
              Near(targets[support].position[1]-targets[primary].position[1],-4,.003f)&&
              Near(targets[support].position[2]-targets[primary].position[2],32,.003f),
              "either support applies its explicit live offset to the late native wrist despite intermediate StateFit and an old manual profile");
        for(int a=0;a<3;++a)Check(Near(targets[primary].position[a],owner.position[a],.003f),"native support pose leaves trigger wrist fixed");
        const float radians=(primary==Right?40.f:-30.f)*.01745329252f;
        for(int a=0;a<9;++a){
            const int row=a/3,axis=a%3;
            float expected[3]{};
            for(int k=0;k<3;++k)expected[k]=(primary==Right?1.f:(k==0?-1.f:1.f)*(row==1?-1.f:1.f))*f.pose.nativeSupportWrist.rotation[row*3+k];
            const float rotated[]{expected[0]*std::cos(radians)+expected[2]*std::sin(radians),expected[1],
                expected[2]*std::cos(radians)-expected[0]*std::sin(radians)};
            Check(Near(targets[support].rotation[a],rotated[axis],.003f),
                "authored M14 wrist mirrors anatomy before deliberate live rotation");
        }
        Check(Near(rays[primary].direction[0],0,.001f)&&Near(rays[primary].direction[2],1,.001f),"visual snap does not steer the barrel");
        const auto snapped=targets[support];
        targets[primary]=owner;targets[support]=owner;
        targets[support].position[0]+=6;targets[support].position[1]-=2;targets[support].position[2]+=50;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        for(int a=0;a<3;++a)Check(Near(targets[support].position[a],snapped.position[a],.003f),
            "moving the controller beyond the initial snap radius retains the chosen native contact");
        for(int a=0;a<9;++a)Check(Near(targets[support].rotation[a],snapped.rotation[a],.003f),
            "a distant raw controller does not replace authored orientation with Touch roll");
        f.Grip(support,0);
        targets[primary]=owner;targets[support]=snapped;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        f.pose.wrist[primary]=targets[primary];f.Grip(support,1);
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),
              "regrip uses the authored visual fore-end even with an old distant manual profile");
        if(profiled&&primary==Left){
            WeaponGrip::Profile custom;custom.enabled=1;
            custom.sockets[1].hands[Right].offset[0]=.025f;
            custom.sockets[1].hands[Right].angles[0]=41;
            FILE* file=_wfopen(profiles.c_str(),L"wb");Check(file!=nullptr,"custom right foregrip fixture");
            const auto text=WeaponGrip::Serialize({{25,custom}});std::fwrite(text.data(),1,text.size(),file);std::fclose(file);
            WritePrivateProfileStringW(L"Live",L"Enabled",L"0",tuning.c_str());GripEditor::Initialize(directory);
            targets[Left]=owner;targets[Right]=snapped;
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
            WeaponGrip::Frame weapon{};std::memcpy(weapon.origin,owner.position,sizeof(weapon.origin));
            HandsMath::Transform expected{};Check(WeaponGrip::Wrist(custom,1,Right,weapon,100,expected),"resolve requested custom right M14 pose");
            for(int a=0;a<3;++a)Check(Near(targets[Right].position[a],expected.position[a],.003f),"native grip leaves explicit right position intact");
            for(int a=0;a<9;++a)Check(Near(targets[Right].rotation[a],expected.rotation[a],.003f),"native grip leaves explicit right wrist rotation intact");
            continue;
        }
        ++f.pose.weaponVariant[primary];targets[primary]=owner;targets[support]=owner;
        targets[support].position[0]+=3;targets[support].position[1]-=1;targets[support].position[2]+=25;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        Check(Near(targets[support].position[2]-targets[primary].position[2],25.f,.003f),"changed upgrades and distant saved sockets retain the acquired real fore-end instead of placing the wrist in air");
    }
    }
    DeleteFileW(profiles.c_str());DeleteFileW(tuning.c_str());DeleteFileW(mod.c_str());RemoveDirectoryW(directory);
    GripEditor::Initialize(L"C:\\__codex_runtime_fixture_missing_7d30b923");
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"restore physical support defaults");
}
void DirectLeftRifleUsesRightForegripAnatomy(){
    wchar_t temporary[MAX_PATH]{},directory[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"fgl",0,directory)!=0,"unique foregrip fixture");
    DeleteFileW(directory);CreateDirectoryW(directory,nullptr);
    const std::wstring profiles=std::wstring(directory)+L"\\weapon-grips.ini";
    for(bool profiled:{false,true}){
    if(profiled){
        WeaponGrip::Profile profile;profile.enabled=1;profile.sockets[1].position[1]=-.038f;
        auto& right=profile.sockets[1].hands[Right];right.offset[0]=.035f;right.angles[2]=-45.f;
        FILE* file=_wfopen(profiles.c_str(),L"wb");Check(file!=nullptr,"saved M14 foregrip fixture");
        const auto text=WeaponGrip::Serialize({{25,profile}});std::fwrite(text.data(),1,text.size(),file);std::fclose(file);
    }
    GripEditor::Initialize(directory);
    Fixture f;
    f.Add(7525,Left,true).type=25;f.Grip(Left,1);f.Step();
    Check(FixtureNative::context.hand[Left].ref==7525,"direct left M14 fixture attaches without a right-hand sample");
    f.pose.weaponModelGripValid[Left]=true;
    f.pose.weaponReach[Left]=63;
    std::memcpy(f.pose.weaponModelGrip[Left].rotation,Glacier,sizeof(Glacier));
    f.pose.wrist[Right]=f.pose.wrist[Left];f.pose.wrist[Right].position[2]+=30;
    HandsMath::Transform targets[2]{};
    auto adjust=[&]{
        targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
        HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
        const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        Check(Near(rays[Left].direction[0],0,.002f)&&Near(rays[Left].direction[2],1,.002f),"right visual foregrip cannot steer the left trigger wrist");
    };
    adjust();f.Grip(Right,1);
    Check(InteractionRuntime::Snapshot().owner[Right]==static_cast<unsigned>(InteractionLogic::State::Support),"right foregrip acquires on a direct left M14 pickup");
    adjust();
    for(int a=0;a<3;++a)Check(Near(targets[Left].position[a],f.pose.wrist[Left].position[a],.002f),"left trigger contact stays fixed");
    Check(Near(targets[Right].position[0]-targets[Left].position[0],3.5f,.002f)&&
        Near(targets[Right].position[1]-targets[Left].position[1],-3.8f,.002f)&&
        Near(targets[Right].position[2]-targets[Left].position[2],30,.002f),"fallback support wrist wraps under the fore-end from its right side");
    if(!profiled)Check(Near(targets[Right].rotation[1],1,.002f)&&targets[Right].rotation[6]<-.8f&&targets[Right].rotation[5]>.8f,
        "right palm faces up, fingers point inward and its thumb points towards the muzzle");
    const auto acquired=targets[Right];
    for(float travel:{22.f,-17.f,0.f}){
        f.pose.wrist[Right].position[2]=f.pose.wrist[Left].position[2]+30+travel;
        adjust();
        for(int a=0;a<3;++a)Check(Near(targets[Right].position[a],acquired.position[a],.003f),
            "controller extension or pull-in cannot slide the visible palm along the gun");
        for(int a=0;a<9;++a)Check(Near(targets[Right].rotation[a],acquired.rotation[a],.003f),
            "locked foregrip orientation stays in the weapon frame");
    }
    const float entry[3][3]{{0,0,17},{18,0,0},{-10,10,3}};
    for(const auto& offset:entry){
        f.Grip(Right,0);
        f.pose.wrist[Right]=f.pose.wrist[Left];f.pose.wrist[Right].position[2]+=30;
        for(int a=0;a<3;++a)f.pose.wrist[Right].position[a]+=offset[a];
        adjust();f.Grip(Right,1);
        Check(InteractionRuntime::Snapshot().owner[Right]==static_cast<unsigned>(InteractionLogic::State::Support),"foregrip accepts each assisted entry position");
        adjust();
        for(int a=0;a<3;++a)Check(Near(targets[Right].position[a],acquired.position[a],.003f),
            "foregrip snaps to the same weapon contact from all assisted entry positions");
    }
    }
    GripEditor::Initialize(L"C:\\__codex_runtime_fixture_missing_7d30b923");
    DeleteFileW(profiles.c_str());RemoveDirectoryW(directory);
}
void ForegripUsesActiveNativePartForEitherHand(){
    using Kind=HandsAim::ForegripModel::Kind;
    for(const int owner:{Left,Right}){
        Fixture f;const int support=1-owner;const std::uint32_t ref=7616+owner;
        f.Add(ref,owner,true).type=6;f.Grip(owner,1);f.Step();
        Check(FixtureNative::context.hand[owner].ref==ref,"M4 fixture acquires the native rifle");
        f.pose.weaponModelGripValid[owner]=f.pose.wristAttacherOffsetValid[owner]=true;
        f.pose.weaponReach[owner]=53;
        f.pose.weaponVariant[owner]=11;
        std::memcpy(f.pose.weaponModelGrip[owner].rotation,Glacier,sizeof(Glacier));
        f.pose.weaponForegrip[owner]={Kind::Handguard,{1.8f,8,31},{3.3f,3.3f,8.5f}};
        FixtureNative::renderedRef[owner]=ref;
        auto& rendered=FixtureNative::renderedHeld[owner];rendered=f.pose.wrist[owner];rendered.position[1]+=5;
        f.pose.wrist[support]=f.pose.wrist[owner];f.pose.wrist[support].position[2]+=31;
        HandsMath::Transform targets[2]{};
        auto adjust=[&]{
            targets[owner]=f.pose.wrist[owner];targets[support]=f.pose.wrist[support];
            HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
            const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        };
        adjust();f.Step();f.Grip(support,1);adjust();
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),
            "the real handguard contact is reachable with either controller");
        auto contact=[&]{
            float wrist[3]{};for(int a=0;a<3;++a)wrist[a]=targets[support].position[a]-targets[owner].position[a];
            return HandPalm::Center<InteractionMath::Vec3>(targets[support].rotation,wrist,100);
        };
        const auto stock=contact();const float side=support==Right?1.f:-1.f;
        Check(Near(stock.x,.018f+side*.36f*.033f,.0005f)&&Near(stock.y,.090f,.0005f)&&Near(stock.z,.31f,.0181f)&&
            Near(targets[support].rotation[1],.9539392f,.001f)&&targets[support].rotation[8]>.75f,
            "stock support palm follows the rendered weapon pivot and reaches under the wood");
        f.pose.weaponVariant[owner]=12;
        f.pose.weaponForegrip[owner]={Kind::Vertical,{1.8f,1.9f,24},{1.7f,5.7f,4.7f}};
        adjust();const auto upgraded=contact();
        Check(Near(upgraded.x,.018f+side*.017f,.0005f)&&Near(upgraded.y,.019f,.0161f)&&Near(upgraded.z,.24f,.0005f)&&
            Near(targets[support].rotation[0],-side,.001f)&&Near(targets[support].rotation[4],side,.001f),
            "the active vertical grip moves the contact onto its side and exchanges glove anatomy");
        for(const float rawOffset:{-.14f,.16f}){
            f.pose.wrist[support].position[2]=f.pose.wrist[owner].position[2]+(31+rawOffset*100);
            adjust();const auto held=contact();
            Check(Near(held.x,upgraded.x,.0005f)&&Near(held.y,upgraded.y,.0005f)&&Near(held.z,upgraded.z,.0005f),
                "tracked wrist motion keeps the chosen vertical contact on the gun");
        }
    }
}
#ifdef INTERACTION_RUNTIME_TEST
void ReloadModeReturnsOnlyFormerForegrip(){
    for(int owner:{Left,Right})for(bool buttonMode:{false,true})for(unsigned scenario=0;scenario<7;++scenario){
        Fixture f;const int support=1-owner;const unsigned bit=1u<<support,ref=7400u+owner;
        f.Pick(owner,ref,true);
        HandsMath::Transform physical[2]{f.pose.wrist[0],f.pose.wrist[1]},targets[2]{};
        physical[support]=physical[owner];physical[support].position[2]+=30;
        HandsAim::Ray rays[2]{};const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        auto adjust=[&](){for(int h=0;h<2;++h){targets[h]=physical[h];rays[h]={};rays[h].active=true;rays[h].direction[2]=1;}
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
            f.pose.wrist[0]=targets[0];f.pose.wrist[1]=targets[1];};
        if(scenario==6){FixtureNative::reloadReaderEnabled=true;FixtureNative::reloadReservedMask=bit;}
        adjust();f.Grip(support,1);
        Check((InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support))==(scenario!=6),"reload return records only an actual prior foregrip for either hand");
        FixtureNative::reloadReaderEnabled=true;FixtureNative::reloadReservedMask=bit;
        FixtureNative::reloadMechanismMask=scenario==1?0:bit;
        f.raw.hands[Right].buttons=buttonMode?1u:0u;adjust();f.Step();
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Empty),"reload mechanism preempts former foregrip without detaching gun");
        Check(!InteractionRuntime::Snapshot().grabAllowed[support],"reserved reload hand remains blocked");
        if(scenario==2){physical[support].position[0]+=80;adjust();}
        if(scenario==3){f.focused=false;f.Step();f.focused=true;}
        if(scenario==4){++f.calibration;f.Step();}
        if(scenario==5){FixtureNative::context.hand[owner].ref=ref+100;FixtureNative::context.hand[owner].object+=100;}
        f.raw.hands[Right].buttons=0;adjust();f.Step();
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Empty),"A release waits for reload's ownership receipt to clear");
        FixtureNative::reloadReservedMask=FixtureNative::reloadMechanismMask=0;
        const auto before=FixtureNative::commands.size();
        // A nearby floor pickup must not replace the exact returning support.
        if(scenario==0)f.Add(ref+200,support);
        adjust();f.Step();
        const bool returned=InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support);
        Check(returned==(scenario==0),"only verified mechanism/A-release with same gun and fresh in-zone grip can return support");
        Check(FixtureNative::commands.size()==before,"support restoration never dispatches pickup, transfer or drop");
        if(scenario==0){adjust();f.Step();Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"returned foregrip survives continued grip without resqueeze");}
    }
    FixtureNative::reloadReaderEnabled=false;
}
#endif
void SupportReleaseRestoresTriggerAim(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{},profiles[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    Check(GetTempFileNameW(temp,L"gar",0,folder)&&DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr),"aim release fixture directory");
    swprintf(profiles,MAX_PATH,L"%ls\\weapon-grips.ini",folder);
    for(bool profiled:{false,true}){
      if(profiled){WeaponGrip::Profile p;p.enabled=1;p.sockets[1].position[2]=.30f;
        FILE* file=_wfopen(profiles,L"wb");Check(file!=nullptr,"aim release profile file");
        const auto text=WeaponGrip::Serialize({{4,p}});std::fwrite(text.data(),1,text.size(),file);std::fclose(file);}
      GripEditor::Initialize(folder);
      for(int owner:{Left,Right}){
        Fixture f;const int support=1-owner;f.Pick(owner,1370+owner,true);
        HandsMath::Transform physical[2]{f.pose.wrist[0],f.pose.wrist[1]},targets[2]{};
        physical[support]=physical[owner];physical[support].position[2]+=30;
        HandsAim::Ray rays[2]{};const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        float yaw=0;
        auto adjust=[&](DWORD now){for(int h=0;h<2;++h){targets[h]=physical[h];rays[h]={};rays[h].active=true;rays[h].direction[0]=std::sin(yaw);rays[h].direction[2]=std::cos(yaw);}
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,now);
            f.pose.wrist[0]=targets[0];f.pose.wrist[1]=targets[1];InteractionRuntime::AfterPose(f.pose,nullptr);};
        adjust(GetTickCount());const auto baseline=targets[owner];const auto baselineRay=rays[owner];
        const auto foregrip=physical[support];
        for(int cycle=0;cycle<4;++cycle){
            physical[support]=foregrip;adjust(GetTickCount());f.Grip(support,1);
            Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"repeated foregrip acquisition remains support");
            adjust(GetTickCount());physical[support].position[0]+=cycle%2?-12:15;
            for(int i=0;i<3;++i){Sleep(12);adjust(GetTickCount());f.Step();}
            Check(std::fabs(rays[owner].direction[0]-baselineRay.direction[0])>.01f,"moving the held foregrip still steers two-hand aim");
            f.Grip(support,0);adjust(GetTickCount());
            for(int a=0;a<9;++a)Check(Near(targets[owner].rotation[a],baseline.rotation[a],.002f),"support release removes the two-hand angle from the trigger wrist");
            for(int a=0;a<3;++a){Check(Near(rays[owner].direction[a],baselineRay.direction[a],.002f),"support release restores controller muzzle aim without permanent skew");
                Check(Near(targets[owner].position[a],baseline.position[a],.002f),"support motion never shifts the trigger grip anchor");}
            physical[support].position[0]+=35;adjust(GetTickCount());
            for(int a=0;a<9;++a)Check(Near(targets[owner].rotation[a],baseline.rotation[a],.002f),"the released free hand cannot steer the held weapon");
        }
        yaw=.35f;for(int row=0;row<3;++row){const float x=physical[owner].rotation[row*3],z=physical[owner].rotation[row*3+2];
            physical[owner].rotation[row*3]=x*std::cos(yaw)+z*std::sin(yaw);physical[owner].rotation[row*3+2]=-x*std::sin(yaw)+z*std::cos(yaw);}
        adjust(GetTickCount());
        Check(Near(rays[owner].direction[0],std::sin(yaw),.002f)&&Near(rays[owner].direction[2],std::cos(yaw),.002f),"one-hand aim follows fresh controller rotation after repeated support releases");
        for(int row=0;row<3;++row){const float x=baseline.rotation[row*3],z=baseline.rotation[row*3+2];
            Check(Near(targets[owner].rotation[row*3],x*std::cos(yaw)+z*std::sin(yaw),.002f)&&Near(targets[owner].rotation[row*3+2],-x*std::sin(yaw)+z*std::cos(yaw),.002f),"trigger wrist follows the controller without a retained support angle");}
      }
    }
    GripEditor::Initialize(folder);DeleteFileW(profiles);wchar_t status[MAX_PATH]{};swprintf(status,MAX_PATH,L"%ls\\grip-tuning-status.ini",folder);DeleteFileW(status);
    Check(RemoveDirectoryW(folder),"aim release fixture cleanup");
}
void ProfiledSupportRecenterDoesNotReuseAim(){
    wchar_t temporary[MAX_PATH]{},directory[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"par",0,directory)&&DeleteFileW(directory)&&CreateDirectoryW(directory,nullptr),"profiled support recenter fixture directory");
    const std::wstring profiles=std::wstring(directory)+L"\\weapon-grips.ini";
    WeaponGrip::Profile profile;profile.enabled=1;
    profile.sockets[1].hands[Left].angles[2]=33;
    FILE* file=_wfopen(profiles.c_str(),L"wb");Check(file!=nullptr,"profiled support recenter profile");
    const auto text=WeaponGrip::Serialize({{4,profile}});std::fwrite(text.data(),1,text.size(),file);std::fclose(file);
    GripEditor::Initialize(directory);
    for(int owner:{Left,Right}){
        Fixture f;const int support=1-owner;f.Pick(owner,7380+owner,true);
        HandsMath::Transform physical[2]{f.pose.wrist[0],f.pose.wrist[1]},targets[2]{};
        physical[support]=physical[owner];physical[support].position[2]+=30;
        const float wristRoll[]{0,0,1,-.6f,.8f,0,.8f,.6f,0};
        std::memcpy(physical[support].rotation,wristRoll,sizeof(wristRoll));
        HandsAim::Ray rays[2]{};const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        auto adjust=[&](){for(int h=0;h<2;++h){targets[h]=physical[h];rays[h]={};rays[h].active=true;rays[h].direction[2]=1;}
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
            f.pose.wrist[0]=targets[0];f.pose.wrist[1]=targets[1];};
        adjust();const auto baseline=targets[owner];f.Grip(support,1);adjust();
        Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),
            "both hands can acquire the saved fore-end socket");
        HandsMath::Transform expected{};WeaponGrip::Frame weapon{};
        std::memcpy(weapon.origin,baseline.position,sizeof(weapon.origin));
        Check(WeaponGrip::Wrist(profile,1,support,weapon,100,expected),"build saved or mirrored support wrist");
        for(int a=0;a<9;++a)Check(Near(targets[support].rotation[a],expected.rotation[a],.002f),
            "the supporting wrist uses its own calibration or mirrors the opposite calibration");
        for(int a=0;a<3;++a)Check(Near(targets[support].position[a],expected.position[a],.002f),
            "both wrist rotations use the same calibrated fore-end socket");
        physical[support].position[0]+=12;
        for(unsigned i=0;i<3;++i){Sleep(12);adjust();f.Step();}
        Check(std::fabs(rays[owner].direction[0])>.01f,"profiled fore-end motion still steers the supported firearm");
        // A new tracking frame/reference can reach the render callback before
        // the worker has replaced its previous, still-fresh ownership session.
        physical[support].position[0]-=12;++f.calibration;f.Stamp();
        InteractionRuntime::Observe(f.raw,true,true,true,f.calibration);
        adjust();
        Check(Near(rays[owner].direction[0],0,.002f)&&Near(rays[owner].direction[2],1,.002f),"profiled fore-end never carries its old lateral aim across a tracking recenter");
        for(unsigned a=0;a<3;++a)Check(Near(targets[owner].position[a],baseline.position[a],.002f),"recenter leaves the profiled firearm trigger anchor fixed");
    }
    GripEditor::Initialize(L"C:\\__codex_runtime_fixture_missing_7d30b923");DeleteFileW(profiles.c_str());
    const auto status=std::wstring(directory)+L"\\grip-tuning-status.ini";DeleteFileW(status.c_str());
    Check(RemoveDirectoryW(directory),"profiled support recenter fixture cleanup");
}
void LiveForegripCorrectionsDoNotMoveWeapon(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{},ini[MAX_PATH]{},status[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    Check(GetTempFileNameW(temp,L"glt",0,folder)!=0,"unique live fixture path");
    Check(DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr),"live fixture folder");
    swprintf(ini,MAX_PATH,L"%ls\\grip-tuning.ini",folder);swprintf(status,MAX_PATH,L"%ls\\grip-tuning-status.ini",folder);
    auto write=[&](int left,int right){FILE* f=_wfopen(ini,L"wb");Check(f!=nullptr,"live fixture ini");std::fprintf(f,"[LeftForegrip]\nRightCm=%d\nRotateZDeg=17\n[RightForegrip]\nRightCm=%d\nRotateZDeg=17\n",left,right);std::fclose(f);};
    for(int primary:{Left,Right}){
        write(2,-3);GripEditor::Initialize(folder);const int support=1-primary;
        Fixture f;f.Pick(primary,1380+primary,true);
        HandsMath::Transform physical[2]{f.pose.wrist[0],f.pose.wrist[1]},targets[2]{};
        physical[support]=physical[primary];physical[support].position[2]+=30;
        HandsAim::Ray rays[2]{};const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        auto adjust=[&](){for(int h=0;h<2;++h){targets[h]=physical[h];rays[h]={};rays[h].active=true;rays[h].direction[2]=1;}
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
            for(int h=0;h<2;++h)f.pose.wrist[h]=targets[h];};
        adjust();f.Grip(support,1);adjust();
        Check(Near(targets[support].position[0]-physical[support].position[0],support==Left?2.f:-3.f),"live ini selects anatomical support hand");
        Check(Near(rays[primary].direction[0],0)&&Near(rays[primary].direction[2],1),"visual tuning cannot steer the muzzle");
        for(int a=0;a<3;++a)Check(Near(targets[primary].position[a],physical[primary].position[a]),"support tuning leaves owner anchor intact");
        write(7,8);for(int i=0;i<20;++i){Sleep(15);adjust();f.Step();GripEditor::Tick();}adjust();
        Check(Near(targets[support].position[0]-physical[support].position[0],support==Left?7.f:8.f),"live save changes the currently held fore-end without releasing grip");
        adjust();Check(Near(targets[support].position[0]-physical[support].position[0],support==Left?7.f:8.f),"live render correction never accumulates");
        write(20,20);for(int i=0;i<20;++i){Sleep(15);adjust();f.Step();GripEditor::Tick();}adjust();
        f.Grip(primary,0);f.pose.weaponGrip[primary]=false;f.pose.weaponGrip[support]=true;adjust();
        Check(Near(targets[support].position[0]-physical[support].position[0],20.f),"live correction follows fore-end after native ownership transfer");
        float offset[3]{},basis[9]{};Check(HandsGame::testCalibrationAttachment(f.pose.player,support,1380+primary,offset,basis,nullptr),"tuned fore-end owner supplies native attachment counter-transform");
        // Compose the compensated native anchor back into world space.
        WeaponGrip::Frame visual{};std::memcpy(visual.origin,targets[support].position,sizeof(visual.origin));std::memcpy(visual.basis,targets[support].rotation,sizeof(visual.basis));
        float actual[3]{};WeaponGrip::Point(visual,offset,1,actual);
        for(int a=0;a<3;++a)Check(Near(actual[a],physical[primary].position[a],.003f),"visual owner correction retains the original rendered handle location");
        // Publish the corrected visual wrist, as the real final IK pass does.
        f.pose.wrist[support]=targets[support];f.Grip(primary,1);
        Check(InteractionRuntime::Snapshot().owner[primary]==static_cast<unsigned>(InteractionLogic::State::Support),"large visual fore-end correction cannot move the physical handle pickup zone");
    }
    DeleteFileW(ini);DeleteFileW(status);GripEditor::Initialize(folder);Check(RemoveDirectoryW(folder),"live fixture cleanup");
}
void WorldRiflePickupAlwaysUsesTriggerSocket(){
    Fixture f;auto& gun=f.Add(1395,Right,true);
    gun.extended=gun.gripSockets=true;
    std::memcpy(gun.grabEnd,gun.world.position,sizeof(gun.grabEnd));gun.grabEnd[2]+=40;
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};targets[Right].position[2]+=40;
    HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
    const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    f.Grip(Right,1);f.pose.weaponGrip[Right]=true;
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    float offset[3]{};
    Check(InteractionRuntime::ReadAttachmentOffset(f.pose.player,Right,1395,offset,nullptr)&&Near(offset[2],0,.002f),
        "world pickup near the fore-end still attaches the trigger handle to the picking hand");
    f.raw.hands[Right].trigger=0;f.Step();f.raw.hands[Right].trigger=1;f.Step();
    Check(f.Fire()==(1u<<Right),"world pickup reaches the trigger even when the floor contact was near the muzzle");
}
void ForegripOwnerKeepsSolvedContact(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{},ini[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    Check(GetTempFileNameW(temp,L"gct",0,folder)!=0,"unique contact fixture path");
    Check(DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr),"contact fixture folder");
    swprintf(ini,MAX_PATH,L"%ls\\grip-tuning.ini",folder);
    FILE* stream=_wfopen(ini,L"wb");Check(stream!=nullptr,"contact fixture ini");
    std::fputs("[LeftForegrip]\nRightCm=-12\nUpCm=2\nRotateYDeg=40\n[RightForegrip]\nRightCm=8\nUpCm=-1\nRotateYDeg=-30\n",stream);std::fclose(stream);
    wchar_t profiles[MAX_PATH]{};swprintf(profiles,MAX_PATH,L"%ls\\weapon-grips.ini",folder);
    for(bool profiled:{false,true}){
      if(profiled){WeaponGrip::Profile profile;profile.enabled=1;profile.sockets[1].position[0]=.03f;profile.sockets[1].position[1]=-.02f;
        profile.sockets[1].hands[Left].offset[0]=.02f;profile.sockets[1].hands[Right].offset[0]=-.03f;
        profile.sockets[1].hands[Left].angles[0]=13;profile.sockets[1].hands[Right].angles[1]=-9;
        stream=_wfopen(profiles,L"wb");Check(stream!=nullptr,"contact profile ini");const auto text=WeaponGrip::Serialize({{4,profile}});std::fwrite(text.data(),1,text.size(),stream);std::fclose(stream);}
      GripEditor::Initialize(folder);
       for(int owner:{Left,Right})for(int scenario:{0,1,2,3,4,5,6}){
         const bool finalPoseError=scenario==1;bool distortFinalRotation=false,coupledReach=false;
        Fixture f;const int support=1-owner;f.Pick(owner,1390+owner,true);
         if(scenario==6)for(int h=0;h<2;++h){
             f.pose.weaponModelGripValid[h]=true;f.pose.weaponReach[h]=63;
             std::memcpy(f.pose.weaponModelGrip[h].rotation,Glacier,sizeof(Glacier));
         }
        HandsMath::Transform physical[2]{f.pose.wrist[0],f.pose.wrist[1]},targets[2]{};
        physical[support]=physical[owner];physical[support].position[2]+=30;
        if(scenario==4){
            // Measured WA2000 rig: the same 2 cm attacher translation points
            // in opposite weapon-local directions for left and right wrists.
            const float axes[2][9]{{1,0,0,0,-1,0,0,0,-1},{-1,0,0,0,1,0,0,0,-1}};
            const float offsets[2][3]{{-.13832511f,.52870482f,1.99805999f},{0,0,2.00000405f}};
            for(int h=0;h<2;++h){std::memcpy(f.pose.gripAxes[h],axes[h],sizeof(axes[h]));
                std::memcpy(f.pose.wristAttacherOffset[h],offsets[h],sizeof(offsets[h]));f.pose.wristAttacherOffsetValid[h]=true;
                WeaponGrip::Frame frame{};HandsMath::Transform native{};Check(WeaponGrip::NativeWrist(axes[h],frame,native),"native WA2000 wrist axes");std::memcpy(physical[h].rotation,native.rotation,sizeof(native.rotation));}
        }
        HandsAim::Ray rays[2]{};const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        auto adjust=[&]{for(int h=0;h<2;++h){targets[h]=physical[h];rays[h]={};rays[h].active=true;rays[h].direction[2]=1;
                 if(scenario==2){const float yaw=h==Left?-.06f:.08f;rays[h].direction[0]=std::sin(yaw);rays[h].direction[2]=std::cos(yaw);}
                 if(scenario==5&&!f.pose.weaponGrip[h]){
                     const float unequipped[9]{1,0,0,0,1,0,0,0,-1};std::memcpy(targets[h].rotation,unequipped,sizeof(unequipped));
                 }}
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
            for(int h=0;h<2;++h){f.pose.wrist[h]=targets[h];
                 if(coupledReach){f.pose.wrist[h].position[1]+=4;f.pose.wrist[h].position[2]-=27;}
                // A bounded arm solve can stop short of its requested wrist.
                if(finalPoseError)f.pose.wrist[h].position[2]=std::min(f.pose.wrist[h].position[2],physical[h].position[2]-(h==Left?1.5f:2.5f));}
            if(scenario==3&&distortFinalRotation)for(auto& wrist:f.pose.wrist){
                const float yaw=std::atan2(wrist.rotation[0],wrist.rotation[2]),angle=std::clamp(yaw,-.04f,.04f)-yaw;
                for(int row=0;row<3;++row){const float x=wrist.rotation[row*3],z=wrist.rotation[row*3+2];
                    wrist.rotation[row*3]=x*std::cos(angle)+z*std::sin(angle);wrist.rotation[row*3+2]=-x*std::sin(angle)+z*std::cos(angle);}}
            InteractionRuntime::AfterPose(f.pose,nullptr);};
        adjust();f.Grip(support,1);adjust();
        distortFinalRotation=true;
         if(scenario!=6){physical[support].position[0]+=12;physical[support].position[1]+=6;}
         coupledReach=scenario==6;Sleep(12);adjust();
        auto anchor=[&](int hand,float out[3]){float offset[3]{},basis[9]{};
            const bool calibrated=HandsGame::testCalibrationAttachment(f.pose.player,hand,1390+owner,offset,basis,nullptr);
            if(!calibrated)
                InteractionRuntime::ReadAttachmentOffset(f.pose.player,hand,1390+owner,offset,nullptr);
            WeaponGrip::Frame visual{};std::memcpy(visual.origin,f.pose.wrist[hand].position,sizeof(visual.origin));std::memcpy(visual.basis,f.pose.wrist[hand].rotation,sizeof(visual.basis));WeaponGrip::Point(visual,offset,1,out);
            if(f.pose.wristAttacherOffsetValid[hand]){auto native=visual;float rest[3]{};
                if(calibrated)for(int row=0;row<3;++row)WeaponGrip::Vector(visual,basis+row*3,native.basis+row*3);
                WeaponGrip::Vector(native,f.pose.wristAttacherOffset[hand],rest);for(int a=0;a<3;++a)out[a]+=rest[a];}};
        auto actualAim=[&](int hand,float out[3]){WeaponGrip::Frame before{},after{};float local[3]{};
            std::memcpy(before.basis,targets[hand].rotation,sizeof(before.basis));std::memcpy(after.basis,f.pose.wrist[hand].rotation,sizeof(after.basis));
            WeaponGrip::Local(before,rays[hand].direction,local);WeaponGrip::Vector(after,local,out);};
         const auto before=f.pose.wrist[support],originalTrigger=f.pose.wrist[owner];
         float aim[3]{},weaponBefore[3]{};actualAim(owner,aim);anchor(owner,weaponBefore);
        f.Grip(owner,0);Check(FixtureNative::context.hand[support].ref==1390u+owner,"foregrip becomes native owner");
         coupledReach=false;
        f.pose.weaponGrip[owner]=false;f.pose.weaponGrip[support]=true;adjust();
        for(int a=0;a<3;++a)Check(Near(f.pose.wrist[support].position[a],before.position[a],.003f),"remaining foregrip wrist keeps its solved contact on ownership change");
        for(int a=0;a<9;++a)Check(Near(f.pose.wrist[support].rotation[a],before.rotation[a],.003f),"remaining foregrip wrist keeps its solved rotation on ownership change");
        float weaponAfter[3]{},aimAfter[3]{};anchor(support,weaponAfter);actualAim(support,aimAfter);
        for(int a=0;a<3;++a){Check(Near(weaponAfter[a],weaponBefore[a],.003f),"contact transfer keeps the native weapon anchor");
            Check(Near(aimAfter[a],aim[a],.003f),"contact transfer keeps the muzzle direction");}
        f.Grip(owner,1);Check(InteractionRuntime::Snapshot().owner[owner]==static_cast<unsigned>(InteractionLogic::State::Support),"original trigger grip remains available");adjust();
         if(scenario==5){
             for(int a=0;a<3;++a)Check(Near(f.pose.wrist[owner].position[a],originalTrigger.position[a],.003f),"regrabbing while the other hand owns the gun lands the original trigger contact");
             for(int a=0;a<9;++a)Check(Near(f.pose.wrist[owner].rotation[a],originalTrigger.rotation[a],.003f),"the trigger wrist stays in its native gun-specific axes despite the unequipped controller grip basis");
         }
        for(int a=0;a<3;++a)Check(Near(f.pose.wrist[support].position[a],before.position[a],.003f),"trigger regrip cannot move the remaining foregrip contact");
        const auto triggerBefore=f.pose.wrist[owner];float beforeRelease[3]{};anchor(support,beforeRelease);f.Grip(support,0);
        Check(FixtureNative::context.hand[owner].ref==1390u+owner,"release of foregrip returns native ownership to trigger");
        f.pose.weaponGrip[owner]=true;f.pose.weaponGrip[support]=false;adjust();
        for(int a=0;a<3;++a)Check(Near(f.pose.wrist[owner].position[a],triggerBefore.position[a],.003f),"returning to the trigger preserves the solved wrist in all axes");
        for(int a=0;a<9;++a)Check(Near(f.pose.wrist[owner].rotation[a],triggerBefore.rotation[a],.003f),"trigger wrist keeps its solved rotation on return transfer");
        anchor(owner,weaponAfter);for(int a=0;a<3;++a)
            Check(Near(weaponAfter[a],beforeRelease[a],.003f),"the visible weapon retains position when the support constraint opens");
        if(scenario!=3){f.Grip(support,1);Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),
            "foregrip can be acquired again after ownership returns to trigger handle");
        f.Grip(support,0);}
      }
    }
    GripEditor::Initialize(folder);DeleteFileW(ini);DeleteFileW(profiles);swprintf(ini,MAX_PATH,L"%ls\\grip-tuning-status.ini",folder);DeleteFileW(ini);
    Check(RemoveDirectoryW(folder),"contact fixture cleanup");
}
void HandoffPreservesRenderedForegripSocket(){
    Fixture f;f.Pick(Right,1396,true);
    f.pose.wrist[Left]=f.pose.wrist[Right];
    f.pose.wrist[Left].position[0]+=6;
    f.pose.wrist[Left].position[1]-=4;
    f.pose.wrist[Left].position[2]+=30;
    const float acrossBarrel[9]{1,0,0,0,1,0,0,0,-1};
    std::memcpy(f.pose.wrist[Left].rotation,acrossBarrel,sizeof(acrossBarrel));
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
    HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
    rays[Left].direction[0]=1;rays[Left].direction[2]=0;
    const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    f.Grip(Left,1);
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    const auto beforeHandle=targets[Right];const auto beforeForegrip=targets[Left];
    // Changing Touch roll cannot rotate the palm around a fixed native wrist.
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    const float touchRoll[9]{0,0,1,0,1,0,1,0,0};std::memcpy(targets[Left].rotation,touchRoll,sizeof(touchRoll));
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    for(int a=0;a<9;++a)Check(Near(targets[Left].rotation[a],acrossBarrel[a],.002f),"native fore-end retains authored wrist rotation instead of arbitrary Touch roll");
    Check(Near(beforeForegrip.position[2]-beforeHandle.position[2],30,.002f),"native foregrip keeps authored position without four centimetre adjustment");
    f.Grip(Right,0);
    f.pose.weaponGrip[Left]=true;f.pose.weaponGrip[Right]=false;
    targets[Left]=beforeForegrip;targets[Right]=beforeHandle;
    // The visual support wrist stays authored; its raw controller still has
    // the most recent Touch roll when native ownership changes.
    std::memcpy(targets[Left].rotation,touchRoll,sizeof(touchRoll));
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    float local[3]{};
    Check(Near(rays[Left].direction[0],0,.002f)&&Near(rays[Left].direction[2],1,.002f),
        "foregrip handoff keeps barrel rotation even when receiving controller points across the barrel");
    Check(InteractionRuntime::ReadAttachmentOffset(f.pose.player,Left,1396,local,nullptr),"foregrip owner retains a native attacher offset");
    for(int axis=0;axis<3;++axis)Check(Near(targets[Left].position[axis]+local[axis],beforeHandle.position[axis],.002f),
        "handoff preserves the rendered handle, lateral contact, height and corrected fore-end distance");
}
void TriggerHandoffFollowsReceivingWrist(){
    for(bool twoHanded:{false,true})for(int start:{Left,Right}){
        Fixture f;const unsigned ref=1398+start;
        f.Pick(start,ref,twoHanded);
        const auto adjust=[&]{
            HandsMath::Transform targets[]{f.pose.wrist[0],f.pose.wrist[1]};
            HandsAim::Ray rays[2]{};
            for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
            const bool active[]{true,true};const float up[][3]{{0,1,0},{0,1,0}};
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        };
        int owner=start;
        for(int cycle=0;cycle<4;++cycle){
            const int receiver=1-owner;
            f.pose.wrist[receiver]=f.pose.wrist[owner];
            const float side=receiver==Left?-1.f:1.f;
            f.pose.wrist[receiver].position[0]+=side*4.5f;
            f.pose.wrist[receiver].position[1]+=2.3f;
            f.pose.wrist[receiver].position[2]-=2.4f;
            adjust();f.Step();
            f.Grip(receiver,1);
            Check(InteractionRuntime::Snapshot().owner[receiver]==static_cast<unsigned>(InteractionLogic::State::Receive),
                "an overlapping trigger grip receives the handle");
            f.Grip(owner,0);
            Check(FixtureNative::context.hand[receiver].ref==ref,"the other hand now owns the same weapon");
            f.pose.weaponGrip[receiver]=true;f.pose.weaponGrip[owner]=false;adjust();f.Step();
            float offset[3]{};
            const bool adjusted=InteractionRuntime::ReadAttachmentOffset(f.pose.player,receiver,ref,offset,nullptr);
            Check(adjusted&&Near(offset[0],0)&&Near(offset[1],0)&&Near(offset[2],0),
                "same-handle transfer cannot inherit donor translation");
            owner=receiver;
        }
    }
}
void PhysicalContactsSurviveRepeatedRegrips(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    Check(GetTempFileNameW(temp,L"gns",0,folder)!=0&&DeleteFileW(folder)&&CreateDirectoryW(folder,nullptr),"physical contact fixture directory");
    GripEditor::Initialize(folder);
    for(int owner:{Left,Right}){
        Fixture f;const int support=1-owner;const auto ref=1480+owner;f.Pick(owner,ref,true);
        HandsMath::Transform physical[2]{f.pose.wrist[0],f.pose.wrist[1]},targets[2]{};
        physical[support]=physical[owner];physical[support].position[0]+=2;physical[support].position[2]+=30;
        HandsAim::Ray rays[2]{};const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        auto adjust=[&]{for(int h=0;h<2;++h){targets[h]=physical[h];rays[h]={};rays[h].active=true;rays[h].direction[2]=1;}
            InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());f.pose.wrist[0]=targets[0];f.pose.wrist[1]=targets[1];};
        adjust();
        for(int cycle=0;cycle<3;++cycle){
            f.Grip(support,1);Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"repeated physical foregrip press remains support, never same-handle receive");adjust();
            for(int a=0;a<3;++a)Check(Near(targets[support].position[a],physical[support].position[a],.003f),"support wrist retains the acquired physical contact on every cycle");
            const auto supportController=physical[support];physical[support].position[0]=physical[owner].position[0];physical[support].position[1]=physical[owner].position[1];physical[support].position[2]=physical[owner].position[2];adjust();f.Step();
            Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"held foregrip cannot change into handle receive while grip stays down");physical[support]=supportController;adjust();
            f.Grip(owner,0);f.pose.weaponGrip[owner]=false;f.pose.weaponGrip[support]=true;adjust();
            Check(FixtureNative::context.hand[support].ref==static_cast<unsigned>(ref),"foregrip remains the owner after trigger release");
            f.Grip(owner,1);Check(InteractionRuntime::Snapshot().owner[owner]==static_cast<unsigned>(InteractionLogic::State::Support),"trigger regrip is the other gun contact");adjust();
            for(int a=0;a<3;++a)Check(Near(targets[owner].position[a],physical[owner].position[a],.003f),"returning trigger wrist retains its physical contact");
            f.raw.hands[owner].trigger=0;f.Step();f.raw.hands[owner].trigger=1;f.Step();Check(f.Fire()==(1u<<support),"regripped trigger fires the foregrip-owned native weapon");f.raw.hands[owner].trigger=0;f.Step();
            f.Grip(support,0);f.pose.weaponGrip[owner]=true;f.pose.weaponGrip[support]=false;adjust();
            Check(FixtureNative::context.hand[owner].ref==static_cast<unsigned>(ref),"releasing foregrip returns ownership to the trigger for the next cycle");
        }
        f.Grip(owner,0);Check(!FixtureNative::context.hand[0].ref&&!FixtureNative::context.hand[1].ref,"final open grips release the actual native rifle");
    }
    GripEditor::Initialize(folder);wchar_t status[MAX_PATH]{};swprintf(status,MAX_PATH,L"%ls\\grip-tuning-status.ini",folder);DeleteFileW(status);Check(RemoveDirectoryW(folder),"physical contact fixture cleanup");
}
void LeftPrimaryRejectsSidewaysNativeSupport(){
    Fixture f;
    // Native animation remains right-handed: its right wrist is seventy
    // centimetres to the side, despite the actual controller on the fore-end.
    f.Pick(Left,1399,true);
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
    targets[Right].position[0]=targets[Left].position[0];
    targets[Right].position[2]=targets[Left].position[2]+30;
    HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
    const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    f.Grip(Right,1);
    Check(InteractionRuntime::Snapshot().owner[Right]==static_cast<unsigned>(InteractionLogic::State::Support),
        "physical fore-end capture supports left rifle despite sideways native right wrist");
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    Check(Near(targets[Right].position[0],targets[Left].position[0])&&
        Near(targets[Right].position[2]-targets[Left].position[2],30)&&
        Near(rays[Left].direction[0],0)&&Near(rays[Left].direction[2],1),
        "left rifle support remains on the barrel instead of adopting the native right trigger wrist");
    Check(HandsMath::Detail::ValidTransform(targets[Right],false),"fallback supporting palm remains orthonormal");
}
void RightFireRequiresTriggerGrip(){
    Fixture f;f.Pick(Right,1398,true);
    f.raw.hands[Right].trigger=1;f.Step();
    for(int i=0;i<4;++i){
        f.Step();auto filtered=f.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(f.Fire()==2&&filtered.hands[Right].trigger==1,
            "held native right fire survives multiple updates to sustain automatic fire");
    }
    // The worker can observe release before the game thread has detached the
    // item. Its old Held state must not grant another shot in that window.
    f.raw.hands[Right].grip=0;f.Stamp();
    InteractionRuntime::Observe(f.raw,true,true,true,f.calibration);
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(f.Fire()==0&&filtered.hands[Right].trigger==0,
        "primary grip release stops native fire before deferred item detach");
    InteractionRuntime::FilterInput(filtered,true,GetTickCount());
    f.Grip(Right,0);
}
void SupportCorrectsWristAndRayForLeftPrimary(){
    Fixture f;
    const float authoredSupport[9]{0,0,1,1,0,0,0,-1,0};
    std::memcpy(f.pose.wrist[Right].rotation,authoredSupport,sizeof(authoredSupport));
    f.pose.wrist[Right].position[0]=f.pose.wrist[Left].position[0];
    f.pose.wrist[Right].position[2]=f.pose.wrist[Left].position[2]+30;
    f.Pick(Left,1401,true);
    HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
    const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    f.Grip(Right,1);
    Check(InteractionRuntime::Snapshot().owner[Right]==static_cast<unsigned>(InteractionLogic::State::Support)&&
        FixtureNative::context.hand[Left].ref==1401&&!FixtureNative::context.hand[Right].ref,"right grip supports a left primary without native duplicate attachment");
    Check(f.Owners().ownedMask==3,"primary and support are both exported as occupied physical hands");
    DWORD aimTime=GetTickCount();
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    targets[Right].position[2]+=10; // Grip acquired away from the authored support point.
    const float controllerPalm[9]{1,0,0,0,1,0,0,0,1};
    std::memcpy(targets[Right].rotation,controllerPalm,sizeof(controllerPalm));
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,aimTime);
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];targets[Right].position[0]+=30;
    for(auto& ray:rays){ray.direction[0]=ray.direction[1]=0;ray.direction[2]=1;}
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,aimTime+16);
    Check(rays[Left].direction[0]>.02f&&rays[Left].direction[2]<.999f,"support movement changes the actual left-primary muzzle ray");
    Check(HandsMath::Detail::ValidTransform(targets[Left],false),"corrected visual primary wrist stays finite and orthonormal");
    Check(std::memcmp(targets[Left].position,f.pose.wrist[Left].position,sizeof(targets[Left].position))==0,"two-hand aiming preserves primary grip position");
    for(int a=0;a<3;++a)Check(Near(targets[Left].rotation[a],rays[Left].direction[a]),"visual weapon and muzzle ray receive the same support correction");
    const float dx=targets[Right].position[0]-targets[Left].position[0];
    const float dy=targets[Right].position[1]-targets[Left].position[1];
    const float dz=targets[Right].position[2]-targets[Left].position[2];
    Check(Near(std::sqrt(dx*dx+dy*dy+dz*dz),40,.001f),"left-first pickup preserves the physical fore-end distance without an artificial forward correction");
    Check(Near(targets[Right].rotation[3],0)&&Near(targets[Right].rotation[4],1)&&Near(targets[Right].rotation[5],0),
        "left-first fore-end retains the receiving controller palm instead of the native opposite-handed wrist rotation");
    f.raw.hands[Right].trigger=1;f.Step();Check(f.Fire()==0,"support hand index trigger cannot fire the primary firearm");
    f.raw.hands[Left].trigger=1;f.Step();Check(f.Fire()==1,"left primary index trigger fires the real left-handed two-handed item");
    const auto before=FixtureNative::commands.size();f.Grip(Right,0);
    Check(FixtureNative::commands.size()==before&&FixtureNative::context.hand[Left].ref==1401,"support release never drops the primary weapon");
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    for(auto& ray:rays){ray.direction[0]=ray.direction[1]=0;ray.direction[2]=1;}
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    for(int a=0;a<9;++a)Check(Near(targets[Left].rotation[a],f.pose.wrist[Left].rotation[a],.002f),"releasing support restores the one-hand wrist orientation");
    Check(Near(rays[Left].direction[0],0)&&Near(rays[Left].direction[1],0)&&Near(rays[Left].direction[2],1),"releasing support clears the two-hand muzzle correction");
    f.Grip(Right,1);f.Grip(Left,0);
    Check(!FixtureNative::context.hand[Left].ref&&FixtureNative::context.hand[Right].ref==1401&&f.Owners().ownedMask==2,
        "releasing primary while the other grip stays held transfers its native item and ownership");
    f.pose.weaponGrip[Right]=true;f.pose.weaponGrip[Left]=false;
    targets[Left]=f.pose.wrist[Left];targets[Right]=f.pose.wrist[Right];
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    float attachment[3]{};
    Check(InteractionRuntime::ReadAttachmentOffset(f.pose.player,Right,1401,attachment,nullptr)&&
        Near(attachment[0],0)&&Near(attachment[1],0)&&Near(attachment[2],-30),
        "foregrip handoff keeps the original item behind the receiving wrist instead of snapping its trigger to the palm");
    Check(!InteractionRuntime::ReadAttachmentOffset(f.pose.player,Right,9999,attachment,nullptr),
        "retained grip cannot migrate to a different native item ref");
    f.raw.hands[Left].trigger=0;f.raw.hands[Right].trigger=0;f.Step();
    f.raw.hands[Right].trigger=1;f.Step();
    auto foregripInput=f.raw;InteractionRuntime::FilterInput(foregripInput,false,GetTickCount());
    Check(f.Fire()==0&&foregripInput.hands[Right].trigger==0,
        "retained fore-end ownership cannot fire without holding the trigger grip");
    f.Grip(Left,1);
    Check(InteractionRuntime::Snapshot().owner[Left]==static_cast<unsigned>(InteractionLogic::State::Support),
        "after foregrip handoff the other hand can grab the original trigger grip again");
    const auto originalPose=f.pose;
    for(int frame=0;frame<12;++frame){
        targets[Left]=originalPose.wrist[Left];targets[Right]=originalPose.wrist[Right];
        for(auto& ray:rays){ray.active=true;ray.direction[0]=ray.direction[1]=0;ray.direction[2]=1;}
        f.pose.wrist[Left].position[0]+=7;f.pose.wrist[Left].position[2]+=9;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        Check(Near(targets[Left].position[2]-targets[Right].position[2],-30,.002f)&&
            Near(targets[Left].position[0]-targets[Right].position[0],0,.002f),
            "regripped handle remains at its original socket despite accumulated authored wrist motion");
    }
    f.pose=originalPose;
    f.physicalTargets=true;f.raw.hands[Left].trigger=0;f.raw.hands[Right].trigger=0;f.Step();
    f.raw.hands[Left].trigger=1;f.Step();
    auto regripInput=f.raw;InteractionRuntime::FilterInput(regripInput,false,GetTickCount());
    Check(!InteractionRuntime::NativeThrowActive(GetTickCount())&&f.Fire()==2&&regripInput.hands[Right].trigger==1,
        "regripping the real handle routes its physical trigger to the retained native owner");
    f.Grip(Left,0);
    Check(f.Fire()==0&&!InteractionRuntime::NativeThrowActive(GetTickCount()),
        "releasing trigger grip stops fire without converting held trigger into a throw chord");
    f.raw.hands[Left].trigger=0;
    f.pose.actionBusy=true;f.Step();
    Check(!InteractionRuntime::ReadAttachmentOffset(f.pose.player,Right,1401,attachment,nullptr),
        "authored action suspends retained attachment corrections");
    f.Grip(Right,0);f.pose.actionBusy=false;f.Step();
    Check(Near(FixtureNative::commands.back().releaseOffset[2],-30),
        "foregrip release during reload starts physics at the retained position on the first resumed frame");
    Check(!InteractionRuntime::ReadAttachmentOffset(f.pose.player,Right,1401,attachment,nullptr),
        "dropping the retained item clears its attachment offset");
}
void TwoHandTrackingGapKeepsAim(){
    for(int primary:{Left,Right}){
    const int support=1-primary;
    Fixture f;
    f.pose.wrist[support].position[0]=f.pose.wrist[primary].position[0];
    f.pose.wrist[support].position[2]=f.pose.wrist[primary].position[2]+30;
    f.Pick(primary,1415+primary,true);
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
    HandsAim::Ray rays[2]{};const bool both[2]{true,true};bool missing[2]{true,true};missing[support]=false;
    const float up[2][3]{{0,1,0},{0,1,0}};
    auto reset=[&]{for(int h=0;h<2;++h){targets[h]=f.pose.wrist[h];rays[h]={};rays[h].active=true;rays[h].direction[2]=1;}};
    reset();InteractionRuntime::AdjustTargets(f.pose,targets,both,rays,up,GetTickCount());
    f.Grip(support,1);Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"fixture establishes physical rifle support");
    const DWORD now=GetTickCount();
    reset();InteractionRuntime::AdjustTargets(f.pose,targets,both,rays,up,now);
    for(unsigned step=0;step<4;++step){reset();targets[support].position[0]+=18;
        InteractionRuntime::AdjustTargets(f.pose,targets,both,rays,up,now+step*16);}
    const auto before=rays[primary];Check(before.direction[0]>.1f,"two-hand aim differs visibly from one-hand controller aim");
    f.raw.hands[support].inputValid=false;f.Step();
    Check(InteractionRuntime::Snapshot().owner[support]==static_cast<unsigned>(InteractionLogic::State::Support),"tracking loss retains the held support relation without a fresh release");
    reset();targets[primary].position[0]+=10;
    InteractionRuntime::AdjustTargets(f.pose,targets,missing,rays,up,now+64);
    for(int a=0;a<3;++a)Check(Near(rays[primary].direction[a],before.direction[a]),"one missing support frame cannot snap rifle back to one-hand direction");
    Check(Near(targets[primary].position[0],f.pose.wrist[primary].position[0]+10),"short support gap still follows primary translation");
    // The authored wrist changes while the missing hand's native animation
    // runs. Recovery must keep the socket captured before the gap.
    f.raw.hands[support].inputValid=true;f.Step();
    f.pose.wrist[support].position[0]+=80;
    reset();targets[support].position[0]-=62;
    InteractionRuntime::AdjustTargets(f.pose,targets,both,rays,up,now+80);
    const float dx=targets[support].position[0]-targets[primary].position[0],dz=targets[support].position[2]-targets[primary].position[2];
    Check(Near(std::sqrt(dx*dx+dz*dz),30.f,.01f),"recovery retains original fore-end socket instead of animated wrist");
    const auto recovered=rays[primary];reset();targets[support]=targets[primary];
    InteractionRuntime::AdjustTargets(f.pose,targets,both,rays,up,now+96);
    for(int a=0;a<3;++a)Check(Near(rays[primary].direction[a],recovered.direction[a]),"one degenerate support sample cannot reset the rifle direction");
    // Keep the session fresh so this checks the solution's 100ms expiry,
    // rather than merely tripping the session freshness gate.
    f.raw.hands[support].inputValid=false;Sleep(190);f.Step();
    reset();InteractionRuntime::AdjustTargets(f.pose,targets,missing,rays,up,GetTickCount());
    Check(rays[primary].direction[2]==1&&rays[primary].direction[0]==0,"tracking hold is bounded and cannot freeze a rifle indefinitely");
    f.Grip(support,0);reset();InteractionRuntime::AdjustTargets(f.pose,targets,both,rays,up,GetTickCount());
    Check(rays[primary].direction[2]==1&&rays[primary].direction[0]==0,"real grip release immediately restores one-hand aim");
    }
}
void SurfaceContactSupportOwnership(){
    for(int owner:{Left,Right}){
        Fixture f;const int support=1-owner;
        f.pose.wrist[support].position[0]=f.pose.wrist[owner].position[0];
        f.pose.wrist[support].position[2]=f.pose.wrist[owner].position[2]+30;
        f.Pick(owner,1425+owner,true);
        HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
        HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
        const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        f.Grip(support,1);const auto now=GetTickCount();
        Check(InteractionRuntime::ReadSupportOwner(f.pose.player,now)==owner,"surface contact identifies the exact left/right foregrip owner");
        Check(InteractionRuntime::ReadSupportOwner(f.pose.player+1,now)==-1,"surface contact never shares an assembly across player identities");
        Check(InteractionRuntime::ReadSupportOwner(f.pose.player,now+101)==-1,"surface contact ignores stale ownership and physical target samples");
        f.Grip(support,0);
        Check(InteractionRuntime::ReadSupportOwner(f.pose.player,GetTickCount())==-1,"grip release immediately separates the visual contact assembly");
        auto& floor=f.Add(1430+owner,support);
        f.Grip(support,1);
        Check(InteractionRuntime::ReadSupportOwner(f.pose.player,GetTickCount())==owner&&!FixtureNative::context.hand[support].ref,
            "exact foregrip contact wins over another item in reach for either hand");
        f.Grip(support,0);
        f.pose.wrist[support].position[0]+=support==Left?-30.f:30.f;
        std::memcpy(floor.world.position,f.pose.wrist[support].position,sizeof(floor.world.position));
        targets[support]=f.pose.wrist[support];
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        f.Grip(support,1);
        Check(FixtureNative::context.hand[support].ref==1430u+owner,"deliberate pickup away from the held foregrip still succeeds");
        Check(InteractionRuntime::ReadSupportOwner(f.pose.player,GetTickCount())==-1,"two independent weapons keep separate wall constraints");
    }
}
void OwnershipAbiRejectsWrongLayout(){
    Check(!InteractionRuntime::ReadOwnership(nullptr),"ownership export rejects null destination");
    InteractionBridge::State state{};state.version=InteractionBridge::Version+1;
    Check(!InteractionRuntime::ReadOwnership(&state),"ownership export rejects incompatible ABI version");
    state={};state.bytes=sizeof(state)-1;Check(!InteractionRuntime::ReadOwnership(&state),"ownership export rejects incompatible ABI size");
    PhysicalHandBridge::State hands{};hands.bytes=sizeof(hands)-1;
    Check(!InteractionRuntime::ReadPhysicalHands(&hands),"physical hand export rejects incompatible size");
    Fixture f;f.physicalTargets=true;f.Step();hands={};
    Check(InteractionRuntime::ReadPhysicalHands(&hands),"physical targets exported even with empty hands");
    SceneAmmoBridge::Frame ammo{};ammo.version=SceneAmmoBridge::Version+1;
    Check(!InteractionRuntime::ReadSceneAmmo(&ammo),"scene ammo export rejects incompatible layout");ammo={};
    Check(InteractionRuntime::ReadSceneAmmo(&ammo)&&ammo.player==hands.player,"scene ammo and solved wrists refer to the same player");
    Check(ammo.wrist[Left].valid&&Near(ammo.wrist[Left].position[1],FixtureNative::context.wristWorld[Left].position[1]/100),"magazine grip uses solved native wrist position");
    float position[3]{};
    Check(PhysicalHandBridge::Position(hands,static_cast<std::uint32_t>(f.pose.player),Left,GetTickCount(),position)&&Near(position[1],f.pose.wrist[Left].position[1]/100),"reload reads the exact physical pickup target in metres");
    Check(!PhysicalHandBridge::Position(hands,999,Left,GetTickCount(),position),"physical hand pose rejects a different player");
    Check(!PhysicalHandBridge::Position(hands,hands.player,Left,hands.tick+101,position),"physical hand pose rejects stale targets");
    HandsMath::Transform targets[2]{f.pose.wrist[0],f.pose.wrist[1]};const bool active[2]{true,true};HandsAim::Ray rays[2]{};
    const float up[2][3]{{0,1,0},{0,1,0}},trackingHead[]{35,182,77};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount(),trackingHead,Glacier);f.physicalTargets=false;f.Step();ammo={};
    Check(InteractionRuntime::ReadSceneAmmo(&ammo)&&ammo.pocketFrame.valid&&Near(ammo.pocketFrame.position[0],0)&&
        Near(ammo.pocketFrame.position[1],1.7f)&&Near(ammo.pocketFrame.position[2],0),
        "side pouch floor origin excludes positional HMD lean and camera offsets");
}
void SidePouchesUseTrackedHeading(){
    wchar_t directory[MAX_PATH]{},path[MAX_PATH]{};GetTempPathW(MAX_PATH,directory);
    Check(GetTempFileNameW(directory,L"pcy",0,path)!=0,"unique side pouch configuration");
    WritePrivateProfileStringW(L"Interaction",L"SharedPouch",L"0",path);
    WritePrivateProfileStringW(L"Interaction",L"SidePouches",L"1",path);
    Check(InteractionRuntime::Install(0x400000,path,100),"side pouches configured independently of shared mode");
    {
        Fixture f;HandsMath::Transform raw[2]{f.pose.wrist[0],f.pose.wrist[1]};
        const bool active[2]{true,true};HandsAim::Ray rays[2]{};const float up[2][3]{{0,1,0},{0,1,0}},eye[]{35,170,77};
        const Hands::Pose neutral=f.raw.head;
        auto frame=[&](const float* body,const float* head,const float* trackedEye=nullptr){
            f.Stamp();InteractionRuntime::Observe(f.raw,f.enabled,f.focused,f.calibrated,f.calibration,&neutral,f.controlsArmed);
            InteractionRuntime::AdjustTargets(f.pose,raw,active,rays,up,GetTickCount(),trackedEye?trackedEye:eye,body,head);f.Step();
            SceneAmmoBridge::Frame scene{};Check(InteractionRuntime::ReadSceneAmmo(&scene)&&scene.pocketFrame.valid,"tracked belt frame exported");return scene;};
        auto first=frame(Glacier,TrackingIdentity);
        Check(Near(first.pocketFrame.basis[0],0)&&Near(first.pocketFrame.basis[2],1),"neutral side pouches align with neutral view");
        const float yaw[9]{0,0,1,0,1,0,-1,0,0};
        auto turned=frame(Glacier,yaw);
        Check(Near(turned.pocketFrame.basis[0],0)&&Near(turned.pocketFrame.basis[2],1),
            "looking toward either side does not rotate the belt away from the hand");
        Check(Near(turned.pocketFrame.position[0],0)&&Near(turned.pocketFrame.position[2],0),
            "physical head yaw cannot add positional camera correction to the belt");
        const float down[9]{1,0,0,0,.5f,.8660254f,0,-.8660254f,.5f},leanedEye[]{65,110,110};
        auto leaned=frame(Glacier,down,leanedEye);
        Check(std::memcmp(leaned.pocketFrame.position,first.pocketFrame.position,sizeof(first.pocketFrame.position))==0&&
            std::memcmp(leaned.pocketFrame.basis,first.pocketFrame.basis,sizeof(first.pocketFrame.basis))==0,
            "leaning forward and looking down to inspect a pouch cannot make it retreat");
        const float stickTurn[]{1,0,0,0,1,0,0,0,-1};
        std::memcpy(f.pose.bodyBasis,stickTurn,sizeof(f.pose.bodyBasis));
        f.raw.hands[Right].stick[0]=1;auto stick=frame(stickTurn,yaw);
        Check(Near(stick.pocketFrame.basis[0],1)&&Near(stick.pocketFrame.basis[2],0),
            "stick turns rotate the torso belt immediately without adding the current physical head yaw");
        auto physical=frame(Glacier,yaw);
        Check(Near(physical.pocketFrame.basis[0],1)&&Near(physical.pocketFrame.basis[2],0),
            "physical body-follow rotates the belt even when the controller reference compensates that turn");
        std::memcpy(f.pose.bodyBasis,Glacier,sizeof(f.pose.bodyBasis));
        auto restored=frame(Glacier,TrackingIdentity);
        Check(Near(restored.pocketFrame.basis[0],first.pocketFrame.basis[0])&&Near(restored.pocketFrame.basis[2],first.pocketFrame.basis[2]),
            "repeated belt turns return to the original heading without accumulated drift");
        f.raw.hands[Right].stick[0]=0;
        std::memcpy(f.pose.bodyBasis,stickTurn,sizeof(f.pose.bodyBasis));auto freeTurn=frame(stickTurn,TrackingIdentity);
        Check(Near(freeTurn.pocketFrame.basis[0],1)&&Near(freeTurn.pocketFrame.basis[2],0),
            "relaxed nearby hands do not freeze ordinary physical body turns");
        std::memcpy(f.pose.bodyBasis,Glacier,sizeof(f.pose.bodyBasis));frame(Glacier,TrackingIdentity);
        f.raw.head.rotation[5]=.5f;auto inspecting=frame(Glacier,down);
        std::memcpy(f.pose.bodyBasis,stickTurn,sizeof(f.pose.bodyBasis));auto frozen=frame(stickTurn,down);
        Check(Near(frozen.pocketFrame.basis[0],1)&&Near(frozen.pocketFrame.basis[2],0)&&Near(frozen.pocketFrame.position[1],inspecting.pocketFrame.position[1]),
            "without a calibrated mapping the native fallback stays usable rather than freezing down");
    }
    DeleteFileW(path);
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"restore default pouch configuration");
}
void PhysicalPocketHeadingUsesCompensatedMapping(){
    Fixture f;f.physicalTargets=true;f.calibration=47143;
    f.raw.head.position[1]=1.6f;
    for(unsigned h=0;h<2;++h){f.raw.hands[h].pose.position[0]=h?.23f:-.23f;f.raw.hands[h].pose.position[1]=.85f;f.raw.hands[h].pose.position[2]=.04f;}
    Hands::Pose neutral=f.raw.head;neutral.tick=47143;neutral.position[1]=1.7f;f.roomReference=&neutral;
    const auto step=[&](){Sleep(2);f.Step();SceneAmmoBridge::Frame a{};
        Check(InteractionRuntime::ReadSceneAmmo(&a)&&InteractionRuntime::Snapshot().pocketHeadingMapped,"calibrated pocket heading reaches shared reload/UI frame");return a;};
    const auto first=step();
    TrackingReference::Yaw(.9f,f.raw.head.rotation);f.raw.head.rotation[5]=.7f;
    const auto peek=step();
    Check(Near(peek.pocketFrame.basis[0],first.pocketFrame.basis[0])&&Near(peek.pocketFrame.basis[2],first.pocketFrame.basis[2]),
        "head-only down-and-side inspection cannot rotate the mapped belt");
    for(unsigned i=1;i<=32;++i){const float turn=i*.05f;TrackingReference::Yaw(turn,f.raw.head.rotation);f.raw.head.rotation[5]=.7f;
        for(unsigned h=0;h<2;++h){const float x=h?.23f:-.23f,z=.04f;
            f.raw.hands[h].pose.position[0]=x*std::cos(turn)+z*std::sin(turn);
            f.raw.hands[h].pose.position[2]=-x*std::sin(turn)+z*std::cos(turn);}
        step();}
    auto turned=step();const auto d=InteractionRuntime::Snapshot();
    Check(d.pocketHeadingTurns>5&&Near(d.pocketTrackingYaw,1.6f,.075f),"physical turn while looking down follows two coherent low hands");
    Check(std::fabs(turned.pocketFrame.basis[0])>.95f,"physical heading rotates the exported world belt");
    const float stick[9]{1,0,0,0,1,0,0,0,-1};
    std::memcpy(f.pose.cameraBasis,stick,sizeof(stick));std::memcpy(f.pose.bodyBasis,stick,sizeof(stick));
    f.raw.hands[Right].stick[0]=1;
    const auto snapped=step();
    Check(Near(snapped.pocketFrame.basis[0],turned.pocketFrame.basis[2],.01f)&&Near(snapped.pocketFrame.basis[2],-turned.pocketFrame.basis[0],.01f),
        "stick yaw rotates the same estimated physical belt exactly once while looking down");
    Check(Near(snapped.pocketFrame.position[1],first.pocketFrame.position[1]),"looking down and turning do not alter pocket height");
}
void SharedPouchUsesVisiblePalm(){
    for(int hand:{Left,Right}){
        Fixture f;f.Pick(hand,18000+hand);
        // Default shared pouch is (0,1.08,.24). Native palm center adds
        // 4cm along fingers and 1.8cm along the palm normal to this wrist.
        f.pose.wrist[hand].position[0]=-4;f.pose.wrist[hand].position[1]=108;f.pose.wrist[hand].position[2]=22.2f;
        HandsMath::Transform raw[2]{f.pose.wrist[0],f.pose.wrist[1]};raw[hand].position[0]=500;
        const bool active[2]{true,true};HandsAim::Ray rays[2]{};const float up[2][3]{{0,1,0},{0,1,0}},eye[]{0,170,0};
        f.Stamp();InteractionRuntime::AdjustTargets(f.pose,raw,active,rays,up,GetTickCount(),eye,Glacier);
        f.Step();f.SettlePocket(hand);
        Check((f.Owners().candidateMask&(1u<<hand))!=0,"settled pouch storage follows visible palm even when the pre-IK target is far away");
        SceneAmmoBridge::Frame scene{};Check(InteractionRuntime::ReadSceneAmmo(&scene)&&Near(scene.pocketFrame.position[1],1.7f),
            "shared pouch frame and visible wrists are exported in one snapshot");
        const float turned[]{1,0,0,0,1,0,0,0,-1};
        f.raw.hands[Right].stick[0]=1;
        std::memcpy(f.pose.bodyBasis,turned,sizeof(f.pose.bodyBasis));
        f.Stamp();InteractionRuntime::AdjustTargets(f.pose,raw,active,rays,up,GetTickCount(),eye,turned);f.Step();scene={};
        Check(InteractionRuntime::ReadSceneAmmo(&scene)&&Near(scene.pocketFrame.basis[0],1)&&Near(scene.pocketFrame.basis[2],0),
            "stick-turn mapping updates pouch yaw immediately even with a palm at the old center");
        std::memcpy(f.pose.bodyBasis,Glacier,sizeof(f.pose.bodyBasis));
        f.Stamp();InteractionRuntime::AdjustTargets(f.pose,raw,active,rays,up,GetTickCount(),eye,Glacier);f.Step();
        if(hand==Left){f.raw.hands[Right].buttons=1;f.Step();
            Check((f.Owners().buttons[Right]&1u)!=0,"left weapon stow readiness cannot consume the other hand's ammunition confirmation");
            f.raw.hands[Right].buttons=0;}
        f.raw.hands[hand].pose.orientationValid=false;f.Step();scene={};
        Check(InteractionRuntime::ReadSceneAmmo(&scene)&&!scene.wrist[hand].valid&&!(scene.stowableHands&(1u<<hand)),
            "lost controller tracking cannot advertise a native animation hand as a live pouch hand");
        f.raw.hands[hand].pose.orientationValid=true;
        f.pose.wrist[hand].position[0]=500;raw[hand].position[0]=-4;
        f.Stamp();InteractionRuntime::AdjustTargets(f.pose,raw,active,rays,up,GetTickCount(),eye,Glacier);f.Step();
        Check(!(f.Owners().candidateMask&(1u<<hand)),"a raw target over the pouch cannot activate a visually distant hand");
    }
}
void PouchProximityNeverBlocksActionMenu(){
    Fixture f;f.pose.wrist[Left].position[0]=-4;f.pose.wrist[Left].position[1]=108;f.pose.wrist[Left].position[2]=14.2f;
    f.physicalTargets=true;f.Step();f.raw.hands[Left].buttons=0x100u;f.Step();
    Check(NativeContextMenu::observedEnabled&&!NativeContextMenu::observedDown,"X does not request the menu");
    f.raw.hands[Left].buttons=0x200u;f.Step();
    Check(NativeContextMenu::observedEnabled&&NativeContextMenu::observedDown,"an empty palm at a pouch cannot disable Y action menu");
}
void NativeActionWinsOverHipStorage(){
    Fixture f;f.Pick(Left,19350);f.pose.wrist[Left].position[0]=-4;f.pose.wrist[Left].position[1]=108;f.pose.wrist[Left].position[2]=14.2f;
    f.physicalTargets=true;BodyDisposal::nativeAvailable=true;auto& entry=BodyDisposal::nativeEntry;
    entry.owner=0x123456;entry.event=0x234567;entry.command=2;entry.key=NativeContextActions::Key::X;lstrcpyW(entry.caption,L"OPEN DOOR");
    f.Step();f.raw.hands[Left].buttons=0x200u;f.Step();
    Check(NativeContextMenu::observedEnabled&&NativeContextMenu::observedDown&&FixtureNative::context.hand[Left].ref==19350,
        "Y opens a door action with a held weapon at the pouch without stowing it");
    BodyDisposal::nativeAvailable=false;
}
void SharedPouchStoresAndDrawsWithOtherHandOccupied(){
    Fixture f;f.Pick(Right,19300);f.Pick(Left,19301);
    f.pose.wrist[Left].position[0]=-4;f.pose.wrist[Left].position[1]=108;f.pose.wrist[Left].position[2]=22.2f;
    HandsMath::Transform raw[2]{f.pose.wrist[0],f.pose.wrist[1]};const bool active[2]{true,true};HandsAim::Ray rays[2]{};
    const float up[2][3]{{0,1,0},{0,1,0}},eye[]{0,170,0};
    f.Stamp();InteractionRuntime::AdjustTargets(f.pose,raw,active,rays,up,GetTickCount(),eye,Glacier);f.Step();
    f.SettlePocket(Left);
    f.raw.hands[Left].buttons=0x100u;f.Step();
    Check(FixtureNative::context.hand[Left].ref==19301,"X remains an action menu input, never a storage confirmation");
    f.raw.hands[Left].buttons=0;f.Grip(Left,0);f.Step();
    Check(!FixtureNative::context.hand[Left].ref&&FixtureNative::context.stored[0].ref==19301&&FixtureNative::context.hand[Right].ref==19300,
        "release inside settled pocket stores only its item while the other hand stays equipped");
    SceneAmmoBridge::Frame scene{};Check(InteractionRuntime::ReadSceneAmmo(&scene)&&(scene.drawHands&1u),"shared bridge advertises draw for the empty hand");
    f.Grip(Left,1);f.Step();
    Check(FixtureNative::context.hand[Left].ref==19301&&FixtureNative::context.hand[Right].ref==19300,
        "grip alone draws the exact stored item without changing the other hand");

}
void RightHandleCanFireLeftForegripOwner(){
    Fixture f;
    f.pose.wrist[Left].position[0]=f.pose.wrist[Right].position[0];
    f.pose.wrist[Left].position[2]=f.pose.wrist[Right].position[2]+30;
    f.Pick(Right,1397,true);
    HandsMath::Transform targets[2]{f.pose.wrist[Left],f.pose.wrist[Right]};
    HandsAim::Ray rays[2]{};for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
    const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
    InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
    f.Grip(Left,1);f.Grip(Right,0);
    Check(FixtureNative::context.hand[Left].ref==1397&&!FixtureNative::context.hand[Right].ref,
        "left fore-end retains native weapon after right handle release");
    f.pose.weaponGrip[Left]=true;f.pose.weaponGrip[Right]=false;
    f.physicalTargets=true;
    f.Grip(Right,1);f.raw.hands[Right].trigger=0;f.Step();
    f.raw.hands[Right].trigger=1;f.Step();
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(f.Fire()==1&&filtered.hands[Right].trigger==0,
        "right trigger at real handle fires left-owned gun without leaking an empty-right native action");
    f.Grip(Right,0);Check(f.Fire()==0,"right handle release ends left-owned gun fire");
}
void NonFirearmNativeActionsRemainAvailable(){
    Fixture f;f.Pick(Right,1501);f.pose.weaponGrip[Right]=false;
    FixtureNative::context.hand[Right].weapon=false;FixtureNative::context.hand[Right].type=ItemPolicy::Detonator;
    f.raw.hands[Right].trigger=1;f.Step();
    Check(f.Fire()==0,"a held tool is excluded from direct firearm dispatch");
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].trigger==1&&filtered.hands[Left].trigger==0,"right native tool/melee action remains available without synthetic left fire");
    Check(filtered.hands[Right].grip==0&&f.Owners().ownedMask==2,"tool fallback still suppresses legacy holster and preserves physical ownership");
}
void LeftDetonatorActivation(){
    Fixture f;f.Add(2501,Left).type=ItemPolicy::Detonator;f.Grip(Left,1);f.Step();
    f.Add(2502,Right).type=2;f.Grip(Right,1);f.Step();
    const auto before=FixtureNative::detonations;
    f.raw.hands[Left].trigger=1;f.Step();
    Check(FixtureNative::detonations==before+1&&FixtureNative::context.hand[Left].ref==2501&&
        FixtureNative::context.hand[Right].ref==2502&&f.Owners().ownedMask==3,
        "left trigger uses detonator while right gun and both hand owners remain attached");
    f.Step();Check(FixtureNative::detonations==before+1,"held detonator trigger does not repeat activation");
    f.raw.hands[Left].trigger=0;f.Step();f.raw.hands[Left].trigger=1;f.Step();
    Check(FixtureNative::detonations==before+2,"detonator reactivates on a new squeeze");
    f.focused=false;f.raw.hands[Left].trigger=0;f.Step();f.raw.hands[Left].trigger=1;f.Step();
    Check(FixtureNative::detonations==before+2,"focus loss blocks tool activation");
}
void NativeThrowArbitration(){
    Fixture f;f.Pick(Right,2001);f.raw.hands[Left].trigger=1;f.raw.hands[Right].trigger=1;f.Step();
    Check(InteractionRuntime::NativeThrowActive(GetTickCount())&&f.Fire()==0,"native throw charge excludes direct firearm dispatch");
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Left].trigger==1&&filtered.hands[Right].trigger==1,"charge trigger and LMB confirmation reach native helper");
    f.raw.hands[Left].trigger=.5f;f.Step();Check(InteractionRuntime::NativeThrowActive(GetTickCount()),"throw charge uses trigger hysteresis");
    f.raw.hands[Left].trigger=0;f.Step();Check(!InteractionRuntime::NativeThrowActive(GetTickCount()),"releasing charge restores normal weapon ownership");
    f.raw.hands[Right].trigger=0;f.Step();f.Add(2002,Left);f.Grip(Left,1);
    f.raw.hands[Left].trigger=1;f.Step();Check(!InteractionRuntime::NativeThrowActive(GetTickCount()),"dual-held left trigger remains independent firing, not a throw chord");
    Fixture bomb;bomb.Add(2003,Right);FixtureNative::context.candidates[0].type=8;bomb.Grip(Right,1);
    Check(InteractionRuntime::FirearmMask(GetTickCount())==0,"bomb with weapon inheritance never acquires firearm dispatch");
    bomb.raw.hands[Right].trigger=1;bomb.Step();filtered=bomb.raw;
    InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].trigger==0,"mine surface placement suppresses the native action trigger");
    bomb.raw.hands[Right].trigger=0;bomb.Step();const auto mineDrops=FixtureNative::commands.size();
    bomb.Grip(Right,0);
    Check(FixtureNative::commands.size()==mineDrops+1&&FixtureNative::commands.back().kind==InteractionGame::Kind::Drop,
        "releasing mine grip dispatches physical drop instead of leaving it stuck in the hand");
}
void DiagnosticsExplainBlockedGrab(){
    Fixture f;f.Add(1601,Left);f.Step();
    auto status=InteractionRuntime::Snapshot();
    Check(status.gameplay&&status.supported&&!status.busy&&status.trackingFresh&&!status.paused,
        "ready native interaction gates are reported accurately");
    Check(status.candidateCount==1&&Near(status.nearestMeters[Left],0)&&status.nearestMeters[Right]>.6f,
        "candidate diagnostics use native post-IK hand distance in metres");
    Check(status.armed[Left]&&status.handFresh[Left]&&!status.gripDown[Left]&&status.grabAllowed[Left],
        "fresh neutral grip and reload arbitration are observable");
    FixtureNative::context.supported=false;f.Grip(Left,1);status=InteractionRuntime::Snapshot();
    Check(!status.supported&&status.paused&&!status.armed[Left]&&status.gripDown[Left],
        "unsupported native item context reports why a held grip cannot grab");
    FixtureNative::context.supported=true;f.Grip(Left,0);
    FixtureNative::context.busy=true;f.Step();status=InteractionRuntime::Snapshot();
    Check(status.busy&&status.paused,"native action queue blocking is visible independently of tracking");
    FixtureNative::context.busy=false;f.raw.hands[Left].inputValid=false;f.Step();status=InteractionRuntime::Snapshot();
    Check(status.trackingFresh&&!status.handFresh[Left]&&!status.armed[Left],
        "invalid individual controller input is visible with a fresh head pose");
}
void WrongOrMissingSolvedPosePauses(){
    Fixture f;f.Pick(Right,1701);f.raw.hands[Right].trigger=1;f.Step();
    Check(f.Fire()==2,"fixture firearm is active before invalid skeletal identity");
    auto other=f.pose;other.player+=0x100;
    InteractionRuntime::AfterPose(other,nullptr);
    const auto before=FixtureNative::commands.size();++FixtureNative::context.gameFrame;
    InteractionRuntime::GameplayTick(f.pose.player);
    Check(InteractionRuntime::Snapshot().paused&&f.Fire()==0&&FixtureNative::triggerMasks.back()==0&&
        FixtureNative::commands.size()==before,"pose from another player cannot mutate items or retain firing");
    f.raw.hands[Right].trigger=0;f.Step();
}
}

void NativeRightButtonReload(){
    wchar_t temporary[MAX_PATH]{},ini[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"rld",0,ini)!=0,"native reload config path");
    WritePrivateProfileStringW(L"Input",L"NativeReloadButton",L"1",ini);
    Check(InteractionRuntime::Install(0x400000,ini,100),"explicit native reload option");
    Fixture f;f.Pick(Right,1801);f.Step();
    const auto before=FixtureNative::commands.size();
    f.raw.hands[Right].buttons=1;f.raw.hands[Left].buttons=0x100;f.Step();
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Right].buttons&1)&&!(filtered.hands[Left].buttons&0x100),"pressing A waits for tap/hold decision; X remains direct action");
    auto menu=f.raw;InteractionRuntime::FilterInput(menu,true,GetTickCount());
    Check(menu.hands[Right].buttons==1&&menu.hands[Left].buttons==0x100,"front-end menu buttons remain available");
    f.raw.hands[Right].buttons=0;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Right].buttons&1),"a menu cancels the pending tap even if it closes before release");
    f.raw.hands[Right].buttons=1;f.Step();f.raw.hands[Right].buttons=0;f.Step();
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].buttons&1,"short A reloads only after release");
    Check(FixtureNative::commands.size()==before,"button reload never dispatches an instant ammo mutation");
    f.raw.hands[Right].buttons=1;f.focused=false;f.Step();f.focused=true;f.Step();
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Right].buttons&1),"focus recovery cannot rearm a continuously held A");
    f.raw.hands[Right].buttons=0;f.Step();f.raw.hands[Right].buttons=1;f.Step();
    f.raw.hands[Right].buttons=0;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].buttons&1,"a new tap after focus recovery reloads on release");
    f.raw.hands[Right].buttons=1;FixtureNative::context.busy=true;f.Step();FixtureNative::context.busy=false;f.Step();
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Right].buttons&1),"finishing a native animation cannot replay held reload");
    f.raw.hands[Right].buttons=0;f.Step();
    f.raw.hands[Left].inputValid=false;f.controlsArmed=false;f.Step();f.raw.hands[Right].buttons=1;f.Step();
    f.raw.hands[Right].buttons=0;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].buttons&1,"right reload does not need left controller or movement arming");
    Fixture left;left.Pick(Left,1803);left.Step();left.raw.hands[Right].buttons=1;left.raw.hands[Left].buttons=0x100;left.Step();
    filtered=left.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Right].buttons&1)&&!(filtered.hands[Left].buttons&0x100),"left-only native reload stays gated");
#ifdef INTERACTION_RUNTIME_TEST
    {
        static std::uint32_t requested[2]{};
        InteractionRuntime::SetDualReloadRequestForTests(+[](std::uint32_t,std::uint32_t ref,unsigned h)->BOOL{
            requested[h]=ref;return TRUE;
        });
        Fixture dual;dual.Pick(Right,1801);dual.Pick(Left,1802);dual.Step();
        FixtureNative::context.busy=true;
        dual.raw.hands[Left].pose.positionValid=false;
        dual.raw.hands[Left].buttons=0x100;dual.Step();
        Check(!requested[Left]&&!requested[Right],"busy dual reload is deferred");
        FixtureNative::context.busy=false;dual.Step();
        Check(requested[Left]==1802&&!requested[Right],"fresh X selects the left firearm even if position tracking drops");
        requested[Left]=0;dual.Step();
        Check(!requested[Left],"held X cannot repeat the reload request");
        FixtureNative::context.hand[Left].twoHanded=true;
        dual.raw.hands[Right].buttons=1;dual.Step();
        filtered=dual.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(requested[Right]==1801&&!(filtered.hands[Right].buttons&1),"A reloads the right firearm without injecting R");
        InteractionRuntime::SetDualReloadRequestForTests(nullptr);
    }
#endif
    DeleteFileW(ini);
}
void NativeAndPhysicalCrouchCamera(){
    // The runtime reads the native stance at player+B64. A synthetic numeric
    // identity may accidentally address mapped memory in the embedded fixture.
    // Supply an owned actor and the stance corresponding to each native pose.
    Fixture f;unsigned char actor[0xC00]{};
    f.pose.player=FixtureNative::context.player=reinterpret_cast<std::uintptr_t>(actor);
    Hands::Pose reference=f.raw.head;reference.position[1]=1.7f;reference.tick=GetTickCount();
    const auto step=[&](float nativeHeight,float headHeight,bool physical){
        const std::uint32_t stance=nativeHeight<150?0x800u:0u;
        std::memcpy(actor+0xB64,&stance,sizeof(stance));
        f.pose.headPosition[1]=nativeHeight;f.raw.head.position[1]=headHeight;f.Stamp();
        InteractionRuntime::Observe(f.raw,true,true,true,f.calibration,&reference,false,false,false,physical);
        ++FixtureNative::context.gameFrame;InteractionRuntime::AfterPose(f.pose,nullptr);
        InteractionRuntime::GameplayTick(f.pose.player);
        VROptions::PlayerView view{};Check(InteractionRuntime::ReadPlayerView(&view),"crouch has a fresh shared camera/hand anchor");return view;
    };
    auto view=step(170,1.7f,false);Check(Near(view.position[1],170)&&view.eyeDrop==0,"standing shared anchor is at tracked floor reference");
    view=step(100,1.7f,false);Check(Near(view.position[1],100)&&Near(view.eyeDrop,70),"native button crouch lowers shared eye and exposes matching compensation");
    view=step(100,1.f,true);Check(Near(view.position[1],170)&&view.eyeDrop==0,"physical crouch is applied by HMD displacement once");
    view=step(120,1.6f,false);Check(Near(view.position[1],170)&&view.eyeDrop==0,"physical recovery ignores the remaining native stance animation");
    step(170,1.7f,false);view=step(110,1.7f,false);Check(Near(view.position[1],110),"later button crouch resumes native camera lowering");
}
void SeatedEyeCamera(){
    Fixture f;unsigned char actor[0xC00]{};
    f.pose.player=FixtureNative::context.player=reinterpret_cast<std::uintptr_t>(actor);
    Hands::Pose reference=f.raw.head;
    const auto step=[&](float nativeHeight,float headHeight,bool physical){
        const std::uint32_t stance=nativeHeight<150?0x800u:0u;
        std::memcpy(actor+0xB64,&stance,sizeof(stance));
        f.pose.headPosition[1]=nativeHeight;f.raw.head.position[1]=headHeight;f.Stamp();
        InteractionRuntime::Observe(f.raw,true,true,true,f.calibration,&reference,false,false,false,physical);
        ++FixtureNative::context.gameFrame;InteractionRuntime::AfterPose(f.pose,nullptr);InteractionRuntime::GameplayTick(f.pose.player);
        VROptions::PlayerView out{};Check(InteractionRuntime::ReadPlayerView(&out),"fresh native seated eye");return out;
    };
    VROptions::PlayerView view{};
    wchar_t temp[MAX_PATH]{},dir[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    Check(GetTempFileNameW(temp,L"sit",0,dir)&&DeleteFileW(dir)&&CreateDirectoryW(dir,nullptr),"isolated seated profile");
    const auto mod=std::wstring(dir)+L"\\mod.ini",hands=std::wstring(dir)+L"\\hands.ini";
    WritePrivateProfileStringW(L"Camera",L"SeatedMode",L"1",mod.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"load seated eye policy");
    for(float physicalHeight:{.8f,1.6f}){
        ++f.calibration;reference.position[1]=physicalHeight;reference.tick=GetTickCount();
        view=step(156,physicalHeight,false);
        Check(Near(view.position[1],156)&&view.eyeDrop==0,"recenter seated or standing uses actual native eyes rather than 170cm");
        Sleep(130);view=step(156,physicalHeight,false); // Settle the native pose before testing later animation changes.
        view=step(92,physicalHeight,false);
        Check(Near(view.position[1],92)&&view.eyeDrop==0,"seated button crouch follows native eyes without subtracting stance twice");
        view=step(156,physicalHeight,false);Check(Near(view.position[1],156),"seated native standing height restores exactly");
        view=step(168,physicalHeight,false);Check(Near(view.position[1],156),"idle or post-action head animation cannot raise seated eye");
        ++f.calibration;reference.tick=GetTickCount();view=step(166,physicalHeight,false);
        Check(Near(view.position[1],156),"recenter does not resample an animated standing head");
    }
    DeleteFileW(mod.c_str());RemoveDirectoryW(dir);
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"restore ordinary eye policy");
}
void LiveEyeFollowsActorRoot(){
    Fixture f;Hands::Pose reference=f.raw.head;
    unsigned char actor[0xC00]{},root[0x70]{};
    const auto locator=reinterpret_cast<std::uintptr_t>(root);
    std::memcpy(actor+4,&locator,sizeof(locator));
    std::memcpy(root,Glacier,sizeof(Glacier));
    f.pose.player=FixtureNative::context.player=reinterpret_cast<std::uintptr_t>(actor);
    reference.tick=GetTickCount();reference.position[1]=1.70f;f.roomReference=&reference;
    f.Step();
    VROptions::PlayerView initial{};
    Check(InteractionRuntime::ReadPlayerView(&initial)&&initial.referenceTick==reference.tick,"read shared camera and hand anchor");
    // The native root can move between two draws without a new controller
    // sample or a fresh solve. The eye follows every actual step, including
    // an abrupt stop or a switch from forward to lateral locomotion.
    const float steps[][3]{{0,0,20},{0,0,38},{16,0,44},{30,1,44},{30,1,44},{30,0,26}};
    for(const auto& step:steps){
        std::memcpy(root+0x24,step,sizeof(step));
        VROptions::PlayerView live{};
        Check(InteractionRuntime::ReadPlayerView(&live)&&live.referenceTick==reference.tick,"reference stays current while sprinting or strafing");
        for(unsigned a=0;a<3;++a)
            Check(Near(live.position[a],initial.position[a]+step[a]),"the camera and hand anchor follow the latest actor translation together");
    }
}
void NativeReloadWithoutAimAtPouch(){
#ifdef INTERACTION_RUNTIME_TEST
    FixtureNative::manualReloadNotices=0;
    InteractionRuntime::SetManualReloadAuthorizeForTests(FixtureNative::AuthorizeManualReload);
#endif
    wchar_t temporary[MAX_PATH]{},directory[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"nra",0,directory)!=0,"unique native reload profile");
    DeleteFileW(directory);Check(CreateDirectoryW(directory,nullptr)!=FALSE,"native reload profile directory");
    const auto mod=std::wstring(directory)+L"\\mod.ini",hands=std::wstring(directory)+L"\\hands.ini";
    WritePrivateProfileStringW(L"Features",L"ButtonReload",L"1",mod.c_str());
    WritePrivateProfileStringW(L"Features",L"ImmersiveReload",L"0",mod.c_str());
    WritePrivateProfileStringW(L"Features",L"RecoverThrownBlades",L"0",mod.c_str());
    WritePrivateProfileStringW(L"Input",L"NativeReloadButton",L"1",hands.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"native reload profile install");
    Check(!FixtureNative::bladeRecoveryEnabled,"RecoverThrownBlades option reaches the native game adapter");
    {Fixture f;f.Pick(Right,1811);f.AtChest(Right);f.pose.weaponGrip[Right]=false;f.Step();
        const auto before=FixtureNative::commands.size();f.raw.hands[Right].buttons=1;f.Step();
        auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(!(filtered.hands[Right].buttons&1),"pouch overlap cannot reload on button press");
#ifdef INTERACTION_RUNTIME_TEST
        Check(FixtureNative::manualReloadNotices==0,"raw held A cannot authorize an automatic reload exception");
#endif
        f.raw.hands[Right].buttons=0;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].buttons&1,"held firearm reload is available on tap release without an aiming IK grip");
#ifdef INTERACTION_RUNTIME_TEST
        Check(FixtureNative::manualReloadNotices==1&&FixtureNative::manualReloadRef==1811,
            "accepted release publishes manual authorization before native R is injected");
        filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(FixtureNative::manualReloadNotices==1,"the 120ms helper pulse cannot replenish a consumed manual authorization");
        filtered=f.raw;InteractionRuntime::FilterInput(filtered,true,GetTickCount());
        Check(FixtureNative::manualReloadNotices==1,"menu confirmation never publishes a manual reload request");
#endif
        Check(FixtureNative::context.hand[Right].ref==1811&&FixtureNative::commands.size()==before,
            "native reload A at pouch does not stow or drop the firearm");}
    {
        Fixture f;f.Pick(Right,1812);
        f.pose.wrist[Right].position[0]=-4;f.pose.wrist[Right].position[1]=108;f.pose.wrist[Right].position[2]=22.2f;
        f.physicalTargets=true;f.Step();
        for(unsigned i=0;i<5;++i){Sleep(50);f.Step();}
        f.raw.hands[Right].buttons=1;
        for(unsigned i=0;i<12;++i){f.Step();auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
            Check(!(filtered.hands[Right].buttons&1),"holding A near a pouch never requests native reload");Sleep(50);}
        Check(FixtureNative::context.hand[Right].ref==1812,"holding A at a pocket cannot store a firearm in release mode");
        f.raw.hands[Right].buttons=0;f.Step();auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].buttons&1,"A releases a reload request even after a long hold; storage belongs to grip");
#ifdef INTERACTION_RUNTIME_TEST
        Check(FixtureNative::manualReloadNotices==2&&FixtureNative::manualReloadRef==1812,
            "a separate accepted A release authorizes the newly held weapon once");
#endif
    }
#ifdef INTERACTION_RUNTIME_TEST
    InteractionRuntime::SetManualReloadAuthorizeForTests(nullptr);
#endif
    DeleteFileW(mod.c_str());DeleteFileW(hands.c_str());RemoveDirectoryW(directory);
}
void RifleReloadDropsIndependentLeftItem(){
    Fixture f;f.Pick(Right,1910,true);f.Pick(Left,1911);
    f.raw.hands[Right].buttons=1;
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Right].buttons&1),"R waits while the rifle's other hand holds an independent item");
    f.AtChest(Left);f.Step();
    Check(FixtureNative::context.hand[Left].ref==1911,"undecided held A cannot drop the independent left item");
    f.raw.hands[Right].buttons=0;f.Step();
    Check(!FixtureNative::context.hand[Left].ref&&FixtureNative::context.hand[Right].ref==1910,
        "reload drops only the independent left item before native animation");
    Check(FixtureNative::commands.back().kind==InteractionGame::Kind::Drop&&!FixtureNative::commands.back().throwMotion,
        "reload release at the chest is a gravity drop, never stow or assisted swing");
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].buttons&1,"R may proceed after confirmed left drop");
    f.Step();Check(!FixtureNative::context.hand[Left].ref,"held left grip cannot immediately regrab the dropped reload item");
}
void ReleaseDuringNativeReloadPose(){
    Fixture f;f.Pick(Right,1901);const auto before=FixtureNative::commands.size();
    f.pose.actionBusy=true;f.raw.hands[Right].grip=0;f.Step();
    Check(FixtureNative::commands.size()==before&&FixtureNative::context.hand[Right].ref==1901,
        "authored reload pose blocks detachment even before the action manager is busy");
    f.pose.actionBusy=false;f.Step();
    Check(FixtureNative::commands.size()==before+1&&!FixtureNative::context.hand[Right].ref,
        "fresh grip-up after reload pose drops without a second squeeze");
}

void ClothesInput(){
    Fixture f;f.Step();FixtureNative::allowClothes=true;
    for(unsigned button:{0x100u,0x200u}){f.raw.hands[Left].buttons=button;f.Step();
        auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(!(filtered.hands[Left].buttons&0x300),"X/Y cannot reach desktop actions or dedicated outfit change");
        filtered=f.raw;InteractionRuntime::FilterInput(filtered,true,GetTickCount());
        Check((filtered.hands[Left].buttons&0x300)==button,"ordinary pause/front-end menus retain their controller buttons");
        filtered=f.raw;InteractionRuntime::FilterInput(filtered,true,GetTickCount(),true);
        Check(!(filtered.hands[Left].buttons&0x300),"gameplay context-list state cannot leak X/Y back into desktop HUD");
        f.raw.hands[Left].buttons=0;f.Step();}
    Check(!FixtureNative::clothesCalls,"clothes change requires an explicit native menu selection");
    FixtureNative::allowClothes=false;
}
void NativeContextCaptions(){
    Fixture f;f.Step();
    NativeContextMenu::selecting=true;auto heldMenu=f.raw;
    for(auto& hand:heldMenu.hands){hand.trigger=hand.grip=1;hand.stick[0]=hand.stick[1]=1;hand.buttons=0x303;}
    InteractionRuntime::FilterInput(heldMenu,true,GetTickCount());
    Check(!heldMenu.hands[0].stick[0]&&!heldMenu.hands[1].stick[1]&&!heldMenu.hands[1].trigger&&
        !(heldMenu.hands[0].buttons&0x300)&&InteractionRuntime::FireMask(GetTickCount())==0,
        "VR menu consumes movement, turn, fire and desktop selection after raw observation");
    FixtureNative::context.holstered[Right].ref=21100;
    f.raw.hands[Left].buttons=0x200;f.Step();
    VRContextUI::Frame shoulder{};
    Check(InteractionRuntime::ReadContextUI(&shoulder)&&VRContextUILogic::HolsterLabel(shoulder,Right)&&
        !VRContextUILogic::HolsterLabel(shoulder,Left),"the open action menu shows the right holster after it consumes Y");
    FixtureNative::context.holstered[Right]={};f.raw.hands[Left].buttons=0;
    NativeContextMenu::selecting=false;
    f.raw.hands[Left].stick[0]=.8f;f.Step();
    Check(NativeContextMenu::observedMovement,"raw locomotion cancels the Y list before helper input filtering");
    auto walking=f.raw;InteractionRuntime::FilterInput(walking,false,GetTickCount());
    Check(walking.hands[Left].stick[0]==.8f,"leaving a canceled Y menu retains locomotion input");
    f.raw.hands[Left].stick[0]=0;f.Step();Check(!NativeContextMenu::observedMovement,"neutral movement does not cancel a new action menu");
    auto& entry=BodyDisposal::nativeEntry;entry.owner=0x123456;entry.event=0x234567;entry.command=28;entry.key=NativeContextActions::Key::X;
    lstrcpyW(entry.caption,L"CLOSE LID");BodyDisposal::nativeAvailable=true;f.Step();
    VRContextUI::Frame ui{};Check(InteractionRuntime::ReadContextUI(&ui)&&ui.nativeHint.nativeCommand==28&&
        ui.nativeHint.key[0]==VRContextUI::Key::Y&&!std::wcscmp(ui.nativeHint.caption[0],L"CLOSE LID"),
        "exact native caption and command tuple cross the UI bridge without a verb mapping");
    BodyDisposal::nativeHintOffset=0;f.Step();ui={};
    Check(InteractionRuntime::ReadContextUI(&ui),"context inside a large object's bounds remains readable");
    float distance=0;for(unsigned a=0;a<3;++a)distance+=(ui.nativeHint.position[a]-BodyDisposal::nativePoint[a])*(ui.nativeHint.position[a]-BodyDisposal::nativePoint[a]);
    Check(Near(std::sqrt(distance),70,.01f),"large truck bounds cannot place the native card on the HMD eye plane");
    f.raw.hands[Left].buttons=0x200;f.Step();auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Left].buttons&0x300),"Y is exclusively owned by the VR list adapter");
    BodyDisposal::nativeAvailable=false;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Left].buttons&0x200),"caption loss cannot leak Y to the old list");
    f.raw.hands[Left].buttons=0;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    f.raw.hands[Left].buttons=0x100;f.Step();filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Left].buttons&0x100),"stale native target cannot authorize another press");
    f.raw.hands[Left].buttons=0;f.Step();entry.key=NativeContextActions::Key::Y;entry.command=41;lstrcpyW(entry.caption,L"PICK UP KNIFE");
    BodyDisposal::nativeAvailable=true;FixtureNative::allowClothes=true;f.Step();f.raw.hands[Left].buttons=0x200;f.Step();
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Left].buttons&0x300)&&!FixtureNative::clothesCalls,
        "native Y uses its original selection without also executing the physical clothes shortcut");
    BodyDisposal::nativeAvailable=false;FixtureNative::allowClothes=false;f.raw.hands[Left].buttons=0;f.Step();
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
}
void QuickWeaponGripOwnership(){
    Fixture f;
    constexpr std::uint32_t held=6731,nearby=6732;
    f.Pick(Left,held);f.Add(nearby,Right);
    FixtureNative::context.hand[Left].type=17; // 6 Shooter
    f.Step();
    f.raw.hands[Left].buttons=0x200;
    NativeContextMenu::quickSelecting=true;NativeContextMenu::gripClaim={true,3};
    auto filtered=f.raw;
    for(auto& hand:filtered.hands){hand.grip=hand.trigger=1;hand.stick[0]=.9f;}
    InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Left].stick[0]==.9f&&!filtered.hands[Right].stick[0]&&
        !filtered.hands[Left].grip&&!filtered.hands[Right].grip,
        "quick ring retains left-stick locomotion while consuming browsing and grip");
    f.raw.hands[Left].grip=0;f.raw.hands[Right].grip=1;f.Step();
    Check(NativeContextMenu::observedGrip.valid==3&&NativeContextMenu::observedGrip.down==2,
        "menu sees the unfiltered right Grip press and left release");
    const auto owners=f.Owners();
    Check(owners.ownedMask==3&&!owners.rawValidMask&&!FixtureNative::context.hand[Right].ref&&
        FixtureNative::context.hand[Left].ref==held,
        "quick row owns both grip edges without a pickup, reload or world drop");
    SceneAmmoBridge::Frame ammo{};
    Check(InteractionRuntime::ReadSceneAmmo(&ammo)&&!(ammo.freeHands|ammo.gripMask|ammo.drawHands),
        "quick weapon Grip cannot take a magazine or a mission item");
    f.raw.hands[Left].buttons=0;
    NativeContextMenu::quickSelecting=false;NativeContextMenu::gripClaim={false,2};f.Step();
    Check(!FixtureNative::context.hand[Right].ref&&!FixtureNative::context.hand[Left].ref,
        "closing the wheel honors the original revolver's Grip-up while consuming the empty hand's squeeze");
    NativeContextMenu::gripClaim={};f.Grip(Right,0);f.Grip(Right,1);
    Check(FixtureNative::context.hand[Right].ref==nearby,
        "new grip cycle restores normal pickup");
    FixtureNative::context.quickGripHands=2;
    NativeContextMenu::gripClaim={false,2};
    f.Step();
    Check(FixtureNative::context.hand[Right].ref==nearby,"a wheel draw survives while physical Grip is held");
    f.raw.hands[Right].buttons=1;f.Step();const auto receiver=f.Owners();
    Check((receiver.rawValidMask&2)&&receiver.buttons[Right]==1,
        "a consumed wheel Grip cannot consume the receiver magazine release button");
    f.raw.hands[Right].buttons=0;
    f.Grip(Right,0);
    Check(!FixtureNative::context.hand[Right].ref,"a wheel draw drops on raw Grip-up even before menu input consumption clears");
    FixtureNative::context.quickGripHands=0;
    f.Pick(Left,held);
    NativeContextMenu::quickSelecting=true;NativeContextMenu::gripClaim={true,3};f.Step();
    NativeContextMenu::quickSelecting=false;NativeContextMenu::gripClaim={false,3};
    FixtureNative::context.hand[Right]=f.Add(nearby,Right);
    FixtureNative::context.quickGripHands=3;
    ++FixtureNative::context.inventoryCancelSerial;
    f.raw.hands[Right].grip=1;f.Step();
    Check(FixtureNative::context.hand[Left].ref==held&&FixtureNative::context.hand[Right].ref==nearby,
        "the menu's closing grip mask cannot manufacture a release in either hand");
    f.Grip(Left,0);
    Check(!FixtureNative::context.hand[Left].ref&&FixtureNative::context.hand[Right].ref==nearby,
        "successful off-hand draw restores Grip release of the original weapon independently");
    NativeContextMenu::gripClaim={};
    Fixture longGun;
    longGun.Pick(Left,held+2,true);
    NativeContextMenu::quickSelecting=true;NativeContextMenu::gripClaim={true,3};longGun.Step();
    Check(FixtureNative::context.hand[Left].ref==held+2,"opening the wheel preserves a squeezed long firearm");
    longGun.Grip(Left,0);
    Check(!FixtureNative::context.hand[Left].ref&&
        FixtureNative::commands.back().kind==InteractionGame::Kind::Drop,
        "Grip-up drops a long firearm to the world even while the wheel is open");
    NativeContextMenu::quickSelecting=false;NativeContextMenu::gripClaim={};
}
void HandActionEntersNativeMenu(){
    Fixture f;f.physicalTargets=true;
    BodyDisposal::handAvailable=true;auto& target=BodyDisposal::handTarget;target={};
    target.ref=991;target.event=0x4567;target.nativeAction=target.action=2;target.score=.001f;
    auto& entry=BodyDisposal::handEntry;entry={};entry.owner=0xabcd;entry.event=target.event;entry.command=2;entry.key=NativeContextActions::Key::X;
    lstrcpyW(entry.caption,L"OPEN DOOR");Sleep(105);f.Step();VRContextUI::Frame ui{};
    Check(InteractionRuntime::ReadContextUI(&ui)&&ui.hint.primary==VRContextUI::Action::Open&&
        ui.hint.nativeOwner==entry.owner&&ui.hint.nativeEvent==entry.event&&ui.hint.nativeCommand==2,
        "hand-selected native door hint retains its real owner/event/command without desktop camera hover");
    Check(NativeContextMenu::offeredPlayer==FixtureNative::context.player&&NativeContextMenu::offeredGeneration&&
        NativeContextMenu::offeredTarget.ref==target.ref&&NativeContextMenu::offeredEntry.owner==entry.owner&&
        NativeContextMenu::offeredEntry.event==entry.event&&NativeContextMenu::offeredEntry.command==entry.command,
        "the displayed hand action is offered to the action menu with its exact native receipt and scene generation");
    BodyDisposal::handAvailable=false;Sleep(105);f.Step();
    Check(!NativeContextMenu::offeredTarget.ref&&!NativeContextMenu::offeredEntry.command,"a lost hand target clears the offered action");
}
void DirectBodyGripArbitration(){
    Fixture f;f.physicalTargets=true;
    FixtureNative::requestedBodyMask=1;
    const auto before=FixtureNative::commands.size();
    f.raw.hands[Left].trigger=1;f.Grip(Left,1);
    Check(FixtureNative::bodyStats.ownedMask==1&&f.Owners().ownedMask==1,
        "body grip reserves the empty physical hand for other subsystems");
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Left].trigger==0&&FixtureNative::commands.size()==before,
        "body grip blocks native trigger actions without creating an item command");
    f.Step();Check(FixtureNative::bodyStats.ownedMask==1,"owned body remains available on following frames");
    f.raw.hands[Left].buttons=0x100;f.Step();
    Check(!FixtureNative::bodyFrame.hidePressed,"body disposal waits for explicit held-menu selection");
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(!(filtered.hands[Left].buttons&0x100)&&filtered.hands[Left].grip==1,
        "disposal X cannot open the native paused action list or release the raw grip");
    f.Step();Check(!FixtureNative::bodyFrame.hidePressed,"holding X does not repeat disposal every game frame");
    f.raw.hands[Left].buttons=0;f.Step();
    f.Pick(Right,2100);f.Step();
    Check(FixtureNative::bodyStats.ownedMask==1,"other hand pickup cannot release the existing body pin");
    f.Grip(Left,0);Check(!(f.Owners().ownedMask&1),"grip release frees the body hand");
    f.Grip(Left,1);f.focused=false;f.Step();
    Check(!FixtureNative::bodyStats.ownedMask,"loss of focus releases the body pin");
    f.focused=true;f.Grip(Left,0);f.Grip(Left,1);FixtureNative::context.busy=true;f.Step();
    Check(!FixtureNative::bodyStats.ownedMask,"native actions cannot retain physical body pins");
    FixtureNative::context.busy=false;f.Grip(Left,0);f.Grip(Left,1);
    f.physicalLeftActive=false;f.Step();
    Check(!FixtureNative::bodyStats.ownedMask,"missing controller target cannot pull a body toward the animated wrist");
    f.physicalLeftActive=true;f.Grip(Left,0);f.Grip(Left,1);Sleep(110);f.Step();
    Check(!FixtureNative::bodyStats.ownedMask,"first frame after a pause releases stale body ownership");

    Fixture lost;lost.physicalTargets=true;FixtureNative::requestedBodyMask=1;lost.Grip(Left,1);
    FixtureNative::requestedBodyMask=0;lost.Add(2102,Left);lost.Step();lost.Step();
    Check(!FixtureNative::context.hand[Left].ref,"a broken body pin cannot silently become an item pickup while grip stays held");
    lost.Grip(Left,0);lost.Grip(Left,1);
    Check(FixtureNative::context.hand[Left].ref==2102,"neutral grip restores item pickup after body release");

    Fixture item;item.physicalTargets=true;FixtureNative::requestedBodyMask=1;
    auto& rifle=item.Add(2101,Left,true);rifle.extended=true;
    std::memcpy(rifle.grabEnd,rifle.world.position,sizeof(rifle.grabEnd));rifle.world.position[2]-=70;
    item.Grip(Left,1);
    Check(!FixtureNative::bodyStats.ownedMask&&FixtureNative::context.hand[Left].ref==2101,
        "a deliberately touched item takes priority over a nearby body");
    item.Step();Check(!FixtureNative::bodyFrame.hands[Left].available,
        "native weapon ownership excludes body grabbing with that hand");
    for(int hand:{Left,Right}){
        Fixture distant;distant.physicalTargets=true;FixtureNative::requestedBodyMask=1u<<hand;
        auto& gun=distant.Add(2110+hand,hand);gun.world.position[2]+=45;
        distant.Grip(hand,1);
        Check(!FixtureNative::bodyStats.ownedMask&&FixtureNative::context.hand[hand].ref==unsigned(2110+hand),
            "pointed weapon inside normal pickup reach wins over a nearby body, in either hand");
    }
}

void BodyGripVisualContactKeepsPhysicalPull(){
    for(unsigned hand=0;hand<2;++hand){
        Fixture f;f.physicalTargets=true;FixtureNative::requestedBodyMask=1u<<hand;f.Grip(hand,1);
        Check(InteractionRuntime::BodyGrabActive(f.pose.player)&&!InteractionRuntime::BodyGrabActive(f.pose.player+1),
            "body visibility uses only the active player grip");
        const auto physicalPalm=HandPalm::Center<InteractionMath::Vec3>(f.pose.wrist[hand].rotation,f.pose.wrist[hand].position,100);
        const float palm[]{physicalPalm.x*100,physicalPalm.y*100,physicalPalm.z*100};
        for(unsigned a=0;a<3;++a)Check(Near(FixtureNative::bodyFrame.hands[hand].position[a],palm[a]),
            "native body pin acquisition uses the physical palm rather than wrist");
        FixtureNative::bodyContactValid=true;
        for(unsigned a=0;a<3;++a)FixtureNative::bodyContact[hand][a]=palm[a]+(a==0?17.f:a==1?-10.f:5.f);
        const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};HandsAim::Ray rays[2]{};
        HandsMath::Transform targets[2]{f.pose.wrist[0],f.pose.wrist[1]};const auto untouched=targets[1-hand];
        unsigned bodyContactMask=0;
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount(),nullptr,nullptr,nullptr,{},&bodyContactMask);
        Check(bodyContactMask==(1u<<hand),"only the gripping hand leaves wall contact to the ragdoll solver");
        const auto visible=HandPalm::Center<InteractionMath::Vec3>(targets[hand].rotation,targets[hand].position,100);
        const float visiblePalm[]{visible.x*100,visible.y*100,visible.z*100};
        PhysicalHandBridge::State physical{};Check(InteractionRuntime::ReadPhysicalHands(&physical),"body contact keeps exported tracking available");
        for(unsigned a=0;a<3;++a){
            Check(Near(visiblePalm[a],FixtureNative::bodyContact[hand][a]),"visible palm touches the actual ragdoll endpoint in either hand");
            Check(Near(physical.position[hand][a]*100,f.pose.wrist[hand].position[a]),"body contact never feeds corrected wrist back to physical pull");
        }
        Check(!std::memcmp(targets[hand].rotation,f.pose.wrist[hand].rotation,36)&&!std::memcmp(&targets[1-hand],&untouched,sizeof(untouched)),
            "body endpoint changes only the gripping wrist translation");
        FixtureNative::bodyContactValid=false;targets[0]=f.pose.wrist[0];targets[1]=f.pose.wrist[1];
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount(),nullptr,nullptr,nullptr,{},&bodyContactMask);
        Check(!bodyContactMask,"loss of the native pin re-enables ordinary hand collision");
        Check(!std::memcmp(&targets[hand],&f.pose.wrist[hand],sizeof(targets[hand])),"lost exact body lease cannot pull the visible hand to a stale point");
        f.Grip(hand,0);Check(!InteractionRuntime::BodyGrabActive(f.pose.player),"grip-up immediately restores ordinary body visibility");
        f.Grip(hand,1);f.focused=false;f.Step();Check(!InteractionRuntime::BodyGrabActive(f.pose.player),"focus loss cannot keep the body-only visibility override");
    }
}
void EmbeddedBladeBeatsBodyAndOutfit(){
    for(int hand:{Left,Right}){
        Fixture f;f.physicalTargets=true;FixtureNative::requestedBodyMask=1u<<hand;FixtureNative::allowClothes=true;
        auto& blade=f.Add(17200+hand,hand);blade.embedded=true;blade.world.position[2]+=30;
        f.Step();VRContextUI::Frame ui{};
        Check(InteractionRuntime::ReadContextUI(&ui)&&ui.hint.ref==unsigned(17200+hand)&&ui.hint.primary==VRContextUI::Action::PickupWeapon,
            "embedded knife hint wins over a closer outfit context action");
        f.Grip(hand,1);
        Check(!FixtureNative::bodyStats.ownedMask&&FixtureNative::context.hand[hand].ref==unsigned(17200+hand),
            "grip extracts the highlighted blade without acquiring its victim");
    }
}

void BodyGripWalkOnly(){
    for(int hand:{Left,Right}){
        Fixture f;f.physicalTargets=true;FixtureNative::requestedBodyMask=1u<<hand;
        f.Grip(hand,1);Check(FixtureNative::bodyStats.ownedMask==(1u<<hand),"body grip acquired for walk-only check");
        f.raw.hands[Left].buttons=0x400;f.raw.hands[Left].stick[1]=1;f.Step();
        auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(!(filtered.hands[Left].buttons&0x400)&&filtered.hands[Left].stick[1]==1,
            "either body hand blocks sprint while preserving walk direction");
        Check(f.raw.hands[Left].buttons&0x400,"raw controller gestures remain unchanged");
        auto menu=f.raw;InteractionRuntime::FilterInput(menu,true,GetTickCount());
        Check(menu.hands[Left].buttons&0x400,"menu input is not changed by walking restriction");
        filtered=f.raw;filtered.hands[Right].buttons=0x4;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Left].buttons&0x400,"two-stick options chord remains available");
        f.Grip(hand,0);filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Left].buttons&0x400,"releasing body restores sprint without losing movement");
    }
}
void ScenePropArbitration(){
    for(int hand:{Left,Right}){
        Fixture f;f.physicalTargets=true;FixtureNative::requestedPropMask=1u<<hand;f.Grip(hand,1);f.Step();
        Check(FixtureNative::propStats.grip.ownedMask==(1u<<hand)&&f.Owners().ownedMask==(1u<<hand),"prop grip reserves either empty physical hand");
        f.raw.hands[hand].trigger=1;auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[hand].trigger==0,"scene prop trigger cannot issue native weapon actions");
        FixtureNative::requestedBodyMask=1u<<hand;f.Step();
        Check(!FixtureNative::bodyFrame.hands[hand].available&&FixtureNative::propStats.grip.ownedMask==(1u<<hand),"an existing prop excludes body grip on that hand");
        f.focused=false;f.Step();Check(!FixtureNative::propStats.grip.ownedMask,"focus loss releases prop reservation");
    }
    Fixture item;item.physicalTargets=true;FixtureNative::requestedPropMask=1u<<Left;item.Add(3300,Left);item.Grip(Left,1);
    Check(!FixtureNative::propStats.grip.ownedMask&&FixtureNative::context.hand[Left].ref==3300,"native item pickup wins over nearby scene props");
    Fixture body;body.physicalTargets=true;FixtureNative::requestedBodyMask=FixtureNative::requestedPropMask=1u<<Left;body.Grip(Left,1);
    Check(FixtureNative::bodyStats.ownedMask==1&&!FixtureNative::propStats.grip.ownedMask,"a body and a prop cannot own the same hand");
}

void MinePlacementNeedsSurfaceAndFreshTrigger(){
    for(int hand:{Left,Right}){
        Fixture f;auto& mine=f.Add(2200+hand,hand);mine.type=ItemPolicy::Bomb;mine.stowable=false;
        f.Grip(hand,1);f.Step();
        const auto before=FixtureNative::commands.size();
        f.raw.hands[hand].trigger=1;f.Step();
        const auto queries=FixtureNative::placementQueries;
        Check(FixtureNative::commands.size()==before&&FixtureNative::context.hand[hand].ref==2200u+hand,
            "mine trigger in air retains native and physical ownership without a release transaction");
        auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[hand].trigger==0,"mine trigger never leaks to vanilla place/action control");
        FixtureNative::surfaceAvailable=true;f.Step();
        Check(FixtureNative::commands.size()==before&&FixtureNative::placementQueries==queries,
            "walking toward a wall with trigger held does not unexpectedly plant the mine");
        f.raw.hands[hand].trigger=0;f.Step();f.raw.hands[hand].trigger=1;f.Step();
        Check(FixtureNative::commands.size()==before+1&&FixtureNative::commands.back().kind==InteractionGame::Kind::PlaceMine&&
            !FixtureNative::context.hand[hand].ref,"fresh index press near surface places the mine in either hand");
        f.Step();Check(!FixtureNative::context.hand[hand].ref,"holding grab after planting cannot immediately reacquire the mine");
    }
    Fixture f;auto& mine=f.Add(2203,Right);mine.type=ItemPolicy::Bomb;mine.stowable=false;
    f.Grip(Right,1);f.Step();FixtureNative::surfaceAvailable=true;
    const auto before=FixtureNative::commands.size();f.focused=false;f.raw.hands[Right].trigger=1;f.Step();
    Check(FixtureNative::commands.size()==before,"focus loss blocks mine placement");
    f.focused=true;f.Step();Check(FixtureNative::commands.size()==before,"held trigger cannot place after focus returns without neutral rearming");
}

void PhysicalBinocularRelease(){
    for(int type:{0x10A,0x119,0x11A}){
        Fixture f;auto& binoc=f.Add(2300+type,Left);binoc.type=type;binoc.weapon=false;binoc.stowable=false;
        FixtureNative::context.hand[Left]=binoc;FixtureNative::context.hand[Left].inInventory=true;
        const auto before=FixtureNative::commands.size();f.Step();
        Check(!FixtureNative::context.hand[Left].ref&&FixtureNative::commands.size()==before+1&&
            FixtureNative::commands.back().kind==InteractionGame::Kind::Drop,"native binocular selected with open grip drops without a second squeeze");
    }
    Fixture f;auto& binoc=f.Add(2700,Left);binoc.type=0x10A;binoc.weapon=false;binoc.stowable=false;
    FixtureNative::context.hand[Left]=binoc;FixtureNative::context.hand[Left].inInventory=true;
    f.Grip(Left,1);Check(FixtureNative::context.hand[Left].ref==2700,"held grip retains selected binocular");
    f.focused=false;f.Grip(Left,0);Check(FixtureNative::context.hand[Left].ref==2700,"focus loss cannot manufacture binocular release");
    f.focused=true;f.Step();Check(!FixtureNative::context.hand[Left].ref,"fresh open grip releases binocular after focus returns");
}
void ProfileSocketsSurviveHandTransfer(){
    wchar_t temp[MAX_PATH]{},folder[MAX_PATH]{},file[MAX_PATH]{};GetTempPathW(MAX_PATH,temp);
    swprintf(folder,MAX_PATH,L"GripRuntime-%lu",temp,GetCurrentProcessId());Check(CreateDirectoryW(folder,nullptr),"create isolated profile fixture");
    swprintf(file,MAX_PATH,L"%ls\\weapon-grips.ini",folder);
    wchar_t controls[MAX_PATH]{};swprintf(controls,MAX_PATH,L"%ls\\hands.ini",folder);
    Check(WritePrivateProfileStringW(L"GripEditor",L"LegacyUI",L"1",controls),"explicitly enable legacy panel fixture");
    WeaponGrip::Profile profile;profile.enabled=1;profile.sockets[1].position[2]=.47f;
    profile.sockets[1].hands[Left].curl=.8f;profile.sockets[1].hands[Left].elbow=33;
    profile.sockets[1].hands[Left].offset[0]=.03f;profile.sockets[1].hands[Right].offset[0]=-.04f;
    FILE* stream=_wfopen(file,L"wb");Check(stream!=nullptr,"profile file opens");const auto text=WeaponGrip::Serialize({{4,profile}});std::fwrite(text.data(),1,text.size(),stream);std::fclose(stream);
    GripEditor::Initialize(folder);
    Fixture f;f.pose.wrist[Left].position[0]=f.pose.wrist[Right].position[0];f.pose.wrist[Left].position[2]=f.pose.wrist[Right].position[2]+47;
    f.Pick(Right,2901,true);
    HandsMath::Transform rendered[2]{},controllers[2]{f.pose.wrist[0],f.pose.wrist[1]};
    auto adjust=[&]{
        HandsMath::Transform targets[2]{controllers[0],controllers[1]};HandsAim::Ray rays[2]{};
        for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}
        const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        InteractionRuntime::AdjustTargets(f.pose,targets,active,rays,up,GetTickCount());
        rendered[0]=targets[0];rendered[1]=targets[1];f.pose.wrist[0]=targets[0];f.pose.wrist[1]=targets[1];
        GripBridge::State state;Check(GripEditor::Read(&state)&&state.valid,"profile publishes actual weapon frame");return state;
    };
    const auto start=adjust();
    Check(Near(start.profile.sockets[1].position[2],.47f),"saved fore-end is used without recapturing animation");
    int owner=Right;
    for(int i=0;i<6;++i){
        const int next=1-owner;f.Grip(next,1);Check(InteractionRuntime::Snapshot().owner[next]==static_cast<unsigned>(InteractionLogic::State::Support),"exact calibrated second zone acquires support");
        f.Grip(owner,0);Check(FixtureNative::context.hand[next].ref==2901,"calibrated handoff retains exact native instance");
        f.pose.weaponGrip[owner]=false;f.pose.weaponGrip[next]=true;owner=next;
        const auto current=adjust();for(int a=0;a<3;++a)Check(Near(current.weapon.origin[a],start.weapon.origin[a],.002f),"repeated handoff keeps one weapon origin without socket drift");
        float offset[3]{},basis[9]{};Check(HandsGame::testCalibrationAttachment&&HandsGame::testCalibrationAttachment(f.pose.player,owner,2901,offset,basis,nullptr),"profile supplies complete native attacher compensation");
    }
    // Calibration is modal: raw grip release cannot drop the test weapon.
    GripEditor::Command(GripBridge::Version,GripBridge::Toggle);GripEditor::Tick();
    const auto modal=f.Owners();Check(modal.ownedMask==3&&!modal.rawValidMask&&!modal.buttons[0]&&!modal.buttons[1],
        "grip editor reserves both hands and hides its buttons from physical reload");
    // Select right fore-end pose even while the right hand natively owns
    // the trigger: both previews swap sockets, the weapon stays anchored.
    for(int i=0;i<6;++i){GripEditor::Command(GripBridge::Version,GripBridge::Next);GripEditor::Tick();}
    GripEditor::Command(GripBridge::Version,GripBridge::Accept);GripEditor::Tick();adjust();
    float previewCurl=0,previewElbow=0;bool previewTrigger=false;
    Check(HandsGame::testCalibrationPose(f.pose.player,Left,&previewCurl,&previewElbow,&previewTrigger,nullptr)&&Near(previewCurl,profile.sockets[0].hands[Left].curl)&&previewTrigger,
        "selecting right fore-end previews the left hand at the handle without a native transfer");
    GripEditor::Command(GripBridge::Version,GripBridge::Close);GripEditor::Tick();
    adjust();
    GripEditor::Command(GripBridge::Version,GripBridge::Direct);GripEditor::Tick();
    const auto frozen=adjust();Check(frozen.directReady&&frozen.hand==static_cast<unsigned>(owner)&&frozen.socket==0,"direct calibration automatically selects the holding hand when there is no support");
    controllers[Right].position[0]+=12;controllers[Left].position[0]+=6;f.pose.wrist[Right].position[0]+=12;f.pose.wrist[Left].position[0]+=6;f.Step();
    const auto moved=adjust();
    for(int a=0;a<3;++a){Check(Near(moved.weapon.origin[a],frozen.weapon.origin[a]),"frozen weapon does not follow either physical wrist");
        Check(Near(rendered[owner].position[a],f.pose.wrist[owner].position[a]),"selected visual hand follows raw tracking instead of a socket preview");}
    float directOffset[3]{},directBasis[9]{};
    Check(HandsGame::testCalibrationAttachment(f.pose.player,Right,2901,directOffset,directBasis,nullptr),"frozen weapon still supplies native attachment compensation");
    GripEditor::Command(GripBridge::Version,GripBridge::Close);GripEditor::Tick();
    GripEditor::Command(GripBridge::Version,GripBridge::Toggle);GripEditor::Tick();
    const auto count=FixtureNative::commands.size();f.Grip(owner,0);Check(FixtureNative::commands.size()==count&&f.Fire()==0,"editor suspends drop and fire while live poses remain available");
    GripEditor::Command(GripBridge::Version,GripBridge::Close);GripEditor::Tick();
    // Pose-only calibration preserves broad native pickup despite tiny saved zones.
    Check(WritePrivateProfileStringW(L"GripEditor",L"LegacyUI",L"0",controls),"disable legacy zones");
    profile.modelValid=1;profile.sockets[0].radius=profile.sockets[1].radius=.025f;
    stream=_wfopen(file,L"wb");Check(stream!=nullptr,"write tiny socket fixture");const auto tiny=WeaponGrip::Serialize({{4,profile}});std::fwrite(tiny.data(),1,tiny.size(),stream);std::fclose(stream);
    GripEditor::Initialize(folder);
    {Fixture broad;broad.physicalTargets=true;broad.Add(2902,Right,true);
        broad.pose.wrist[Right].position[0]+=18;broad.Grip(Right,1);
        Check(FixtureNative::context.hand[Right].ref==2902,"visual calibration retains native floor pickup reach outside tiny sockets");}
    profile.sockets[1].position[2]=.30f;profile.sockets[1].hands[Right].offset[0]=-.04f;
    stream=_wfopen(file,L"wb");Check(stream!=nullptr,"write wrist offset fixture");const auto offsetProfile=WeaponGrip::Serialize({{4,profile}});std::fwrite(offsetProfile.data(),1,offsetProfile.size(),stream);std::fclose(stream);
    GripEditor::Initialize(folder);
    {Fixture grip;grip.physicalTargets=true;
        grip.pose.wrist[Right]=grip.pose.wrist[Left];grip.pose.wrist[Right].position[0]-=4;grip.pose.wrist[Right].position[2]+=30;
        grip.Pick(Left,2903,true);grip.physicalTargets=false;
        HandsMath::Transform targets[2]{grip.pose.wrist[0],grip.pose.wrist[1]};HandsAim::Ray rays[2]{};
        for(auto& ray:rays){ray.active=true;ray.direction[2]=1;}const bool active[2]{true,true};const float up[2][3]{{0,1,0},{0,1,0}};
        InteractionRuntime::AdjustTargets(grip.pose,targets,active,rays,up,GetTickCount());
        grip.pose.wrist[0]=targets[0];grip.pose.wrist[1]=targets[1];
        grip.Grip(Right,1);
        Check(InteractionRuntime::Snapshot().owner[Right]==static_cast<unsigned>(InteractionLogic::State::Support),"right offset wrist acquires support");
        targets[0]=grip.pose.wrist[0];targets[1]=grip.pose.wrist[1];
        InteractionRuntime::AdjustTargets(grip.pose,targets,active,rays,up,GetTickCount()+16);
        Check(Near(rays[Left].direction[0],0,.001f)&&Near(rays[Left].direction[2],1,.001f),"two-hand aim includes the right anatomical wrist offset instead of steering sideways");
        for(int a=0;a<3;++a)Check(Near(targets[Right].position[a],grip.pose.wrist[Right].position[a],.002f),"profile right support wrist stays on its physical contact");}
    DeleteFileW(file);DeleteFileW(controls);GripEditor::Initialize(folder);Check(RemoveDirectoryW(folder),"profile fixture cleanup");
}

void PhysicalMeleeInputAndSafePhase(){
    Fixture f;f.physicalTargets=true;f.Pick(Right,3301);
    FixtureNative::context.hand[Right].type=0x2A;f.raw.hands[Right].trigger=1;f.Step();
    Check(FixtureNative::meleeTicks&&FixtureNative::meleeAllowed&&Near(FixtureNative::meleeRawTrigger,1),
        "physical melee receives fresh raw tracking in the native safe phase");
    auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].trigger==1,"dev native finisher option retains blade trigger");
    wchar_t tmp[MAX_PATH]{},folder[MAX_PATH]{},mod[MAX_PATH]{},hands[MAX_PATH]{};GetTempPathW(MAX_PATH,tmp);
    swprintf(folder,MAX_PATH,L"%lsVR-native-finisher-%lu",tmp,GetCurrentProcessId());Check(CreateDirectoryW(folder,nullptr),"finisher fixture directory");
    swprintf(mod,MAX_PATH,L"%ls\\mod.ini",folder);swprintf(hands,MAX_PATH,L"%ls\\hands.ini",folder);
    Check(WritePrivateProfileStringW(L"Features",L"NativeMeleeFinishers",L"0",mod),"disable native melee option");
    Check(InteractionRuntime::Install(0x400000,hands,100),"reload finisher feature policy");
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(filtered.hands[Right].trigger==0,"physical-only option blocks duplicate native blade click");
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"restore dev native finisher policy");
    DeleteFileW(mod);Check(RemoveDirectoryW(folder),"finisher fixture cleanup");
    filtered=f.raw;InteractionRuntime::FilterInput(filtered,true,GetTickCount());
    Check(filtered.hands[Right].trigger==1,"menu confirmation retains its trigger");
    f.focused=false;f.Step();Check(!FixtureNative::meleeAllowed,"unfocused game pauses physical melee");
    f.focused=true;f.Step();Check(FixtureNative::meleeAllowed,"fresh focus restores melee processing");
}

void ImmersiveToolInput(){
    for(int primary:{Left,Right}){
        Fixture f;f.Add(3400+primary,primary).type=ItemPolicy::FiberWire;f.Grip(primary,1);f.Step();
        const auto oneHandCommands=FixtureNative::commands.size();
        f.raw.hands[primary].trigger=1;f.Step();auto filtered=f.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].trigger==(primary==Right?1.f:0.f),
            "one right handle can request the native finisher without a support grip; a left item cannot attack the native right hand");
        Check(FixtureNative::commands.size()==oneHandCommands&&!InteractionGame::wireVisualReady,
            "one-handle trigger does not move the item, invent a victim or prepare a duplicate wire; native target and range checks remain in control");
        if(primary==Right){
            filtered=f.raw;filtered.hands[Right].grip=0;
            InteractionRuntime::FilterInput(filtered,false,GetTickCount());
            Check(filtered.hands[Right].trigger==0,"one-handle grip release blocks the native attack before the next game tick");
            filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount()+101);
            Check(filtered.hands[Right].trigger==0,"a stale native owner cannot request a wire finisher");
            filtered=f.raw;filtered.hands[Right].inputValid=false;
            InteractionRuntime::FilterInput(filtered,false,GetTickCount());
            Check(filtered.hands[Right].trigger==0,"invalid controller input cannot request the one-handle wire attack");
            f.inventorySelecting=true;f.Step();filtered=f.raw;
            InteractionRuntime::FilterInput(filtered,false,GetTickCount());
            Check(filtered.hands[Right].trigger==0,"inventory selection cannot request a one-handle wire attack");
            f.inventorySelecting=false;
            f.raw.hands[Right].trigger=0;f.raw.hands[Left].trigger=1;f.Step();filtered=f.raw;
            InteractionRuntime::FilterInput(filtered,false,GetTickCount());
            Check(filtered.hands[Right].trigger==0,"free left trigger cannot operate the one-handed right wire");
            f.raw.hands[Left].trigger=0;f.raw.hands[Right].trigger=1;f.focused=false;f.Step();filtered=f.raw;
            InteractionRuntime::FilterInput(filtered,false,GetTickCount());
            Check(filtered.hands[Right].trigger==0,"unfocused one-handle wire cannot request an attack");
            f.focused=true;f.raw.hands[Right].trigger=0;f.Step();
        }
        f.raw.hands[primary].trigger=0;const int other=1-primary;
        f.pose.wrist[other]=f.pose.wrist[primary];f.pose.wrist[other].position[0]+=(other==Left?-.1f:.1f)*100;
        f.Step();f.Grip(other,1);f.Step();f.Step();
        Check(FixtureNative::context.hand[Right].type==ItemPolicy::FiberWire,"both grips choose stock right wire handle through an acknowledged transfer");
        f.raw.hands[Left].trigger=1;f.Step();filtered=f.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(InteractionGame::wireVisualReady,"two grips request native two-handle visual preparation");
        Check(filtered.hands[Right].trigger==1,"either trigger still operates a prepared wire with two owned handles");
        VRContextUI::Frame wire{};
        Check(InteractionRuntime::ReadContextUI(&wire)&&!wire.wireValid,
            "native wire preparation never adds a procedural duplicate, including a rejected native asset lookup");
        f.raw.hands[Left].grip=0;filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].trigger==0,"support grip-up blocks attack before the next native tick");
        FixtureNative::context.busy=true;++FixtureNative::context.generation;f.Step();
        f.raw.hands[Right].grip=0;++FixtureNative::context.generation;f.Step();
        const auto before=FixtureNative::stats.committed;
        FixtureNative::context.busy=false;++FixtureNative::context.generation;f.Step();f.Step();
        Check(!FixtureNative::context.hand[Right].ref&&FixtureNative::stats.committed>before,
            "released wire drops after the native action ends across command-generation changes");
    }
    {
        Fixture held;held.Add(3490,Right).type=ItemPolicy::FiberWire;
        held.raw.hands[Right].trigger=1;held.Grip(Right,1);held.Step();auto filtered=held.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].trigger==0,"acquiring a wire while its trigger is down cannot start a finisher");
        held.raw.hands[Right].trigger=0;held.Step();held.raw.hands[Right].trigger=1;held.Step();filtered=held.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].trigger==1,"neutral then press arms the one-handle wire for its exact owner");
        FixtureNative::context.supported=false;held.Step();filtered=held.raw;
        InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(filtered.hands[Right].trigger==0,"unsupported gameplay cannot request the native wire finisher");
    }
    Fixture shock;shock.Pick(Left,3500);FixtureNative::context.hand[Left].type=ItemPolicy::StunGun;
    shock.raw.hands[Left].trigger=1;shock.Step();auto filtered=shock.raw;
    InteractionRuntime::FilterInput(filtered,false,GetTickCount());Check(filtered.hands[Left].trigger==0,"left stun contact does not also inject a scripted melee attack");
}

void HostageViewStrafeAndPendingRelease(){
    Fixture f;Hands::Pose zero=f.raw.head;zero.tick=GetTickCount();
    FixtureNative::hostageStats.nativeMode=true;
    const auto step=[&](){
        f.Stamp();InteractionRuntime::Observe(f.raw,true,true,true,f.calibration,&zero,false,false,false,false);
        ++FixtureNative::context.gameFrame;InteractionRuntime::AfterPose(f.pose,nullptr);
        InteractionRuntime::GameplayTick(f.pose.player);VROptions::PlayerView view{};
        Check(InteractionRuntime::ReadPlayerView(&view),"hostage view uses a fresh tracking reference");return view;
    };
    const auto normal=step();FixtureNative::hostageStats.nativeActive=true;step();
    const float sideways[]{1,0,0,0,1,0,0,0,-1};std::memcpy(f.pose.cameraBasis,sideways,sizeof(sideways));
    std::memcpy(f.pose.bodyBasis,sideways,sizeof(sideways));const auto held=step();
    Check(Near(held.basis[0],normal.basis[0])&&Near(held.basis[2],normal.basis[2]),"sideways native movement cannot rotate the hostage VR eye");
    Check(Near(held.bodyYaw,1.5707963f)&&held.bodyTurn==0,"native camera change is compensated in WASD rather than injected into the VR view");
    std::memcpy(f.pose.bodyBasis,normal.basis,sizeof(f.pose.bodyBasis));const auto separate=step();
    Check(Near(separate.bodyYaw,0)&&Near(separate.basis[2],normal.basis[2]),
        "hostage movement uses actor yaw even when the native orbit camera faces sideways");
    const float backwards[]{0,0,-1,0,1,0,-1,0,0};
    std::memcpy(f.pose.bodyBasis,backwards,sizeof(backwards));const auto reversed=step();
    Check(Near(std::fabs(reversed.bodyYaw),3.1415926f),"backward actor heading is compensated independently of its orbit camera");
    Check(!FixtureNative::hostageStats.grip.ownedMask,"fixture models released grip while entry/release is still native-active");
    const auto pending=step();Check(Near(pending.basis[2],normal.basis[2]),"tap release retains the view until native entry/exit finishes");
    f.raw.hands[Left].stick[1]=1;
    const float headRight[]{0,0,-1,0,1,0,1,0,0};std::memcpy(f.raw.head.rotation,headRight,sizeof(headRight));
    f.Stamp();InteractionRuntime::Observe(f.raw,true,true,true,f.calibration,&zero,true,false,false,false);
    ++FixtureNative::context.gameFrame;InteractionRuntime::AfterPose(f.pose,nullptr);InteractionRuntime::GameplayTick(f.pose.player);
    Check(!FixtureNative::hostageFrame.pairInputValid&&!FixtureNative::hostageFrame.movementValid&&
        FixtureNative::hostageFrame.turn==0,"pending release preserves view without accepting paired movement");
    f.raw.hands[Left].stick[1]=0;

    FixtureNative::hostageStats.nativeActive=false;f.pose.cameraMode=1;step();const auto exiting=step();
    Check(Near(exiting.basis[0],normal.basis[0])&&Near(exiting.basis[2],normal.basis[2]),"released shield retains its rendered heading while native camera is still third person");
    f.pose.cameraMode=2;step();const auto released=step();
    Check(Near(released.basis[0],normal.basis[0])&&Near(released.basis[2],normal.basis[2]),"native FPS resume rebases yaw instead of exposing the sideways orbit");
    Check(Near(held.position[0],normal.position[0])&&Near(held.position[2],normal.position[2])&&
        Near(released.position[0],normal.position[0])&&Near(released.position[2],normal.position[2]),
        "grip and release retain the ordinary eye without a special backward/side offset");
}
void HostageUsesRawControllerWithoutRenderedTargets(){
    for(int owner:{Left,Right}){
        Fixture f;f.physicalTargets=true;FixtureNative::requestedHostageMask=1u<<owner;
        FixtureNative::hostageStats.nativeMode=FixtureNative::hostageStats.nativeActive=true;
        Hands::Pose zero=f.raw.head;zero.tick=GetTickCount();f.raw.hands[owner].grip=1;
        const auto step=[&](){f.Stamp();
            InteractionRuntime::Observe(f.raw,true,true,true,f.calibration,&zero,true,false,false,false);
            ++FixtureNative::context.gameFrame;InteractionRuntime::AfterPose(f.pose,nullptr);
            InteractionRuntime::GameplayTick(f.pose.player);
        };
        f.Step();step();step();
        Check(FixtureNative::hostageStats.grip.ownedMask==(1u<<owner),"raw controller regression starts with a held captive");
        const auto before=FixtureNative::hostageFrame.hands[owner].position;
        const auto receiveBefore=FixtureNative::hostageFrame.hands[1-owner].position;
        // No AdjustTargets call: the player's displayed wrist remains pinned
        // to the NPC while raw Touch moves almost a metre sideways.
        f.raw.hands[owner].pose.position[0]+=.9f;
        f.raw.hands[1-owner].pose.position[0]+=.38f;
        const float pointRight[]{0,0,-1,0,1,0,1,0,0};
        std::memcpy(f.raw.hands[owner].pose.rotation,pointRight,sizeof(pointRight));
        const float lookBack[]{-1,0,0,0,1,0,0,0,-1};
        std::memcpy(f.raw.head.rotation,lookBack,sizeof(lookBack));step();
        const auto& actual=FixtureNative::hostageFrame;
        Check(Near(actual.hands[owner].position.x-before.x,.9f,.001f),
            "native grip tracks the raw controller even when no fresh render target is published");
        Check(actual.hands[1-owner].valid&&Near(actual.hands[1-owner].position.x-receiveBefore.x,.38f,.001f),
            "potential receiving hand also follows tracking before a mirrored handoff");
        Check(actual.pairInputValid&&!actual.movementValid&&actual.turn==0,
            "neither wrist movement nor HMD rotation steers the held pair");
        const auto retained=actual.hands[owner].position;std::memcpy(f.raw.head.rotation,TrackingIdentity,sizeof(TrackingIdentity));step();
        Check(Near(FixtureNative::hostageFrame.hands[owner].position.x,retained.x)&&FixtureNative::hostageFrame.turn==0,
            "head-only rotation cannot change the physical back contact or the turn command");
        // Lose the independent reference after the last pre-IK target ages
        // out, while the animated/post-IK wrist is still perfectly valid.
        Sleep(121);zero.orientationValid=false;step();
        Check(!FixtureNative::hostageFrame.hands[owner].valid,
            "a pinned native wrist cannot masquerade as a fresh physical hostage target when independent mapping is unavailable");
    }
}
void PairedHostageControls(){
    Fixture f;
    f.physicalTargets=true;f.turnArmed=true;
    Hands::Pose reference=f.raw.head;reference.tick=9925;f.roomReference=&reference;
    f.Pick(Right,3411);
    FixtureNative::requestedHostageMask=1u<<Left;
    FixtureNative::hostageStats.nativeMode=FixtureNative::hostageStats.nativeActive=true;
    f.Grip(Left,1);f.Step();
    VROptions::PlayerView baseline{};
    Check(InteractionRuntime::ReadPlayerView(&baseline),"held pair starts with the shared VR anchor");

    const float headRight[]{0,0,-1,0,1,0,1,0,0};
    std::memcpy(f.raw.head.rotation,headRight,sizeof(headRight));
    std::memcpy(f.raw.hands[Left].pose.rotation,headRight,sizeof(headRight));
    f.raw.hands[Left].stick[0]=.36f;f.raw.hands[Left].stick[1]=.72f;
    f.raw.hands[Right].stick[0]=.65f;f.raw.hands[Right].trigger=1;
    f.Step();
    const auto& move=FixtureNative::hostageFrame;
    Check(move.pairInputValid&&move.movementValid&&Near(move.movement.x,.36f)&&Near(move.movement.z,.72f)&&
        Near(move.turn,.65f),"held pair receives raw local walk and right-stick turn through independent axes");
    auto filtered=f.raw;filtered.hands[Left].stick[0]=-.72f;filtered.hands[Left].stick[1]=.36f;
    InteractionRuntime::FilterInput(filtered,false,GetTickCount());
    Check(Near(filtered.hands[Left].stick[0],.36f)&&Near(filtered.hands[Left].stick[1],.72f)&&
        filtered.hands[Right].stick[0]==0&&filtered.hands[Right].trigger==1,
        "native pair receives local WASD and its free pistol keeps firing without duplicate mouse turn");

    const float angle=.2f,s=std::sin(angle),c=std::cos(angle);
    const float turnedBody[]{s,0,c,0,1,0,c,0,-s};
    const float orbit[]{-1,0,0,0,1,0,0,0,1};
    std::memcpy(f.pose.bodyBasis,turnedBody,sizeof(turnedBody));
    std::memcpy(f.pose.cameraBasis,orbit,sizeof(orbit));f.Step();
    VROptions::PlayerView turned{};
    Check(InteractionRuntime::ReadPlayerView(&turned)&&Near(turned.basis[0],s)&&Near(turned.basis[2],c)&&
        turned.bodyTurn==0,"shared VR anchor follows the completed actor turn without inheriting orbit yaw or HMD yaw");

    f.positionalTracking=false;f.Step();
    Check(FixtureNative::hostageFrame.movementValid&&Near(FixtureNative::hostageFrame.turn,.65f),
        "paired sticks remain available when view translation is disabled");
    f.raw.hands[Right].pose.positionValid=false;
    f.raw.hands[Left].stick[0]=0;f.raw.hands[Left].stick[1]=.14f;f.raw.hands[Right].stick[0]=.18f;
    f.Step();
    Check(FixtureNative::hostageFrame.movementValid&&Near(FixtureNative::hostageFrame.turn,.18f),
        "small stick inputs steer a held pair while the turn controller position is occluded");
    f.raw.hands[Right].pose.positionValid=true;
    f.positionalTracking=true;f.raw.head.position[0]=.3f;
    f.raw.hands[Left].stick[0]=f.raw.hands[Left].stick[1]=0;f.Step();
    Check(InteractionRuntime::ReadPlayerView(&turned)&&!turned.roomActive&&!FixtureNative::hostageFrame.movementValid,
        "leaning remains tracked without synthesizing a paired walking step");

    f.raw.hands[Left].stick[1]=1;f.inventorySelecting=true;f.enabled=false;f.Step();
    const auto& paused=FixtureNative::hostageFrame;
    Check(FixtureNative::hostageStats.grip.ownedMask==(1u<<Left)&&paused.suspended&&
        !paused.pairInputValid&&!paused.movementValid&&paused.turn==0,
        "inventory freezes both stick commands and retains captive ownership");
    f.inventorySelecting=false;f.enabled=true;f.controlsArmed=f.turnArmed=false;f.Step();
    const auto& unarmed=FixtureNative::hostageFrame;
    Check(unarmed.pairInputValid&&!unarmed.movementValid&&unarmed.turn==0,
        "sticks require their ordinary input rearm before paired movement resumes");

    f.controlsArmed=f.turnArmed=true;
    f.raw.hands[Left].buttons=0x200;
    f.raw.hands[Right].stick[0]=.85f;f.Step();
    Check(NativeContextMenu::observedEnabled&&NativeContextMenu::observedDown&&
        NativeContextMenu::observedGrip.restrained==(1u<<Left)&&FixtureNative::hostageFrame.turn==0,
        "Y offers the quick wheel with only the holding hand reserved and suspends paired turning immediately");
    NativeContextMenu::quickSelecting=true;NativeContextMenu::gripClaim={true,3};f.Step();
    const auto& wheel=FixtureNative::hostageFrame;
    Check(wheel.movementValid&&wheel.turn==0&&wheel.hands[Left].down&&wheel.hands[Left].available&&!wheel.hands[Right].available,
        "wheel claims the receiving grip without releasing the hold or stopping left-stick movement");
    NativeContextMenu::quickSelecting=false;NativeContextMenu::gripClaim={};f.raw.hands[Left].buttons=0;f.Step();
    Check(FixtureNative::hostageFrame.turn==0,"closing Y with a browsing axis still deflected cannot turn the pair");
    f.raw.hands[Right].stick[0]=0;f.Step();f.raw.hands[Right].stick[0]=.85f;f.Step();
    Check(Near(FixtureNative::hostageFrame.turn,.85f),"returning the browsing axis to neutral re-arms paired turning");
}
void HostageOwnershipAndWalk(){
    for(int hand:{Left,Right}){Fixture f;f.physicalTargets=true;FixtureNative::requestedHostageMask=1u<<hand;
        f.Grip(hand,1);f.Step();Check(f.Owners().ownedMask==(1u<<hand),"hostage grip reserves either free hand without an item");
        FixtureNative::requestedBodyMask=FixtureNative::requestedPropMask=1u<<hand;f.Step();
        Check(!FixtureNative::bodyStats.ownedMask&&!FixtureNative::propStats.grip.ownedMask&&FixtureNative::hostageStats.grip.ownedMask==(1u<<hand),
            "existing living hostage grip excludes bodies and props");
        f.raw.hands[hand].trigger=1;f.raw.hands[Left].buttons=0x500;f.raw.hands[Left].stick[1]=1;
        auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(!filtered.hands[hand].trigger&&!(filtered.hands[Left].buttons&0x500)&&filtered.hands[Left].stick[1]==1,
            "hostage hand cannot attack/open action list; controller sprint is removed and walk retained");
        auto menu=f.raw;InteractionRuntime::FilterInput(menu,true,GetTickCount());Check(menu.hands[Left].buttons==0x500,"hostage does not block menu controls");
        f.focused=false;f.Step();Check(!FixtureNative::hostageStats.grip.ownedMask,"focus loss releases living hostage ownership");}
    Fixture f;f.physicalTargets=true;f.Pick(Right,3401);FixtureNative::requestedHostageMask=1u<<Left;f.Grip(Left,1);f.Step();
    Check(f.Owners().ownedMask==3&&FixtureNative::context.hand[Right].ref==3401,"free left hand can hold a hostage beside a native right firearm");
    f.raw.hands[Right].trigger=1;f.Step();Check((f.Fire()&(1u<<Right))!=0,"other hand keeps independent firearm authorization");
    FixtureNative::hostageStats.nativeMode=true;
    f.Step(); // Observe the native lease before its paired head animation changes.
    f.pose.bodyPosition[0]=25;f.pose.bodyPosition[2]=50;f.pose.headPosition[0]=125;f.pose.headPosition[2]=150;
    const float bodyForward[]{0,0,-1,0,1,0,-1,0,0};std::memcpy(f.pose.bodyBasis,bodyForward,sizeof(bodyForward));
    f.Step();VROptions::PlayerView hostageView{};
    Check(InteractionRuntime::ReadPlayerView(&hostageView)&&Near(hostageView.position[0],25)&&Near(hostageView.position[2],40)&&
        Near(hostageView.basis[2],-1),"hostage eye and free-hand space follow the body rather than the animated head or orbit camera");
    f.pose.actionBusy=true;f.Step();
    Check(InteractionRuntime::ReadPlayerView(&hostageView)&&Near(hostageView.position[0],25)&&Near(hostageView.position[2],40),
        "paired hostage animation cannot discard the live body-relative eye anchor");
    f.pose.actionBusy=false;
    InteractionRuntime::SuspendCameraReference(f.pose.player);
    Check(InteractionRuntime::ReadPlayerView(&hostageView),"forced native hostage view keeps a live camera reference between pose callbacks");

    auto reloadInput=f.raw;reloadInput.hands[Right].buttons|=1u;reloadInput.hands[Left].buttons|=0x100u;
    InteractionRuntime::FilterInput(reloadInput,false,GetTickCount());
    Check(!(reloadInput.hands[Right].buttons&1u)&&!(reloadInput.hands[Left].buttons&0x100u),"held captive blocks native A/X reload without disabling the physical reload adapter");
    f.inventorySelecting=true;f.enabled=false;FixtureNative::context.busy=true;f.Step();
    Check(FixtureNative::hostageStats.grip.ownedMask==(1u<<Left),"inventory selection does not release an existing hostage");
    FixtureNative::context.gameplay=false;FixtureNative::context.supported=false;f.Step();
    Check(FixtureNative::hostageFrame.suspended&&FixtureNative::hostageStats.grip.ownedMask==(1u<<Left),"native inventory world pause retains the hostage lease");
    f.inventorySelecting=false;f.enabled=true;FixtureNative::context.gameplay=true;FixtureNative::context.supported=true;f.Step();
    Check(!FixtureNative::hostageFrame.suspended&&FixtureNative::hostageFrame.gameplay&&FixtureNative::hostageStats.grip.ownedMask==(1u<<Left),"free weapon busy phase does not freeze physical captive movement");
    f.inventorySelecting=false;FixtureNative::context.busy=false;f.Step();
    Check(FixtureNative::hostageStats.grip.ownedMask==(1u<<Left),"drawing with the other hand retains captive ownership");
}

void PickupOutlineForAllItems(){
    const struct {int type;bool weapon,ammo;} cases[]{
        {2,true,false},{ItemPolicy::Bomb,true,false},{0x28,true,false},
        {ItemPolicy::Coin,false,false},{ItemPolicy::Detonator,false,false},
        {ItemPolicy::FiberWire,false,false},{0x10A,false,false},{0,false,false},{0,false,true}};
    std::uint32_t ref=7300;
    for(const auto& itemCase:cases)for(int hand:{Left,Right}){
        Fixture f;auto& item=f.Add(++ref,hand);item.type=itemCase.type;item.weapon=itemCase.weapon;item.ammo=itemCase.ammo;
        f.Step();PickupOutlineBridge::Frame frame{};
        Check(InteractionRuntime::ReadPickupOutline(&frame),"all native pickup item classes can publish an outline");
        unsigned selected=0;for(const auto& outline:frame.items)if(outline.ref==ref){++selected;
            Check(outline.object==item.object&&!std::memcmp(outline.position,item.world.position,sizeof(outline.position)),
                "tools and ammo retain the exact selected object's native geometry");}
        Check(selected==1,"the selected item is published once, including near both hands");
        item.pickable=false;f.Step();
        Check(!InteractionRuntime::ReadPickupOutline(&frame)||(!frame.items[0].ref&&!frame.items[1].ref),
            "an item without a pickup action has no outline");
    }
    Fixture mixed;auto& tool=mixed.Add(7398,Right);tool.type=ItemPolicy::Coin;tool.weapon=false;
    auto& gun=mixed.Add(7399,Right);gun.world.position[0]+=30;mixed.Step();PickupOutlineBridge::Frame frame{};
    Check(InteractionRuntime::ReadPickupOutline(&frame)&&(frame.items[0].ref==tool.ref||frame.items[1].ref==tool.ref),
        "a nearer tool receives the contour instead of skipping to a neighboring gun");
}
void PickupOutlineSnapshotAndIni(){
    wchar_t temporary[MAX_PATH]{},directory[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"pol",0,directory)!=0,"unique config fixture path");
    DeleteFileW(directory);Check(CreateDirectoryW(directory,nullptr)!=FALSE,"config fixture directory");
    const auto mod=std::wstring(directory)+L"\\mod.ini",hands=std::wstring(directory)+L"\\hands.ini";
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"load defaults without a PickupOutline entry");
    {Fixture defaults;const auto& item=defaults.Add(7220,Right);defaults.Step();
        PickupOutlineBridge::Frame frame{};VRContextUI::Frame ui{};
        Check(!InteractionRuntime::ReadPickupOutline(&frame)&&InteractionRuntime::ReadContextUI(&ui)&&
            ui.hint.ref==item.ref&&VRContextUILogic::Prompt{&ui.hint}.WorldPickup()&&
            Near(ui.hint.position[1],item.world.position[1]+12),"default Grip label anchors at the selected object without a contour");}
    WritePrivateProfileStringW(L"UI",L"PickupOutline",L"1",mod.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"explicitly enable contour for snapshot regression");
    Fixture f;f.Add(7201,Right);f.Step();PickupOutlineBridge::Frame frame{};
    Check(InteractionRuntime::ReadPickupOutline(&frame)&&(frame.items[0].ref==7201||frame.items[1].ref==7201),
        "outline publishes the exact free-hand pickup with a copied native model transform");
    VRContextUI::Frame ui{};
    const bool contextRead=InteractionRuntime::ReadContextUI(&ui);
    Check(contextRead&&ui.hint.ref==7201&&ui.hint.outlined&&ui.hint.primary==VRContextUI::Action::PickupWeapon,
        "VR hint and contour select the same original pickup reference");
    const auto& selected=frame.items[0].ref?frame.items[0]:frame.items[1];
    Check(selected.object==FixtureNative::context.candidates[0].object,"outline identifies the exact native object, not every instance of its weapon template");
    Check(std::memcmp(selected.position,FixtureNative::context.candidates[0].world.position,12)==0,
        "outline render origin is native model origin rather than an approximate grip marker");
    f.focused=false;InteractionRuntime::Observe(f.raw,f.enabled,f.focused,f.calibrated,f.calibration);
    Check(!InteractionRuntime::ReadPickupOutline(&frame),"focus loss hides selection before the next gameplay tick");
    Check(!InteractionRuntime::ReadContextUI(&ui),"focus loss also hides the context label before the next game tick");
    f.focused=true;f.raw.hands[Right].grip=1;f.Step();
    Check(!InteractionRuntime::ReadPickupOutline(&frame)||(!frame.items[0].ref&&!frame.items[1].ref),
        "successful pickup removes the world outline");
    WritePrivateProfileStringW(L"UI",L"PickupOutlineWidthPixels",L"10.25",mod.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"read wide contour from mod.ini");
    {Fixture wide;wide.Add(7203,Left);wide.Step();
        Check(InteractionRuntime::ReadPickupOutline(&frame)&&Near(frame.widthPixels,10.25f),"configured width is preserved instead of silently reverting to default");}
    WritePrivateProfileStringW(L"UI",L"PickupOutline",L"0",mod.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"read mod.ini alongside hands.ini");
    {Fixture disabled;disabled.Add(7202,Left);auto& coin=disabled.Add(7204,Right);coin.type=ItemPolicy::Coin;coin.weapon=false;disabled.Step();
        Check(!InteractionRuntime::ReadPickupOutline(&frame),"PickupOutline=0 disables both weapon and general item contours");}
    WritePrivateProfileStringW(L"UI",L"PickupOutline",L"1",mod.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"reload explicitly enabled outline setting");
    {Fixture enabled;auto& coin=enabled.Add(7205,Left);coin.type=ItemPolicy::Coin;coin.weapon=false;enabled.Step();
        Check(InteractionRuntime::ReadPickupOutline(&frame)&&(frame.items[0].ref==coin.ref||frame.items[1].ref==coin.ref),
            "PickupOutline=1 restores general item contours after disabling them");}
    DeleteFileW(mod.c_str());RemoveDirectoryW(directory);
}
void BodyActionsWithoutContours(){
    Fixture f;f.physicalTargets=true;FixtureNative::bodyPreviewAvailable=true;f.Step();VRContextUI::Frame ui{};
    Check(InteractionRuntime::ReadContextUI(&ui)&&ui.hint.ref==991&&ui.hint.primary==VRContextUI::Action::Drag,
        "body pickup keeps its contextual drag hint");
    Check(!ui.hint.outlined&&FixtureNative::outlineRequests.empty(),"dragging a corpse never requests its mesh contour");
    FixtureNative::bodyPreviewAvailable=false;FixtureNative::allowClothes=true;
    auto& target=BodyDisposal::handTarget;target={};target.ref=990;target.action=target.nativeAction=4;target.score=.1f;
    auto& entry=BodyDisposal::handEntry;entry={};entry.owner=990;entry.command=4;entry.key=NativeContextActions::Key::X;
    lstrcpyW(entry.caption,L"CHANGE CLOTHES");
    // Wait for the observed publication, rather than assuming one Sleep(105)
    // both expires the 100ms preview and avoids a tracking-recovery frame.
    bool outfitVisible=false;const auto until=GetTickCount()+300;
    do {Sleep(15);f.Step();ui={};outfitVisible=InteractionRuntime::ReadContextUI(&ui)&&ui.hint.ref==990&&ui.hint.primary==VRContextUI::Action::Clothes;
    }while(!outfitVisible&&static_cast<LONG>(GetTickCount()-until)<0);
    Check(outfitVisible,
        "outfit action remains available in the native action menu");
    Check(!ui.hint.outlined&&FixtureNative::outlineRequests.empty(),"outfit selection never requests a corpse contour");
}
void HeldInformationVisibility(){
    Fixture f;f.physicalTargets=true;f.Step();VRContextUI::Frame ui{};
    Check(InteractionRuntime::ReadContextUI(&ui)&&!ui.reveal,"idle controllers publish no visible HUD");
    f.raw.hands[Left].buttons=0x200;
    InteractionRuntime::Observe(f.raw,f.enabled,f.focused,f.calibrated,f.calibration);
    Check(InteractionRuntime::ReadContextUI(&ui)&&!ui.reveal,"a fresh Y press stays in the compact state");
    NativeContextMenu::selecting=true;
    Check(InteractionRuntime::ReadContextUI(&ui)&&ui.reveal==(VRContextUILogic::Info|VRContextUILogic::Actions),
        "expanded menu and weapon/vitals information are published together");
    NativeContextMenu::selecting=false;
    f.raw.hands[Left].buttons=0;
    InteractionRuntime::Observe(f.raw,f.enabled,f.focused,f.calibrated,f.calibration);
    Check(InteractionRuntime::ReadContextUI(&ui)&&!ui.reveal,"Y release hides the HUD before another gameplay tick");
}
void RetiredPda(){
    Fixture f;f.physicalTargets=true;f.Step();
    Check(!InteractionRuntime::QueuePDA(FixtureNative::context.player,Left),"retired PDA cannot be selected from inventory");
    f.raw.hands[Right].trigger=f.raw.hands[Right].grip=1;f.Step();Sleep(420);f.Step();
    Check(!InteractionRuntime::Snapshot().pdaOwnedMask,"old GRIP+trigger chord cannot reserve a hand or create a PDA");
    VRContextUI::Frame ui{};f.Step();Check(InteractionRuntime::ReadContextUI(&ui)&&ui.pdaHand==-1&&!ui.pdaWorld.valid,"no device or wrist popup is published");
}
void ReleaseCapturesRenderedAttachment(){
    for(int hand:{Left,Right}){
        Fixture f;f.Pick(hand,7300+hand);
        auto& rendered=FixtureNative::renderedHeld[hand];rendered=f.pose.wrist[hand];
        rendered.position[0]+=8;rendered.position[1]+=7;rendered.position[2]+=22;
        const float rotation[9]{1,0,0,0,1,0,0,0,-1};std::memcpy(rendered.rotation,rotation,36);
        FixtureNative::renderedRef[hand]=7300+hand;
        f.Grip(hand,0);
        Check(FixtureNative::geometry.heldRef[hand]==7300u+hand&&FixtureNative::geometry.heldWorld[hand].valid&&
            std::memcmp(FixtureNative::geometry.heldWorld[hand].position,rendered.position,12)==0&&
            std::memcmp(FixtureNative::geometry.heldWorld[hand].basis,rendered.rotation,36)==0,
            "gameplay release receives this hand's post-IK item transform rather than an approximate wrist root");
        Check(FixtureNative::commands.back().kind==InteractionGame::Kind::Drop,
            "render capture preserves ordinary grip-release arbitration");
        FixtureNative::renderedRef[hand]=0;FixtureNative::renderedHeld[hand]={};f.Step();
        Check(!FixtureNative::geometry.heldRef[hand]&&!FixtureNative::geometry.heldWorld[hand].valid,
            "detached native render receipt cannot persist into the next solved frame");
    }
}
void SnapTurnDuringNativeReload(){
    wchar_t temporary[MAX_PATH]{},directory[MAX_PATH]{};GetTempPathW(MAX_PATH,temporary);
    Check(GetTempFileNameW(temporary,L"srl",0,directory)!=0,"unique snap reload profile");
    DeleteFileW(directory);Check(CreateDirectoryW(directory,nullptr)!=FALSE,"create snap reload profile");
    const std::wstring hands=std::wstring(directory)+L"\\hands.ini",mod=std::wstring(directory)+L"\\mod.ini";
    WritePrivateProfileStringW(L"Controls",L"SnapTurn",L"1",mod.c_str());
    WritePrivateProfileStringW(L"Input",L"SnapTurnDegrees",L"45",hands.c_str());
    Check(InteractionRuntime::Install(0x400000,hands.c_str(),100),"enable exact reload snap profile");
    {
        Fixture f;unsigned char actor[0xC00]{},geometry[0x80]{};
        const auto pointer=reinterpret_cast<std::uintptr_t>(geometry);std::memcpy(actor+4,&pointer,sizeof(pointer));
        std::memcpy(geometry,Glacier,sizeof(Glacier));f.pose.player=FixtureNative::context.player=reinterpret_cast<std::uintptr_t>(actor);
        Hands::Pose reference=f.raw.head;reference.tick=8871;reference.position[1]=1.7f;f.roomReference=&reference;f.turnArmed=true;
        const auto view=[&](){VROptions::PlayerView out{};Check(InteractionRuntime::ReadPlayerView(&out),"reload keeps a fresh compensated camera/hand anchor");return out;};
        f.Step();f.Step();const auto initial=InteractionRuntime::Snapshot().snapTurns;
        // Native arm/interaction ownership stays busy throughout reload.
        f.pose.actionBusy=f.pose.reloadView=true;FixtureNative::context.busy=true;++FixtureNative::context.generation;
        f.Step();Check(InteractionRuntime::Snapshot().paused,"reload still pauses item/grab interactions");
        const auto commands=FixtureNative::commands.size();f.raw.hands[Right].stick[0]=1;f.Step();
        auto out=view();Check(InteractionRuntime::Snapshot().snapTurns==initial+1&&Near(out.basis[0],std::sqrt(.5f))&&Near(out.basis[2],std::sqrt(.5f)),
            "busy reload snaps the shared view by 45 degrees");
        f.Step();f.Step();Check(InteractionRuntime::Snapshot().snapTurns==initial+1,"held reload stick cannot repeat a snap");
        f.raw.hands[Right].stick[0]=0;f.Step();f.raw.hands[Right].stick[0]=1;f.Step();out=view();
        Check(InteractionRuntime::Snapshot().snapTurns==initial+2&&Near(out.basis[0],1)&&Near(out.basis[2],0),"neutral re-arms another reload snap");
        Check(FixtureNative::commands.size()==commands&&InteractionRuntime::Snapshot().paused,"camera turning does not dispatch an item command or release reload ownership");
        f.raw.hands[Right].stick[0]=0;f.pose.actionBusy=f.pose.reloadView=false;FixtureNative::context.busy=false;++FixtureNative::context.generation;
        f.Step();f.Step();out=view();Check(Near(out.basis[0],1)&&Near(out.basis[2],0),"reload completion cannot restore the pre-snap heading");
        for(unsigned step=1;step<=12;++step){const float yaw=1.57079632679f*step/12;
            const float native[]{std::sin(yaw),0,std::cos(yaw),0,1,0,std::cos(yaw),0,-std::sin(yaw)};
            std::memcpy(f.pose.cameraBasis,native,sizeof(native));f.Step();out=view();
            Check(Near(out.basis[0],1,.0003f)&&Near(out.basis[2],0,.0003f),"native heading follow does not double a completed reload snap");}
        f.pose.actionBusy=f.pose.reloadView=true;FixtureNative::context.busy=true;f.Step();
        const auto beforeDenied=InteractionRuntime::Snapshot().snapTurns;
        f.focused=false;f.raw.hands[Right].stick[0]=1;f.Step();f.focused=true;f.Step();
        Check(InteractionRuntime::Snapshot().snapTurns==beforeDenied,"focus loss requires a neutral stick before reload snapping resumes");
        f.raw.hands[Right].stick[0]=0;f.Step();f.inventorySelecting=true;f.raw.hands[Right].stick[0]=1;f.Step();
        f.inventorySelecting=false;f.Step();Check(InteractionRuntime::Snapshot().snapTurns==beforeDenied,"inventory cannot defer a held snap into reload gameplay");
    }
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"restore ordinary runtime profile");
    DeleteFileW(hands.c_str());DeleteFileW(mod.c_str());Check(RemoveDirectoryW(directory)!=FALSE,"remove only the owned snap reload fixture");
}
void ActionHeadingSurvivesGameplayGeneration(){
    Fixture f;
    unsigned char player[16]{},geometry[0x54]{};
    const auto pointer=reinterpret_cast<std::uintptr_t>(geometry);
    std::memcpy(player+4,&pointer,sizeof(pointer));std::memcpy(geometry,Glacier,sizeof(Glacier));
    f.pose.player=FixtureNative::context.player=reinterpret_cast<std::uintptr_t>(player);
    Hands::Pose reference=f.raw.head;reference.tick=12345;reference.position[1]=1.7f;f.roomReference=&reference;
    f.Step();f.Step();
    const auto before=InteractionRuntime::CameraReferenceDiagnostics().actionRebases;
    for(unsigned n=0;n<32;++n){
        VROptions::PlayerView ordinary{};
        Check(InteractionRuntime::ReadPlayerView(&ordinary),"pre-reload movement reference is available");
        // The real native adapter bumps command generation at gameplay loss
        // and resume, while the scene/player and tracking calibration persist.
        f.pose.actionBusy=true;FixtureNative::context.gameplay=false;++FixtureNative::context.generation;
        const float yaw=.3f+float(n)*.017f;
        const float native[9]{std::sin(yaw),0,std::cos(yaw),0,1,0,std::cos(yaw),0,-std::sin(yaw)};
        std::memcpy(f.pose.cameraBasis,native,sizeof(native));f.Step();f.Step();f.Step();
        VROptions::PlayerView view{};
        Check(!InteractionRuntime::ReadPlayerView(&view),"authored orbit is never exposed as a fresh room heading");
        float movement=99;
        Check(InteractionRuntime::ReadMovementYaw(f.pose.player,reference.tick,&movement)&&Near(movement,ordinary.bodyYaw),
            "reload retains consumed body yaw while the ordinary render bridge is suspended");
        Check(!InteractionRuntime::ReadMovementYaw(f.pose.player+1,reference.tick,&movement)&&
            !InteractionRuntime::ReadMovementYaw(f.pose.player,reference.tick+1,&movement),
            "movement reference cannot cross player or HMD calibration identities");
        f.pose.actionBusy=false;FixtureNative::context.gameplay=true;++FixtureNative::context.generation;
        f.Step();f.Step();view={};
        Check(InteractionRuntime::ReadPlayerView(&view),"room view resumes after native action gameplay generation changes");
        for(unsigned a=0;a<9;++a)Check(Near(view.basis[a],Glacier[a],.0003f),
            "repeated actions cannot accumulate an authored orbit turn in camera or controller frame");
    }
    Check(InteractionRuntime::CameraReferenceDiagnostics().actionRebases==before+32,
        "each action restores one room heading without changing HMD calibration");
    f.focused=false;f.Step();float yaw=99;
    Check(!InteractionRuntime::ReadMovementYaw(f.pose.player,reference.tick,&yaw)&&yaw==99,
        "inactive tracking cannot publish a movement correction");
    f.focused=true;f.Step();++f.calibration;f.Stamp();
    InteractionRuntime::Observe(f.raw,true,true,true,f.calibration,&reference);
    Check(!InteractionRuntime::ReadMovementYaw(f.pose.player,reference.tick,&yaw),
        "new calibration cannot consume body yaw from the previous solved pose");
}
void TraversalHeadingPreservesConsumedRoomMotion(){
    for(unsigned scenario=0;scenario<4;++scenario){
        Fixture f;Hands::Pose reference=f.raw.head;reference.tick=33000+scenario*10;
        reference.position[1]=f.raw.head.position[1]=1.7f;f.roomReference=&reference;f.Step();
        f.raw.head.position[0]=.4f;f.Step();f.roomMoveApplied=true;
        for(unsigned step=1;step<=8;++step){
            f.pose.bodyPosition[0]=f.pose.headPosition[0]=step*5.f;Sleep(1);f.Step();
        }
        VROptions::PlayerView before{};Check(InteractionRuntime::ReadPlayerView(&before)&&Near(before.trackingOrigin[0],.4f),
            "native room walking consumed real tracking displacement before traversal exit");
        const auto previous=f.calibration,next=previous+1;
        Check(!InteractionRuntime::PreserveRoomScaleHeading(f.pose.player+1,previous,next,reference.tick+1)&&
            !InteractionRuntime::PreserveRoomScaleHeading(f.pose.player,previous+7,next,reference.tick+1),
            "foreign player or calibration cannot queue a room migration");
        if(scenario!=3){
            Check(InteractionRuntime::PreserveRoomScaleHeading(f.pose.player,previous,next,reference.tick+1),
                "explicit traversal yaw alignment queues one matching room migration");
            f.Step(); // An old in-flight gameplay sample cannot consume the new reference early.
        }
        ++reference.tick;f.calibration=next;
        TrackingReference::Yaw(3.14159265f,reference.rotation);
        std::memcpy(f.raw.head.rotation,reference.rotation,sizeof(reference.rotation));
        if(scenario==1)++FixtureNative::context.sceneGeneration;
        if(scenario==2)++reference.tick;
        f.Step();VROptions::PlayerView after{};
        Check(InteractionRuntime::ReadPlayerView(&after),"FPS publishes the newly aligned camera/hands reference");
        Check(Near(after.trackingOrigin[0],scenario==0?.4f:0.f),
            "only the exact explicit heading change retains raw origin; scene/reference changes and ordinary recenter reset it");
        if(scenario==0){
            Check(!after.roomActive&&Near(after.bodyTurn,0),
                "looking backwards at traversal exit cannot invent room walking or automatic turning after alignment");
            ++f.calibration;++reference.tick;f.Step();after={};
            Check(InteractionRuntime::ReadPlayerView(&after)&&Near(after.trackingOrigin[0],0),
                "a consumed traversal migration cannot leak into the following full recenter");
        }
    }
}
void NativeViewSkipsSkeletalCallbacks(){
    Fixture f;unsigned char player[16]{},geometry[0x54]{};
    const auto pointer=reinterpret_cast<std::uintptr_t>(geometry);
    std::memcpy(player+4,&pointer,sizeof(pointer));std::memcpy(geometry,Glacier,sizeof(Glacier));
    f.pose.player=FixtureNative::context.player=reinterpret_cast<std::uintptr_t>(player);
    Hands::Pose reference=f.raw.head;reference.tick=23456;reference.position[1]=1.7f;f.roomReference=&reference;
    f.Step();f.Step();const auto before=InteractionRuntime::CameraReferenceDiagnostics().actionRebases;
    Check(!InteractionRuntime::SuspendCameraReference(f.pose.player+1),"foreign player cannot suspend the room reference");
    Check(InteractionRuntime::SuspendCameraReference(f.pose.player),"native scripted camera retains the existing ordinary room reference");
    auto& native=FixtureNative::context;native.gameplay=false;++native.generation;
    for(unsigned frame=0;frame<8;++frame){
        // Real RunPlayer returns before BuildContext when the native camera
        // owns the actor. Only the input worker and native player tick run.
        f.Stamp();InteractionRuntime::Observe(f.raw,false,true,true,f.calibration,&reference);
        InteractionRuntime::SuspendCameraReference(f.pose.player);
        ++native.gameFrame;InteractionRuntime::GameplayTick(f.pose.player);
        VROptions::PlayerView view{};Check(!InteractionRuntime::ReadPlayerView(&view),
            "missing skeletal callbacks never expose the pre-action pose as an ordinary tracked frame");
    }
    const float yaw=.75f,turn=.2f;
    const float orbit[9]{std::sin(yaw),0,std::cos(yaw),0,1,0,std::cos(yaw),0,-std::sin(yaw)};
    const float root[9]{std::sin(turn),0,std::cos(turn),0,1,0,std::cos(turn),0,-std::sin(turn)};
    std::memcpy(f.pose.cameraBasis,orbit,sizeof(orbit));std::memcpy(geometry,root,sizeof(root));
    native.gameplay=true;++native.generation;f.Step();f.Step();
    VROptions::PlayerView view{};Check(InteractionRuntime::ReadPlayerView(&view),"native FPS resumes after a whole scripted callback gap");
    for(unsigned a=0;a<9;++a)Check(Near(view.basis[a],root[a],.0003f),
        "camera and hands retain the room heading plus the actor's net turn, excluding the authored orbit");
    const auto resumed=InteractionRuntime::CameraReferenceDiagnostics();
    Check(!resumed.actionPending&&resumed.actionRebases==before+1,
        "scripted callback gap consumes one heading restoration without HMD recenter");
}
void RuntimeTimingSurvivesDiagnosticsPublication(){
    Fixture f;f.physicalTargets=true;f.Step();
    const auto before=InteractionRuntime::Snapshot();
    for(auto section:{InteractionRuntime::GameplayCost,InteractionRuntime::NativeAdapterCost,InteractionRuntime::ProduceCost,
                     InteractionRuntime::LootCost,InteractionRuntime::BodyTickCost,InteractionRuntime::TargetsCost})
        Check(before.cost[section].samples>0,"real orchestration publishes measured section counts through the status snapshot");
    // Contact is measured by the hands hook outside Produce. Its completed
    // sample must survive the next full replacement of session.diagnostics.
    InteractionRuntime::HandContactCost().Record(3456);
    const auto measured=InteractionRuntime::Snapshot();
    Check(measured.cost[InteractionRuntime::ContactCost].samples==before.cost[InteractionRuntime::ContactCost].samples+1&&
          measured.cost[InteractionRuntime::ContactCost].lastUs==3456&&measured.cost[InteractionRuntime::ContactCost].peakUs>=3456&&
          measured.cost[InteractionRuntime::ContactCost].overBudget==before.cost[InteractionRuntime::ContactCost].overBudget+1,
          "status retains the completed hand-contact duration, peak and budget breach");
    f.Step();const auto after=InteractionRuntime::Snapshot();
    Check(after.cost[InteractionRuntime::GameplayCost].samples==measured.cost[InteractionRuntime::GameplayCost].samples+1&&
          after.cost[InteractionRuntime::ProduceCost].samples==measured.cost[InteractionRuntime::ProduceCost].samples+1&&
          after.cost[InteractionRuntime::ContactCost].samples==measured.cost[InteractionRuntime::ContactCost].samples&&
          after.cost[InteractionRuntime::ContactCost].lastUs==3456,
          "new per-frame session diagnostics cannot erase independent accumulated timers");
    Fixture replacement;const auto renewed=InteractionRuntime::Snapshot();
    Check(renewed.cost[InteractionRuntime::GameplayCost].samples>after.cost[InteractionRuntime::GameplayCost].samples&&
          renewed.cost[InteractionRuntime::ContactCost].samples==after.cost[InteractionRuntime::ContactCost].samples&&
          renewed.cost[InteractionRuntime::ContactCost].lastUs==3456,
          "player/scene generation replacement preserves diagnostic history for stall analysis");
}
void SuspendedScopeKeepsNeutralArmedTrigger(){
    Fixture f;f.Pick(Right,1971,true);
    FixtureNative::scopedReadyMask=2;
    f.raw.hands[Right].trigger=0;f.Step();
    Sleep(110);
    f.Stamp();InteractionRuntime::Observe(f.raw,true,true,true,f.calibration);
    InteractionRuntime::GameplayTick(f.pose.player);
    f.raw.hands[Right].trigger=1;f.Stamp();
    InteractionRuntime::Observe(f.raw,true,true,true,f.calibration);
    Check(f.Fire()==2,"fresh scoped trigger survives a suspended skeletal context");
    FixtureNative::scopedReadyMask=0;
    Check(f.Fire()==0,"stale skeletal firing stays blocked as soon as live optic ownership ends");
}
int main(){
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"runtime installs with a verified fixture adapter");
    {
        Fixture view;VROptions::PlayerView frame{};
        Check(InteractionRuntime::ReadPlayerView(&frame),"ordinary FPS publishes the shared room anchor");
        view.pose.actionBusy=true;view.Step();frame={};
        Check(!InteractionRuntime::ReadPlayerView(&frame),"authored animation cannot replace the shared reference with its orbit camera");
        view.pose.actionBusy=false;view.pose.cameraMode=1;view.Step();frame={};
        Check(!InteractionRuntime::ReadPlayerView(&frame),"transitional third-person camera waits for native FPS resume");
        view.pose.cameraMode=2;view.Step();frame={};
        Check(InteractionRuntime::ReadPlayerView(&frame),"FPS resumes shared view without changing HMD calibration");
    }
#ifdef INTERACTION_RUNTIME_TEST
    // Integration includes this fixture without replacing the production DLL
    // readers; its real LoadLibrary/GetProcAddress ownership path stays live.
    InteractionRuntime::SetReloadReadersForTests(FixtureNative::ReadReload,FixtureNative::ReadMechanism);
    EmptyReceiverBeltBeatsPointedPickup();
#endif
    SuspendedScopeKeepsNeutralArmedTrigger();
    RuntimeTimingSurvivesDiagnosticsPublication();SnapTurnDuringNativeReload();ActionHeadingSurvivesGameplayGeneration();TraversalHeadingPreservesConsumedRoomMotion();NativeViewSkipsSkeletalCallbacks();HeldInformationVisibility();RetiredPda();SidePouchesUseTrackedHeading();PhysicalPocketHeadingUsesCompensatedMapping();
    BothHandsAndRawFilteredInput();LoadoutSilverballersRequireGrip();SplitPickupPublishesActualWeapon();ChestStowAndOppositeHandDraw();ShoulderCueKeepsOneVisit();TrackingGapAndNeutralRearm();SharedPouchUsesVisiblePalm();SharedPouchStoresAndDrawsWithOtherHandOccupied();PouchProximityNeverBlocksActionMenu();NativeActionWinsOverHipStorage();
    ReleaseCapturesRenderedAttachment();
    TransferredRifleKeepsPhysicalForegripAndNativeEditorSeed();
    HandoffPreservesRenderedForegripSocket();
    PhysicalSupportAcquisitionNeverSnaps();
    NativeSupportGripUsesAuthoredWrist();
    DirectLeftRifleUsesRightForegripAnatomy();
    ForegripUsesActiveNativePartForEitherHand();
#ifdef INTERACTION_RUNTIME_TEST
    ReloadModeReturnsOnlyFormerForegrip();
#endif
    SupportReleaseRestoresTriggerAim();ProfiledSupportRecenterDoesNotReuseAim();ForegripOwnerKeepsSolvedContact();PhysicalContactsSurviveRepeatedRegrips();
    LiveForegripCorrectionsDoNotMoveWeapon();
    WorldRiflePickupAlwaysUsesTriggerSocket();
    FireUsesActualRefsAndNeutralTriggers();RightFireRequiresTriggerGrip();LeftPrimaryRejectsSidewaysNativeSupport();SupportCorrectsWristAndRayForLeftPrimary();OwnershipAbiRejectsWrongLayout();NonFirearmNativeActionsRemainAvailable();DiagnosticsExplainBlockedGrab();
    WrongOrMissingSolvedPosePauses();
    RightHandleCanFireLeftForegripOwner();
    TwoHandTrackingGapKeepsAim();SurfaceContactSupportOwnership();
    NativeRightButtonReload();
    NativeAndPhysicalCrouchCamera();
    LiveEyeFollowsActorRoot();
    ReleaseDuringNativeReloadPose();
    RifleReloadDropsIndependentLeftItem();
    NativeReloadWithoutAimAtPouch();
    Check(InteractionRuntime::Install(0x400000,L"C:\\__codex_runtime_fixture_missing_7d30b923.ini",100),"restore grip-first defaults");
    {Fixture f;f.Pick(Right,1804);f.Pick(Left,1805);f.Step();
        const auto before=FixtureNative::commands.size();f.raw.hands[Right].buttons=1;f.Step();
        auto filtered=f.raw;InteractionRuntime::FilterInput(filtered,false,GetTickCount());
        Check(!(filtered.hands[Right].buttons&1)&&FixtureNative::commands.size()==before,
            "default A neither opens native R interface nor drops the other held item");}
    LeftDetonatorActivation();NativeThrowArbitration();
    DirectBodyGripArbitration();
    BodyGripVisualContactKeepsPhysicalPull();
    ClothesInput();NativeContextCaptions();QuickWeaponGripOwnership();HandActionEntersNativeMenu();
    EmbeddedBladeBeatsBodyAndOutfit();BodyGripWalkOnly();
    ScenePropArbitration();
    MinePlacementNeedsSurfaceAndFreshTrigger();
    PhysicalBinocularRelease();
    PhysicalMeleeInputAndSafePhase();ImmersiveToolInput();
    HostageOwnershipAndWalk();HostageViewStrafeAndPendingRelease();HostageUsesRawControllerWithoutRenderedTargets();PairedHostageControls();
    TriggerHandoffFollowsReceivingWrist();ProfileSocketsSurviveHandTransfer();PickupOutlineSnapshotAndIni();PickupOutlineForAllItems();BodyActionsWithoutContours();
    SeatedEyeCamera();
    {
        Fixture f;
        using InteractionRuntime::UtilityScreen;
        const auto observe=[&](UtilityScreen screen){
            f.Stamp();InteractionRuntime::Observe(f.raw,screen==UtilityScreen::Gameplay,true,true,f.calibration,
                nullptr,false,false,false,false,false,true,screen);
        };
        observe(UtilityScreen::Active);
        observe(UtilityScreen::Other); // A nested briefing page still suspends gameplay.
        f.raw.hands[Left].grip=1;f.raw.hands[Right].inputValid=false;
        observe(UtilityScreen::Gameplay);
        f.raw.hands[Left].grip=0;f.raw.hands[Right].inputValid=true;
        f.Step();
        const auto& geometry=FixtureNative::geometry;
        Check(geometry.utilitySequence&&!geometry.utilityOpen&&geometry.utilityKnownGrips==3&&
            geometry.utilityPressedGrips==1&&geometry.pressedGrips==0,
            "map or briefing can span no player ticks and still records each first valid Grip on return");
    }
    std::printf("Interaction runtime: %d checks of post-IK native geometry, both hands, raw/filtered input, storage draw, tracking recovery, actual firearm masks and two-hand correction: PASS\n",FixtureNative::assertions);
    return 0;
}
