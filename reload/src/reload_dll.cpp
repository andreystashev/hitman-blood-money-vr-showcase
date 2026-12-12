#include "../../src/runtime_paths.hpp"
#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include <windows.h>
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <d3d9.h>
#include "MinHook.h"
#include "profile.hpp"
#include "game_runtime.hpp"
#include "camera_reload.hpp"
#include "camera_hands.hpp"
#include "hands_input_ipc.hpp"
#include "reload_game.hpp"
#include "reload_logic.hpp"
#include "reload_visual.hpp"
#include "reload_pose.hpp"
#include "reload_grip.hpp"
#include "../../src/pocket_config.hpp"
#include "throw_config.hpp"
#include "camera_anchor.hpp"
#include "tracking_reference.hpp"
#include "shoulder_zone.hpp"
#include "tracking_origin.hpp"
#include "reload_bootstrap.hpp"
#include "interaction_bridge.hpp"
#include "options_bridge.hpp"
#include "reload_profiles.hpp"
#include "reload_configuration.hpp"
#include "hands_math.hpp"
#include "mod_features.hpp"
#include "physical_magazines.hpp"
#include "reload_button.hpp"
#include "pickup_outline_bridge.hpp"
#include "physical_hand_bridge.hpp"
#include "loose_rounds.hpp"
#include "casing_flight.hpp"
#include "round_visibility.hpp"
#include "weapon_parts.hpp"
#include "weapon_model_pose.hpp"
#include "native_reload_contact.hpp"
#include "native_weapon_render.hpp"
#include "native_reload_animation.hpp"
#include "shot_slide.hpp"
#include "native_magazine_physics.hpp"
#include "reload_audio.hpp"
#include "scene_ammo_bridge.hpp"
#include "held_ammo_action.hpp"
#include "physical_cartridges.hpp"
#include "cylinder_rounds.hpp"
#include "vr_context_ui.hpp"
#include "vr_context_ui_logic.hpp"
#include "item_caption.hpp"

static_assert(sizeof(void*)==4,"Blood Money reload requires x86");
namespace {
using ReloadLogic::Vec3;
using ReloadLogic::Pose;
wchar_t folder[MAX_PATH]{};
FILE* logFile=nullptr;
SRWLOCK stateLock=SRWLOCK_INIT,queueLock=SRWLOCK_INIT;
std::atomic<bool> enabled{true},debugMode{false};
bool supportGripBlocked=false;
bool userEnabled=true,nativeLongGunReload=true,nativeAutomaticMagazines=false,interactionGeometry=false;
bool pairedMagazines=false;
bool nativeLongGunCasings=true;
wchar_t configurationPath[MAX_PATH]{};
std::uint64_t profileWeapon=0,profileGeneration=0;bool profileDetachableUpgrade=false;
ReloadLogic::Config baseLogicConfig{};
Vec3 baseWellOffset{},baseSlideOffset{};
std::atomic<unsigned long> accepted{0},refused{0},inputFrames{0};
std::atomic<unsigned long> debugQueued{0},debugConsumed{0};
std::atomic<unsigned> debugLastAction{0};
std::atomic<std::uint32_t> interactionOwned{0},interactionCandidates{0},interactionTick{0};
ReloadLogic::Config logicConfig{};
ReloadLogic::Engine engine;
float unitsPerMeter=100,magazineLength=.09f;
float ejectionOffset[]{.025f,.035f,.02f};
Vec3 wellOffset{0,-0.06f,-0.02f},slideOffset{0,0.035f,0.02f};
bool showHints=true,useNativeAnchors=true;
bool nativeMagazines=false;
bool reloadPrompts=true;
bool testMagazineProxy=false;
bool testAmmoLabels=false;
bool nativeWeaponParts=false;
bool animateShotSlide=true,nativeShotCasings=false,slideInteriorCover=true;
ShotSlide::Cycle shotCycle,svdInteriorCycle;
ReloadAudio::ManualSlide slideSound;
float slideContactLift=.055f;
unsigned firedCasings=0;
unsigned retainedCasings=0;std::uint64_t casingWeapon=0,casingGeneration=0;
std::atomic<bool> nativePoseBridge{false};
NativeReloadAnimation::Curve reloadCurve{};
std::uint64_t curveWeapon=0,curveGeneration=0;
unsigned curveClip=0,curveAttempts=0;
std::uintptr_t curveHeader=0,curveModel=0;
DWORD curveAttempt=0;
float magazineContactDrop=.10f;
template<class T>bool ReadPart(std::uintptr_t at,T& value){SIZE_T bytes=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&bytes)&&bytes==sizeof(value);}
bool testInsertDown=false,testInsertArmed=false;
HeldAmmoAction::Button ammoStoreButton;
float magazinePickupRadius=1.6f;
bool magazinePocketHints=true;
PhysicalMagazines::World magazines;
std::uintptr_t magazineScene=0,magazinePlayer=0;
PhysicalCartridges::World cartridges;
std::uint64_t pendingMagazineRelease=0;
struct PendingMagazineLogic {std::uint64_t id=0;ReloadLogic::Output before{};} pendingMagazineLogic;
struct MagazineDock {
    std::uint64_t weapon=0,since=0;unsigned side=0;
    ReloadGame::Transform approach{},wristInReceiver{};
    ReloadGrip::MagazineFace face{};
} magazineDock;
NativeMagazine::Model sceneHeld{};unsigned sceneHeldHand=0;int sceneHeldRounds=0;bool sceneGripBlocked=false;DWORD sceneCollectAttempt=0;
HeldAmmoAction::GripRelease sceneRelease;
ShoulderZone::ReachCue sceneStorageCue;
int sceneStorageSlot=-1;
void PlayReachCue(HMODULE hands,unsigned hand){
    using Play=void(__cdecl*)(unsigned);
    if(hands)if(const auto play=reinterpret_cast<Play>(GetProcAddress(hands,"BloodMoneyHands_PlayAmmoReach")))play(hand);
}
ReloadGame::Transform scenePickupOrigin{};
bool BeginSceneHold(const ReloadGame::Context& context,std::uint32_t ref,std::uintptr_t object,int rounds,unsigned hand,DWORD now){
    if(!NativeMagazine::Adopt(context,ref,object,sceneHeld,rounds==0))return false;
    scenePickupOrigin={};
    if(sceneHeld.sceneItem)NativeMagazine::Pose(sceneHeld,scenePickupOrigin);
    NativeWeaponRender::PublishScenePickup(sceneHeld.object,sceneHeld.outlineObject);
    sceneHeldRounds=rounds;sceneHeldHand=hand;sceneGripBlocked=true;sceneRelease.PickedUp(now);sceneCollectAttempt=0;
    sceneStorageCue={};sceneStorageSlot=-1;
    ReloadAudio::PlayPickup();
    return true;
}
ThrowMotion::History sceneMotion;ThrowMotion::RotationHistory sceneRotation;std::uint32_t sceneMotionRef=0;std::uint64_t sceneMotionTick=0;float sceneStep=.016f;
void FollowScene(const ReloadGame::Transform& pose,std::uint64_t now){
    if(sceneMotionRef!=sceneHeld.ref){sceneMotion.Reset();sceneRotation.Reset();sceneMotionTick=0;sceneMotionRef=sceneHeld.ref;}
    if(sceneMotionTick&&now>sceneMotionTick)sceneStep=std::clamp(float(now-sceneMotionTick)*.001f,.002f,.05f);sceneMotionTick=now;
    float relative[]{pose.position[0]/unitsPerMeter,pose.position[1]/unitsPerMeter,pose.position[2]/unitsPerMeter};ElevatorTransport::current.Relative(relative,unitsPerMeter);
    sceneMotion.Add(double(now)*.001,{relative[0],relative[1],relative[2]});
    sceneRotation.Add(double(now)*.001,pose.basis,true);
    if(NativeMagazine::Move(sceneHeld,pose))
        NativeWeaponRender::PublishScenePickup(sceneHeld.object,sceneHeld.outlineObject);
}
float SurfaceDistance(const NativeMagazine::Model& m,Vec3 hand,float* centerSquared=nullptr){
    ReloadGame::Transform p{};if(!NativeMagazine::Pose(m,p))return 1e6f;float d=0;
    const float delta[]{hand.x-p.position[0]/unitsPerMeter,hand.y-p.position[1]/unitsPerMeter,hand.z-p.position[2]/unitsPerMeter};
    if(centerSquared)*centerSquared=delta[0]*delta[0]+delta[1]*delta[1]+delta[2]*delta[2];
    for(unsigned a=0;a<3;++a){const auto row=(2-a)*3;const float local=delta[0]*p.basis[row]+delta[1]*p.basis[row+1]+delta[2]*p.basis[row+2];
        const float outside=std::max(0.f,std::fabs(local)-m.halfExtents[a]/unitsPerMeter);d+=outside*outside;}
    return std::sqrt(d);
}
void DropSceneHeld(bool releaseWorld=false){
    if(sceneHeld.ref&&NativeMagazine::Current(sceneHeld)){
        if(sceneHeld.sceneItem)NativeMagazine::PrepareCollection(sceneHeld);
        if(sceneHeld.sceneItem&&!releaseWorld){
            if(scenePickupOrigin.valid)NativeMagazine::Move(sceneHeld,scenePickupOrigin);
        }else{
            ReloadGame::Transform pose{};NativeMagazine::Pose(sceneHeld,pose);
            const double now=double(GetTickCount64())*.001;
            const auto relative=MagazineMotion::Launch(sceneMotion,now,magazines.throwConfig);
            const auto w=sceneRotation.Velocity(now,pose.basis);
            const auto& carrier=ElevatorTransport::current;
            const auto v=ThrowMotion::CarrierVelocity(relative,{carrier.velocity[0],carrier.velocity[1],carrier.velocity[2]},false);
            const float velocity[]{v.x*unitsPerMeter,v.y*unitsPerMeter,v.z*unitsPerMeter},angular[]{w.x,w.y,w.z};
            const bool dropped=NativeMagazine::DropMotion(sceneHeld,velocity,angular,sceneStep);
            if(dropped&&!sceneHeld.sceneItem){
                if(!ThrowMotion::GentleRelease(v))NativeMagazine::RegisterThrow(sceneHeld,magazinePlayer);
                magazines.TrackSceneDrop(sceneHeld,sceneHeldRounds);
            }
        }
    }
    if(sceneHeld.sceneItem){
        using Forget=void(__cdecl*)(std::uint32_t,std::uint32_t);
        if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))
            if(const auto forget=reinterpret_cast<Forget>(GetProcAddress(hands,"BloodMoneyHands_ForgetScenePickup")))
                forget(static_cast<std::uint32_t>(magazinePlayer),sceneHeld.ref);
    }
    sceneHeld={};sceneHeldRounds=0;scenePickupOrigin={};sceneRelease={};
    NativeWeaponRender::PublishScenePickup(0,0);
}
LooseRounds::World looseRounds;
NativeMagazine::Model looseRoundModels[LooseRounds::World::Capacity]{};
NativeMagazine::Model spentCasingModels[LooseRounds::World::Capacity]{};
NativeMagazine::Model cartridgeModels[PhysicalCartridges::World::Capacity][2]{};
struct CartridgeLoad {
    std::uint64_t command=0;
    ReloadGame::Transform weapon{};
    NativeReloadAnimation::TubeFeed feeds[2]{};
    bool cylinder=false;
} pendingTube;
struct SeatingShells {
    NativeMagazine::Model models[2]{};
    ReloadGame::Transform starts[2]{},local[2]{};
    bool fed[2]{},cylinder=false;
    NativeReloadAnimation::TubeFeed feeds[2]{};
    std::uint64_t weapon=0,generation=0,born=0;
} seatingShells;
struct CartridgeDock {
    std::uint64_t weapon=0,generation=0,born=0;
    ReloadGame::Transform wristInReceiver{};
    Vec3 pinchLocal{};
} cartridgeDock;
unsigned authoredShellsFed=0,cylinderRoundsFed=0;
LooseRounds::World spentCasings;RoundVisibility::Cache roundVisibility;
CylinderRounds::Cache cylinderRounds;
bool CylinderOwnerLive(const CylinderRounds::Identity& id,unsigned count){
    NativeMagazine::Model owner{};owner.ref=id.ref;owner.object=id.weapon;owner.scene=id.scene;
    std::uintptr_t ground=0,modifier=0;unsigned short nativeCount=0;
    return count>1&&count<=31&&NativeMagazine::Current(owner)&&ReadPart(id.weapon+0x124,ground)&&ground==id.ground&&
        ReadPart(ground+0x84,modifier)&&modifier&&ReadPart(modifier+0x10,nativeCount)&&nativeCount==count;
}
void CylinderHide(std::uintptr_t ground,unsigned index,bool hidden){
    using Hide=void(__thiscall*)(void*,unsigned,bool);
    reinterpret_cast<Hide>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),0x115DE0))(reinterpret_cast<void*>(ground),index,hidden);
}
struct PendingRound {std::uint64_t command=0;Pose pose{};Vec3 velocity{};float floor=0;} pendingRound;
struct MagazinePresence {std::uint32_t ref=0;std::uintptr_t object=0;bool present=true;} magazinePresence[64]{};
bool nativeReady=false,preparedMagazine=true;
float extractionStart=0;
int magazineAxis=1;
float maxHeadReach=1.25f,headOffsetUp=0,headOffsetForward=0;
bool headRelativeHands=true;
std::atomic<CameraReload::ReadView> readView{nullptr};
std::atomic<CameraHands::ReadReference> readReference{nullptr};
HANDLE inputMapping=nullptr;
const HandsInputIPC::SharedInput* inputShared=nullptr;
bool gripDown=false,neutralRequired=true;
DWORD lastGripReady=0;
std::uint64_t frameSerial=0,debugSerial=0;
std::uint64_t acquiredGeneration=0,acquiredWeapon=0;
ULONGLONG lastCallbackTime=0;
struct DebugCommand {ReloadLogic::DebugAction action{};std::uint64_t id=0;};
DebugCommand commands[16]{};
unsigned queueRead=0,queueWrite=0;
struct Session {
    VRContextUI::Frame contextUI{};
    ReloadGame::Context native{};
    ReloadLogic::Output logic{};
    ReloadVisual::VisualState visual{};
    DWORD tick=0;
    bool tracking=false,bridge=false;
    bool sceneAmmoActive=false,magazineHandValid=false;float magazinePalm[3]{},chestCenter[3]{};
    bool sceneFrameFresh=false,handsOwnOffhand=false,neutralPending=false;unsigned ownedHands=0;
    bool pocketFrameValid=false;float pocketCenters[2][3]{};int pocketContact=-1;
    ReloadLogic::SupplyZone supplyZone=ReloadLogic::SupplyZone::None;
    bool supplyReady=false;Vec3 supplyRelative{};
    unsigned sceneHeldRef=0,sceneHeldCount=0,sceneCandidateRef=0;
    InteractionBridge::Zone zones[2]{};
    unsigned persistentMagazines=0,magazineErrors=0,completeMagazineModels=0;
    bool nativeMagazineReady=false,nativeModelPoseReady=false,seating=false;unsigned nativeClipBone=0,nativeClipMask=0,animationFrames=0,slideFrames[2]{};
    unsigned pairedClipMask=0;float pairedClipShift[3]{};
    bool nativeHeldVisible=false,nativePouchVisible=false;
    bool physicalHandBridge=false;float offhandWorld[3]{};int floorMagazine=-1;
    float slideContactWorld[3]{},slidePullDirection[3]{};bool slideContactReady=false;
    bool reloadButtonFresh=false,reloadButtonDown=false,mechanismButtonMode=false,mechanismEligible=false,chargingContact=false;
    bool foregripBlocked=false;
    unsigned cylinderHiddenMask=0;
    unsigned nativeHeldCartridges=0,authoredHeldCartridges=0,tubeFeedSamples=0,seatingShellCount=0,shellsFed=0,cylinderFed=0;
    bool cartridgeFingerAnchor=false;
    unsigned discardedRounds=0,firedCasings=0,fallbackCasings=0,activeDebris=0,magazineDrawRecords=0;float slideFraction=0;
    float heldMagazineWorld[3]{},heldMagazineBasis[9]{},heldMagazinePalm[3]{},heldMagazineContact[3]{};
    float magazineGripErrorCm=0,magazineFaceGapCm=0,magazinePalmBelowFeedCm=0,magazineContactBelowCenterCm=0;bool magazineGripMeasured=false,magazineInstalledMaterial=false;
    std::uint32_t heldMagazineObject=0,heldMagazineRenderObject=0,heldMagazinePoseRef=0;
    std::uint32_t cartridgeObjects[2]{};
    ReloadGame::Transform dockedWrist{},magazineInWeapon{},magazineInHand{},seatingInWeapon{};
    float dockContact[3]{},dockAxis[3]{},magazineTipWorld[3]{},magazineControllerTip[3]{},dockedTargetPalm[3]{};
} session;
struct FallingMagazine { ReloadVisual::Box box{}; DWORD born=0;float floor=0; } falling[4]{};
unsigned nextFalling=0;
ReloadVisual::Box pendingFalling{};std::uint64_t pendingFallingCommand=0;
float pendingFloor=0;
void SpawnMagazine(const ReloadVisual::Box& box,float floor,DWORD now){
    if(box.visible)falling[nextFalling++%4]={box,now,floor};
}
void FallingVisual(ReloadVisual::VisualState& visual,DWORD now){
    for(unsigned i=0;i<4;++i){const auto& prop=falling[i];const float t=(now-prop.born)/1000.f;
        if(!prop.box.visible||t>2.5f)continue;
        auto box=prop.box;
        box.center[1]=std::max(prop.floor+std::max(box.halfExtents[0],box.halfExtents[2]),box.center[1]-(.35f*t+4.905f*t*t)*unitsPerMeter);
        const float angle=std::min(t,.45f)*3.5f,c=std::cos(angle),s=std::sin(angle);
        for(unsigned row=0;row<3;++row){const float y=box.basis[row*3+1],z=box.basis[row*3+2];
            box.basis[row*3+1]=y*c-z*s;box.basis[row*3+2]=y*s+z*c;}
        if(t>1.5f)box.color=(box.color&0xFFFFFFu)|(static_cast<unsigned>((2.5f-t)*255)<<24);
        visual.detached[i]=box;
    }
}

void Log(const char* message) {
    if(logFile){RuntimePaths::Print(logFile,"[%lu] %s\n",GetTickCount(),message);}
}
Vec3 Add(Vec3 a,Vec3 b){return {a.x+b.x,a.y+b.y,a.z+b.z};}
Vec3 Scale(Vec3 a,float scale){return {a.x*scale,a.y*scale,a.z*scale};}
Vec3 Cross(Vec3 a,Vec3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
Vec3 Axis(const float* basis,int row){return {basis[row*3],basis[row*3+1],basis[row*3+2]};}
Pose PoseOf(const ReloadGame::Transform& transform) {
    return {{transform.position[0]/unitsPerMeter,transform.position[1]/unitsPerMeter,transform.position[2]/unitsPerMeter},
            Axis(transform.basis,0),Axis(transform.basis,1)};
}
Vec3 Local(Vec3 offset,const Pose& pose) {
    return Add(pose.position,Add(Scale(Cross(pose.up,pose.forward),offset.x),
        Add(Scale(pose.up,offset.y),Scale(pose.forward,offset.z))));
}
void Store(float* out,Vec3 v,float scale=1){out[0]=v.x*scale;out[1]=v.y*scale;out[2]=v.z*scale;}
ReloadGame::Transform CartridgeTransform(const Pose& pose){
    ReloadGame::Transform out{};out.valid=true;
    Store(out.position,pose.position,unitsPerMeter);
    Store(out.basis,pose.forward);Store(out.basis+3,pose.up);Store(out.basis+6,Cross(pose.up,pose.forward));
    return out;
}
ReloadGame::Transform SceneWrist(const SceneAmmoBridge::Wrist& pose){
    ReloadGame::Transform wrist{};wrist.valid=pose.valid&&HandsMath::Detail::Orthonormal(pose.basis,false)&&
        HandsMath::Detail::Finite(pose.position,3);
    std::memcpy(wrist.basis,pose.basis,36);
    for(unsigned a=0;a<3;++a)wrist.position[a]=pose.position[a]*unitsPerMeter;
    return wrist;
}
void UpdateDebrisModels(LooseRounds::World& debris,NativeMagazine::Model (&models)[LooseRounds::World::Capacity],std::uint64_t time){
    for(unsigned i=0;i<LooseRounds::World::Capacity;++i){
        auto& model=models[i];if(!model.ref)continue;
        Pose pose{};
        if(!enabled.load()||!debris.Pose(i,time,pose)){
            NativeMagazine::Destroy(model);debris.entries[i]={};
        }else NativeMagazine::MoveCartridge(model,CartridgeTransform(pose));
    }
}
ReloadGame::Transform WeaponMeshPose(const ReloadGame::Transform& local,const float* basis,const float* position){
    ReloadGame::Transform out=local;
    for(unsigned row=0;row<3;++row)WeaponParts::Vector(local.basis+row*3,basis,out.basis+row*3);
    WeaponParts::Vector(local.position,basis,out.position);
    for(unsigned a=0;a<3;++a)out.position[a]+=position[a];
    return out;
}
bool RenderedModel(const ReloadGame::Context& context,HMODULE hands,ReloadGame::Transform& out){
    const auto read=hands?reinterpret_cast<WeaponModelPose::Read>(GetProcAddress(hands,"BloodMoneyHands_GetWeaponModelPose")):nullptr;
    WeaponModelPose::State state{};const unsigned h=unsigned(context.weaponHand);
    if(!read||h>1||!context.weaponLocal.valid||!read(&state)||state.bytes!=sizeof(state)||state.version!=WeaponModelPose::Version||
       state.player!=context.player||GetTickCount()-state.tick>100||state.ref[h]!=context.weaponRef||
       !HandsMath::Detail::Orthonormal(state.basis[h],false)||!HandsMath::Detail::Finite(state.position[h],3))return false;
    out=WeaponMeshPose(context.weaponLocal,state.basis[h],state.position[h]);
    return HandsMath::Detail::Orthonormal(out.basis,false)&&HandsMath::Detail::Finite(out.position,3);
}
Vec3 MagazinePalmRig(std::uintptr_t player,HMODULE hands,unsigned hand){
    using Read=BOOL(__cdecl*)(std::uintptr_t,unsigned,float*);
    static Read read=nullptr;
    if(!read&&hands)read=reinterpret_cast<Read>(GetProcAddress(hands,"BloodMoneyHands_ReadMagazinePalm"));
    float point[3]{};
    if(!read||!read(player,hand,point))return ReloadGrip::DefaultMagazinePalm;
    return {point[0]/unitsPerMeter,point[1]/unitsPerMeter,point[2]/unitsPerMeter};
}
Vec3 CartridgePinch(std::uintptr_t player,HMODULE hands,unsigned hand,bool& measured){
    using Read=BOOL(__cdecl*)(std::uintptr_t,unsigned,float*);
    static Read read=nullptr;
    if(!read&&hands)read=reinterpret_cast<Read>(GetProcAddress(hands,"BloodMoneyHands_ReadCartridgePinch"));
    float point[3]{};
    measured=read&&read(player,hand,point);
    if(!measured)return {.094f,hand?.014f:-.014f,.034f};
    return {point[0]/unitsPerMeter,point[1]/unitsPerMeter,point[2]/unitsPerMeter};
}
Pose CartridgePinchPose(const ReloadGame::Transform& wrist,Vec3 point,unsigned hand,bool shell){
    const auto fingers=Axis(wrist.basis,2);
    const auto thumb=Scale(Axis(wrist.basis,1),hand?1.f:-1.f);
    const auto axis=ReloadGrip::Unit(shell?Add(thumb,Scale(fingers,.25f)):Add(thumb,Scale(fingers,.55f)));
    return {Scale(ReloadGrip::WorldPosition(wrist,Scale(point,unitsPerMeter)),1.f/unitsPerMeter),axis,Axis(wrist.basis,0)};
}
bool RoundVisual(ReloadVisual::VisualState& visual,std::uint64_t now){
    bool present=false;
    for(unsigned i=0;i<LooseRounds::World::Capacity;++i){Pose p{};if(!looseRounds.Pose(i,now,p))continue;
        if(looseRoundModels[i].ref)continue;
        if(ReloadProfiles::BreakAction(looseRounds.entries[i].weaponType))continue;
        auto& box=visual.looseRounds[i];box.visible=1;box.cartridge=1;box.color=0xFFE3B35F;
        present=true;
        Store(box.center,p.position,unitsPerMeter);Store(box.basis,p.forward);Store(box.basis+3,p.up);Store(box.basis+6,Cross(p.up,p.forward));
        box.halfExtents[0]=.016f*unitsPerMeter;box.halfExtents[1]=box.halfExtents[2]=.005f*unitsPerMeter;
    }
    for(unsigned i=0;i<LooseRounds::World::Capacity;++i){Pose p{};if(!spentCasings.Pose(i,now,p))continue;
        if(spentCasingModels[i].ref)continue;
        auto& box=visual.looseCasings[i];box.visible=1;box.cartridge=2;box.color=0xFFD1A44E;
        present=true;
        Store(box.center,p.position,unitsPerMeter);Store(box.basis,p.forward);Store(box.basis+3,p.up);Store(box.basis+6,Cross(p.up,p.forward));
        const int type=spentCasings.entries[i].weaponType;
        const float automatic=ReloadProfiles::AutomaticCaseLength(type);
        const bool longCase=type>=0&&ReloadProfiles::CartridgeFamily(type)==1;
        box.halfExtents[0]=(automatic>0?automatic*.5f:longCase?.030f:.0115f)*unitsPerMeter;
        box.halfExtents[1]=box.halfExtents[2]=(longCase?.0048f:.0055f)*unitsPerMeter;
    }
    return present;
}
bool PartBox(const WeaponParts::Model& parts,unsigned index,const ReloadGame::Transform& root,ReloadVisual::Box& box){
    if(!index||index>=parts.count||!root.valid)return false;
    WeaponParts::Definition d{};WeaponParts::Bone rest{};
    if(!ReadPart(parts.definitions+index*64,d)||!ReadPart(parts.rest+index*48,rest)||!WeaponParts::Finite(rest))return false;
    float local[3]{};WeaponParts::Vector(d.center,rest.basis,local);for(unsigned a=0;a<3;++a)local[a]+=rest.position[a];
    WeaponParts::Vector(local,root.basis,box.center);
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(d.size[a])||!std::isfinite(d.center[a])||d.size[a]<0||d.size[a]>200)return false;
        box.center[a]+=root.position[a];box.halfExtents[a]=std::max(.2f,d.size[a]);
        WeaponParts::Vector(rest.basis+(2-a)*3,root.basis,box.basis+a*3);
    }
    box.visible=1;return true;
}
void DebrisVolumes(ReloadVisual::VisualState& visual,const ReloadGame::Context& context,const SceneAmmoBridge::Frame& scene,
                   const WeaponParts::Model* parts,const ReloadGame::Transform* rendered){
    unsigned count=0;
    if(context.bodyWorld.valid){
        const float height=scene.head.position[1]*unitsPerMeter-context.bodyWorld.position[1];
        if(height>.6f*unitsPerMeter&&height<2.5f*unitsPerMeter){auto& body=visual.debrisOccluders[count++];body.visible=1;
            std::memcpy(body.center,context.bodyWorld.position,12);body.center[1]+=(height-.04f*unitsPerMeter)*.5f;
            body.basis[0]=body.basis[4]=body.basis[8]=1;
            body.halfExtents[0]=.18f*unitsPerMeter;body.halfExtents[1]=(height-.40f*unitsPerMeter)*.5f;body.halfExtents[2]=.15f*unitsPerMeter;}}
    for(unsigned h=0;h<2;++h)if(scene.wrist[h].valid){auto& box=visual.debrisOccluders[count++];const auto& wrist=scene.wrist[h];
        const auto palm=ReloadGrip::Palm(wrist.basis,wrist.position,h);Store(box.center,palm.position,unitsPerMeter);
        std::memcpy(box.basis,wrist.basis,36);box.halfExtents[0]=.05f*unitsPerMeter;box.halfExtents[1]=.08f*unitsPerMeter;box.halfExtents[2]=.09f*unitsPerMeter;box.visible=1;}
    for(unsigned h=0;h<2;++h)if(scene.wrist[h].valid&&scene.elbow[h].valid&&count<8){
        const auto& w=scene.wrist[h];const auto& e=scene.elbow[h];float length=0,d[3]{};
        for(unsigned a=0;a<3;++a){d[a]=w.position[a]-e.position[a];length+=d[a]*d[a];}length=std::sqrt(length);
        if(length<.04f||length>.9f)continue;
        auto& arm=visual.debrisOccluders[count++];arm.visible=1;
        const float seed[]{std::fabs(d[1]/length)>.9f?1.f:0.f,std::fabs(d[1]/length)>.9f?0.f:1.f,0};
        auto axis=Cross(Vec3{d[0]/length,d[1]/length,d[2]/length},Vec3{seed[0],seed[1],seed[2]});
        const float n=std::sqrt(axis.x*axis.x+axis.y*axis.y+axis.z*axis.z);axis=Scale(axis,1/n);
        const auto other=Cross(Vec3{d[0]/length,d[1]/length,d[2]/length},axis);
        Store(arm.basis,axis);Store(arm.basis+3,other);
        for(unsigned a=0;a<3;++a){arm.basis[6+a]=d[a]/length;arm.center[a]=(w.position[a]+e.position[a])*.5f*unitsPerMeter;}
        arm.halfExtents[0]=arm.halfExtents[1]=.055f*unitsPerMeter;arm.halfExtents[2]=(length*.5f+.02f)*unitsPerMeter;
    }
    if(parts&&rendered)for(unsigned index:{parts->frame,parts->slide,parts->longSlide}){
        ReloadVisual::Box box{};if(PartBox(*parts,index,*rendered,box)&&count<8)visual.debrisOccluders[count++]=box;}
}
ReloadGame::Transform HandCartridge(const PhysicalCartridges::Entry& entry,int index){
    auto pose=CartridgeTransform(entry.pose);
    const bool shells=ReloadProfiles::TubeLoading(entry.type);
    const float spacing=shells?.0125f:.0075f;
    if(entry.rounds==2)for(unsigned a=0;a<3;++a)
        pose.position[a]+=(index?1.f:-1.f)*unitsPerMeter*(spacing*pose.basis[6+a]+(shells?.007f:0)*pose.basis[a]);
    return pose;
}
ReloadGame::Transform ShellFrame(const WeaponParts::Bone& bone){
    ReloadGame::Transform pose{};pose.valid=true;
    std::memcpy(pose.position,bone.position,12);std::memcpy(pose.basis,bone.basis,36);return pose;
}
void ClearSeatingShells(){
    for(auto& model:seatingShells.models)if(model.ref)NativeMagazine::Destroy(model);
    seatingShells={};
}
void UpdateSeatingShells(const ReloadGame::Context& c,const ReloadGame::Transform& weapon,std::uint64_t now){
    if(!seatingShells.born)return;
    if(!enabled.load()||!c.gameplay||c.weaponId!=seatingShells.weapon||c.generation!=seatingShells.generation||!weapon.valid){
        ClearSeatingShells();return;
    }
    constexpr int approachMs=38,travelMs=108;
    for(unsigned i=0;i<2;++i){
        auto& model=seatingShells.models[i];if(!model.ref)continue;
        const auto& feed=seatingShells.feeds[i];
        const auto elapsed=std::int64_t(now-seatingShells.born)-std::int64_t(i*ReloadAudio::CartridgeIntervalMs);
        if(elapsed>=approachMs+travelMs){NativeMagazine::Destroy(model);continue;}
        const float path=std::clamp(float(elapsed-approachMs)/travelMs,0.f,1.f)*(feed.count-1);
        const auto first=static_cast<unsigned>(path);
        const auto local=elapsed<approachMs?ReloadGrip::Blend(seatingShells.starts[i],ShellFrame(feed.samples[0]),std::clamp(float(elapsed)/approachMs,0.f,1.f)):
            ReloadGrip::Blend(ShellFrame(feed.samples[first]),ShellFrame(feed.samples[std::min(first+1,feed.count-1)]),path-first);
        seatingShells.local[i]=local;
        const bool moved=NativeMagazine::MoveCartridge(model,ReloadGrip::InFrame(weapon,local));
        if(moved&&elapsed>=approachMs&&!seatingShells.fed[i]){
            seatingShells.fed[i]=true;
            if(seatingShells.cylinder)++cylinderRoundsFed;else ++authoredShellsFed;
        }
    }
    if(!seatingShells.models[0].ref&&!seatingShells.models[1].ref)seatingShells={};
}
NativeReloadAnimation::TubeFeed CylinderFeed(const WeaponParts::Model& parts,unsigned bone,
                                             const NativeReloadAnimation::Curve& curve){
    WeaponParts::Definition definition{};
    WeaponParts::Bone bind{},opened{},moved{};
    if(!bone||!ReadPart(parts.definitions+bone*64,definition)||!ReadPart(parts.rest+bone*48,bind)||
       !NativeReloadAnimation::SampleTransform(curve,0,1,opened)||
       !NativeReloadAnimation::DeltaPose(bind,curve.closedPose[0],opened,moved))return {};
    float offset[3]{};WeaponParts::Vector(definition.center,moved.basis,offset);
    for(unsigned a=0;a<3;++a)moved.position[a]+=offset[a];
    NativeReloadAnimation::TubeFeed feed{};feed.count=2;feed.samples[0]=feed.samples[1]=moved;
    for(unsigned a=0;a<3;++a)feed.samples[0].position[a]-=moved.basis[a]*.04f*unitsPerMeter;
    return feed;
}
void UpdateCartridgeModels(const ReloadGame::Context& context,std::uint64_t now){
    cartridges.Advance(now,[&](Vec3 from,Vec3 to){float a[3]{},b[3]{};Store(a,from,unitsPerMeter);Store(b,to,unitsPerMeter);return NativeMagazine::LineClear(context.player,a,b);});
    const bool active=enabled.load();
    for(unsigned i=0;i<PhysicalCartridges::World::Capacity;++i){
        const auto& entry=cartridges.entries[i];
        for(int round=0;round<2;++round){
            auto& model=cartridgeModels[i][round];
            const bool visible=active&&entry.Visible(now)&&round<entry.rounds;
            if(model.ref&&(!visible||model.weaponType!=entry.type||!NativeMagazine::Current(model)))NativeMagazine::Destroy(model);
            if(!visible)continue;
            const auto pose=HandCartridge(entry,round);
            if(!model.ref){
                if(entry.type!=context.weaponType||!NativeMagazine::CreateLoadedCartridge(context,pose,model))
                    NativeMagazine::CreateCartridge(entry.type,pose,model,false,unitsPerMeter);
            }else if(entry.held||!entry.resting||entry.support.carrier.ref)NativeMagazine::MoveCartridge(model,pose);
        }
    }
}
void RecycleCartridges(std::uintptr_t player){
    if(cartridges.player!=player||!cartridges.scene)return;
    cartridges.Recycle(GetTickCount64(),[&](std::uint32_t ammo,int rounds){
        return cartridges.scene==NativeMagazine::SceneId()&&ReloadGame::ReturnCartridges(player,ammo,rounds);
    });
}
void WorldRoundVisual(ReloadVisual::VisualState& visual,const ReloadGame::Context& context,const SceneAmmoBridge::Frame& scene,bool sceneFresh,std::uint64_t time,decltype(&NativeMagazine::LineClear) query=NativeMagazine::LineClear,
                      const WeaponParts::Model* parts=nullptr,const ReloadGame::Transform* rendered=nullptr){
    if(!nativeMagazines||!enabled.load()||!context.gameplay||!sceneFresh||!scene.gameplay||!scene.head.valid)return;
    if(!RoundVisual(visual,time))return;
    float eye[3]{};for(unsigned a=0;a<3;++a)eye[a]=scene.head.position[a]*unitsPerMeter;
    DebrisVolumes(visual,context,scene,parts,rendered);
    roundVisibility.Apply(visual,DWORD(time),[](unsigned i){return i<16?looseRounds.entries[i].born:spentCasings.entries[i-16].born;},
        [&](const float* point){return query(context.player,eye,point);});
    for(const auto& box:visual.looseRounds)if(box.visible)visual.enabled=true;
    for(const auto& box:visual.looseCasings)if(box.visible)visual.enabled=true;
    visual.tick=DWORD(time);
}
ReloadGame::Transform MagazinePose(const Pose& tip,const NativeMagazine::Model* model=nullptr){
    ReloadGame::Transform pose{};pose.valid=true;
    // Native clip mesh uses the gun's forward/up/right frame. Its long axis
    // follows gun-up, which becomes the magazine insertion axis in the hand.
    Store(pose.basis,tip.up);Store(pose.basis+3,tip.forward);Store(pose.basis+6,Cross(tip.forward,tip.up));
    if(model&&model->fullEffect){float forward[3]{},right[3]{};
        std::memcpy(forward,pose.basis,12);std::memcpy(right,pose.basis+6,12);
        std::memcpy(pose.basis,right,12);for(unsigned a=0;a<3;++a)pose.basis[6+a]=-forward[a];}
    const float halfLength=model&&model->halfExtents[1]>0?model->halfExtents[1]/unitsPerMeter:magazineLength*.5f;
    Store(pose.position,Add(tip.position,Scale(tip.forward,-halfLength)),unitsPerMeter);
    if(model&&model->weaponPart){float offset[3]{};WeaponParts::Vector(model->feedOffset,pose.basis,offset);
        Store(pose.position,tip.position,unitsPerMeter);for(unsigned a=0;a<3;++a)pose.position[a]-=offset[a];}
    return pose;
}
ReloadGame::Transform ReceiverMagazinePose(const Pose& tip,const NativeMagazine::Model* model,const ReloadGame::Transform* weapon){
    if(!weapon||!weapon->valid||!model||!model->weaponPart)return MagazinePose(tip,model);
    auto pose=*weapon;
    if(model->fullEffect){
        const auto side=Cross(tip.forward,tip.up);
        Store(pose.basis,model->receiverQuarterTurn?side:tip.up);
        Store(pose.basis+3,tip.forward);
        Store(pose.basis+6,model->receiverQuarterTurn?Scale(tip.up,-1):side);
    }
    float feed[3]{};
    WeaponParts::Vector(model->feedOffset,pose.basis,feed);Store(pose.position,tip.position,unitsPerMeter);
    for(unsigned a=0;a<3;++a)pose.position[a]-=feed[a];
    return pose;
}
Vec3 MagazineLengthAxis(const NativeMagazine::Model& model){
    using namespace ReloadGrip;
    auto length=Unit(Vec3{model.gripLength[0],model.gripLength[1],model.gripLength[2]});
    if(Dot(length,length)<.5f)length=Unit(Vec3{model.feedOffset[0],model.feedOffset[1],model.feedOffset[2]});
    return Dot(length,length)>.5f?length:Vec3{0,1,0};
}
Vec3 MagazineNormal(const NativeMagazine::Model& model,Vec3 length){
    using namespace ReloadGrip;
    auto normal=Vec3{model.gripNormal[0],model.gripNormal[1],model.gripNormal[2]};
    if(Dot(normal,normal)<.5f)normal=model.fullEffect?Vec3{-1,0,0}:Vec3{0,0,1};
    return Unit(Add(normal,Scale(length,-Dot(normal,length))));
}
float MagazineHalfLength(const NativeMagazine::Model& model,Vec3 length){
    return std::fabs(ReloadGrip::Dot({model.feedOffset[0],model.feedOffset[1],model.feedOffset[2]},length));
}
ReloadGame::Transform HandMagazinePose(const Pose& tip,const NativeMagazine::Model* model,bool rightHand=false){
    if(!model||!model->weaponPart)return MagazinePose(tip,model);
    ReloadGame::Transform pose{};pose.valid=true;
    const auto length=MagazineLengthAxis(*model);
    ReloadGrip::MagazineModelBasis(tip,length,MagazineNormal(*model,length),rightHand,pose.basis);
    float feed[3]{};WeaponParts::Vector(model->feedOffset,pose.basis,feed);Store(pose.position,tip.position,unitsPerMeter);
    for(unsigned a=0;a<3;++a)pose.position[a]-=feed[a];return pose;
}
Pose MagazinePalmContact(Pose palm,const NativeMagazine::Model& model,unsigned hand=1,
    Vec3 rig=ReloadGrip::DefaultMagazinePalm){
    const auto length=MagazineLengthAxis(model),face=MagazineNormal(model,length);
    const float depth=(model.gripHalfThickness>0?model.gripHalfThickness:
        std::fabs(face.x)*model.halfExtents[0]+std::fabs(face.y)*model.halfExtents[1]+
        std::fabs(face.z)*model.halfExtents[2])/unitsPerMeter;
    const float thumb=hand?1.f:-1.f;
    const auto fingers=Scale(Cross(palm.up,palm.forward),-thumb*(rig.x-.04f));
    const float palmar=rig.z-.018f+ReloadGrip::MagazinePalmClearance+depth;
    const float towardThumb=thumb*rig.y-std::min(.010f,MagazineHalfLength(model,length)*.12f/unitsPerMeter);
    palm.position=Add(palm.position,Add(fingers,Add(Scale(palm.up,palmar),Scale(palm.forward,towardThumb))));
    return palm;
}
bool SolvedPalm(const SceneAmmoBridge::Frame& scene,bool fresh,unsigned hand,Pose& palm){
    if(!fresh||!scene.gameplay||hand>1||!scene.wrist[hand].valid)return false;
    const auto& w=scene.wrist[hand];HandsMath::Transform wrist{};
    std::memcpy(wrist.rotation,w.basis,36);std::memcpy(wrist.position,w.position,12);
    if(!HandsMath::Detail::ValidTransform(wrist,false))return false;
    palm=ReloadGrip::Palm(w.basis,w.position,hand);return true;
}
ReloadGame::Transform ScenePackGrip(const SceneAmmoBridge::Wrist& wrist,unsigned hand,
    const NativeMagazine::Model& model,Vec3 palmRig){
    auto palm=ReloadGrip::Palm(wrist.basis,wrist.position,hand);
    auto length=MagazineLengthAxis(model);
    const auto face=MagazineNormal(model,length);
    const auto extent=[&](Vec3 axis){return std::fabs(axis.x)*model.halfExtents[0]+
        std::fabs(axis.y)*model.halfExtents[1]+std::fabs(axis.z)*model.halfExtents[2];};
    const float halfDepth=extent(face);
    auto center=ReloadGrip::MagazinePalmCenter(SceneWrist(wrist),unitsPerMeter,palmRig);
    if(model.sceneItem){
        const auto fingers=Axis(wrist.basis,2);
        // Flat evidence lies along the fingers. A bottle aligns with the
        // thumb and keeps the top from its authored pickup orientation.
        const bool flat=halfDepth<.45f*extent(ReloadGrip::Cross(face,length));
        if(flat)palm.forward=fingers;
        else if(scenePickupOrigin.valid&&ReloadGrip::Direction(scenePickupOrigin,length).y<-.25f)
            length=Scale(length,-1);
        palmRig.x=flat?std::max(.058f,palmRig.x-.008f):std::max(.072f,palmRig.x);
        palmRig.z=std::max(.017f,palmRig.z);
        center=ReloadGrip::MagazinePalmCenter(SceneWrist(wrist),unitsPerMeter,palmRig);
    }
    ReloadGame::Transform pose{};pose.valid=true;
    ReloadGrip::MagazineModelBasis(palm,length,face,false,pose.basis);
    // Move() uses the bounds centre and compensates for the mesh pivot.
    const float clearance=model.sceneItem?.004f:ReloadGrip::MagazinePalmClearance;
    Store(pose.position,Add(center,Scale(palm.up,halfDepth+unitsPerMeter*clearance)));
    return pose;
}
bool VisibleHandInput(ReloadLogic::Input& input,const SceneAmmoBridge::Frame& scene,bool fresh,unsigned hand){
    Pose palm{};if(!SolvedPalm(scene,fresh,hand,palm)){
        input.trackingValid=input.storageHandValid=input.magazineHandValid=false;return false;}
    // Contact, insertion and the native magazine all follow the same rendered
    // palm. A raw pre-IK target can lie elsewhere, especially near the torso.
    input.offhand=input.magazineHand=palm;input.magazineHandValid=true;
    input.storageHand=palm.position;input.storageHandValid=true;return true;
}
bool PouchDrawRequested(const SceneAmmoBridge::Frame& scene,bool fresh,unsigned hand,const PocketZones::Config& pockets,unsigned buttons){
    if(hand>1||!pockets.enabled||!(scene.gripMask&(1u<<hand))||!(scene.freeHands&(1u<<hand))||
       !(scene.drawHands&(1u<<hand))||(scene.preferredPickupHands&(1u<<hand))||!scene.pocketFrame.valid||
       (pockets.confirmation&&!(buttons&(hand?1u:0x100u))))return false;
    Pose palm{},frame{};if(!SolvedPalm(scene,fresh,hand,palm))return false;
    const auto& p=scene.pocketFrame;frame.position={p.position[0],p.position[1],p.position[2]};frame.forward=Axis(p.basis,0);
    return PocketZones::Contact(frame,palm.position,pockets)>=0;
}
// Submit reload instructions to the existing blue context cards.
void ContextCards(Session& next,const SceneAmmoBridge::Frame& scene,bool sceneFresh,
                  const ReloadLogic::Output& output,unsigned offhand,unsigned readyMask,
                  const Pose* offhandPose=nullptr,int floor=-1,const Pose* boltPose=nullptr){
    auto& ui=next.contextUI;ui={};ui.tick=next.tick;ui.units=unitsPerMeter;
    ui.enabled=enabled.load()&&showHints&&reloadPrompts&&sceneFresh&&scene.gameplay;
    using A=VRContextUI::Action;using K=VRContextUI::Key;
    for(auto& box:next.visual.sidePouches)box.visible=0;
    for(auto& label:next.visual.pocketLabels)label={};
    for(auto& label:next.visual.labels)label.prompt=ReloadVisual::Prompt::None;
    if(!testAmmoLabels)for(auto& label:next.visual.ammoLabels)label={};
    if(sceneHeld.ref)return;
    auto set=[&](VRContextUI::Hint& hint,unsigned ref,A action,const wchar_t* text,K key,Vec3 at){
        hint={};hint.ref=ref?ref:0xffff0001u;hint.primary=action;hint.key[0]=key;hint.nativeOwner=offhand+1;
        Store(hint.position,at,unitsPerMeter);hint.position[1]+=.08f*unitsPerMeter;lstrcpynW(hint.caption[0],text,160);
    };
    auto named=[&](const wchar_t* verb,int type,wchar_t (&caption)[160]){wchar_t name[64]{};
        ItemCaption::Get(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),type,name,[](auto at,auto& v){return ReadPart(at,v);});
        if(name[0])std::swprintf(caption,160,L"%ls - %ls",verb,name);else lstrcpynW(caption,verb,160);
    };
    if(output.holdingMagazine&&offhandPose){
        wchar_t caption[160]{};named(output.magazineLatched?(output.mechanism==ReloadLogic::Mechanism::Magazine?L"Seat magazine":L"Insert cartridge"):output.mechanism==ReloadLogic::Mechanism::Magazine?L"Store magazine":L"Store cartridge",next.native.weaponType,caption);
        set(ui.hint,0xffff0010u+offhand,A::Stow,caption,output.magazineLatched?K::ReleaseGrip:offhand?K::A:K::X,offhandPose->position);
        if(output.magazineLatched){ui.hint.secondary=A::Stow;ui.hint.key[1]=offhand?K::A:K::X;
            named(output.mechanism==ReloadLogic::Mechanism::Magazine?L"Store magazine":L"Store cartridge",
                next.native.weaponType,ui.hint.caption[1]);}
    }else if(floor>=0&&unsigned(floor)<PhysicalMagazines::World::Capacity){
        ReloadGame::Transform pose{};const auto& model=magazines.entries[floor].model;
        wchar_t caption[160]{};named(L"Collect magazine",model.weaponType,caption);
        if(NativeMagazine::Pose(model,pose))set(ui.hint,model.ref,A::Collect,caption,K::Grip,
            {pose.position[0]/unitsPerMeter,pose.position[1]/unitsPerMeter,pose.position[2]/unitsPerMeter});
    }
    if(!ui.hint.ref&&boltPose&&output.actionOpen&&!output.holdingMagazine&&
       (output.mechanism==ReloadLogic::Mechanism::Revolver||output.shellLoading)){
        const auto* caption=output.shellLoading?
            (ReloadProfiles::BreakAction(next.native.weaponType)?L"Close breech":L"Close action"):L"Close cylinder";
        set(ui.hint,0xffff0050u+offhand,A::Use,caption,next.native.weaponHand?K::A:K::X,boltPose->position);
        ui.hint.nativeOwner=unsigned(next.native.weaponHand)+1;
    }
    const auto& pockets=logicConfig.pockets;
    if(pockets.enabled&&scene.pocketFrame.valid){Pose frame{};frame.position={scene.pocketFrame.position[0],scene.pocketFrame.position[1],scene.pocketFrame.position[2]};frame.forward=Axis(scene.pocketFrame.basis,0);
        for(unsigned h=0;h<2;++h){Pose palm{};if((scene.preferredPickupHands&(1u<<h))||!SolvedPalm(scene,sceneFresh,h,palm)||PocketZones::Contact(frame,palm.position,pockets)<0)continue;
            if(output.holdingMagazine&&offhand==h)continue;
            const bool stow=(scene.stowableHands&readyMask&(1u<<h))!=0;
            const bool free=(scene.freeHands&(1u<<h))!=0,draw=free&&(scene.drawHands&(1u<<h));
            const bool supply=!ReloadLogic::TrackedInventory(logicConfig)&&free&&h==offhand&&output.actionOpen&&output.canTakeAmmo;
            if(!stow&&!draw&&!supply)continue;
            auto& hint=ui.hint.ref?ui.nativeHint:ui.hint;if(hint.ref)break;
            set(hint,0xffff0020u+h,stow?A::Stow:draw?A::PickupItem:A::TakeMagazine,
                stow?L"Store in inventory":draw?L"Draw stored item":output.mechanism==ReloadLogic::Mechanism::Magazine?L"Take magazine":L"Take cartridge",
                stow?(pockets.confirmation?(h?K::A:K::X):K::ReleaseGrip):
                    draw?(pockets.confirmation?(h?K::GripA:K::GripX):K::Grip):K::Grip,palm.position);
            hint.nativeOwner=h+1;
            // In release mode grip already draws the stored item; a second
            // instruction using the same grip cannot also promise ammunition.
            if(draw&&supply&&pockets.confirmation){hint.secondary=A::TakeMagazine;hint.key[1]=K::Grip;lstrcpyW(hint.caption[1],output.mechanism==ReloadLogic::Mechanism::Magazine?L"Take magazine":L"Take cartridge");}
        }
    }
    if(pockets.enabled&&pockets.sharedPouch&&pockets.hints&&scene.pocketFrame.valid&&!scene.preferredPickupHands){
        Pose frame{};frame.position={scene.pocketFrame.position[0],scene.pocketFrame.position[1],scene.pocketFrame.position[2]};frame.forward=Axis(scene.pocketFrame.basis,0);
        Store(ui.pouch.position,PocketZones::Center(frame,pockets,0),unitsPerMeter);ui.pouch.valid=ui.enabled;
        for(unsigned h=0;h<2;++h){Pose palm{};if(SolvedPalm(scene,sceneFresh,h,palm)&&PocketZones::Contact(frame,palm.position,pockets)>=0)ui.pouchNearMask|=1u<<h;}
    }
}
void SharedPouchLabels(ReloadVisual::VisualState& visual,const SceneAmmoBridge::Frame& scene,bool fresh,
    const Pose& frame,const PocketZones::Config& pockets,const ReloadLogic::Output& output,unsigned offhand,unsigned readyMask,bool carrying){
    for(auto& label:visual.pocketLabels)label={};
    visual.sidePouches[0].color=0x506F7F88;
    for(unsigned h=0;h<2;++h){Pose palm{};
        if(!((scene.freeHands|scene.stowableHands)&(1u<<h))||!SolvedPalm(scene,fresh,h,palm)||PocketZones::Contact(frame,palm.position,pockets)<0)continue;
        const bool ready=(scene.stowableHands&readyMask&(1u<<h))!=0;
        const bool supply=!ReloadLogic::TrackedInventory(logicConfig)&&!carrying&&h==offhand&&output.canTakeAmmo;
        visual.sidePouches[0].color=ready||supply?0xB060E9A5:0x9092C7DA;
    }
}
void SharedPouchVisual(ReloadVisual::VisualState& visual,const SceneAmmoBridge::Frame& scene,bool fresh,
    const ReloadLogic::Output& output,unsigned offhand,unsigned readyMask,bool carrying){
    const auto& pockets=logicConfig.pockets;
    if(!fresh||!scene.gameplay||!scene.pocketFrame.valid||!pockets.enabled||!pockets.sharedPouch||
       !enabled.load()||!showHints||!pockets.hints||!magazinePocketHints)return;
    Pose frame{};const auto& p=scene.pocketFrame;frame.position={p.position[0],p.position[1],p.position[2]};
    frame.forward=Axis(p.basis,0);frame.up={0,1,0};auto& box=visual.sidePouches[0];
    box.visible=1;Store(box.center,PocketZones::Center(frame,pockets,0),unitsPerMeter);
    Store(box.basis,Cross(frame.up,frame.forward));Store(box.basis+3,frame.up);Store(box.basis+6,frame.forward);
    box.halfExtents[0]=.055f*unitsPerMeter;box.halfExtents[1]=.06f*unitsPerMeter;box.halfExtents[2]=.025f*unitsPerMeter;
    visual.enabled=visual.showHints=1;
    SharedPouchLabels(visual,scene,true,frame,pockets,output,offhand,readyMask,carrying);
}
Vec3 MagazineTipOffset(const NativeMagazine::Model& model,bool rightHand=false,bool alternate=false){
    Pose reference{};float basis[9]{},offset[3]{};
    const auto length=MagazineLengthAxis(model);
    ReloadGrip::MagazineModelBasis(reference,length,MagazineNormal(model,length),rightHand,basis);
    WeaponParts::Vector(alternate?model.alternateFeedOffset:model.feedOffset,basis,offset);
    return {offset[0]/unitsPerMeter,offset[1]/unitsPerMeter,offset[2]/unitsPerMeter};
}
NativeMagazine::Model MagazineSide(const NativeMagazine::Model& model,unsigned side){
    auto selected=model;if(selected.pairedMagazine&&side==1)std::memcpy(selected.feedOffset,selected.alternateFeedOffset,12);return selected;
}
void TestMagazineVisual(ReloadVisual::VisualState& visual,const ReloadLogic::Output& output,const NativeMagazine::Model* model){
    if(!testMagazineProxy||!output.valid||output.paused||!output.holdingMagazine)return;
    visual.enabled=enabled.load();auto& box=visual.magazine;box.visible=1;box.color=0xE099B7C9;box.loaded=output.heldMagRounds>0;
    const auto p=MagazinePose(output.magazineTip,model);std::memcpy(box.center,p.position,sizeof(box.center));
    Store(box.basis,output.magazineTip.forward);Store(box.basis+3,output.magazineTip.up);
    Store(box.basis+6,Cross(output.magazineTip.up,output.magazineTip.forward));
    const float fallback[]{magazineLength*.5f*unitsPerMeter,.012f*unitsPerMeter,.018f*unitsPerMeter};
    const unsigned local[]{1,2,0};
    for(unsigned a=0;a<3;++a)box.halfExtents[a]=model&&model->halfExtents[local[a]]>0?model->halfExtents[local[a]]:fallback[a];
}
bool MagazinePresent(const ReloadGame::Context& c){
    for(const auto& e:magazinePresence)if(e.ref==c.weaponRef&&e.object==c.weapon)
        return e.present||c.count>(c.chamber?1:0);
    return true;
}
void RememberMagazine(const ReloadGame::Context& c,bool present){
    for(auto& e:magazinePresence)if(e.ref==c.weaponRef&&e.object==c.weapon){e.present=present;return;}
    for(auto& e:magazinePresence)if(!e.ref){e={c.weaponRef,c.weapon,present};return;}
}
bool KnownPhysicalMagazine(std::uintptr_t player,std::uintptr_t weapon,std::uint32_t ref){
    if(!nativeMagazines||player!=magazinePlayer||magazineScene!=NativeMagazine::SceneId())return false;
    const auto reader=readReference.load();
    CameraHands::Reference reference{};reference.bytes=sizeof(reference);reference.version=CameraHands::Version;
    if(!reader||!reader(&reference)||!reference.ready)return false;
    for(const auto& e:magazinePresence)if(e.ref==ref&&e.object==weapon)return true;
    return false;
}
void Queue(ReloadLogic::DebugAction action) {
    AcquireSRWLockExclusive(&queueLock);
    if(queueWrite-queueRead<16){commands[queueWrite++%16]={action,++debugSerial};++debugQueued;}
    ReleaseSRWLockExclusive(&queueLock);
}
DebugCommand Pop() {
    AcquireSRWLockExclusive(&queueLock);DebugCommand command{};
    if(queueRead!=queueWrite){command=commands[queueRead++%16];++debugConsumed;debugLastAction=static_cast<unsigned>(command.action);}
    ReleaseSRWLockExclusive(&queueLock);return command;
}
void ClearQueue() {
    AcquireSRWLockExclusive(&queueLock);queueRead=queueWrite;ReleaseSRWLockExclusive(&queueLock);
}
bool Focused() {
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId();
}
bool OpenInput() {
    if(inputShared)return true;
    wchar_t name[96];if(!HandsInputIPC::MappingName(GetCurrentProcessId(),name,96))return false;
    inputMapping=OpenFileMappingW(FILE_MAP_READ,FALSE,name);if(!inputMapping)return false;
    inputShared=static_cast<const HandsInputIPC::SharedInput*>(MapViewOfFile(inputMapping,FILE_MAP_READ,0,0,sizeof(*inputShared)));
    if(!inputShared){CloseHandle(inputMapping);inputMapping=nullptr;return false;}
    return true;
}
bool ReadInput(Hands::TrackingFrame& frame,unsigned hand) {
    if(hand>1||!OpenInput()||!HandsInputIPC::Compatible(*inputShared,GetCurrentProcessId())||inputShared->shutdown)return false;
    // Read-only mapping: InterlockedCompareExchange would write to it, even
    // with identical operands. Use the producer's seqlock with volatile reads.
    for(int attempt=0;attempt<3;++attempt) {
        const LONG before=inputShared->producerSequence;if(before&1)continue;
        MemoryBarrier();const auto sample=inputShared->sample;MemoryBarrier();
        if(before!=inputShared->producerSequence)continue;
        const auto heartbeat=static_cast<DWORD>(inputShared->producerHeartbeatTick);
        // Sample time after the copy: the producer may cross a millisecond
        // boundary while publishing. Unsigned age must not underflow.
        const DWORD now=GetTickCount();
        if(now-heartbeat>100)return false;
        constexpr std::uint32_t required=HandsInputIPC::Enabled|HandsInputIPC::Focused|HandsInputIPC::Gameplay;
        if((sample.gates&required)!=required||(sample.gates&HandsInputIPC::Inventory))return false;
        frame=sample.frame;
        auto fresh=[&](const Hands::Hand& hand) {
            return hand.inputValid&&hand.pose.positionValid&&hand.pose.orientationValid&&
                now-hand.pose.tick<=100&&std::isfinite(hand.grip)&&hand.grip>=0&&hand.grip<=1.05f;
        };
        return frame.present&&frame.mounted&&frame.head.positionValid&&frame.head.orientationValid&&
            now-frame.tick<=100&&now-frame.head.tick<=100&&fresh(frame.hands[hand]);
    }
    return false;
}
bool PhysicalPose(const Hands::TrackingFrame& tracking,const ReloadGame::Context& context,Pose& pose,Pose* sourceAnchor=nullptr,Vec3* pointing=nullptr) {
    if(pointing)*pointing={};
    const auto reader=readReference.load();
    if(!reader||!headRelativeHands||!context.bodyWorld.valid||!context.headWorld.valid)return false;
    CameraHands::Reference reference{};reference.bytes=sizeof(reference);reference.version=CameraHands::Version;
    if(!reader(&reference)||!reference.ready)return false;
    ReloadPose::Input input{};
    std::memcpy(input.bodyBasis,context.bodyWorld.basis,sizeof(input.bodyBasis));
    std::memcpy(input.neutralHeadRotation,reference.rotation,sizeof(input.neutralHeadRotation));
    std::memcpy(input.headWorld,context.headWorld.position,sizeof(input.headWorld));
    const auto options=OptionsBridge::Current();
    if(options.firstPerson&&options.stabilizeCamera)
        BuildCameraAnchor(context.bodyWorld.basis,context.headWorld.position,input.bodyBasis,input.headWorld);
    // Use the same shared rig anchor as the camera and hands.
    const auto handsModule=GetModuleHandleW(L"BloodMoneyHands.dll");
    using AnchorReader=BOOL(__cdecl*)(VROptions::PlayerView*);
    const auto readAnchor=handsModule?reinterpret_cast<AnchorReader>(GetProcAddress(handsModule,"BloodMoneyHands_GetPlayerView")):nullptr;
    VROptions::PlayerView anchor{};
    const bool sharedAnchor=readAnchor&&readAnchor(&anchor)&&anchor.valid&&
        anchor.referenceTick==reference.tick&&GetTickCount()-anchor.tick<=100;
    const bool sharedFirstPerson=options.firstPerson&&sharedAnchor;
    if(sharedAnchor&&(options.firstPerson||anchor.bodyYaw!=0)){
        std::memcpy(input.bodyBasis,anchor.basis,sizeof(input.bodyBasis));
        std::memcpy(input.headWorld,anchor.position,sizeof(input.headWorld));
    }
    if(reference.translation) {
        if(!sharedFirstPerson){
            TrackingReference::FloorAnchor(context.bodyWorld.position,unitsPerMeter,input.headWorld);
            if(sharedAnchor)input.headWorld[1]-=anchor.eyeDrop;
        }
        float displacement[3]{};
        float origin[3];for(unsigned a=0;a<3;++a)origin[a]=reference.position[a]+(sharedAnchor?anchor.trackingOrigin[a]:0);
        if(!HorizontalHeadDisplacement(input.bodyBasis,reference.rotation,origin,tracking.head.position,unitsPerMeter,displacement))return false;
        for(unsigned axis=0;axis<3;++axis)input.headWorld[axis]+=displacement[axis];
    }
    if(sourceAnchor){
        *sourceAnchor={{input.headWorld[0]/unitsPerMeter,input.headWorld[1]/unitsPerMeter,input.headWorld[2]/unitsPerMeter},Axis(input.bodyBasis,0),Axis(input.bodyBasis,1)};
        float yaw=0,forward[3]{},up[3]{};HandsMath::Transform heading{};
        if(TrackingReference::Heading(tracking.head.rotation,yaw)){
            TrackingReference::Yaw(yaw,heading.rotation);
            if(HandsMath::ControllerAim(input.bodyBasis,reference.rotation,heading,forward,up)){
                sourceAnchor->forward={forward[0],forward[1],forward[2]};sourceAnchor->up={up[0],up[1],up[2]};}}
    }
    std::memcpy(input.currentHeadPosition,tracking.head.position,sizeof(input.currentHeadPosition));
    const int offhand=sceneHeld.ref?int(sceneHeldHand):1-context.weaponHand;
    std::memcpy(input.controllerPosition,tracking.hands[offhand].pose.position,sizeof(input.controllerPosition));
    std::memcpy(input.controllerRotation,tracking.hands[offhand].pose.rotation,sizeof(input.controllerRotation));
    input.unitsPerMeter=unitsPerMeter;input.maxReachMeters=maxHeadReach;
    input.headOffsetUp=headOffsetUp;input.headOffsetForward=headOffsetForward;
    input.magazineAxis=static_cast<unsigned>(magazineAxis);
    if(!ReloadPose::Map(input,pose))return false;
    if(pointing){
        // A magazine's insertion axis (+controller Y by default) is not the
        // hand's pointing ray (-controller Z). Use the same mapping as Hands.
        HandsMath::Transform controller{};float forward[3]{},up[3]{};
        std::memcpy(controller.rotation,input.controllerRotation,sizeof(controller.rotation));
        std::memcpy(controller.position,input.controllerPosition,sizeof(controller.position));
        if(HandsMath::ControllerAim(input.bodyBasis,reference.rotation,controller,forward,up))
            *pointing={forward[0],forward[1],forward[2]};
    }
    return true;
}
ReloadVisual::VisualState Visual(const ReloadLogic::Output& output,const ReloadLogic::Input& input,DWORD now) {
    ReloadVisual::VisualState visual{};visual.tick=now;visual.enabled=enabled.load()&&output.valid&&!output.paused;
    visual.showHints=showHints;
    if(!visual.enabled)return visual;
    visual.pouch.visible=showHints&&(output.reserve>0||output.holdingMagazine);
    visual.pouch.color=output.canTakeAmmo?0xB060D8FF:0x50508090;
    Store(visual.pouch.center,output.pouchCenter,unitsPerMeter);visual.pouch.radius=logicConfig.pouchRadius*unitsPerMeter;
    visual.magazineWell.visible=showHints&&(output.holdingMagazine||output.actionOpen||
        (output.mechanism==ReloadLogic::Mechanism::Magazine&&!output.magInserted));
    Store(visual.magazineWell.center,input.magWell.position,unitsPerMeter);
    visual.magazineWell.radius=logicConfig.wellEnterRadius*unitsPerMeter;
    visual.magazineWell.color=output.state==ReloadLogic::State::InsertingMagazine||output.state==ReloadLogic::State::InsertingRound?0xD030EF80:0xA050B8FF;
    visual.slide.visible=showHints&&(output.canCycle||output.canCloseAction||
        output.state==ReloadLogic::State::HoldingSlide||output.state==ReloadLogic::State::HoldingCylinder);
    Store(visual.slide.center,input.slideGrip.position,unitsPerMeter);visual.slide.radius=logicConfig.slideRadius*unitsPerMeter;
    visual.slide.color=output.slidePulled?0xD030EF80:0xA0FFC040;
    visual.magazine.visible=output.holdingMagazine;
    const Pose& tip=output.magazineTip;
    Store(visual.magazine.center,Add(tip.position,Scale(tip.forward,-magazineLength*.5f)),unitsPerMeter);
    Store(visual.magazine.basis,tip.forward);Store(visual.magazine.basis+3,tip.up);
    Store(visual.magazine.basis+6,Cross(tip.up,tip.forward));
    visual.magazine.halfExtents[0]=magazineLength*.5f*unitsPerMeter;
    visual.magazine.halfExtents[1]=0.012f*unitsPerMeter;
    visual.magazine.halfExtents[2]=0.018f*unitsPerMeter;
    visual.magazine.color=0xFF98A4B0;
    if(output.mechanism!=ReloadLogic::Mechanism::Magazine){
        visual.magazine.halfExtents[1]=visual.magazine.halfExtents[2]=.006f*unitsPerMeter;
        visual.magazine.color=0xFFE7BC56;
        visual.magazine.cartridge=1;
    }
    visual.magazine.loaded=output.heldMagRounds>0;
    if(output.state==ReloadLogic::State::InsertingMagazine||output.state==ReloadLogic::State::InsertingRound){
        const Vec3 d{tip.position.x-input.magWell.position.x,tip.position.y-input.magWell.position.y,tip.position.z-input.magWell.position.z};
        const float along=d.x*input.magWell.forward.x+d.y*input.magWell.forward.y+d.z*input.magWell.forward.z;
        Store(visual.magazine.center,Add(input.magWell.position,Scale(input.magWell.forward,along-magazineLength*.5f)),unitsPerMeter);
        Store(visual.magazine.basis,input.magWell.forward);Store(visual.magazine.basis+3,input.magWell.up);
        Store(visual.magazine.basis+6,Cross(input.magWell.up,input.magWell.forward));
    }
    visual.pouchMagazine=visual.magazine;
    visual.pouchMagazine.visible=output.canTakeAmmo&&showHints;
    Store(visual.pouchMagazine.center,output.pouchCenter,unitsPerMeter);
    Store(visual.pouchMagazine.basis,input.head.up);Store(visual.pouchMagazine.basis+3,input.head.forward);
    Store(visual.pouchMagazine.basis+6,Cross(input.head.forward,input.head.up));
    visual.pouchMagazine.loaded=1;
    return visual;
}
bool SlideTarget(const ReloadLogic::Output& output,const ReloadLogic::Input& input){
    if(output.state==ReloadLogic::State::HoldingSlide)return true;if(!output.canCycle)return false;
    if(logicConfig.reloadSlidePriority&&output.chamberRounds>0)return false;
    const auto s=Add(input.offhand.position,Scale(input.slideGrip.position,-1)),w=Add(input.offhand.position,Scale(input.magWell.position,-1));
    const float sd=s.x*s.x+s.y*s.y+s.z*s.z,wd=w.x*w.x+w.y*w.y+w.z*w.z;
    const bool well=output.magInserted&&wd<logicConfig.wellEnterRadius*logicConfig.wellEnterRadius;
    return (sd<logicConfig.slideRadius*logicConfig.slideRadius&&(!well||sd<wd))||
        (!well&&!output.chamberRounds&&output.magInserted&&output.magRounds>0);
}
ReloadVisual::VisualState NativeHints(const ReloadLogic::Output& output,const ReloadLogic::Input& input,DWORD now){
    ReloadVisual::VisualState visual{};visual.tick=now;
    visual.enabled=enabled.load()&&showHints&&(reloadPrompts||testAmmoLabels)&&output.valid&&!output.paused;
    visual.showHints=visual.enabled;if(!visual.enabled)return visual;
    if(reloadPrompts){auto& label=visual.labels[0];Vec3 at=input.magWell.position;
        const bool slide=SlideTarget(output,input);
        label.prompt=slide?ReloadVisual::Prompt::Rack:output.holdingMagazine?ReloadVisual::Prompt::Insert:
            !output.magInserted?(output.reserve>0?ReloadVisual::Prompt::Take:ReloadVisual::Prompt::NoReserve):ReloadVisual::Prompt::Eject;
        if(label.prompt==ReloadVisual::Prompt::Eject){const auto d=Add(input.offhand.position,Scale(input.magWell.position,-1));
            if(d.x*d.x+d.y*d.y+d.z*d.z>.22f*.22f)label.prompt=ReloadVisual::Prompt::None;}
        if(label.prompt==ReloadVisual::Prompt::Take)at=output.pouchCenter;
        if(slide)at=input.slideGrip.position;
        if(logicConfig.testFloorMagazine&&label.prompt==ReloadVisual::Prompt::Take)label.prompt=ReloadVisual::Prompt::None;
        if(output.autoMagazinePending)label.prompt=ReloadVisual::Prompt::None;
        const auto right=Cross(input.magWell.forward,input.magWell.up);
        at=Add(at,Scale(right,-.22f));at.y+=.06f;Store(label.center,at,unitsPerMeter);
        if(label.prompt==ReloadVisual::Prompt::NoReserve)label.color=0xD0E1C598;
        // A button can insert a held magazine; it does not own an empty hand
        // or replace the instruction to find ammunition at the pocket.
        if(logicConfig.testButtonInsert&&output.holdingMagazine&&!output.magInserted)
            label.prompt=ReloadVisual::Prompt::ButtonInsert;
    }
    if(!ReloadLogic::TrackedInventory(logicConfig)&&logicConfig.supplyConfirmation&&logicConfig.pockets.confirmation&&output.canTakeAmmo&&input.gripDown&&
       PocketZones::Contact(ReloadLogic::StorageFrame(input),ReloadLogic::StoragePoint(input),logicConfig.pockets)>=0){
        auto& label=visual.ammoLabels[0];Store(label.center,input.offhand.position,unitsPerMeter);
        label.center[1]+=.08f*unitsPerMeter;lstrcpyW(label.text,L"A  Take magazine?");visual.labels[0].prompt=ReloadVisual::Prompt::None;
    }
    return visual;
}
void MagazineAmmoLabel(ReloadVisual::AmmoLabel& label,const PhysicalMagazines::Entry& entry,const ReloadGame::Transform& pose){
    std::memcpy(label.center,pose.position,12);float height=.03f*unitsPerMeter;
    for(unsigned a=0;a<3;++a)height+=entry.model.halfExtents[a]*std::fabs(pose.basis[(2-a)*3+1]);
    label.center[1]+=height;label.color=entry.rounds==0?0xE0B0B8C0:entry.replacement?0xE0A5EFD1:0xE0E7C67C;
    std::swprintf(label.text,96,L"%ls %d/%d",entry.replacement?L"NEW":L"REMOVED",entry.rounds,entry.capacity);
}
void AmmoHints(ReloadVisual::VisualState& visual,const ReloadLogic::Output& output,const ReloadLogic::Input& input,int weaponHand=1){
    if(!testAmmoLabels||!showHints||!output.valid||output.paused)return;
    visual.enabled=enabled.load();visual.showHints=true;
    const auto right=Cross(input.magWell.forward,input.magWell.up);
    auto at=Add(input.magWell.position,Scale(right,weaponHand?-.23f:.23f));at.y+=.17f;
    Store(visual.ammoLabels[0].center,at,unitsPerMeter);
    std::swprintf(visual.ammoLabels[0].text,96,L"MAG %d/%d | CHAMBER %d",output.magRounds,output.magCapacity,output.chamberRounds);
    at.y-=.035f;Store(visual.ammoLabels[1].center,at,unitsPerMeter);
    std::swprintf(visual.ammoLabels[1].text,96,L"WEAPON %d | RESERVE %d | TOTAL %d",output.magRounds+output.chamberRounds,output.reserve,output.magRounds+output.chamberRounds+output.reserve);
    struct Candidate {unsigned index;float distance;ReloadGame::Transform pose;};Candidate candidates[PhysicalMagazines::World::Capacity]{};unsigned count=0;
    for(unsigned i=0;i<PhysicalMagazines::World::Capacity;++i){const auto& e=magazines.entries[i];
        ReloadGame::Transform pose{};if(!e.model.ref||!NativeMagazine::Pose(e.model,pose))continue;
        const float dx=pose.position[0]/unitsPerMeter-input.head.position.x,dy=pose.position[1]/unitsPerMeter-input.head.position.y,dz=pose.position[2]/unitsPerMeter-input.head.position.z;
        const float distance=dx*dx+dy*dy+dz*dz;if(!e.held&&distance>std::max(5.f,magazinePickupRadius)*std::max(5.f,magazinePickupRadius))continue;
        candidates[count++]={i,e.held?-1.f:distance,pose};}
    std::sort(candidates,candidates+count,[](const auto& a,const auto& b){return a.distance<b.distance;});
    for(unsigned i=0;i<std::min(count,16u);++i){const auto& c=candidates[i];MagazineAmmoLabel(visual.ammoLabels[i+2],magazines.entries[c.index],c.pose);}
}
float ProfileNumber(int type,const wchar_t* key,float fallback) {
    wchar_t section[40],text[48];swprintf(section,40,L"Weapon_%d",type);
    GetPrivateProfileStringW(section,key,L"",text,48,configurationPath);
    if(!text[0])return fallback;wchar_t* end=nullptr;const float value=std::wcstof(text,&end);
    return end!=text&&!*end&&std::isfinite(value)&&value>=-.5f&&value<=.5f?value:fallback;
}
bool NativeShotOwnsCasings(const ReloadGame::Context& context){
    if(context.weaponType==31)return true; // Sako TRG already ejects a case on firing.
    return nativeShotCasings&&!ReloadProfiles::EjectsCartridgeCase(context.weaponType,context.detachableUpgrade);
}
struct ShotCasingClaims {
    std::uintptr_t player=0,weapon=0;
    std::uint64_t generation=0;
    DWORD tick=0;
    int pending=0;

    bool Matches(const ReloadGame::Context& context)const{
        return player==context.player&&weapon==context.weapon&&generation==context.generation;
    }
    void Claim(const ReloadGame::Context& context,DWORD now){
        if(!Matches(context)||now-tick>350)*this={context.player,context.weapon,context.generation};
        tick=now;
        pending=std::min(pending+1,8);
    }
    int Consume(const ReloadGame::Context& context,DWORD now){
        if(!Matches(context)||now-tick>350){*this={};return 0;}
        const auto count=std::clamp(context.observedShots,0,pending);
        pending=0;
        return count;
    }
};
thread_local ShotCasingClaims shotCasingClaims;
ReloadGame::Transform EjectionPort(const ReloadGame::Context& context,const WeaponParts::Model* parts,const ReloadGame::Transform& rendered){
    auto port=rendered;float canonical[9]{};std::memcpy(canonical,rendered.basis,sizeof(canonical));
    // Frame and handle bone axes differ among SVD/SMGs. Casings always leave
    // the right of the actual muzzle direction, regardless of carrying hand.
    if(context.barrelValid){float f[3]{};WeaponParts::Vector(context.barrelLocal,rendered.basis,f);
        Vec3 forward{f[0],f[1],f[2]},up=Axis(rendered.basis,1);
        up=ReloadGrip::Unit(Add(up,Scale(forward,-ReloadGrip::Dot(up,forward))));
        if(ReloadGrip::Dot(up,up)>.5f){Store(canonical,forward);Store(canonical+3,up);Store(canonical+6,Cross(up,forward));}}
    std::memcpy(port.basis,canonical,sizeof(canonical));
    if(!parts)return port;
    WeaponParts::Bone local{};bool havePort=false;
    if(ReloadProfiles::ForType(context.weaponType,context.detachableUpgrade).mechanism==ReloadLogic::Mechanism::Magazine&&ReloadProfiles::DetachableMagazine(context.weaponType)&&ReadPart(parts->rest+parts->frame*48,local)&&WeaponParts::Finite(local)){
        float feed[3]{};WeaponParts::Vector(parts->feed,rendered.basis,feed);
        for(unsigned a=0;a<3;++a)feed[a]+=rendered.position[a];
        CasingFlight::ReceiverPort(feed,canonical,ejectionOffset,unitsPerMeter,port.position);return port;
    }
    const unsigned portBone=parts->ejection?parts->ejection:parts->loading;
    if(portBone){WeaponParts::Definition definition{};WeaponParts::Bone rest{};
        if(ReadPart(parts->definitions+portBone*64,definition)&&ReadPart(parts->rest+portBone*48,rest)&&WeaponParts::Finite(rest)){
            WeaponParts::Vector(definition.center,rest.basis,local.position);for(unsigned a=0;a<3;++a)local.position[a]+=rest.position[a];
            WeaponParts::Vector(local.position,rendered.basis,port.position);for(unsigned a=0;a<3;++a)port.position[a]+=rendered.position[a]+canonical[6+a]*1.5f;return port;}}
    havePort=NativeInterior::Ejection(*parts,[](std::uintptr_t at,auto& value){return ReadPart(at,value);},local);
    if(havePort){WeaponParts::Vector(local.position,rendered.basis,port.position);for(unsigned a=0;a<3;++a)port.position[a]+=rendered.position[a];}
    return port;
}

void ArbitrateSupport(ReloadLogic::Input& input,bool supportOwns,bool reloadOwns,float rawGrip,bool pouchPreempt=false){
    if(pouchPreempt){supportGripBlocked=false;reloadOwns=true;}
    if(supportOwns&&!reloadOwns)supportGripBlocked=true;
    if(rawGrip<=.45f)supportGripBlocked=false;
    // Keep tracking/shot processing live while Hands owns the foregrip.
    if(supportGripBlocked)input.gripDown=input.gripPressed=input.gripReleased=false;
}
void EjectCasings(const ReloadGame::Context& context,const ReloadGame::Transform& port,int ejectCount,std::uint64_t time){
    const auto right=Axis(port.basis,2);
    const bool useNativePool=ReloadProfiles::SlidePistol(context.weaponType)||nativeLongGunCasings;
    for(int n=0;n<std::min(ejectCount,8);++n){
        const auto flight=CasingFlight::Launch(port.basis,0x9e3779b9u+firedCasings*747796405u+std::uint32_t(time),
            ReloadProfiles::CartridgeFamily(context.weaponType)==1);
        float direction[3]{};Store(direction,flight.velocity,.5f);
        auto exit=port;
        float offset[3]{};Store(offset,right,.018f*unitsPerMeter);
        for(unsigned a=0;a<3;++a)exit.position[a]+=offset[a];
        if(!useNativePool||!NativeMagazine::EjectCasing(context,exit,direction)){
            // Reuse the authored empty-case mesh also used for chamber debris.
            // Its native scene draw receives lighting and depth from Glacier.
            auto& model=spentCasingModels[spentCasings.serial%LooseRounds::World::Capacity];
            if(model.ref)NativeMagazine::Destroy(model);
            NativeMagazine::CreateCartridge(context.weaponType,CartridgeTransform(PoseOf(exit)),model,true,unitsPerMeter);
            spentCasings.SpawnSpent(PoseOf(exit),flight.velocity,context.bodyWorld.position[1]/unitsPerMeter,time,flight.spin,
                flight.spinDelay,context.weaponType);
        }
        ++firedCasings;
    }
}
bool OnFrame(const ReloadGame::Context& context,ReloadLogic::AmmoCommand& command,void*) {
    static ReloadLogic::BeltHeading beltHeading;
    const auto nativeScene=NativeMagazine::SceneId();
    if(nativeMagazines&&enabled.load()&&context.gameplay&&!context.busy)
        NativeMagazine::PrimeCartridgeMeshes(nativeScene,ReloadProfiles::BreakAction(context.weaponType));
    const int casingShots=shotCasingClaims.Consume(context,GetTickCount());
    if(seatingShells.born&&(!enabled.load()||!context.gameplay||context.weaponId!=seatingShells.weapon||
       context.generation!=seatingShells.generation))ClearSeatingShells();
    // Returning to the inventory, dropping a gun or disabling this feature
    // restores only our round changes, on the same verified native thread.
    if(!enabled.load()||!nativeWeaponParts||!context.supported||context.weapon!=cylinderRounds.owner.weapon||
       context.weaponRef!=cylinderRounds.owner.ref||context.weaponGeometry!=cylinderRounds.owner.ground||
       nativeScene!=cylinderRounds.owner.scene)cylinderRounds.Reset(CylinderOwnerLive,CylinderHide);
    DWORD now=GetTickCount();
    const ULONGLONG time=GetTickCount64();
    ElevatorTransport::Carrier carrier{};const auto elevatorExecutable=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::uintptr_t refPool=0;const bool refsReady=ReadPart(GameAddress::At(elevatorExecutable,0x4BA0C0),refPool)&&refPool;
    const auto resolveCarrier=[&](unsigned ref,ElevatorTransport::Carrier& out){
        if(!refsReady)return false;
        return ElevatorTransport::FromRef(ref,[](auto at,auto& v){return ReadPart(at,v);},[&](unsigned value){
            using Resolve=std::uintptr_t(__cdecl*)(unsigned);return reinterpret_cast<Resolve>(GameAddress::At(elevatorExecutable,0xE5BE0))(value);},out);};
    unsigned carrierRef=0;
    if(context.player&&context.gameplay&&ReadPart(context.player+0x1374,carrierRef))resolveCarrier(carrierRef,carrier);
    const auto previousCarrier=ElevatorTransport::current;
    static std::uintptr_t carrierScene=0,carrierPlayer=0;
    if(carrierScene!=nativeScene||carrierPlayer!=context.player){ElevatorTransport::current.Reset();
        carrierScene=nativeScene;carrierPlayer=context.player;}
    ElevatorTransport::current.Update(carrier,double(time)*.001,unitsPerMeter);magazines.carrier=ElevatorTransport::current;
    if(!previousCarrier.Same(ElevatorTransport::current)){sceneMotion.Reset();sceneRotation.Reset();}
    cartridges.Reset(context.player,nativeScene);cartridges.carrier=ElevatorTransport::current;
    looseRounds.carrier=spentCasings.carrier=ElevatorTransport::current;
    // All visual ammunition shares a bounded REF cache, including carriers
    // the hero has already left. No per-round scene scan or render-thread read.
    struct CarrierSample {unsigned ref=0;bool valid=false;ElevatorTransport::Carrier value{};} samples[16];
    unsigned carrierSamples=0;
    const auto cachedCarrier=[&](unsigned ref,ElevatorTransport::Carrier& out){
        for(unsigned i=0;i<carrierSamples;++i)if(samples[i].ref==ref){out=samples[i].value;return samples[i].valid;}
        if(carrierSamples==16)return false;auto& entry=samples[carrierSamples++];entry.ref=ref;
        entry.valid=resolveCarrier(ref,entry.value);out=entry.value;return entry.valid;};
    if(context.gameplay){looseRounds.UpdateCarriers(time,cachedCarrier);spentCasings.UpdateCarriers(time,cachedCarrier);cartridges.UpdateCarriers(time,cachedCarrier);}
    UpdateDebrisModels(looseRounds,looseRoundModels,time);
    UpdateDebrisModels(spentCasings,spentCasingModels,time);
    magazines.Refresh();
    if(sceneHeld.ref&&!NativeMagazine::CurrentPickup(sceneHeld)){
        sceneHeld={};sceneHeldRounds=0;scenePickupOrigin={};sceneRelease={};
        NativeWeaponRender::PublishScenePickup(0,0);
    }
    if(sceneHeld.ref)NativeMagazine::Suspend(sceneHeld);
    if(sceneHeld.ref&&(context.player!=magazinePlayer||sceneHeld.scene!=nativeScene))DropSceneHeld();
    if(nativeMagazines)magazines.Advance(GetTickCount64(),unitsPerMeter);
    if(nativeMagazines&&(!enabled.load()||!context.supported||context.weaponId!=profileWeapon||context.generation!=profileGeneration||context.detachableUpgrade!=profileDetachableUpgrade))
        magazines.LeaveWeapon();
    if(!enabled.load()||(context.gameplay&&(!context.supported||context.weaponId!=profileWeapon||context.generation!=profileGeneration)))
        cartridges.LeaveWeapon(time);
    if(nativeMagazines&&(magazineScene!=nativeScene||magazinePlayer!=context.player)){
        magazines.LeaveWeapon();magazines.ClearInstalled();for(auto& e:magazinePresence)e={};
        for(auto& model:looseRoundModels)if(model.ref)NativeMagazine::Destroy(model);
        for(auto& model:spentCasingModels)if(model.ref)NativeMagazine::Destroy(model);
        NativeWeaponRender::PublishCartridges({});
        for(auto& pair:cartridgeModels)for(auto& model:pair)if(model.ref)NativeMagazine::Destroy(model);
        looseRounds.Clear();spentCasings.Clear();roundVisibility={};pendingRound={};pendingTube={};
        ClearSeatingShells();
        magazineScene=nativeScene;magazinePlayer=context.player;
    }
    const auto activeProfile=ReloadProfiles::ForType(context.weaponType,context.detachableUpgrade);
    const bool magazineMechanism=activeProfile.mechanism==ReloadLogic::Mechanism::Magazine;
    const bool physicalMagazine=magazineMechanism&&ReloadProfiles::PhysicalMagazine(context.weaponType,nativeAutomaticMagazines);
    const bool profileChanged=context.supported&&(context.weaponId!=profileWeapon||
        context.generation!=profileGeneration||context.detachableUpgrade!=profileDetachableUpgrade);
    // Use one inspection of the current native assembly for readiness, grip
    // dimensions and animation. Refresh on every tick so upgrades stay live.
    WeaponParts::Model parts{};
    NativeMagazine::Model magazineShape{};
    bool installedAvailable=false;
    const bool installedParts=nativeWeaponParts&&magazineMechanism&&(physicalMagazine||profileChanged)&&
        NativeMagazine::InspectInstalled(context,parts,magazineShape,installedAvailable);
    if(profileChanged) {
        beltHeading={};
        if(nativeMagazines)magazines.LeaveWeapon();
        if(!profileWeapon){baseLogicConfig=logicConfig;baseWellOffset=wellOffset;baseSlideOffset=slideOffset;}
        const auto& profile=activeProfile;
        ejectionOffset[0]=ProfileNumber(context.weaponType,L"EjectionPortRightMeters",.025f);
        ejectionOffset[1]=ProfileNumber(context.weaponType,L"EjectionPortUpMeters",.035f);
        ejectionOffset[2]=ProfileNumber(context.weaponType,L"EjectionPortForwardMeters",context.weaponType==24?.18f:.02f);
        wchar_t section[40];swprintf(section,40,L"Weapon_%d",context.weaponType);
        useNativeAnchors=profile.nativeAnchors&&GetPrivateProfileIntW(section,L"UseNativeAnchors",1,configurationPath)!=0;
        logicConfig=baseLogicConfig;
        const bool slidePistol=ReloadProfiles::SlidePistol(context.weaponType);
        const bool sideAction=ReloadProfiles::SideAction(context.weaponType);
        logicConfig.holdMechanismMode=baseLogicConfig.holdMechanismMode&&!slidePistol&&!sideAction&&
            !ReloadProfiles::OneHandChargingHandle(context.weaponType)&&profile.mechanism!=ReloadLogic::Mechanism::Revolver;
        logicConfig.chargingHandle=ReloadProfiles::ChargingHandle(context.weaponType);
        logicConfig.rearChargingHandle=context.weaponType==6;
        logicConfig.wideSideHandle=ReloadProfiles::WideSideHandle(context.weaponType);
        logicConfig.topSlide=ReloadProfiles::TopSlide(context.weaponType);
        logicConfig.trackedSlideGrip=slidePistol||sideAction||logicConfig.chargingHandle;
        logicConfig.tubeLoading=ReloadProfiles::TubeLoading(context.weaponType,context.detachableUpgrade);
        logicConfig.rackLoadedInternal=ReloadProfiles::FixedMagazinePistol(context.weaponType)||context.weaponType==23;
        logicConfig.reloadSlidePriority=baseLogicConfig.reloadSlidePriority&&
            (ReloadProfiles::ForegripChargingHandle(context.weaponType)||ReloadProfiles::SniperMagazine(context.weaponType));
        wellOffset=baseWellOffset;slideOffset=baseSlideOffset;magazineLength=profile.magazineLength;
        logicConfig.physicalMagazines=nativeMagazines&&(profile.mechanism!=ReloadLogic::Mechanism::Magazine||ReloadProfiles::PhysicalMagazine(context.weaponType,nativeAutomaticMagazines));
        if(logicConfig.physicalMagazines){logicConfig.magazineTipOffset.y=.045f;logicConfig.magazineTipOffset.z=magazineLength*.7f;}
        if(profile.mechanism!=ReloadLogic::Mechanism::Magazine){
            logicConfig.magazineTipOffset={0,0,.035f};logicConfig.wellEnterRadius=.13f;logicConfig.wellExitRadius=.20f;
            logicConfig.insertionSnapRadius=.12f;logicConfig.guidedInsertionAngleDegrees=150;logicConfig.guidedMagazineInsertion=true;
        }
        if(installedParts)logicConfig.magazineTipOffset=MagazineTipOffset(magazineShape,context.weaponHand==0);
        if(!ReloadProfiles::MagazinePistol(context.weaponType)) {
            wellOffset={profile.wellRight,profile.wellUp,profile.wellForward};slideOffset={profile.handleRight,profile.handleUp,profile.handleForward};
            const float contactRadius=logicConfig.chargingHandle?.115f:sideAction?.085f:.10f;
            logicConfig.slideRadius=ProfileNumber(context.weaponType,L"SlideRadiusMeters",contactRadius);
            logicConfig.slidePullDistance=profile.pull;logicConfig.insertionDistance=profile.insert;if(profile.mechanism==ReloadLogic::Mechanism::Magazine&&!nativeWeaponParts)logicConfig.magazineTipOffset.z=magazineLength*.66f;
        }
        wellOffset={ProfileNumber(context.weaponType,L"WellRightMeters",wellOffset.x),ProfileNumber(context.weaponType,L"WellUpMeters",wellOffset.y),ProfileNumber(context.weaponType,L"WellForwardMeters",wellOffset.z)};
        slideOffset={ProfileNumber(context.weaponType,L"SlideRightMeters",slideOffset.x),ProfileNumber(context.weaponType,L"SlideUpMeters",slideOffset.y),ProfileNumber(context.weaponType,L"SlideForwardMeters",slideOffset.z)};
        const float pull=ProfileNumber(context.weaponType,L"SlidePullMeters",logicConfig.slidePullDistance);
        const float insert=ProfileNumber(context.weaponType,L"InsertionTravelMeters",logicConfig.insertionDistance);
        if(pull>=.01f&&pull<=.2f)logicConfig.slidePullDistance=pull;
        if(insert>=.01f&&insert<=.2f)logicConfig.insertionDistance=insert;
        if(!context.weaponHand)logicConfig.pouchOffset.x=-logicConfig.pouchOffset.x;
        engine=ReloadLogic::Engine(logicConfig);profileWeapon=context.weaponId;profileGeneration=context.generation;profileDetachableUpgrade=context.detachableUpgrade;
        // A fixed receiver such as the C96 has no slide animation to sample.
        // Its gesture must never inherit the preceding weapon's pull axis.
        reloadCurve={};curveWeapon=curveGeneration=0;curveClip=curveAttempts=0;curveHeader=curveModel=0;curveAttempt=0;
        for(auto& prop:falling)prop={};pendingFalling={};pendingFallingCommand=0;
        pendingRound={};magazineDock={};
        ClearQueue(); // Commands queued for the previous weapon cannot cross identities.
        neutralRequired=true;gripDown=false;lastGripReady=0;supportGripBlocked=false;ammoStoreButton={};
    }
    const auto callbackAge=lastCallbackTime?time-lastCallbackTime:0;
    const bool callbackGap=callbackAge>150;
    const bool sameReload=session.native.weaponId==context.weaponId&&session.native.generation==context.generation;
    const bool handlePoseGap=logicConfig.chargingHandle||logicConfig.wideSideHandle||logicConfig.topSlide;
    const bool continuingSlide=sameReload&&logicConfig.trackedSlideGrip&&(session.logic.slidePulled||handlePoseGap)&&
        session.logic.state==ReloadLogic::State::HoldingSlide;
    const bool activeSlide=continuingSlide&&context.gameplay&&(!handlePoseGap||(!callbackGap&&!context.busy));
    lastCallbackTime=time;
    if(callbackGap){ClearQueue();if(!activeSlide){neutralRequired=true;gripDown=false;lastGripReady=0;}ammoStoreButton={};}
    ReloadLogic::Snapshot snapshot{};
    snapshot.generation=context.generation;snapshot.weaponId=context.weaponId;
    snapshot.valid=context.player&&context.weapon;snapshot.supported=context.supported;
    snapshot.gameplay=context.gameplay&&!context.busy&&enabled.load()&&(!callbackGap||context.dualMagazineEject);
    snapshot.nativeCount=context.count;snapshot.reserve=context.reserve;snapshot.capacity=context.capacity;snapshot.chambered=context.chamber;
    snapshot.mechanism=activeProfile.mechanism;
    snapshot.manualCycle=context.operation==1;
    snapshot.shellLoading=ReloadProfiles::ShellLoading(context.weaponType,context.detachableUpgrade);
    const bool sameWeapon=session.native.player==context.player&&session.native.weapon==context.weapon&&
        session.native.weaponRef==context.weaponRef&&session.native.weaponGeometry==context.weaponGeometry&&
        session.native.generation==context.generation;
    const bool knownPair=sameWeapon&&session.pairedClipMask;
    if(nativeMagazines){nativeReady=!magazineMechanism||
            (physicalMagazine&&(nativeWeaponParts?installedAvailable:NativeMagazine::Available(context,NativeMagazine::MeshSource::InstalledWeapon)));
        snapshot.supported=snapshot.supported&&(nativeReady||knownPair);
        if(!nativeReady&&knownPair)snapshot.gameplay=false;
        snapshot.magazinePresent=activeProfile.mechanism!=ReloadLogic::Mechanism::Magazine||MagazinePresent(context);}
    ReloadLogic::Input input{};input.frameId=++frameSerial;input.timeMs=time;
    input.debugMode=debugMode.load();
    Hands::TrackingFrame tracking{};
    InteractionBridge::State handOwnership{};
    const auto handsModule=GetModuleHandleW(L"BloodMoneyHands.dll");
    const auto readHands=handsModule?reinterpret_cast<InteractionBridge::ReadState>(GetProcAddress(handsModule,"BloodMoneyHands_GetInteractionState")):nullptr;
    const int offhand=sceneHeld.ref?int(sceneHeldHand):1-context.weaponHand;
    const unsigned offhandMask=1u<<offhand;
    const bool handsFresh=readHands&&readHands(&handOwnership)&&handOwnership.enabled&&handOwnership.player==context.player&&now-handOwnership.tick<=100;
    SceneAmmoBridge::Frame sceneAmmo{};
    const auto readScene=handsModule?reinterpret_cast<SceneAmmoBridge::Read>(GetProcAddress(handsModule,"BloodMoneyHands_GetSceneAmmo")):nullptr;
    const bool sceneFresh=readScene&&readScene(&sceneAmmo)&&sceneAmmo.version==SceneAmmoBridge::Version&&sceneAmmo.bytes==sizeof(sceneAmmo)&&
        sceneAmmo.player==context.player&&now-sceneAmmo.tick<=100&&sceneAmmo.count<=SceneAmmoBridge::Capacity;
    // Preserve native reload for models whose detachable magazine cannot be
    // inspected/cloned. Never claim invisible or unsupported ammunition.
    static ReloadButton::Gesture nativeReloadButton;
    const bool inputFresh=ReadInput(tracking,unsigned(offhand));
    input.allowSlidePoseGap=activeSlide;
    const unsigned reloadHand=unsigned(context.weaponHand);
    const unsigned reloadMask=ReloadButton::Mask(reloadHand);
    const bool rawReceiver=handsFresh&&now-handOwnership.rawTick<=100&&(handOwnership.rawValidMask&(1u<<reloadHand));
    Hands::TrackingFrame receiverTracking{};
    const bool nativeButtonFresh=rawReceiver||ReadInput(receiverTracking,reloadHand);
    const auto reloadButtons=rawReceiver?handOwnership.buttons[reloadHand]:receiverTracking.hands[reloadHand].buttons;
    const bool nativeButton=nativeButtonFresh&&(reloadButtons&reloadMask);
    const bool storeOwnsButton=(sceneHeld.ref&&sceneHeldHand==reloadHand)||(session.logic.holdingMagazine&&unsigned(offhand)==reloadHand);
    const bool stowOwnsButton=handsFresh&&logicConfig.pockets.enabled&&logicConfig.pockets.confirmation&&
        (handOwnership.candidateMask&(1u<<reloadHand));
    const bool detachable=magazineMechanism&&!snapshot.shellLoading&&ReloadProfiles::DetachableMagazine(context.weaponType);
    const bool shieldReceiver=detachable&&context.holdingShield;
    input.prioritySupply=ReloadLogic::PriorityBeltSupply(snapshot,sameWeapon?&session.logic:nullptr,logicConfig,detachable);
    const bool buttonBlocked=!context.gameplay||storeOwnsButton||(!shieldReceiver&&(stowOwnsButton||
        PouchDrawRequested(sceneAmmo,sceneFresh,reloadHand,logicConfig.pockets,reloadButtons)));
    // The shield hand cannot operate the slide. Give the gun hand the same
    // immediate receiver release even if the button is held past tap time.
    const bool mechanismButton=logicConfig.holdMechanismMode&&!snapshot.shellLoading&&!shieldReceiver;
    const auto reloadButton=nativeReloadButton.Tick(context.weaponId,context.generation,mechanismButton,
        nativeButtonFresh,nativeButton,buttonBlocked,now);
    input.mechanismMode=reloadButton.mechanism;
    const bool nativePressed=reloadButton.eject;
    if(!context.dualMagazineEject&&nativeLongGunReload&&!sceneHeld.ref&&context.supported&&activeProfile.mechanism==ReloadLogic::Mechanism::Magazine&&!ReloadProfiles::MagazinePistol(context.weaponType)&&
       !(nativeMagazines&&nativeAutomaticMagazines&&ReloadProfiles::DetachableMagazine(context.weaponType)&&(nativeReady||knownPair))&&
       ReloadProfiles::ForType(context.weaponType,context.detachableUpgrade).mechanism!=ReloadLogic::Mechanism::Revolver){
        ammoStoreButton={};
        if(nativePressed&&nativeLongGunReload)ReloadGame::RequestNativeReload(context);
        magazines.LeaveWeapon();command={};
        Session idle{};idle.native=context;idle.tick=now;
        WorldRoundVisual(idle.visual,context,sceneAmmo,sceneFresh,time);
        UpdateCartridgeModels(context,time);
        SharedPouchVisual(idle.visual,sceneAmmo,sceneFresh,idle.logic,unsigned(offhand),handsFresh?handOwnership.candidateMask:0u,false);
        ContextCards(idle,sceneAmmo,sceneFresh,idle.logic,unsigned(offhand),handsFresh?handOwnership.candidateMask:0u);
        AcquireSRWLockExclusive(&stateLock);session=idle;ReleaseSRWLockExclusive(&stateLock);
        return false;
    }
    const bool itemOwnsOffhand=context.dualMagazineEject||
        (handsFresh&&((handOwnership.ownedMask&~handOwnership.supportMask)&offhandMask));
    const bool trackedInventory=ReloadLogic::TrackedInventory(logicConfig);
    const bool carryingMagazine=session.logic.holdingMagazine&&session.native.weaponId==context.weaponId&&
        session.native.generation==context.generation;
    using ReadPhysicalTracking=BOOL(__cdecl*)(std::uintptr_t,unsigned,unsigned,Hands::TrackingFrame*);
    const bool physicalGesture=carryingMagazine||logicConfig.trackedSlideGrip;
    const auto readPhysicalTracking=(trackedInventory||physicalGesture)&&!inputFresh&&handsModule?
        reinterpret_cast<ReadPhysicalTracking>(GetProcAddress(handsModule,"BloodMoneyHands_GetPhysicalTracking")):nullptr;
    const bool trackingSample=inputFresh||(readPhysicalTracking&&readPhysicalTracking(context.player,unsigned(offhand),sizeof(tracking),&tracking));
    float supplyYaw=0;
    if(trackedInventory&&trackingSample&&TrackingReference::Heading(tracking.head.rotation,supplyYaw)){
        const auto& hand=tracking.hands[offhand].pose.position;
        const auto& head=tracking.head.position;
        if(tracking.head.positionValid&&tracking.hands[offhand].pose.positionValid)
            beltHeading.Observe(supplyYaw,{head[0],head[1],head[2]},{hand[0],hand[1],hand[2]},input,logicConfig,time);
    }else if(!trackingSample){
        beltHeading={};
    }
    const auto inventoryZone=ReloadLogic::InventorySupplyZone(input,logicConfig);
    const bool inventoryPose=trackingSample&&inventoryZone!=ReloadLogic::SupplyZone::None;
    const bool solvedHandReady=VisibleHandInput(input,sceneAmmo,sceneFresh,unsigned(offhand));
    Pose physical{},physicalAnchor{};Vec3 pickupAim{};
    const bool mapped=(inputFresh||inventoryPose||(physicalGesture&&trackingSample))&&
        PhysicalPose(tracking,context,physical,&physicalAnchor,&pickupAim);
    PhysicalHandBridge::State physicalHands{};float handPosition[3]{};
    const auto readPhysical=handsModule?reinterpret_cast<PhysicalHandBridge::Read>(GetProcAddress(handsModule,"BloodMoneyHands_GetPhysicalHands")):nullptr;
    const bool canonicalHand=readPhysical&&readPhysical(&physicalHands)&&PhysicalHandBridge::Position(physicalHands,static_cast<std::uint32_t>(context.player),offhand,GetTickCount(),handPosition);
    const bool sharedPouch=logicConfig.pockets.enabled&&logicConfig.pockets.sharedPouch;
    const bool visibleHandReady=solvedHandReady||(!sceneFresh&&!logicConfig.pockets.enabled);
    if(canonicalHand&&(!sharedPouch||!solvedHandReady))physical.position={handPosition[0],handPosition[1],handPosition[2]};
    const bool physicalReady=mapped||canonicalHand;
    // A snap turn can invalidate the render palm for a frame. The tracked
    // inventory can still use the fresh physical pose for the same hand.
    const bool fresh=!itemOwnsOffhand&&context.weaponWorld.valid&&physicalReady&&
        (visibleHandReady||inventoryPose||(physicalGesture&&physicalReady));
    now=GetTickCount();
    // TouchInput consumes filtered keyboard bindings. Reload needs physical
    // right grab / left X as well, even when those bindings are suppressed.
    if(handsFresh&&now-handOwnership.rawTick<=100)for(unsigned h=0;h<2;++h)if(handOwnership.rawValidMask&(1u<<h)){
        tracking.hands[h].grip=handOwnership.grip[h];tracking.hands[h].buttons=handOwnership.buttons[h];}
    const bool rawInsertValid=!itemOwnsOffhand&&(inputFresh||(handsFresh&&now-handOwnership.rawTick<=100&&(handOwnership.rawValidMask&offhandMask)));
    input.testButtonsValid=rawInsertValid;
    input.allowMagazinePoseGap=carryingMagazine&&session.logic.magazineLatched&&context.gameplay&&!context.busy&&!callbackGap&&
        !itemOwnsOffhand&&rawInsertValid&&tracking.hands[offhand].grip>.45f;
    if(handsFresh&&now-handOwnership.rawTick<=100&&(handOwnership.rawValidMask&2u))
        input.supplyConfirm=(handOwnership.buttons[1]&1u)!=0;
    if(rawInsertValid){const bool down=(tracking.hands[offhand].buttons&(offhand?1u:0x100u))!=0;
        if(!down)testInsertArmed=true;
        input.testInsertPressed=testInsertArmed&&down&&!testInsertDown;testInsertDown=down;
    }else {testInsertArmed=false;testInsertDown=false;}
    input.trackingValid=fresh;
    input.poseAgeMs=fresh?now-(canonicalHand?physicalHands.tick:tracking.hands[offhand].pose.tick):1000;
    if(!enabled.load()||context.generation!=acquiredGeneration||context.weaponId!=acquiredWeapon){acquiredGeneration=acquiredWeapon=0;}
    // Newly picked up loaded guns may ask the native engine to chamber their
    // first round. Do not seize that weapon and block its initialization.
    // After an explicit physical eject we retain ownership of an empty chamber.
    const bool initialChamber=snapshot.mechanism==ReloadLogic::Mechanism::Magazine&&!snapshot.manualCycle&&
        !logicConfig.chargingHandle&&context.count>0&&!context.chamber&&
        (acquiredGeneration!=context.generation||acquiredWeapon!=context.weaponId);
    struct ReceiverRelease {std::uint64_t weapon=0,generation=0;DWORD tick=0;};
    static ReceiverRelease receiverRelease;
    if(!context.gameplay||!detachable||receiverRelease.weapon!=context.weaponId||
       receiverRelease.generation!=context.generation||now-receiverRelease.tick>350)receiverRelease={};
    // The dual-hand request has already consumed the raw receiver button
    // and validated its held weapon. Pouch and stow gestures only arbitrate
    // the local button path; a second arbitration can swallow the right A.
    if(detachable&&context.gameplay&&(nativePressed||context.dualMagazineEject))
        receiverRelease={context.weaponId,context.generation,now};
    const bool receiverEject=receiverRelease.weapon&&physicalMagazine;
    if(enabled.load()&&snapshot.supported&&snapshot.gameplay&&
       (context.dualMagazineEject||receiverEject||((fresh||input.debugMode)&&!initialChamber))){
        acquiredGeneration=context.generation;acquiredWeapon=context.weaponId;
    }
    snapshot.supported=snapshot.supported&&acquiredWeapon==context.weaponId&&acquiredGeneration==context.generation;
    input.head=PoseOf(context.headWorld);
    if(context.bodyWorld.valid){input.head.forward=Axis(context.bodyWorld.basis,0);input.head.up=Axis(context.bodyWorld.basis,1);}
    if(mapped)input.head=physicalAnchor;
    // Gestures follow the physical controller. A valid animation wrist matrix
    // alone cannot prove that the hands solver applied a fresh tracking pose.
    if(!solvedHandReady){input.offhand=physical;
        input.storageHand=physical.position;input.storageHandValid=mapped||canonicalHand;}
    input.trackedOffhandValid=mapped||canonicalHand;
    input.trackedOffhand=canonicalHand?Vec3{handPosition[0],handPosition[1],handPosition[2]}:physical.position;
    float triggerPosition[3]{};
    input.triggerGripValid=context.supported&&PhysicalHandBridge::Position(physicalHands,static_cast<std::uint32_t>(context.player),context.weaponHand,now,triggerPosition);
    if(input.triggerGripValid)input.triggerGrip={triggerPosition[0],triggerPosition[1],triggerPosition[2]};
    if(sceneFresh&&sceneAmmo.wrist[offhand].valid){const auto& w=sceneAmmo.wrist[offhand];
        HandsMath::Transform wrist{};std::memcpy(wrist.rotation,w.basis,36);std::memcpy(wrist.position,w.position,12);
        if(HandsMath::Detail::ValidTransform(wrist,false)){
            input.magazineHand=ReloadGrip::Palm(w.basis,w.position,unsigned(offhand));
            input.magazineHandValid=true;
        }
    }
    if(sceneFresh&&sceneAmmo.head.valid&&(!trackedInventory||!mapped)){const auto& head=sceneAmmo.head;
        input.head.position={head.position[0],head.position[1],head.position[2]};input.head.forward=Axis(head.basis,0);input.head.up=Axis(head.basis,1);}
    if(sceneFresh&&sceneAmmo.pocketFrame.valid){const auto& frame=sceneAmmo.pocketFrame;
        input.pocketFrame.position={frame.position[0],frame.position[1],frame.position[2]};
        input.pocketFrame.forward=Axis(frame.basis,0);input.pocketFrame.up={0,1,0};input.pocketFrameValid=true;}
    // Storage follows head translation and yaw, never HMD pitch/roll.
    input.head.forward.y=0;const float headHorizontal=std::hypot(input.head.forward.x,input.head.forward.z);
    input.head.forward=headHorizontal>.001f?Scale(input.head.forward,1/headHorizontal):Vec3{0,0,1};input.head.up={0,1,0};
    ReloadGame::Transform visibleRoot=context.weaponWorld;const bool visibleRootReady=RenderedModel(context,handsModule,visibleRoot);
    UpdateSeatingShells(context,visibleRoot,time);
    Pose gun=PoseOf(visibleRoot);
    const auto& grip=handOwnership.weapon[context.weaponHand];
    if(handsFresh&&grip.ref==context.weaponRef&&grip.ref&&now-grip.tick<=100)
        gun={{grip.position[0],grip.position[1],grip.position[2]},
            {grip.forward[0],grip.forward[1],grip.forward[2]},{grip.up[0],grip.up[1],grip.up[2]}};
    auto anchorNear=[](Vec3 a,Vec3 b,float radius){return std::hypot(std::hypot(a.x-b.x,a.y-b.y),a.z-b.z)<=radius;};
    if(context.barrelValid&&(visibleRootReady||!handsFresh||!grip.ref)){float forward[3]{};WeaponParts::Vector(context.barrelLocal,visibleRoot.basis,forward);
        gun.forward={forward[0],forward[1],forward[2]};}
    input.magWell.position=Local(wellOffset,gun);input.magWell.forward=gun.up;input.magWell.up=gun.forward;
    const bool pistolMagazine=ReloadProfiles::MagazinePistol(context.weaponType);
    if(pistolMagazine){
        input.magWell.forward=ReloadGrip::PistolFeed(gun.up,gun.forward);
        input.magWell.up=ReloadGrip::Unit(Add(gun.forward,Scale(input.magWell.forward,-ReloadGrip::Dot(gun.forward,input.magWell.forward))));
    }
    if(snapshot.mechanism==ReloadLogic::Mechanism::Revolver||context.weaponType==23||context.weaponType==22){
        input.magWell.forward=gun.forward;input.magWell.up=gun.up;
    }
    if(useNativeAnchors&&context.clipWorld.valid&&anchorNear(PoseOf(context.clipWorld).position,input.magWell.position,.12f))
        input.magWell.position=PoseOf(context.clipWorld).position;
    input.slideGrip.position=Local(slideOffset,gun);input.slideGrip.forward=Scale(gun.forward,-1);input.slideGrip.up=gun.up;
    if(snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&session.native.weaponId==context.weaponId&&
        session.native.generation==context.generation&&session.logic.actionOpen)
        input.slideGrip.forward=Cross(gun.up,gun.forward);
    if(useNativeAnchors&&context.slideWorld.valid&&anchorNear(PoseOf(context.slideWorld).position,input.slideGrip.position,.12f))
        input.slideGrip.position=PoseOf(context.slideWorld).position;
    ReloadGame::Transform rendered=visibleRoot;
    const auto partRead=[](std::uintptr_t at,auto& value){return ReadPart(at,value);};
    const auto executable=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const bool actualParts=nativeWeaponParts&&(magazineMechanism?
        (physicalMagazine&&installedParts):
        WeaponParts::InspectMechanism(executable,context.weaponGeometry,partRead,parts));
    snapshot.pairedMagazine=pairedMagazines&&logicConfig.physicalMagazines&&magazineMechanism&&(actualParts?parts.pairedMagazine:knownPair)&&
        (context.weaponType==5||context.weaponType==6);
    if(knownPair&&!actualParts)snapshot.gameplay=false;
    const bool installedKnown=magazines.RestoreInstalled(context,snapshot);
    if(!installedKnown&&snapshot.pairedMagazine&&snapshot.magazinePresent)snapshot.installedPaired=true;
    // A transient model/upgrade inspection gap cannot silently turn a funded
    // second bank into an ordinary clip. Keep its journal until this exact
    // assembly is verified again; no ammo transaction uses an unknown mesh.
    if(installedKnown&&snapshot.installedPaired&&!snapshot.pairedMagazine){
        snapshot.supported=false;magazines.LeaveWeapon(); // A rejected pose must not strand a held model in midair.
    }
    if(actualParts&&snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&parts.cylinder){
        // The cylinder lives under the swing arm; Schofield instead hinges
        // the entire barrel. Animate that shared root and all descendants.
        unsigned hinge=parts.cylinder;
        for(unsigned depth=0;depth<parts.count;++depth){WeaponParts::Definition d{};
            if(!ReadPart(parts.definitions+hinge*64,d)||d.parent==parts.frame||!d.parent||d.parent>=parts.count)break;hinge=d.parent;}
        parts.slide=hinge;parts.longSlide=0;
    }
    if(actualParts&&ReloadProfiles::BreakAction(context.weaponType)){
        // Retail Air_Rifle: barrel2 owns the break3 latch and clip4.
        // Decode the moving barrel subtree, not the small latch alone.
        for(unsigned i=1;i<parts.count;++i){WeaponParts::Definition d{};
            if(ReadPart(parts.definitions+i*64,d)&&!std::strcmp(d.name,"w_bone_barrel")){parts.slide=i;parts.longSlide=0;break;}}
    }
    const bool renderedParts=actualParts&&visibleRootReady;
    std::uintptr_t animationHeader=0;
    if(actualParts&&(parts.slide||parts.longSlide||parts.clip))
        ReadPart(context.weapon+0xFC,animationHeader);
    const bool newAnimation=curveWeapon!=context.weaponId||curveGeneration!=context.generation||
        curveClip!=parts.clip||curveModel!=parts.model||curveHeader!=animationHeader;
    if(actualParts&&newAnimation){
        curveWeapon=context.weaponId;curveGeneration=context.generation;curveClip=parts.clip;
        curveModel=parts.model;curveHeader=animationHeader;curveAttempts=0;reloadCurve={};
    }
    // Allow a retry while the native asset is coming in. An unchanged
    // unsupported animation then keeps its linear fallback without decoding
    // or writing to the log every second.
    if(animationHeader&&(!curveAttempts||(!reloadCurve.frames&&curveAttempts==1&&now-curveAttempt>=1000))){
        curveAttempt=now;
        ++curveAttempts;
        const bool sampled=NativeReloadAnimation::BuildNative(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),context.weapon,parts,
            [](std::uintptr_t at,auto& value){return ReadPart(at,value);},reloadCurve);
        char message[256];std::snprintf(message,sizeof(message),"Native Reload animation: decoded=%d frames=%u slideOpen=%u longSlideOpen=%u clip=%u mask=%08x parts=%u/%u feed=(%.3f,%.3f,%.3f)",
            int(sampled),reloadCurve.frames,reloadCurve.open[0],reloadCurve.open[1],parts.clip,parts.clipMask,parts.slide,parts.longSlide,
            reloadCurve.magazineFeed.x,reloadCurve.magazineFeed.y,reloadCurve.magazineFeed.z);Log(message);
    }
    Pose seatedTip=input.magWell;
    unsigned cylinderSlots[30]{};
    if(renderedParts&&magazineMechanism){
        const float handWorld[]{input.offhand.position.x*unitsPerMeter,input.offhand.position.y*unitsPerMeter,input.offhand.position.z*unitsPerMeter};
        float nearest[3]{};for(unsigned q=0;q<3;++q){float local=0;
            for(unsigned a=0;a<3;++a)local+=(handWorld[a]-rendered.position[a])*rendered.basis[(2-q)*3+a];
            nearest[q]=std::clamp(local,parts.center[q]-parts.size[q],parts.center[q]+parts.size[q]);}
        float contact[3]{};WeaponParts::Vector(nearest,rendered.basis,contact);for(unsigned a=0;a<3;++a)contact[a]=(contact[a]+rendered.position[a])/unitsPerMeter;
        input.magazineContact={contact[0],contact[1],contact[2]};input.magazineContactValid=true;
        float feed[3]{};WeaponParts::Vector(parts.feed,rendered.basis,feed);
        for(unsigned a=0;a<3;++a)feed[a]+=rendered.position[a];
        input.magWell=PoseOf(rendered);input.magWell.position={feed[0]/unitsPerMeter,feed[1]/unitsPerMeter,feed[2]/unitsPerMeter};
        float feedAxis[3]{},mouthUp[3]{};
        auto localFeed=reloadCurve.magazineFeed;
        const Vec3 clipShaft{parts.clipRest.basis[3],parts.clipRest.basis[4],parts.clipRest.basis[5]};
        if(pistolMagazine){
            const Vec3 barrel=context.barrelValid?Vec3{context.barrelLocal[0],context.barrelLocal[1],context.barrelLocal[2]}:Vec3{0,0,1};
            localFeed=ReloadGrip::PistolFeed({0,1,0},barrel,localFeed,clipShaft);
        }else if(ReloadGrip::Dot(localFeed,localFeed)<=.5f)localFeed=clipShaft;
        WeaponParts::Vector(&localFeed.x,rendered.basis,feedAxis);
        WeaponParts::Vector(parts.clipRest.basis,rendered.basis,mouthUp);
        input.magWell.forward=ReloadGrip::Unit({feedAxis[0],feedAxis[1],feedAxis[2]});
        const Vec3 lip{mouthUp[0],mouthUp[1],mouthUp[2]};
        input.magWell.up=ReloadGrip::Unit(Add(lip,Scale(input.magWell.forward,-ReloadGrip::Dot(lip,input.magWell.forward))));
        seatedTip=input.magWell;
        // Hands meet BELOW the receiver; the final visual seating happens
        // after this accessible contact, without overlapping controllers.
        input.magWell.position=Add(input.magWell.position,Scale(input.magWell.forward,-magazineContactDrop));
    }
    if(logicConfig.rearChargingHandle)
        input.slideGrip.position=Local({0,.12f,-.025f},gun);
    bool modelHandle=false;
    if(renderedParts){
        NativeReloadContact::Handle handle{};
        const bool onSide=context.barrelValid&&ReloadProfiles::ModelSideHandle(context.weaponType)&&
            NativeReloadContact::SideHandle(parts,partRead,context.barrelLocal,
                context.weaponType==25||context.weaponType==30,handle);
        modelHandle=onSide||(context.barrelValid&&logicConfig.topSlide&&
            NativeReloadContact::TopSlide(parts,partRead,context.barrelLocal,handle));
        if(modelHandle){
            input.slideGrip.position=Scale(ReloadGrip::WorldPosition(rendered,handle.point),1/unitsPerMeter);
            input.slideGrip.forward=ReloadGrip::Direction(rendered,handle.pull);
            input.slideGrip.up=ReloadGrip::Direction(rendered,handle.up);
            input.slideOutward=ReloadGrip::Direction(rendered,handle.outward);
        }
        WeaponParts::Definition d{};WeaponParts::Bone rest{};float center[3]{},world[3]{},back[3]{};
        const unsigned slidePart=parts.slide?parts.slide:parts.longSlide;
        if(!modelHandle&&slidePart&&ReadPart(parts.definitions+slidePart*64,d)&&ReadPart(parts.rest+slidePart*48,rest)){
            // The M4's stock w_bone_slide_01 includes the charging handle
            // above the grip. The grasp is at its rear edge, by the stock.
            if(logicConfig.rearChargingHandle)d.center[2]-=.75f*d.size[2];
            WeaponParts::Vector(d.center,rest.basis,center);for(unsigned a=0;a<3;++a)center[a]+=rest.position[a];
            WeaponParts::Vector(center,rendered.basis,world);WeaponParts::Vector(rest.basis,rendered.basis,back);
            input.slideGrip.position={(rendered.position[0]+world[0])/unitsPerMeter,(rendered.position[1]+world[1])/unitsPerMeter,(rendered.position[2]+world[2])/unitsPerMeter};
            input.slideGrip.forward={-back[0],-back[1],-back[2]};input.slideGrip.up=Axis(rendered.basis,1);
            if(!logicConfig.chargingHandle&&!logicConfig.topSlide)input.slideGrip.position=Add(input.slideGrip.position,
                Scale(input.slideGrip.up,ReloadProfiles::AutomaticMagazine(context.weaponType)?.02f:slideContactLift));
        }
    }
    if(renderedParts&&!modelHandle&&(context.barrelValid||reloadCurve.valid[0])){
        // Contact and visual travel use the same receiver axis. The rest
        // orientation of an authored charging-handle bone may be sideways.
        float localAxis[3]{},worldAxis[3]{};
        if(!NativeReloadAnimation::PullAxis(reloadCurve,0,localAxis))for(unsigned a=0;a<3;++a)localAxis[a]=-context.barrelLocal[a];
        WeaponParts::Vector(localAxis,rendered.basis,worldAxis);
        input.slideGrip.forward={worldAxis[0],worldAxis[1],worldAxis[2]};
        if((ReloadProfiles::SideAction(context.weaponType)||logicConfig.chargingHandle)&&context.barrelValid){
            const auto axis=ReloadGrip::Unit(gun.forward);
            const auto up=ReloadGrip::Unit(Add(gun.up,Scale(axis,-ReloadGrip::Dot(gun.up,axis))));
            if(ReloadGrip::Dot(up,up)>.5f){
                input.slideGrip.forward=Scale(axis,-1);
                input.slideGrip.up=up;
            }
        }
    }
    if(renderedParts&&!magazineMechanism){
        unsigned loading=parts.cylinder?parts.cylinder:parts.loading;
        if(!loading){for(unsigned i=1;i<parts.count;++i){WeaponParts::Definition d{};if(ReadPart(parts.definitions+i*64,d)&&WeaponParts::ClipName(d.name)){loading=i;break;}}}
        WeaponParts::Bone local{};WeaponParts::Definition definition{};
        if(loading&&ReadPart(parts.definitions+loading*64,definition)&&ReadPart(parts.rest+loading*48,local)){
            if(parts.cylinder&&session.logic.actionOpen){WeaponParts::Bone opened{},moved{};
                if(NativeReloadAnimation::SampleTransform(reloadCurve,0,1,opened)&&NativeReloadAnimation::DeltaPose(local,reloadCurve.closedPose[0],opened,moved))local=moved;}
            float center[3]{},world[3]{};WeaponParts::Vector(definition.center,local.basis,center);
            for(unsigned a=0;a<3;++a)center[a]+=local.position[a];WeaponParts::Vector(center,rendered.basis,world);
            input.magWell.position={(world[0]+rendered.position[0])/unitsPerMeter,(world[1]+rendered.position[1])/unitsPerMeter,(world[2]+rendered.position[2])/unitsPerMeter};
            if(parts.cylinder){input.magWell.forward=gun.forward;input.magWell.up=gun.up;}
            else {input.magWell.forward=gun.up;input.magWell.up=gun.forward;
                if(logicConfig.tubeLoading)input.magWell.position=Add(input.magWell.position,Scale(gun.up,-.024f));}
        }
    }
    if(renderedParts&&ReloadProfiles::FixedMagazinePistol(context.weaponType)){
        // The stock C96 has a frame and hammer only. Use the rear receiver
        // and its top loading port without moving the unrelated hammer mesh.
        input.slideGrip.position=Local(slideOffset,PoseOf(rendered));
        input.magWell.position=Local(wellOffset,PoseOf(rendered));
        input.magWell.forward=Scale(gun.up,-1);input.magWell.up=gun.forward;
    }
    const bool cylinderSlotsReady=renderedParts&&carryingMagazine&&snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&
        CylinderRounds::Slots(parts,unsigned(context.capacity),partRead,cylinderSlots);
    const unsigned loaded=unsigned(context.count);
    const auto firstChamber=cylinderSlotsReady&&loaded<unsigned(context.capacity)?
        CylinderFeed(parts,cylinderSlots[loaded],reloadCurve):NativeReloadAnimation::TubeFeed{};
    if(firstChamber.count){
        const auto mouth=ReloadGrip::InFrame(rendered,ShellFrame(firstChamber.samples[0]));
        input.magWell=PoseOf(mouth);
    }
    NativeReloadAnimation::TubeFeed tubeFeed{};
    if(renderedParts&&logicConfig.tubeLoading){
        tubeFeed=reloadCurve.tube;
        if(tubeFeed.count){
            const auto mouth=ReloadGrip::InFrame(rendered,ShellFrame(tubeFeed.samples[0]));
            input.magWell.position=PoseOf(mouth).position;
            input.magWell.forward=gun.up;input.magWell.up=gun.forward;
        }
    }
    const bool trackedGrip=(handsFresh&&now-handOwnership.rawTick<=100&&(handOwnership.rawValidMask&offhandMask))||
        (trackingSample&&tracking.hands[offhand].inputValid&&now-tracking.tick<=100);
    const auto gripSample=tracking.hands[offhand].grip;
    const bool validRawGrip=trackedGrip&&std::isfinite(gripSample)&&gripSample>=0&&gripSample<=1;
    const bool validGrip=!itemOwnsOffhand&&validRawGrip;
    input.confirmedGripUp=!sceneHeld.ref&&validGrip&&gripSample<=.45f;
    struct ShieldOffhand {
        std::uintptr_t player=0,weapon=0;
        DWORD heldAt=0;
        int hand=-1;
        bool sawRelease=false;
    };
    static ShieldOffhand shieldOffhand;
    const bool matchingShieldOffhand=shieldOffhand.player==context.player&&
        shieldOffhand.weapon==context.weapon&&shieldOffhand.hand==offhand;
    if(context.holdingShield&&context.gameplay&&context.weapon&&!sceneHeld.ref){
        if(!matchingShieldOffhand)shieldOffhand={context.player,context.weapon,now,offhand};
        shieldOffhand.heldAt=now;
    }else if(shieldOffhand.player!=context.player||now-shieldOffhand.heldAt>1400||
             (context.weapon&&!matchingShieldOffhand)||sceneHeld.ref)shieldOffhand={};
    const bool shieldTransition=shieldOffhand.heldAt&&shieldOffhand.weapon==context.weapon&&
        shieldOffhand.hand==offhand&&context.gameplay&&!context.dualMagazineEject;
    if(shieldTransition&&validRawGrip&&gripSample<=.45f){
        // The actual release can arrive before the native paired action and
        // the published hand owner both clear. Preserve that physical edge.
        shieldOffhand.sawRelease=true;
        if(itemOwnsOffhand||!snapshot.gameplay||!fresh)gripDown=false;
    }
    const bool rearmAfterShield=shieldTransition&&shieldOffhand.sawRelease&&!nativeButton;
    if(rearmAfterShield)neutralRequired=false;
    if(handlePoseGap)
        input.allowSlidePoseGap=snapshot.gameplay&&!itemOwnsOffhand&&!sceneHeld.ref&&
            (activeSlide||(sameReload&&session.logic.chargingApproach));
    if(fresh&&validGrip&&snapshot.gameplay){
        ++inputFrames;
        lastGripReady=now;
        const bool nextGrip=gripDown?gripSample>.45f:gripSample>=.70f;
        // A fresh grip can resume an existing hold after a missed callback.
        // Suppress edges on that frame so it cannot start a second action.
        const bool resumeHeld=neutralRequired&&carryingMagazine&&nextGrip&&!nativeButton;
        if(neutralRequired&&!resumeHeld) {
            if(gripSample<=.45f&&!nativeButton)neutralRequired=false;
        } else {
            neutralRequired=false;
            input.gripDown=nextGrip;input.gripPressed=!resumeHeld&&nextGrip&&!gripDown;input.gripEdgesValid=true;
            input.gripReleased=!nextGrip&&gripDown;input.magReleasePressed=!resumeHeld&&reloadButton.eject;
        }
        if(rearmAfterShield&&nextGrip)shieldOffhand={};
        gripDown=nextGrip;
    } else {
        // Remember a raw release while the wrist is missing. An immediately
        // following squeeze can use the next solved pose; a stale or occupied
        // hand still has to release its grip before starting another action.
        const bool gripReadyRecently=lastGripReady&&now-lastGripReady<=120;
        if(snapshot.gameplay&&input.confirmedGripUp&&!nativeButton){
            neutralRequired=false;gripDown=false;lastGripReady=now;
        }else if(!rearmAfterShield&&(!validGrip||!snapshot.gameplay||!gripReadyRecently)&&
                 !activeSlide&&!input.allowSlidePoseGap&&!input.allowMagazinePoseGap){
            neutralRequired=true;gripDown=false;lastGripReady=0;
        }
    }
    input.trackingValid=fresh&&validGrip&&!neutralRequired;
    if(detachable){
        input.receiverButton=receiverRelease.weapon&&snapshot.supported&&snapshot.gameplay&&context.weaponWorld.valid&&
            (!nativeMagazines||!nativeWeaponParts||actualParts||installedAvailable);
        input.magReleasePressed=input.receiverButton;
        if(input.receiverButton)receiverRelease={};
    }
    if(input.debugMode){const auto debug=Pop();input.debugAction=debug.action;input.debugCommandId=debug.id;}
    const Vec3 pickupPoint=canonicalHand?Vec3{handPosition[0],handPosition[1],handPosition[2]}:input.offhand.position;
    const bool priorityBelt=input.prioritySupply&&inventoryPose&&input.trackingValid&&
        !sceneHeld.ref&&!session.logic.holdingMagazine&&!itemOwnsOffhand;
    const bool worldItemPointed=sceneFresh&&(sceneAmmo.preferredPickupHands&offhandMask)&&!priorityBelt;
    const bool inventorySupply=inventoryPose&&input.trackingValid&&snapshot.supported&&snapshot.gameplay&&snapshot.reserve>0&&
        !sceneHeld.ref&&!session.logic.holdingMagazine&&(session.logic.canTakeAmmo||
            (snapshot.mechanism==ReloadLogic::Mechanism::Magazine&&(logicConfig.physicalMagazines||!snapshot.magazinePresent)));
    int floorMagazine=-1;
    if(nativeMagazines&&context.gameplay&&!context.busy){
        const float impact=magazines.Impacts(time,unitsPerMeter,sceneHeld.ref);
        if(impact>0)ReloadAudio::Play(ReloadAudio::Effect::MagazineImpact,impact);
    }
    const bool pairsOnly=logicConfig.refundEjectedMagazines&&!logicConfig.testFloorMagazine;
    if(nativeMagazines&&fresh&&snapshot.supported&&!worldItemPointed&&!priorityBelt&&(!pairsOnly||snapshot.pairedMagazine)){
        auto grabPoint=pickupPoint;
        floorMagazine=magazines.Nearest(grabPoint,unitsPerMeter,pairsOnly?logicConfig.magazineCatchRadius:magazinePickupRadius,
            logicConfig.testFloorMagazine&&!logicConfig.pockets.enabled,context.weaponType,pairsOnly?nullptr:&pickupAim,pairsOnly);
        if(floorMagazine<0&&pairsOnly&&canonicalHand&&solvedHandReady){
            grabPoint=input.offhand.position;
            floorMagazine=magazines.Nearest(grabPoint,unitsPerMeter,logicConfig.magazineCatchRadius,false,context.weaponType,nullptr,true);
        }
        if(floorMagazine>=0){input.worldMagazine=std::uint32_t(floorMagazine+1);input.worldRounds=magazines.entries[floorMagazine].rounds;
            input.worldPaired=magazines.entries[floorMagazine].paired;
            input.worldReusablePair=magazines.entries[floorMagazine].reusablePair;
            input.worldSide=magazines.entries[floorMagazine].preferredSide;
            for(unsigned side=0;side<2;++side)input.worldBanks[side]=magazines.entries[floorMagazine].banks[side];
            input.worldMagazineDistance=SurfaceDistance(magazines.entries[floorMagazine].model,grabPoint);}
    }
    const int heldMagazine=magazines.Held();
    const int tipMagazine=heldMagazine>=0?heldMagazine:floorMagazine;
    const auto& gripShape=tipMagazine>=0?magazines.entries[tipMagazine].model:magazineShape;
    const bool gripModel=nativeMagazines&&gripShape.weaponPart;
    struct HeldFacing {std::uint64_t weapon=0,generation=0;bool decided=false,opposite=false;};
    static HeldFacing facing;
    if(!carryingMagazine||facing.weapon!=context.weaponId||facing.generation!=context.generation)
        facing={context.weaponId,context.generation};
    const bool stableRifleMagazine=context.weaponType==25||context.weaponType==27;
    const bool rifleLeft=offhand==0&&ReloadProfiles::SideAction(context.weaponType)&&
        ReloadProfiles::DetachableMagazine(context.weaponType);
    if((stableRifleMagazine||rifleLeft)&&gripModel&&renderedParts&&!facing.decided&&(carryingMagazine||input.gripDown)){
        const auto receiver=ReceiverMagazinePose(seatedTip,&gripShape,&rendered);
        const auto grasp=ReloadGrip::Magazine(input.magazineHandValid?input.magazineHand:input.offhand,logicConfig);
        const auto length=MagazineLengthAxis(gripShape),normal=MagazineNormal(gripShape,length);
        float basis[9]{};
        ReloadGrip::MagazineModelBasis(grasp,length,normal,false,basis);
        if(stableRifleMagazine){
            float reverse[9]{};
            ReloadGrip::MagazineModelBasis(grasp,length,normal,true,reverse);
            const auto delta=ReloadGrip::BasisAlignment(reverse,receiver.basis)-ReloadGrip::BasisAlignment(basis,receiver.basis);
            facing.opposite=std::fabs(delta)>.08f?delta>0:offhand==1;
            facing.decided=true;
        }else{
            const auto front=ReloadGrip::LocalPosition(receiver,Add(ReloadGrip::WorldPosition(receiver,{}),gun.forward));
            const float alignment=ReloadGrip::MagazineFacing(basis,front,gun.forward,grasp.forward);
            if(std::fabs(alignment)>.25f){facing.decided=true;facing.opposite=alignment<0;}
        }
    }
    const bool oppositeFace=stableRifleMagazine&&facing.decided?facing.opposite:offhand==1||(rifleLeft&&facing.opposite);
    if(gripModel&&(tipMagazine>=0||(actualParts&&magazineMechanism))){
        input.magazineTipOverride=true;input.magazineTipOffset=MagazineTipOffset(gripShape,oppositeFace);
        input.alternateMagazineTipValid=gripShape.pairedMagazine;
        if(gripShape.pairedMagazine)input.alternateMagazineTipOffset=MagazineTipOffset(gripShape,oppositeFace,true);
    }
    const auto palmRig=nativeMagazines&&gripShape.weaponPart?
        MagazinePalmRig(context.player,handsModule,unsigned(offhand)):ReloadGrip::DefaultMagazinePalm;
    if(nativeMagazines&&gripShape.weaponPart){
        input.magazineHand=MagazinePalmContact(input.magazineHandValid?input.magazineHand:input.offhand,gripShape,unsigned(offhand),palmRig);
        input.magazineHandValid=true;
    }else if(nativeMagazines&&snapshot.mechanism!=ReloadLogic::Mechanism::Magazine){
        auto palm=input.magazineHandValid?input.magazineHand:input.offhand;
        palm.position=Add(palm.position,Scale(palm.up,.030f));
        input.magazineHand=palm;input.magazineHandValid=true;
    }
    const bool pinchRounds=logicConfig.tubeLoading||snapshot.mechanism==ReloadLogic::Mechanism::Revolver||
        ReloadProfiles::BreakAction(context.weaponType);
    const auto cartridgeWrist=nativeMagazines&&pinchRounds&&sceneFresh?SceneWrist(sceneAmmo.wrist[offhand]):ReloadGame::Transform{};
    bool cartridgeFingerAnchor=false;
    Vec3 cartridgePinch{};
    Pose pinchedRound{};
    if(cartridgeWrist.valid&&carryingMagazine){
        cartridgePinch=CartridgePinch(context.player,handsModule,unsigned(offhand),cartridgeFingerAnchor);
        pinchedRound=CartridgePinchPose(cartridgeWrist,cartridgePinch,unsigned(offhand),logicConfig.tubeLoading);
        if(const int held=cartridges.Held();held>=0){
            auto entry=cartridges.entries[held];entry.pose=pinchedRound;
            input.cartridgeContact=PoseOf(HandCartridge(entry,0)).position;
            input.cartridgeContactValid=true;
        }
    }
    if(carryingMagazine&&canonicalHand&&solvedHandReady){
        const auto& wrist=sceneAmmo.wrist[offhand].position;
        input.dockControllerOffset={handPosition[0]-wrist[0],handPosition[1]-wrist[1],handPosition[2]-wrist[2]};
        input.dockControllerValid=HandsMath::Detail::Finite(&input.dockControllerOffset.x,3);
        if(mapped)input.dockControllerForward=ReloadGrip::Magazine(physical,logicConfig).forward;
    }
    int sceneCandidate=-1;NativeMagazine::Model sceneCandidateModel{};float sceneDistance=magazinePickupRadius,sceneCenter=1e30f,sceneFocus=1e30f;
    const bool scenePoseFresh=nativeMagazines&&sceneFresh&&sceneAmmo.gameplay&&sceneAmmo.wrist[offhand].valid;
    const bool sceneTracking=scenePoseFresh&&(sceneHeld.ref||
        ((sceneAmmo.freeHands&offhandMask)&&enabled.load()&&physicalReady&&visibleHandReady));
    const bool sceneGrip=scenePoseFresh&&(sceneAmmo.gripMask&offhandMask);
    const bool sceneRawFresh=handsFresh&&now-handOwnership.rawTick<=100&&(handOwnership.rawValidMask&offhandMask);
    const auto catchPoint=input.magazineContactValid?input.magazineContact:input.magWell.position;
    const auto catchDelta=Add(input.offhand.position,Scale(catchPoint,-1));
    const bool catchPair=input.worldReusablePair||(input.magReleasePressed&&snapshot.pairedMagazine&&
        snapshot.magazinePresent&&snapshot.installedMagazineSide==0&&
        ReloadGrip::Dot(catchDelta,catchDelta)<=logicConfig.magazineCatchRadius*logicConfig.magazineCatchRadius);
    const auto& pocketFrame=ReloadLogic::StorageFrame(input);const auto pocketPoint=ReloadLogic::StoragePoint(input);
    const auto supplyPocket=PocketZones::Supply(logicConfig.pockets);
    input.supplyBlocked=worldItemPointed||floorMagazine>=0;
    const bool pouchDraw=PouchDrawRequested(sceneAmmo,sceneFresh,unsigned(offhand),logicConfig.pockets,handOwnership.buttons[offhand]);
    if(pouchDraw){input.supplyBlocked=true;input.testInsertPressed=false;
        if(!input.receiverButton)input.magReleasePressed=false;}
    const int pocketContact=input.supplyBlocked?-1:PocketZones::Contact(pocketFrame,pocketPoint,supplyPocket);
    const unsigned preferredPocket=PocketZones::Nearest(pocketFrame,pocketPoint,logicConfig.pockets);
    const bool chargingContact=logicConfig.chargingHandle&&snapshot.supported&&snapshot.gameplay&&input.trackingValid&&
        (!context.chamber||ReloadProfiles::OneHandChargingHandle(context.weaponType)||
         (input.mechanismMode&&!logicConfig.reloadSlidePriority)||activeSlide)&&
        !session.logic.holdingMagazine&&ReloadLogic::SlideContact(input,logicConfig);
    if(sceneTracking&&!sceneHeld.ref&&!session.logic.holdingMagazine&&!worldItemPointed&&!inventorySupply&&!catchPair&&!chargingContact){
        for(unsigned i=0;i<sceneAmmo.count;++i){const auto& a=sceneAmmo.items[i];NativeMagazine::Model model{};
            if(!NativeMagazine::InspectPickup(a.ref,a.object,model))continue;float center=1e30f;const float distance=SurfaceDistance(model,pickupPoint,&center);
            ReloadGame::Transform pose{};if(!NativeMagazine::Pose(model,pose))continue;
            const Vec3 position{pose.position[0]/unitsPerMeter,pose.position[1]/unitsPerMeter,pose.position[2]/unitsPerMeter};
            const float score=InteractionFocus::AmmoScore(pickupPoint,pickupAim,position,magazinePickupRadius);
            if(distance<=magazinePickupRadius&&score>=0&&(score<sceneFocus||(score==sceneFocus&&center<sceneCenter))){
                sceneDistance=distance;sceneCenter=center;sceneFocus=score;sceneCandidate=int(i);sceneCandidateModel=model;}}
    }
    const auto chest=logicConfig.pockets.enabled?PocketZones::Center(pocketFrame,logicConfig.pockets,preferredPocket):Local(logicConfig.pouchOffset,input.head);
    const bool chestContact=logicConfig.bodyPouches&&(logicConfig.pockets.enabled?pocketContact>=0:
        std::hypot(std::hypot(input.offhand.position.x-chest.x,input.offhand.position.y-chest.y),input.offhand.position.z-chest.z)<=logicConfig.pouchRadius);
    const bool sceneOwnedFrame=sceneHeld.ref!=0;
    const auto ammoIdentity=!sceneOwnedFrame&&session.logic.holdingMagazine?context.weaponId:0;
    const bool ammoActionFresh=!sceneOwnedFrame&&input.trackingValid&&snapshot.supported&&snapshot.gameplay&&
        handsFresh&&now-handOwnership.rawTick<=100&&(handOwnership.rawValidMask&offhandMask);
    const bool storeAmmo=ammoStoreButton.Update(ammoIdentity,unsigned(offhand),ammoActionFresh,
        (handOwnership.buttons[offhand]&(offhand?1u:0x100u))!=0);
    input.ammoStorePressed=storeAmmo;
    if(storeAmmo){input.testInsertPressed=false;if(!input.receiverButton)input.magReleasePressed=false;}
    if(sceneRawFresh&&handOwnership.grip[offhand]<=.45f)sceneGripBlocked=false;
    const bool canCollect=sceneOwnedFrame&&!context.busy&&(context.gameplay||(sceneFresh&&sceneAmmo.gameplay));
    bool atStorage=false;
    int reachedSlot=-1;
    if(sceneOwnedFrame&&sceneRawFresh){
        using StowSlot=int(__cdecl*)(std::uint32_t,unsigned);
        const auto slot=handsModule?reinterpret_cast<StowSlot>(GetProcAddress(handsModule,"BloodMoneyHands_SceneItemStowSlot")):nullptr;
        if(slot){
            const int side=slot(static_cast<std::uint32_t>(context.player),unsigned(offhand));
            atStorage=side>=0&&side<2;
            if(atStorage)reachedSlot=sceneStorageSlot=side;
        }else if(handsModule){
            using Stow=BOOL(__cdecl*)(std::uint32_t,unsigned);
            const auto stow=reinterpret_cast<Stow>(GetProcAddress(handsModule,"BloodMoneyHands_SceneItemStow"));
            atStorage=stow&&stow(static_cast<std::uint32_t>(context.player),unsigned(offhand));
            if(atStorage)reachedSlot=offhand;
        }
    }
    const auto storageCueRef=canCollect&&atStorage&&handOwnership.grip[offhand]>.45f?sceneHeld.ref:0;
    if(sceneStorageCue.Update(reachedSlot,sceneOwnedFrame&&sceneRawFresh&&scenePoseFresh,storageCueRef))
        PlayReachCue(handsModule,unsigned(offhand));
    const auto release=sceneRelease.Update(handOwnership.rawTick,sceneOwnedFrame&&sceneRawFresh,
        handOwnership.grip[offhand],[&]{return atStorage;});
    if(canCollect&&release!=HeldAmmoAction::Release::Held&&(!sceneCollectAttempt||now-sceneCollectAttempt>=200)){
        const bool firstAttempt=!sceneCollectAttempt;
        sceneCollectAttempt=now;
        const bool ammo=!sceneHeld.sceneItem;
        const auto ref=sceneHeld.ref;
        if(release==HeldAmmoAction::Release::World){
            if(sceneTracking)FollowScene(ScenePackGrip(sceneAmmo.wrist[offhand],offhand,sceneHeld,
                MagazinePalmRig(context.player,handsModule,unsigned(offhand))),time);
            DropSceneHeld(true);
        }else{
            const auto collect=handsModule?reinterpret_cast<SceneAmmoBridge::Collect>(GetProcAddress(handsModule,"BloodMoneyHands_CollectSceneAmmo")):nullptr;
            using CollectHolstered=BOOL(__cdecl*)(std::uint32_t,std::uint32_t,int);
            const auto collectHolstered=!ammo&&sceneStorageSlot>=0&&handsModule?
                reinterpret_cast<CollectHolstered>(GetProcAddress(handsModule,"BloodMoneyHands_CollectSceneItemInHolster")):nullptr;
            const bool stored=HeldAmmoAction::CollectScene(sceneHeld,sceneHeldRounds,NativeMagazine::PrepareCollection,
                [&](std::uint32_t item){const auto player=static_cast<std::uint32_t>(context.player);
                    return collectHolstered?collectHolstered(player,item,sceneStorageSlot):collect&&collect(player,item);},
                [&](std::uint32_t item){magazines.ForgetScene(item);});
            if(stored){
                ReloadAudio::Play(ReloadAudio::Effect::StoragePut,.7f);
                scenePickupOrigin={};sceneRelease={};sceneStorageCue={};
                NativeWeaponRender::PublishScenePickup(0,0);
            }else NativeMagazine::Suspend(sceneHeld);
            if(!ammo&&(firstAttempt||stored)){
                char message[96]{};
                std::snprintf(message,sizeof(message),"Mission pickup: ref=%u hand=%d inventory=%s",ref,offhand,stored?"stored":"retry");
                Log(message);
            }
        }
    }
    if(sceneHeld.ref&&sceneTracking)
        FollowScene(ScenePackGrip(sceneAmmo.wrist[offhand],offhand,sceneHeld,MagazinePalmRig(context.player,handsModule,offhand)),time);
    if(!priorityBelt&&!sceneOwnedFrame&&!sceneHeld.ref&&sceneCandidate>=0&&sceneGrip&&!sceneGripBlocked&&!session.logic.holdingMagazine&&
       session.logic.state!=ReloadLogic::State::HoldingSlide&&sceneTracking){
        const auto w=Add(input.offhand.position,Scale(input.magWell.position,-1));
        const bool gunContact=ReloadLogic::SlideContact(input,logicConfig)||
            (w.x*w.x+w.y*w.y+w.z*w.z<logicConfig.wellEnterRadius*logicConfig.wellEnterRadius);
        const bool nearerWorld=floorMagazine<0||sceneDistance<SurfaceDistance(magazines.entries[floorMagazine].model,pickupPoint);
        if(nearerWorld&&(!gunContact||sceneDistance<.12f)){
            const auto& a=sceneAmmo.items[sceneCandidate];
            if(BeginSceneHold(context,a.ref,a.object,a.rounds,unsigned(offhand),now)){
                FollowScene(ScenePackGrip(sceneAmmo.wrist[offhand],offhand,sceneHeld,MagazinePalmRig(context.player,handsModule,offhand)),time);
            }
        }
    }
    if(sceneOwnedFrame||sceneHeld.ref){input.gripDown=false;input.worldMagazine=0;input.testInsertPressed=false;
        if(!input.receiverButton)input.magReleasePressed=false;}
    const bool slidePriority=!snapshot.shellLoading&&ReloadLogic::MechanismAvailable(logicConfig.holdMechanismMode,input.mechanismMode,snapshot.chambered,session.logic.state==ReloadLogic::State::HoldingSlide)&&(!logicConfig.reloadSlidePriority||!snapshot.chambered||
        session.logic.state==ReloadLogic::State::HoldingSlide||snapshot.mechanism!=ReloadLogic::Mechanism::Magazine);
    const bool releaseForegrip=(!snapshot.chambered&&(logicConfig.reloadSlidePriority||logicConfig.chargingHandle))||
        (logicConfig.chargingHandle&&input.mechanismMode&&slidePriority);
    const bool discrete=snapshot.mechanism!=ReloadLogic::Mechanism::Magazine;
    // Widened belt supply wins over a dropped shell or another pickup
    // only during an active reload reach.
    const int floorCartridge=discrete&&snapshot.mechanism!=ReloadLogic::Mechanism::Revolver&&!worldItemPointed&&!priorityBelt?
        cartridges.Nearest(context.weaponType,pickupPoint,pickupAim):-1;
    if(context.supported&&handsFresh){
        const bool reloadOwns=session.logic.holdingMagazine||session.logic.state==ReloadLogic::State::HoldingSlide||session.logic.state==ReloadLogic::State::RemovingMagazine;
        const bool handleApproach=input.gripDown&&session.logic.chargingApproach&&
            (logicConfig.topSlide||ReloadGrip::Dot(input.slideOutward,input.slideOutward)>.5f);
        const bool preempt=(input.gripPressed||handleApproach)&&(logicConfig.reloadSlidePriority||logicConfig.trackedSlideGrip)&&slidePriority&&
            !session.logic.holdingMagazine&&ReloadLogic::SlideContact(input,logicConfig);
        if(preempt||releaseForegrip||catchPair||chargingContact)supportGripBlocked=false;
        const bool legacyPouch=!trackedInventory&&logicConfig.pockets.enabled&&sceneFresh&&(sceneAmmo.freeHands&offhandMask);
        const bool pouchPreempt=(priorityBelt||!preempt)&&(inventorySupply||legacyPouch)&&ReloadLogic::SupplyContact(input,logicConfig)&&!sceneHeld.ref;
        ArbitrateSupport(input,!releaseForegrip&&(handOwnership.supportMask&offhandMask)!=0,
            reloadOwns||preempt||catchPair||chargingContact||floorCartridge>=0||floorMagazine>=0,tracking.hands[offhand].grip,pouchPreempt);
    }
    if(floorCartridge>=0&&!sceneHeld.ref){input.worldMagazine=unsigned(floorCartridge+1);input.worldRounds=cartridges.entries[floorCartridge].rounds;
        input.worldMagazineDistance=.15f;input.supplyBlocked=true;}
    // A receiver button can acquire a gun for the first time with the other
    // hand busy. Seed the world transaction from the installed magazine.
    ReloadLogic::Output beforeRelease=session.logic;
    if(context.dualMagazineEject||(input.receiverButton&&(!sameReload||!beforeRelease.valid))){
        ReloadLogic::Input observe{};observe.timeMs=input.timeMs;
        beforeRelease=engine.Tick(snapshot,observe);
    }
    const auto output=engine.Tick(snapshot,input);command=output.command;
    if(context.dualMagazineEject&&RuntimePaths::VerboseModule(reinterpret_cast<const void*>(&Log))){
        char line[330]{};
        std::snprintf(line,sizeof(line),"Dual eject hand=%u ref=%u type=%d count=%d playable=%d supported=%d native=%d parts=%d root=%d blocked=%d gesture=%d ready=%d before=%d after=%d command=%d",
            reloadHand,context.weaponRef,context.weaponType,context.count,int(snapshot.gameplay),int(snapshot.supported),int(nativeReady),
            int(actualParts),int(context.weaponWorld.valid),int(buttonBlocked),int(nativePressed),int(input.receiverButton),
            int(beforeRelease.magInserted),int(output.magInserted),int(command.valid));
        Log(line);
    }
    if(inventoryPose&&input.gripPressed&&output.canTakeAmmo&&!output.holdingMagazine){
        char message[160]{};
        std::snprintf(message,sizeof(message),"Inventory ammo grip: weapon=%d zone=%u blocked=%d world=%u floor=%d paused=%d reserve=%d",
            context.weaponType,unsigned(inventoryZone),int(input.supplyBlocked),input.worldMagazine,floorCartridge,int(output.paused),output.reserve);
        Log(message);
    }
    if(continuingSlide&&session.logic.slidePulled&&output.paused&&!output.slidePulled){
        char message[180]{};
        std::snprintf(message,sizeof(message),"Pistol slide interrupted: snapshot=%d supported=%d gameplay=%d busy=%d tracking=%d callbackAge=%llu",
            int(snapshot.valid),int(snapshot.supported),int(snapshot.gameplay),int(context.busy),int(input.trackingValid),static_cast<unsigned long long>(callbackAge));
        Log(message);
    }
    if(output.magazineLatched&&!session.logic.magazineLatched)ReloadAudio::Play(ReloadAudio::Effect::Insert,.35f);
    if(command.valid&&beforeRelease.magInserted&&!output.magInserted)pendingMagazineRelease=command.id;
    // A cached pre-commit ammo snapshot may temporarily pause the FSM while
    // tracking remains continuous. Keep the sound gesture across that wait.
    const bool shellActionOpen=output.shellLoading&&output.actionOpen;
    const auto slideEvents=slideSound.Tick(context.weaponId,context.generation,input.trackingValid&&snapshot.gameplay&&output.valid&&enabled.load(),
        output.state==ReloadLogic::State::HoldingSlide||shellActionOpen,shellActionOpen?1.f:output.slideTravel/std::max(.01f,logicConfig.slidePullDistance));
    ReloadAudio::PlaySlide(slideEvents);
    if(snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&output.valid&&!output.paused&&
       session.native.weaponId==context.weaponId&&session.native.generation==context.generation&&output.actionOpen!=session.logic.actionOpen)
        ReloadAudio::Play(output.actionOpen?ReloadAudio::Effect::CylinderOpen:ReloadAudio::Effect::CylinderClose);
    ReloadGame::Transform dockedWrist{},dockedOwner{},magazineInWeapon{},magazineInHand{},seatingInWeapon{};
    const bool retainDock=output.magazineLatched&&output.paused&&input.allowMagazinePoseGap&&session.dockedWrist.valid;
    if(nativeMagazines&&!discrete){
        const int held=magazines.Held();const auto* heldModel=held>=0?&magazines.entries[held].model:nullptr;
        if(!heldModel&&magazines.seating.ref)heldModel=&magazines.seating;
        if(!heldModel&&actualParts)heldModel=&magazineShape;
        auto heldTip=output.magazineTip;
        const bool seatedLatch=output.magazineLatched||(session.logic.magazineLatched&&output.magInserted&&!output.holdingMagazine);
        if(!sceneFresh&&!seatedLatch&&renderedParts&&((output.holdingMagazine&&!output.magInserted)||
            (session.logic.holdingMagazine&&output.magInserted)))
            heldTip=ReloadGrip::Guide(heldTip,input.magWell,logicConfig.wellEnterRadius,logicConfig.insertionAngleDegrees);
        const unsigned side=output.magInserted?output.magazineSide:session.logic.magInserted?session.logic.magazineSide:output.heldSide;
        NativeMagazine::Model seatedModel=heldModel?MagazineSide(*heldModel,side):NativeMagazine::Model{};
        NativeMagazine::Model latchedModel=heldModel?MagazineSide(*heldModel,output.magInserted?output.magazineSide:output.heldSide):NativeMagazine::Model{};
        auto hand=HandMagazinePose(heldTip,heldModel?&latchedModel:nullptr,oppositeFace);
        auto well=ReceiverMagazinePose(renderedParts?seatedTip:input.magWell,heldModel?&seatedModel:nullptr,renderedParts?&rendered:nullptr);
        if(stableRifleMagazine&&output.holdingMagazine&&!seatedLatch&&renderedParts&&heldModel&&heldModel->weaponPart&&fresh){
            // Start correcting receiver roll before contact, around the
            // actual grasp. The latched preview inherits this carried pose.
            const auto grip=ReloadGrip::Magazine(input.magazineHandValid?input.magazineHand:input.offhand,logicConfig);
            const auto error=Add(heldTip.position,Scale(input.magWell.position,-1));
            hand=ReloadGrip::AlignMagazineApproach(hand,well,Scale(grip.position,unitsPerMeter),
                std::sqrt(ReloadGrip::Dot(error,error)),ReloadGrip::Dot(heldTip.forward,input.magWell.forward));
        }
        if(seatedLatch&&renderedParts&&heldModel&&fresh&&!output.paused){
            auto dockTip=seatedTip;
            dockTip.position=Add(dockTip.position,Scale(dockTip.forward,-std::clamp(magazineContactDrop*.50f,.022f,.060f)));
            const auto preview=ReceiverMagazinePose(dockTip,&latchedModel,&rendered);
            const unsigned dockSide=output.magInserted?output.magazineSide:output.heldSide;
            if(magazineDock.weapon!=context.weaponId||magazineDock.side!=dockSide){
                // The FSM's latched tip is already at the receiver. Start
                // the visual approach at the actual magazine in the palm.
                const auto grip=ReloadGrip::Magazine(input.magazineHandValid?input.magazineHand:input.offhand,logicConfig);
                auto freeTip=grip;freeTip.position=Local(MagazineTipOffset(latchedModel,oppositeFace),grip);
                const auto freeMagazine=HandMagazinePose(freeTip,&latchedModel,oppositeFace);
                auto approach=freeMagazine;
                if(held>=0){ReloadGame::Transform current{};if(NativeMagazine::Pose(*heldModel,current))approach=current;}
                magazineDock={context.weaponId,time,dockSide,ReloadGrip::RelativeTo(preview,approach),{},{}};
            }
            if(!magazineDock.wristInReceiver.valid&&sceneFresh){
                const auto wrist=SceneWrist(sceneAmmo.wrist[offhand]);
                if(wrist.valid){
                    // The captured rotation belongs to the hand, while the
                    // mesh takes the receiver's authored rotation on contact.
                    magazineDock.wristInReceiver=ReloadGrip::RelativeTo(preview,wrist);
                    const auto palm=ReloadGrip::MagazinePalmCenter(wrist,unitsPerMeter,palmRig);
                    const auto point=ReloadGrip::LocalPosition(preview,palm);
                    const Vec3 towardWrist{-wrist.basis[0],-wrist.basis[1],-wrist.basis[2]};
                    const auto outward=Add(ReloadGrip::LocalPosition(preview,Add(palm,towardWrist)),Scale(point,-1));
                    const auto length=MagazineLengthAxis(latchedModel);
                    magazineDock.face=ReloadGrip::ContactFace(MagazineNormal(latchedModel,length),length,
                        latchedModel.gripHalfThickness,latchedModel.gripHalfWidth,point,outward,
                        MagazineHalfLength(latchedModel,length),ReloadGrip::MagazinePalmClearance*unitsPerMeter);
                }
            }
            const float t=std::clamp(float(time-magazineDock.since)/105.f,0.f,1.f);
            const float weight=t*t*(3-2*t);
            const auto approach=ReloadGrip::InFrame(preview,magazineDock.approach);
            hand=ReloadGrip::Blend(approach,preview,weight);
            if(output.magazineLatched){
                magazineInWeapon=ReloadGrip::RelativeTo(rendered,hand);
            }
            if(output.magazineLatched&&magazineDock.wristInReceiver.valid&&sceneFresh){
                dockedWrist=ReloadGrip::InFrame(preview,magazineDock.wristInReceiver);
                const auto palm=ReloadGrip::MagazinePalmCenter(dockedWrist,unitsPerMeter,palmRig);
                const auto target=ReloadGrip::WorldPosition(preview,magazineDock.face.point);
                const auto shift=Scale(Add(target,Scale(palm,-1)),weight);
                dockedWrist.position[0]+=shift.x;
                dockedWrist.position[1]+=shift.y;
                dockedWrist.position[2]+=shift.z;
                const auto& elbow=sceneAmmo.elbow[offhand];
                if(elbow.valid){
                    const Vec3 forearm{dockedWrist.position[0]-elbow.position[0]*unitsPerMeter,
                        dockedWrist.position[1]-elbow.position[1]*unitsPerMeter,dockedWrist.position[2]-elbow.position[2]*unitsPerMeter};
                    ReloadGrip::RelaxMagazineWrist(dockedWrist,forearm,unitsPerMeter,palmRig);
                }
                dockedOwner=SceneWrist(sceneAmmo.wrist[context.weaponHand]);
            }
        }else if(!seatedLatch)magazineDock={};
        // Use the validated interaction anchor. An unchecked animated bone
        // can still sit at the native animation gun, far from the VR grip.
        // MagazinePose is centered on the visible geometry; the animated
        // native clip transform is a mesh pivot, not this interaction center.
        const bool extracting=fresh&&output.valid&&!output.paused&&output.state==ReloadLogic::State::RemovingMagazine;
        if(extracting){
            const auto d=Add(input.offhand.position,Scale(input.magWell.position,-1));
            const float along=d.x*input.magWell.forward.x+d.y*input.magWell.forward.y+d.z*input.magWell.forward.z;
            if(session.logic.state!=ReloadLogic::State::RemovingMagazine)extractionStart=along;
            auto preview=well;const auto displacement=Scale(input.magWell.forward,(along-extractionStart)*unitsPerMeter);
            preview.position[0]+=displacement.x;preview.position[1]+=displacement.y;preview.position[2]+=displacement.z;
            magazines.Extraction(context,preview,true);
        }else magazines.Extraction(context,well,false);
        // A pending native ammo CAS pauses accounting, not the tracked hand.
        if(session.logic.magazineLatched&&output.magInserted&&heldModel){
            if(renderedParts&&session.magazineInWeapon.valid&&session.heldMagazinePoseRef==heldModel->ref&&
               session.native.weaponId==context.weaponId&&session.native.generation==context.generation)
                hand=ReloadGrip::InFrame(rendered,session.magazineInWeapon);
            else{
                ReloadGame::Transform current{};
                if(NativeMagazine::Pose(*heldModel,current))hand=current;
            }
        }
        if(output.holdingMagazine&&heldModel&&!output.magazineLatched){
            if(solvedHandReady&&fresh&&!output.paused)
                magazineInHand=ReloadGrip::RelativeTo(SceneWrist(sceneAmmo.wrist[offhand]),hand);
            else if(session.heldMagazinePoseRef==heldModel->ref&&session.native.weaponId==context.weaponId&&
                    session.native.generation==context.generation&&!session.logic.magazineLatched)
                magazineInHand=session.magazineInHand;
        }
        // A brief gap can pause the reload FSM while the final wrist still
        // renders. Never move its magazine using the paused world-space tip.
        if(fresh&&output.valid&&!output.paused&&snapshot.gameplay&&!retainDock)
            magazines.MoveHeld(hand,magazineInWeapon.valid?0:time,unitsPerMeter);
        if(magazines.seating.ref&&output.valid&&context.gameplay&&!context.busy){
            // Once committed, the receiver owns the remaining seating stroke.
            // Loss of the free hand must not break its per-eye render pose.
            seatingInWeapon=session.seatingInWeapon;
            if(renderedParts){
                const auto pose=magazines.Seat(well,time);
                if(magazines.seating.ref&&pose.valid)seatingInWeapon=ReloadGrip::RelativeTo(rendered,pose);
                if(!magazines.seating.ref){
                    seatingInWeapon={};
                    if(output.magInserted)ReloadAudio::PlayInsert();
                }
            }
        }
        Pose floorPose=input.head;floorPose.position=PoseOf(context.bodyWorld).position;floorPose.up={0,1,0};
        floorPose.forward.y=0;const float horizontal=std::hypot(floorPose.forward.x,floorPose.forward.z);
        floorPose.forward=horizontal>.1f?Scale(floorPose.forward,1.f/horizontal):Vec3{0,0,1};
        const float floorHeight=actualParts?std::max(.16f,2*magazineShape.halfExtents[1]/unitsPerMeter+.02f):.16f;
        Pose floorTip=floorPose;floorTip.position=Local({context.weaponHand?-.35f:.35f,floorHeight,.5f},floorPose);floorTip.forward=floorPose.up;floorTip.up=floorPose.forward;
        const auto floor=MagazinePose(floorTip,actualParts?&magazineShape:nullptr);
        if(command.valid)pendingMagazineLogic={command.id,beforeRelease};
        preparedMagazine=magazines.Prepare(context,beforeRelease,output,input,hand,well,&floor,renderedParts);
        if(preparedMagazine&&magazines.pending.seat)
            seatingInWeapon=ReloadGrip::RelativeTo(rendered,hand);
        command.resourcesReady=preparedMagazine;
        if(!preparedMagazine)Log("Native magazine preparation rejected; ammo transition will roll back.");
        Pose pouch=input.head;pouch.position=output.pouchCenter;pouch.forward=input.head.up;pouch.up=input.head.forward;
        magazines.Pouch(context,MagazinePose(pouch),!trackedInventory&&!logicConfig.pockets.enabled&&!logicConfig.testAutoMagazine&&snapshot.supported&&output.valid&&!output.paused&&output.reserve>0&&!output.holdingMagazine);
    }
    if(nativeMagazines&&discrete){
        if(command.valid)pendingMagazineLogic={command.id,session.logic};
        std::uint32_t returnAmmo=0;
        if(command.valid&&snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&
           !session.logic.holdingMagazine&&output.holdingMagazine)
            ReadPart(context.weapon+0x90,returnAmmo);
        command.resourcesReady=cartridges.Prepare(context.weaponType,session.logic,output,input,returnAmmo);
        const int held=cartridges.Held();
        const auto& entrance=tubeFeed.count?tubeFeed:firstChamber;
        const int inserted=command.count-command.expectedCount;
        if(command.valid&&command.resourcesReady&&entrance.count&&inserted>0&&inserted<=2&&held>=0){
            pendingTube={};
            pendingTube.command=command.id;pendingTube.weapon=rendered;pendingTube.cylinder=firstChamber.count!=0;
            pendingTube.feeds[0]=entrance;
            if(inserted==2)pendingTube.feeds[1]=tubeFeed.count?tubeFeed:CylinderFeed(parts,cylinderSlots[loaded+1],reloadCurve);
        }
        if(output.holdingMagazine&&fresh&&!output.paused){
            auto pose=output.magazineTip;
            if(cartridgeWrist.valid&&carryingMagazine){
                pose=pinchedRound;
                if(output.magazineLatched&&renderedParts&&held>=0){
                    if(cartridgeDock.weapon!=context.weaponId||cartridgeDock.generation!=context.generation){
                        cartridgeDock={context.weaponId,context.generation,time,
                            ReloadGrip::RelativeTo(rendered,cartridgeWrist),cartridgePinch};
                    }
                    auto target=ReloadGrip::InFrame(rendered,cartridgeDock.wristInReceiver);
                    auto heldEntry=cartridges.entries[held];
                    heldEntry.pose=CartridgePinchPose(target,cartridgeDock.pinchLocal,unsigned(offhand),logicConfig.tubeLoading);
                    const auto leading=HandCartridge(heldEntry,0);
                    auto mouth=input.magWell.position;
                    if(entrance.count){
                        const auto contact=ReloadGrip::InFrame(rendered,ShellFrame(entrance.samples[0]));
                        mouth=Add(PoseOf(contact).position,Scale(Axis(contact.basis,0),-.014f));
                    }
                    const Vec3 delta=Add(mouth,Scale(PoseOf(leading).position,-1));
                    const float distance=std::sqrt(ReloadGrip::Dot(delta,delta));
                    const float t=std::clamp(float(time-cartridgeDock.born)/95.f,0.f,1.f);
                    const Vec3 shift=Scale(delta,unitsPerMeter*t*t*(3-2*t)*std::min(1.f,.16f/std::max(.001f,distance)));
                    Store(target.position,Add({target.position[0],target.position[1],target.position[2]},shift));
                    dockedWrist=target;dockedOwner=SceneWrist(sceneAmmo.wrist[context.weaponHand]);
                    pose=CartridgePinchPose(target,cartridgeDock.pinchLocal,unsigned(offhand),logicConfig.tubeLoading);
                }
            }
            cartridges.MoveHeld(pose);
        }
    }
    if(!pinchRounds||!output.magazineLatched)cartridgeDock={};
    NativeWeaponRender::State renderState{};renderState.ground=context.weaponGeometry;renderState.slide=parts.slide;renderState.longSlide=parts.longSlide;
    unsigned pairedClipMask=0;float pairedClipShift[3]{};
    if(actualParts&&snapshot.pairedMagazine){
        pairedClipMask=parts.clipMask;
        for(unsigned a=0;a<3;++a)pairedClipShift[a]=parts.feedOffset[a]-parts.alternateFeedOffset[a];
    }else if(knownPair&&snapshot.pairedMagazine){
        pairedClipMask=session.pairedClipMask;std::memcpy(pairedClipShift,session.pairedClipShift,12);
    }
    // This is a receiver placement, independent of hand/gesture freshness.
    // The saved bank changes only when the native ammo command is accepted.
    if(installedKnown&&snapshot.installedPaired&&snapshot.magazinePresent&&snapshot.installedMagazineSide==1){
        renderState.magazineMask=pairedClipMask;std::memcpy(renderState.magazineShift,pairedClipShift,12);
    }
    renderState.tick=now;renderState.active=nativeWeaponParts&&fresh&&output.valid&&!output.paused&&context.supported&&enabled.load();
    const bool canAnimate=renderState.active&&actualParts;
    // Keep the proven Custom_Pistol shot cycle: its fire slot can exist
    // without moving the slide. Stock pistols retain their authored cycle.
    std::uintptr_t authoredFire=0;const bool ownShotVisuals=snapshot.shellLoading||context.weaponType==2||context.weaponType==3||
        (ReadPart(context.weapon+0x100,authoredFire)&&!authoredFire);
    const float pull=shotCycle.Tick(context.weaponId,context.generation,time,canAnimate,
        animateShotSlide&&ownShotVisuals?context.observedShots:0,output.state==ReloadLogic::State::HoldingSlide||shellActionOpen,
        shellActionOpen?1.f:output.slideTravel/std::max(.01f,logicConfig.slidePullDistance));
    // The SVD can animate its own bolt after a shot. Keep the stationary
    // liner available during that cycle without supplying a second motion.
    const float svdOpening=svdInteriorCycle.Tick(context.weaponId,context.generation,time,
        context.weaponType==30&&slideInteriorCover&&canAnimate,context.observedShots,
        output.state==ReloadLogic::State::HoldingSlide,pull);
    if(actualParts){
        NativeReloadAnimation::Sample(reloadCurve,0,pull,renderState.delta[0]);NativeReloadAnimation::Sample(reloadCurve,1,pull,renderState.delta[1]);
        if(pull>0){WeaponParts::Bone frame{};
            if(ReadPart(parts.rest+parts.frame*48,frame)&&WeaponParts::Finite(frame))for(unsigned p=0;p<2;++p)
                if(!reloadCurve.valid[p]&&(p?parts.longSlide:parts.slide))for(unsigned a=0;a<3;++a)renderState.delta[p][a]=-frame.basis[a]*std::min(12.f,logicConfig.slidePullDistance*unitsPerMeter)*pull;
        }
        if(context.barrelValid)for(unsigned p=0;p<2;++p)
            if((p?parts.longSlide:parts.slide)&&(!reloadCurve.valid[p]||logicConfig.chargingHandle))NativeReloadAnimation::LinearBolt(reloadCurve,p,pull,
                std::min(12.f,logicConfig.slidePullDistance*unitsPerMeter),renderState.delta[p],context.barrelLocal);
        if(((parts.cylinder&&snapshot.mechanism==ReloadLogic::Mechanism::Revolver)||ReloadProfiles::BreakAction(context.weaponType))&&reloadCurve.transforms[0]){
            renderState.mechanismTransform=NativeReloadAnimation::SampleTransform(reloadCurve,0,output.actionOpen?1.f:0.f,renderState.mechanismPose);
            renderState.mechanismClosed=reloadCurve.closedPose[0];
            if(context.weaponType==17&&output.actionOpen){WeaponParts::Bone bind{};
                if(ReadPart(parts.rest+parts.slide*48,bind)&&WeaponParts::Finite(bind)){
                    renderState.mechanismBindPose=true;renderState.mechanismClosed=bind;}}
            for(unsigned i=1;i<parts.count;++i){unsigned parent=i;
                for(unsigned depth=0;depth<parts.count&&parent<parts.count;++depth){if(parent==parts.slide){renderState.mechanismMask|=1u<<i;break;}
                    WeaponParts::Definition d{};if(!ReadPart(parts.definitions+parent*64,d)||d.parent==parent)break;parent=d.parent;}}
        }
        renderState.frame=parts.frame;
        if(slideInteriorCover&&canAnimate&&pull>.03f&&(context.weaponType==2||context.weaponType==3))
            NativeInterior::Shape(parts,partRead,renderState.interior);
        if(svdOpening>.03f)NativeInterior::ReceiverShape(parts,partRead,renderState.interior);
        if(slideInteriorCover&&canAnimate&&pull>.03f&&context.weaponType==7)
            NativeInterior::ShellPortShape(parts,partRead,renderState.interior);
    }
    if(casingWeapon!=context.weaponId||casingGeneration!=context.generation){retainedCasings=0;casingWeapon=context.weaponId;casingGeneration=context.generation;}
    const bool retainsCases=!snapshot.shellLoading&&(snapshot.mechanism==ReloadLogic::Mechanism::Revolver||snapshot.manualCycle);
    if(retainsCases&&casingShots>0)retainedCasings=std::min(unsigned(context.capacity),retainedCasings+unsigned(casingShots));
    int ejectCount=retainsCases?0:casingShots;
    if(snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&output.actionOpen&&!session.logic.actionOpen){ejectCount=int(retainedCasings);retainedCasings=0;}
    if(actualParts&&snapshot.mechanism==ReloadLogic::Mechanism::Revolver&&output.valid&&context.gameplay&&!context.busy){
        unsigned hidden=0;
        // Until the cylinder opens, spent cases still occupy their chambers.
        // Once they are ejected, each accepted native insertion reveals one
        // numbered cartridge. Use committed native count, never tentative CAS.
        const unsigned visible=std::min(unsigned(context.capacity),unsigned(context.count)+retainedCasings);
        const unsigned feeding=seatingShells.cylinder?unsigned(seatingShells.models[0].ref!=0)+unsigned(seatingShells.models[1].ref!=0):0;
        if(CylinderRounds::Mask(parts,unsigned(context.capacity),visible-std::min(visible,feeding),partRead,hidden))
            cylinderRounds.Apply({nativeScene,context.weapon,context.weaponGeometry,context.weaponRef},parts.count,hidden,CylinderOwnerLive,CylinderHide);
    }
    if(snapshot.manualCycle&&output.slidePulled&&!session.logic.slidePulled&&retainedCasings){ejectCount=1;--retainedCasings;}
    if((fresh||visibleRootReady)&&visibleRoot.valid&&ejectCount>0)
        EjectCasings(context,EjectionPort(context,actualParts?&parts:nullptr,visibleRoot),ejectCount,time);
    auto publishMagazine=[&](unsigned i,const NativeMagazine::Model& model){
        if(!model.weaponPart)return;renderState.magazines[i]=model.object;
    };
    for(unsigned i=0;i<PhysicalMagazines::World::Capacity;++i)publishMagazine(i,magazines.entries[i].model);
    publishMagazine(64,magazines.pouch);publishMagazine(65,magazines.extraction);publishMagazine(66,magazines.seating);
    const int heldIndex=magazines.Held();
    const auto& pendingMagazine=magazines.pending;
    const auto* heldVisual=heldIndex>=0?&magazines.entries[heldIndex].model:nullptr;
    // Prepare creates/activates the model before OnCommit. The first render
    // after that commit already needs the same depth and final wrist pose.
    if(pendingMagazine.command&&pendingMagazine.next.held&&output.holdingMagazine){
        heldVisual=&pendingMagazine.next.model;
        publishMagazine(67,pendingMagazine.next.model);
    }
    if(context.gameplay&&!context.busy){
        if(heldVisual&&output.holdingMagazine)renderState.heldMagazine=heldVisual->object;
        renderState.seatingMagazine=pendingMagazine.seat?pendingMagazine.next.model.object:magazines.seating.object;
    }
    NativeWeaponRender::Publish(renderState);
    interactionOwned=sceneHeld.ref||output.holdingMagazine||output.state==ReloadLogic::State::HoldingSlide||
        output.state==ReloadLogic::State::HoldingCylinder||output.state==ReloadLogic::State::RemovingMagazine?offhandMask:0u;
    auto withinRadius=[](Vec3 a,Vec3 b,float radius){const Vec3 d{a.x-b.x,a.y-b.y,a.z-b.z};return d.x*d.x+d.y*d.y+d.z*d.z<=radius*radius;};
    const bool pouchEligible=output.canTakeAmmo&&ReloadLogic::SupplyContact(input,logicConfig);
    const auto slideHand=ReloadLogic::SlideHand(input,logicConfig);
    const auto supplyHand=ReloadLogic::SupplyHand(input);
    const bool slideEligible=slidePriority&&(output.canCycle||output.canCloseAction)&&ReloadLogic::SlideContact(input,logicConfig);
    const auto magazineContact=input.magazineContactValid?input.magazineContact:input.magWell.position;
    const float magazineRadius=input.magazineContactValid?.065f:logicConfig.wellEnterRadius;
    const bool wellEligible=logicConfig.gripInstalledMagazine&&nativeMagazines&&output.magInserted&&withinRadius(input.offhand.position,magazineContact,magazineRadius);
    const bool supplyReady=pouchEligible&&fresh&&!supportGripBlocked&&output.valid&&!output.paused&&output.armed&&
        !sceneHeld.ref&&!input.worldMagazine&&!input.magReleasePressed&&!wellEligible&&!slideEligible;
    interactionCandidates=fresh&&!supportGripBlocked&&output.valid&&!output.paused&&(pouchEligible||slideEligible||wellEligible||floorMagazine>=0||floorCartridge>=0||sceneCandidate>=0)?offhandMask:0u;
    interactionTick=now;
    Session next{};next.sceneAmmoActive=sceneTracking;next.magazineHandValid=input.magazineHandValid;
    next.dockedWrist=retainDock?session.dockedWrist:ReloadGrip::RelativeTo(dockedOwner,dockedWrist);
    next.magazineInWeapon=retainDock?session.magazineInWeapon:magazineInWeapon;
    next.magazineInHand=magazineInHand;
    next.seatingInWeapon=seatingInWeapon;
    if(dockedWrist.valid)Store(next.dockedTargetPalm,ReloadGrip::MagazinePalmCenter(dockedWrist,unitsPerMeter,palmRig));
    Store(next.dockContact,input.magWell.position,unitsPerMeter);Store(next.dockAxis,input.magWell.forward);
    Store(next.magazineTipWorld,output.magazineTip.position,unitsPerMeter);
    Store(next.magazineControllerTip,Add(output.magazineTip.position,input.dockControllerOffset),unitsPerMeter);
    next.sceneFrameFresh=sceneFresh;next.handsOwnOffhand=itemOwnsOffhand;next.neutralPending=neutralRequired;next.ownedHands=interactionOwned.load();
    Store(next.magazinePalm,ReloadGrip::Magazine(input.magazineHandValid?input.magazineHand:input.offhand,logicConfig).position,unitsPerMeter);
    Store(next.chestCenter,chest,unitsPerMeter);next.sceneHeldRef=sceneHeld.ref;next.sceneHeldCount=sceneHeldRounds;
    next.pocketFrameValid=input.pocketFrameValid;next.pocketContact=pocketContact;
    next.supplyZone=inventoryZone;next.supplyReady=supplyReady;next.supplyRelative=input.supplyRelative;
    for(unsigned side=0;side<PocketZones::Count(logicConfig.pockets);++side)Store(next.pocketCenters[side],PocketZones::Center(pocketFrame,logicConfig.pockets,side),unitsPerMeter);
    if(context.weaponWorld.valid&&snapshot.supported&&output.canCycle){
        Store(next.slideContactWorld,input.slideGrip.position,unitsPerMeter);
        Store(next.slidePullDirection,input.slideGrip.forward);
        next.slideContactReady=ReloadLogic::SlideContact(input,logicConfig);
    }
    next.sceneCandidateRef=sceneCandidateModel.ref;next.native=context;next.logic=output;next.tick=now;next.tracking=fresh;next.bridge=readView.load()!=nullptr;
    next.nativeModelPoseReady=renderedParts;next.nativeClipBone=actualParts?parts.clip:0;next.nativeClipMask=actualParts?parts.clipMask:0;
    next.pairedClipMask=pairedClipMask;std::memcpy(next.pairedClipShift,pairedClipShift,12);
    next.animationFrames=reloadCurve.frames;next.slideFrames[0]=reloadCurve.open[0];next.slideFrames[1]=reloadCurve.open[1];next.seating=magazines.seating.ref!=0;
    for(auto object:renderState.magazines)if(object){std::uintptr_t base=0;unsigned short draw=0;
        if(ReadPart(object+4,base)&&base&&ReadPart(base+0x58,draw)&&draw)++next.magazineDrawRecords;}
    if(heldVisual){
        const auto& source=*heldVisual;
        next.heldMagazineObject=next.heldMagazineRenderObject=static_cast<std::uint32_t>(source.object);
        next.heldMagazinePoseRef=source.ref;
        ReloadGame::Transform model{};
        if(NativeMagazine::Pose(source,model)){
            std::memcpy(next.heldMagazineWorld,model.position,12);
            std::memcpy(next.heldMagazineBasis,model.basis,36);
            next.magazineInstalledMaterial=source.weaponPart&&!source.fullEffect&&!source.borrowed;
            const auto wrist=SceneWrist(sceneAmmo.wrist[offhand]);
            if(sceneFresh&&wrist.valid&&source.gripHalfThickness>0){
                const auto palm=ReloadGrip::MagazinePalmCenter(wrist,unitsPerMeter,palmRig);
                const auto axis=MagazineLengthAxis(source);
                const auto normal=Scale(MagazineNormal(source,axis),oppositeFace?1.f:-1.f);
                const auto local=ReloadGrip::LocalPosition(model,palm);
                const bool latched=output.magazineLatched&&magazineDock.wristInReceiver.valid;
                const auto face=latched?magazineDock.face:ReloadGrip::MagazineFace{normal,
                    Add(local,Scale(normal,source.gripHalfThickness-ReloadGrip::Dot(local,normal)))};
                const auto expected=latched?Add(face.point,Scale(face.outward,-ReloadGrip::MagazinePalmClearance*unitsPerMeter)):face.point;
                const float distance=ReloadGrip::Dot(Add(local,Scale(expected,-1)),face.outward);
                const auto contact=ReloadGrip::WorldPosition(model,expected);
                const auto miss=Add(palm,Scale(contact,-1));
                const float cm=100.f/unitsPerMeter;
                next.magazineGripMeasured=true;
                next.magazineFaceGapCm=distance*cm;
                next.magazineGripErrorCm=std::sqrt(ReloadGrip::Dot(miss,miss))*cm;
                const auto sideModel=MagazineSide(source,output.heldSide);
                const Vec3 feed{sideModel.feedOffset[0],sideModel.feedOffset[1],sideModel.feedOffset[2]};
                next.magazineContactBelowCenterCm=-ReloadGrip::Dot(ReloadGrip::LocalPosition(model,contact),axis)*cm;
                next.magazinePalmBelowFeedCm=ReloadGrip::Dot(Add(feed,Scale(local,-1)),axis)*cm;
                Store(next.heldMagazinePalm,palm);Store(next.heldMagazineContact,contact);
            }
        }
    }else if(magazines.seating.ref)next.heldMagazineObject=next.heldMagazineRenderObject=static_cast<std::uint32_t>(magazines.seating.object);
    else if(sceneHeld.ref&&(context.gameplay||sceneTracking)){
        next.heldMagazineObject=static_cast<std::uint32_t>(sceneHeld.outlineObject?sceneHeld.outlineObject:sceneHeld.object);
        next.heldMagazineRenderObject=static_cast<std::uint32_t>(sceneHeld.object);
    }
    if(command.valid&&command.ejectedRounds){
        const auto ejection=EjectionPort(context,actualParts?&parts:nullptr,visibleRoot);
        pendingRound.command=command.id;pendingRound.pose=PoseOf(ejection);
        pendingRound.pose.position=Add(pendingRound.pose.position,Scale(Axis(ejection.basis,2),.018f));
        pendingRound.velocity=Add(Scale(Axis(ejection.basis,2),.9f),Scale(Axis(ejection.basis,1),.6f));
        if(ReloadProfiles::CartridgeFamily(context.weaponType)==1)
            pendingRound.velocity=Add(pendingRound.velocity,Scale(Axis(ejection.basis,0),-.62f));
        pendingRound.floor=context.bodyWorld.position[1]/unitsPerMeter;
    }
    next.physicalHandBridge=canonicalHand;Store(next.offhandWorld,input.offhand.position,unitsPerMeter);next.floorMagazine=floorMagazine;
    next.reloadButtonFresh=nativeButtonFresh;next.reloadButtonDown=nativeButton;
    next.mechanismButtonMode=input.mechanismMode;next.mechanismEligible=slidePriority;next.cylinderHiddenMask=cylinderRounds.hidden;
    next.chargingContact=chargingContact;
    next.foregripBlocked=releaseForegrip&&!ReloadProfiles::OneHandChargingHandle(context.weaponType);
    next.visual=Visual(output,input,now);
    if(ReloadProfiles::BreakAction(context.weaponType)){
        next.visual.magazine.visible=0;
        next.visual.pouchMagazine.visible=0;
    }
    if(!logicConfig.pockets.enabled&&handsFresh&&context.gameplay&&!context.busy&&handOwnership.zones[0].radius>0&&showHints){
        next.visual.enabled=enabled.load();next.visual.holster.visible=1;
        for(unsigned a=0;a<3;++a)next.visual.holster.center[a]=handOwnership.zones[0].center[a]*unitsPerMeter;
        next.visual.holster.radius=handOwnership.zones[0].radius*unitsPerMeter;
        next.visual.holster.color=handOwnership.candidateMask?0xD030EF80:0x9060B0C0;
    }
    if(!nativeMagazines&&output.valid&&!output.paused&&
       (context.dualMagazineEject||(session.native.weaponId==context.weaponId&&session.native.generation==context.generation))){
        ReloadVisual::Box dropped{};
        if(output.mechanism==ReloadLogic::Mechanism::Magazine&&beforeRelease.magInserted&&!output.magInserted){
            dropped=next.visual.magazine;dropped.visible=1;dropped.loaded=beforeRelease.magRounds>0;
            Store(dropped.center,Add(input.magWell.position,Scale(input.magWell.forward,-magazineLength*.5f)),unitsPerMeter);
            Store(dropped.basis,input.magWell.forward);Store(dropped.basis+3,input.magWell.up);
            Store(dropped.basis+6,Cross(input.magWell.up,input.magWell.forward));
        }else if(session.logic.holdingMagazine&&!output.holdingMagazine&&output.nativeCountWanted<=session.logic.nativeCountWanted)
            dropped=session.visual.magazine;
        if(dropped.visible){
            if(command.valid){pendingFalling=dropped;pendingFallingCommand=command.id;pendingFloor=context.bodyWorld.position[1];}
            else SpawnMagazine(dropped,context.bodyWorld.position[1],now);
        }
    }
    FallingVisual(next.visual,now);
    if(nativeMagazines){
        next.visual=NativeHints(output,input,now);next.visual.enabled=next.visual.enabled&&fresh;
        const int proxyHeld=magazines.Held();
        if(fresh)TestMagazineVisual(next.visual,output,proxyHeld>=0?&magazines.entries[proxyHeld].model:nullptr);
        next.persistentMagazines=magazines.Count();next.magazineErrors=magazines.failures;next.nativeMagazineReady=nativeReady;
        for(const auto& e:magazines.entries)if(e.model.ref&&e.model.fullEffect)++next.completeMagazineModels;
        next.nativeHeldVisible=magazines.Held()>=0;next.nativePouchVisible=magazines.pouch.ref!=0;
    }
    if(fresh)AmmoHints(next.visual,output,input,context.weaponHand);
    if(nativeMagazines&&!discrete&&((fresh&&output.valid&&!output.paused)||sceneTracking)){
        next.visual.outlines[0].visible=next.visual.outlines[2].visible=0;
        next.visual.enabled=enabled.load();next.visual.showHints=showHints;
        next.visual.pouch.visible=showHints&&!logicConfig.pockets.enabled;next.visual.pouch.radius=logicConfig.pouchRadius*unitsPerMeter;
        next.visual.pouch.color=chestContact?0x7060D99B:0x386DA58B;Store(next.visual.pouch.center,chest,unitsPerMeter);
        auto& label=next.visual.ammoLabels[17];Store(label.center,chest,unitsPerMeter);label.center[1]+=.07f*unitsPerMeter;
        if(!logicConfig.pockets.enabled)std::swprintf(label.text,96,L"\u0417\u0410\u041f\u0410\u0421: \u043e\u0442\u043f\u0443\u0441\u0442\u0438 \u043c\u0430\u0433\u0430\u0437\u0438\u043d \u0437\u0434\u0435\u0441\u044c");
    }

    WorldRoundVisual(next.visual,context,sceneAmmo,sceneFresh,time,NativeMagazine::LineClear,renderedParts?&parts:nullptr,renderedParts?&rendered:nullptr);
    UpdateCartridgeModels(context,time);
    std::uintptr_t movingRounds[4]{};
    if(context.gameplay&&!context.busy){
        if(const int slot=cartridges.Held();slot>=0)
            for(unsigned i=0;i<2;++i)if(cartridgeModels[slot][i].ref)movingRounds[i]=cartridgeModels[slot][i].object;
        for(unsigned i=0;i<2;++i)if(seatingShells.models[i].ref)movingRounds[2+i]=seatingShells.models[i].object;
    }
    NativeWeaponRender::PublishCartridges(movingRounds);
    next.tubeFeedSamples=tubeFeed.count;next.shellsFed=authoredShellsFed;next.cylinderFed=cylinderRoundsFed;
    next.cartridgeFingerAnchor=cartridgeFingerAnchor;
    for(unsigned i=0;i<2;++i)if(seatingShells.models[i].ref){
        ++next.seatingShellCount;
        next.cartridgeObjects[i]=static_cast<std::uint32_t>(seatingShells.models[i].object);
    }
    if(const int held=cartridges.Held();held>=0){
        const auto& entry=cartridges.entries[held];
        next.cartridgeObjects[0]=next.cartridgeObjects[1]=0;
        for(int i=0;i<entry.rounds;++i){
            const auto& cartridge=cartridgeModels[held][i];
            const auto pose=HandCartridge(entry,i);
            if(i==0)std::memcpy(next.heldMagazineWorld,pose.position,12);
            if(NativeMagazine::Current(cartridge)){
                next.cartridgeObjects[i]=static_cast<std::uint32_t>(cartridge.object);
                ++next.nativeHeldCartridges;
                if(cartridge.cartridgeBind[0]||cartridge.cartridgeBind[1]||cartridge.cartridgeBind[2])++next.authoredHeldCartridges;
            }else if(output.holdingMagazine&&fresh&&!ReloadProfiles::BreakAction(entry.type)){
                auto& box=i?next.visual.extraCartridge:next.visual.magazine;
                std::memcpy(box.center,pose.position,12);std::memcpy(box.basis,pose.basis,36);
                box.visible=1;box.cartridge=1;box.color=logicConfig.tubeLoading?0xFF91382C:0xFFAF8A55;
                box.halfExtents[0]=(logicConfig.tubeLoading?.0325f:.017f)*unitsPerMeter;
                box.halfExtents[1]=box.halfExtents[2]=(logicConfig.tubeLoading?.009f:.006f)*unitsPerMeter;
                next.visual.enabled=true;
            }
        }
        next.nativeHeldVisible=next.nativeHeldCartridges>0;
    }
    if(reloadPrompts&&fresh&&output.valid&&!output.paused&&output.holdingMagazine&&!output.magazineLatched){
        auto& label=next.visual.ammoLabels[16];Store(label.center,input.offhand.position,unitsPerMeter);label.center[1]+=.1f*unitsPerMeter;
        std::swprintf(label.text,96,L"%ls: STORE | GRIP: DROP",offhand?L"A":L"X");
    }
    if(output.magazineLatched&&reloadPrompts){next.visual.labels[0].prompt=ReloadVisual::Prompt::None;
        auto& label=next.visual.ammoLabels[0];Store(label.center,input.magWell.position,unitsPerMeter);label.center[1]+=.1f*unitsPerMeter;
        lstrcpyW(label.text,discrete?L"Release GRIP to insert cartridge":L"Release GRIP to seat magazine");}
    next.discardedRounds=looseRounds.serial;next.firedCasings=firedCasings;next.fallbackCasings=spentCasings.serial;next.slideFraction=pull;
    for(const auto& entry:looseRounds.entries)if(entry.live&&time<entry.expires)++next.activeDebris;
    for(const auto& entry:spentCasings.entries)if(entry.live&&time<entry.expires)++next.activeDebris;
    if(logicConfig.pockets.enabled&&enabled.load()&&sceneFresh&&sceneAmmo.gameplay&&input.pocketFrameValid){
        next.visual.pouch.visible=next.visual.pouchMagazine.visible=0;next.visual.ammoLabels[17]={};
        if(next.visual.labels[0].prompt==ReloadVisual::Prompt::Take)next.visual.labels[0].prompt=ReloadVisual::Prompt::None;
        for(unsigned side=0;side<PocketZones::Count(logicConfig.pockets);++side){const auto p=PocketZones::Center(pocketFrame,logicConfig.pockets,side);
            if(logicConfig.pockets.confirmation&&!logicConfig.pockets.sidePouches&&side)continue;
            int nearHand=-1;Vec3 handPoint{};float best=.37f*.37f;
            for(unsigned h=0;h<2;++h)if(sceneAmmo.wrist[h].valid&&((sceneAmmo.freeHands|sceneAmmo.stowableHands)&(1u<<h))){
                Pose palm{};if(sharedPouch&&!SolvedPalm(sceneAmmo,sceneFresh,h,palm))continue;
                const auto& w=sceneAmmo.wrist[h];auto position=sharedPouch?palm.position:ReloadGrip::Palm(w.basis,w.position,h).position;
                float target[3]{};if(!sharedPouch&&PhysicalHandBridge::Position(physicalHands,static_cast<std::uint32_t>(context.player),h,now,target))
                    position={target[0],target[1],target[2]};
                const auto d=Add(position,Scale(p,-1));const float distance=d.x*d.x+d.y*d.y+d.z*d.z;
                if(distance<best){best=distance;nearHand=int(h);handPoint=position;}}
            const bool nativeStow=nearHand>=0&&(sceneAmmo.stowableHands&(1u<<nearHand));
            const bool ready=nativeStow&&handsFresh&&(handOwnership.candidateMask&(1u<<nearHand));
            const bool visible=showHints&&logicConfig.pockets.hints&&magazinePocketHints;
            if(logicConfig.pockets.sidePouches){auto& pouch=next.visual.sidePouches[side];
                pouch.visible=visible;Store(pouch.center,p,unitsPerMeter);
                const auto right=Cross(pocketFrame.up,pocketFrame.forward);
                Store(pouch.basis,right);Store(pouch.basis+3,pocketFrame.up);Store(pouch.basis+6,pocketFrame.forward);
                pouch.halfExtents[0]=.065f*unitsPerMeter;pouch.halfExtents[1]=(sharedPouch?.06f:.075f)*unitsPerMeter;pouch.halfExtents[2]=.03f*unitsPerMeter;
                pouch.color=ready?0xC060E9A5:nearHand>=0?0xB092C7DA:0x906F7F88;
            }else{auto& marker=next.visual.pockets[side];marker.visible=visible&&nearHand>=0;
                marker.radius=logicConfig.pockets.markerRadius*unitsPerMeter;Store(marker.center,p,unitsPerMeter);
                marker.color=ready?0xC060E9A5:0x5092C7DA;}
            if(visible){next.visual.enabled=1;next.visual.showHints=showHints;}
            if(visible&&nearHand>=0&&!sharedPouch){auto& label=next.visual.pocketLabels[side];
                Store(label.center,handPoint,unitsPerMeter);label.center[1]+=.08f*unitsPerMeter;
                const bool carrying=sceneHeld.ref||output.holdingMagazine;
                const wchar_t* action=nativeStow?(logicConfig.pockets.confirmation?(nearHand?L"A  Stow weapon":L"X  Stow weapon"):L"Release GRIP to store"):
                    carrying?L"Release GRIP to drop":trackedInventory?L"":output.canTakeAmmo?L"Hold GRIP  Take magazine":output.valid?L"No spare ammunition":L"";
                if(nativeStow&&!ready)action=L"Hold near pouch";
                lstrcpyW(label.text,action);}
        }
        if(sharedPouch&&next.visual.sidePouches[0].visible)
            SharedPouchVisual(next.visual,sceneAmmo,sceneFresh,output,unsigned(offhand),
                handsFresh?handOwnership.candidateMask:0u,sceneHeld.ref||output.holdingMagazine);
    }
    if(trackedInventory){
        if(next.visual.labels[0].prompt==ReloadVisual::Prompt::Take)next.visual.labels[0].prompt=ReloadVisual::Prompt::None;
        next.visual.pouch.visible=showHints&&pouchEligible;
        if(pouchEligible){
            Store(next.visual.pouch.center,supplyHand,unitsPerMeter);
            next.visual.pouch.radius=.065f*unitsPerMeter;
            if(showHints&&reloadPrompts){
                auto& label=next.visual.ammoLabels[17];
                Store(label.center,Add(supplyHand,{0,.08f,0}),unitsPerMeter);
                lstrcpyW(label.text,discrete?L"Hold GRIP  Take round":L"Hold GRIP  Take magazine");
            }
        }
    }
    if(fresh&&!supportGripBlocked&&output.valid&&!output.paused){
        if(logicConfig.gripInstalledMagazine&&nativeMagazines&&output.magInserted&&!output.holdingMagazine){Store(next.zones[0].center,magazineContact);next.zones[0].radius=magazineRadius;next.zones[0].handMask=offhandMask;}
        if(output.canTakeAmmo&&!trackedInventory&&!logicConfig.pockets.enabled){Store(next.zones[0].center,output.pouchCenter);next.zones[0].radius=logicConfig.pouchRadius;next.zones[0].handMask=offhandMask;}
        if(wellEligible&&!slideEligible){Store(next.zones[1].center,magazineContact);next.zones[1].radius=magazineRadius;next.zones[1].handMask=offhandMask;}
        else if(logicConfig.trackedSlideGrip&&slideEligible){Store(next.zones[1].center,slideHand);
            next.zones[1].radius=logicConfig.chargingHandle?logicConfig.slideRadius:.065f;next.zones[1].handMask=offhandMask;}
        else if(!logicConfig.trackedSlideGrip&&slidePriority&&(output.canCycle||output.canCloseAction)){Store(next.zones[1].center,input.slideGrip.position);next.zones[1].radius=logicConfig.slideRadius;next.zones[1].handMask=offhandMask;}
        else if(logicConfig.gripInstalledMagazine&&nativeMagazines&&output.magInserted){Store(next.zones[1].center,magazineContact);next.zones[1].radius=magazineRadius;next.zones[1].handMask=offhandMask;}
        if(floorCartridge>=0){Store(next.zones[0].center,input.offhand.position);next.zones[0].radius=.18f;next.zones[0].handMask=offhandMask;}
        if(nativeMagazines&&floorMagazine>=0){ReloadGame::Transform p{};if(NativeMagazine::Pose(magazines.entries[floorMagazine].model,p)){
            Store(next.zones[0].center,input.offhand.position);
            next.zones[0].radius=.18f;next.zones[0].handMask=offhandMask;}}
        // Both modules arbitrate pocket contact at the same solved palm.
        // Publish a real pocket whenever supply is available, never the old
        // chest source, so a stored weapon cannot steal a magazine draw.
        if(trackedInventory&&pouchEligible){
            Store(next.zones[0].center,supplyHand);
            next.zones[0].radius=.10f;
            next.zones[0].handMask=offhandMask|(priorityBelt&&supplyReady?InteractionBridge::PrioritySupply:0u);
        }
        else if(!trackedInventory&&logicConfig.pockets.enabled&&output.canTakeAmmo&&!input.supplyBlocked){Store(next.zones[0].center,chest);next.zones[0].radius=supplyPocket.radius;next.zones[0].handMask=offhandMask;}
    }
    if(!trackedInventory&&!sharedPouch&&logicConfig.pockets.confirmation&&pocketContact>=0&&output.canTakeAmmo&&!output.holdingMagazine){
        auto& label=next.visual.pocketLabels[preferredPocket];next.visual.enabled=enabled.load()&&fresh;next.visual.showHints=showHints;
        Store(label.center,input.offhand.position,unitsPerMeter);label.center[1]+=.08f*unitsPerMeter;
        lstrcpyW(label.text,logicConfig.supplyConfirmation?L"GRIP + A  Take magazine":L"GRIP  Take magazine");
    }
    if(!interactionGeometry){
        next.visual.pouch.visible=next.visual.holster.visible=false;
        if(!logicConfig.pockets.confirmation)for(auto& pocket:next.visual.pockets)pocket.visible=false;
    }
    auto guideHand=input.offhand;guideHand.position=slideHand;
    ContextCards(next,sceneAmmo,sceneFresh,output,unsigned(offhand),handsFresh?handOwnership.candidateMask:0u,&guideHand,floorMagazine,
        snapshot.mechanism==ReloadLogic::Mechanism::Revolver||snapshot.shellLoading?&input.slideGrip:nullptr);
    using Action=VRContextUI::Action;using Key=VRContextUI::Key;
    auto& hint=next.contextUI.hint;
    if(!hint.ref&&sceneCandidate>=0&&!sceneHeld.ref){
        const auto& candidate=sceneAmmo.items[sceneCandidate];
        hint.ref=candidate.ref;hint.primary=Action::Collect;hint.key[0]=Key::Grip;hint.nativeOwner=unsigned(offhand)+1;
        wchar_t name[64]{};
        ItemCaption::Get(executable,candidate.type,name,partRead);
        lstrcpynW(hint.caption[0],name[0]?name:L"Ammunition",160);
    }
    if(floorCartridge>=0&&!output.holdingMagazine&&!sceneHeld.ref){
        hint={};hint.ref=0xfffe0000u+unsigned(floorCartridge);hint.primary=Action::Collect;hint.key[0]=Key::Grip;hint.nativeOwner=unsigned(offhand)+1;
        Store(hint.position,cartridges.entries[floorCartridge].pose.position,unitsPerMeter);hint.position[1]+=.08f*unitsPerMeter;
        wchar_t name[64]{};ItemCaption::Get(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),context.weaponType,name,[](auto at,auto& v){return ReadPart(at,v);});
        std::swprintf(hint.caption[0],160,L"Collect cartridge - %ls",name[0]?name:L"weapon");next.contextUI.pouch.valid=0;
    }
    if(!logicConfig.bodyPouches&&!trackedInventory){next.visual.pouch.visible=0;next.visual.ammoLabels[17]={};}
    AcquireSRWLockExclusive(&stateLock);session=next;ReleaseSRWLockExclusive(&stateLock);
    if(nativeMagazines){
        static unsigned previous=~0u;
        const unsigned signature=unsigned(output.state)|(unsigned(output.holdingMagazine)<<8)|(unsigned(output.autoMagazinePending)<<9)|
            (unsigned(output.paused)<<10)|(unsigned(canonicalHand)<<11)|(unsigned(floorMagazine+1)<<16);
        if(signature!=previous){previous=signature;char line[256];std::snprintf(line,sizeof(line),
            "Reload state=%u held=%d rounds=%d pending=%d paused=%d handBridge=%d floor=%d hand=(%.2f,%.2f,%.2f) head=(%.2f,%.2f,%.2f)",
            unsigned(output.state),int(output.holdingMagazine),output.heldMagRounds,int(output.autoMagazinePending),int(output.paused),int(canonicalHand),floorMagazine,
            input.offhand.position.x,input.offhand.position.y,input.offhand.position.z,input.head.position.x,input.head.position.y,input.head.position.z);Log(line);}
    }
    if(output.valid&&snapshot.supported&&(!nativeMagazines||!command.valid)){
        if(output.mechanism==ReloadLogic::Mechanism::Magazine)ReloadGame::SetMagazinePresent(
            (output.magInserted&&!magazines.seating.ref&&!(nativeMagazines&&output.state==ReloadLogic::State::RemovingMagazine&&magazines.extraction.ref)));
        if(nativeMagazines)RememberMagazine(context,output.magInserted);
    }
    // Once acquired, preserve the native guard while tracking is temporarily
    // lost; the FSM pauses instead of allowing vanilla auto-reload to take over.
    return enabled.load()&&output.valid&&snapshot.supported;
}
void OnCommit(std::uint64_t id,bool applied,void*) {
    if(pendingRound.command==id){
        if(applied){
            const auto port=CartridgeTransform(pendingRound.pose);
            if(nativeMagazines){
                const unsigned slot=looseRounds.serial%LooseRounds::World::Capacity;
                auto& round=looseRoundModels[slot];if(round.ref)NativeMagazine::Destroy(round);
                if(NativeMagazine::CreateCartridge(session.native.weaponType,port,round,false,unitsPerMeter)){
                    const bool rifle=ReloadProfiles::CartridgeFamily(session.native.weaponType)==1;
                    looseRounds.SpawnSpent(pendingRound.pose,pendingRound.velocity,pendingRound.floor,GetTickCount64(),
                        rifle?6.f:12.f,rifle?.095f:0.f,session.native.weaponType);
                }else looseRounds.Spawn(pendingRound.pose,pendingRound.velocity,pendingRound.floor,GetTickCount64(),session.native.weaponType);
            }else looseRounds.Spawn(pendingRound.pose,pendingRound.velocity,pendingRound.floor,GetTickCount64(),session.native.weaponType);
        }
        pendingRound={};
    }
    const auto& action=session.logic.command;
    const int seatedCartridges=cartridges.pending.id==id&&cartridges.pending.slot>=0?
        action.count-action.expectedCount:0;
    if(pendingTube.command==id){
        if(applied&&seatedCartridges>0&&seatedCartridges<=2){
            ClearSeatingShells();
            const auto slot=cartridges.pending.slot;
            const auto& held=cartridges.entries[slot];
            seatingShells.weapon=session.native.weaponId;seatingShells.generation=session.native.generation;
            seatingShells.cylinder=pendingTube.cylinder;seatingShells.born=GetTickCount64();
            for(int i=0;i<seatedCartridges;++i){
                if(!pendingTube.feeds[i].count)continue;
                const int round=held.rounds-seatedCartridges+i;
                seatingShells.feeds[i]=pendingTube.feeds[i];
                seatingShells.starts[i]=ReloadGrip::RelativeTo(pendingTube.weapon,HandCartridge(held,round));
                seatingShells.models[i]=cartridgeModels[slot][round];cartridgeModels[slot][round]={};
            }
        }
        pendingTube={};
    }
    cartridges.Commit(id,applied);
    if(applied&&seatedCartridges>0){
        if(session.logic.mechanism==ReloadLogic::Mechanism::Revolver||logicConfig.tubeLoading)ReloadAudio::PlayCartridges(seatedCartridges);
        else ReloadAudio::PlayInsert();
    }
    if(nativeMagazines&&session.logic.mechanism==ReloadLogic::Mechanism::Magazine){const bool ejected=pendingMagazineRelease==id;if(ejected)pendingMagazineRelease=0;
        const bool inserted=!session.logic.command.stowMagazine&&magazines.pending.command==id&&magazines.pending.remove&&magazines.pending.slot>=0&&magazines.entries[magazines.pending.slot].held;
        magazines.Commit(id,applied);if(applied&&ejected)ReloadAudio::Play(ReloadAudio::Effect::MagazineRelease);if(applied&&inserted&&!magazines.seating.ref)ReloadAudio::PlayInsert();
        if(applied){ReloadGame::SetMagazinePresent(session.logic.magInserted&&!magazines.seating.ref);RememberMagazine(session.native,session.logic.magInserted);}}
    engine.Acknowledge(id,applied);if(applied)++accepted;else ++refused;
    if(applied&&pendingMagazineLogic.id==id&&!pendingMagazineLogic.before.holdingMagazine&&
       session.logic.holdingMagazine&&!action.cosmeticEjection&&
       (action.worldMagazine||session.logic.heldFromReserve||action.reserve<action.expectedReserve||action.testGrantedRounds))
        ReloadAudio::PlayPickup();
    if(id==pendingFallingCommand){
        if(applied){SpawnMagazine(pendingFalling,pendingFloor,GetTickCount());
            AcquireSRWLockExclusive(&stateLock);FallingVisual(session.visual,GetTickCount());ReleaseSRWLockExclusive(&stateLock);}
        pendingFalling={};pendingFallingCommand=0;
    }
    if(!applied){
        AcquireSRWLockExclusive(&stateLock);
        if(pendingMagazineLogic.id==id){
            session.logic=pendingMagazineLogic.before;session.logic.command={};
            if(session.logic.holdingMagazine){
                const unsigned offhand=1u<<(1-session.native.weaponHand);
                session.ownedHands|=offhand;interactionOwned.fetch_or(offhand);
            }
        }
        session.visual.enabled=0;
        ReleaseSRWLockExclusive(&stateLock);
    }
    if(pendingMagazineLogic.id==id)pendingMagazineLogic={};
}
bool __cdecl ReadVisual(ReloadVisual::View* view,ReloadVisual::VisualState* visual,void*) {
    const auto reader=readView.load();if(!reader||!view||!visual)return false;
    CameraReload::View native{};if(!reader(&native))return false;
    AcquireSRWLockShared(&stateLock);
    const bool visible=session.visual.enabled&&GetTickCount()-session.tick<=150;
    if(visible)*visual=session.visual;
    ReleaseSRWLockShared(&stateLock);
    if(!visible)return false;
    std::memcpy(view->basis,native.basis,sizeof(view->basis));std::memcpy(view->position,native.position,sizeof(view->position));
    std::memcpy(view->fov,native.fov,sizeof(view->fov));view->tick=native.tick;view->generation=native.generation;view->valid=native.valid;
    visual->showHints=0; // Geometry still draws. All gameplay instructions use the stock action row.
    return true;
}
const char* StateName(ReloadLogic::State state) {
    switch(state){
        case ReloadLogic::State::Ready:return "ready";
        case ReloadLogic::State::MagazineOut:return "magazine_out";
        case ReloadLogic::State::HoldingMagazine:return "holding_magazine";
        case ReloadLogic::State::InsertingMagazine:return "inserting_magazine";
        case ReloadLogic::State::NeedsChamber:return "needs_chamber";
        case ReloadLogic::State::HoldingSlide:return "holding_slide";
        case ReloadLogic::State::CylinderOpen:return "cylinder_open";
        case ReloadLogic::State::HoldingRound:return "holding_round";
        case ReloadLogic::State::InsertingRound:return "inserting_round";
        case ReloadLogic::State::HoldingCylinder:return "holding_cylinder";
        default:return "unavailable";
    }
}
void __cdecl DrawCaptureOverlay(IDirect3DDevice9* device,IDirect3DSurface9* backbuffer) {
    ReloadVisual::View view{};ReloadVisual::VisualState visual{};
    if(ReadVisual(&view,&visual,nullptr))ReloadVisual::DrawCapture(device,backbuffer,view,visual);
}
void Status(const char* phase) {
    AcquireSRWLockShared(&stateLock);const auto copy=session;ReleaseSRWLockShared(&stateLock);
    const auto game=ReloadGame::Snapshot();const auto visual=ReloadVisual::Snapshot();
    std::wstring path,temporary;FILE* file=RuntimePaths::OpenStatus(folder,L"reload-status.json",path,temporary);if(!file)return;
    const auto boolean=[](bool value){return value?"true":"false";};
    std::fprintf(file,"{\"version\":\"reload-0.3\",\"pid\":%lu,\"updatedTick\":%lu,\"phase\":\"%s\",\"enabled\":%s,\"debugMode\":%s,\"hookInstalled\":%s,\"managed\":%s,",
        GetCurrentProcessId(),GetTickCount(),phase,boolean(enabled.load()),boolean(debugMode.load()),boolean(game.installed),boolean(game.managed));
    std::fprintf(file,"\"reloadProfile\":\"%s\",",ReloadProfiles::ForType(copy.native.weaponType,copy.native.detachableUpgrade).name);
    std::fprintf(file,"\"reloadButtonFresh\":%s,\"reloadButtonDown\":%s,\"mechanismButtonMode\":%s,\"mechanismEligible\":%s,\"chargingContact\":%s,\"cylinderHiddenMask\":%u,",
        boolean(copy.reloadButtonFresh),boolean(copy.reloadButtonDown),boolean(copy.mechanismButtonMode),boolean(copy.mechanismEligible),boolean(copy.chargingContact),copy.cylinderHiddenMask);
    std::fprintf(file,"\"nativeWeaponParts\":%s,\"nativePoseBridge\":%s,\"nativeSlidePoses\":%lu,\"nativeMagazineDraws\":%lu,\"reloadAnimationFrames\":%u,\"reloadSlideFrames\":[%u,%u],\"magazineSeating\":%s,",
        boolean(nativeWeaponParts),boolean(nativePoseBridge.load()),NativeWeaponRender::slideDraws.load(),NativeWeaponRender::magazineDraws.load(),copy.animationFrames,copy.slideFrames[0],copy.slideFrames[1],boolean(copy.seating));
    std::fprintf(file,"\"nativeClipMask\":%u,",copy.nativeClipMask);
    std::fprintf(file,"\"nativeModelPoseReady\":%s,\"nativeClipBone\":%u,",boolean(copy.nativeModelPoseReady),copy.nativeClipBone);
    std::fprintf(file,"\"testFloorMagazine\":%s,\"slideTravelMeters\":%.4f,\"discardedRoundVisuals\":%u,",boolean(logicConfig.testFloorMagazine),copy.logic.slideTravel,copy.discardedRounds);
    std::fprintf(file,"\"animateShotSlide\":%s,\"nativeShotCasings\":%s,\"slideInteriorCover\":%s,\"firedCasings\":%u,\"slideRenderFraction\":%.4f,\"interiorDraws\":%lu,",
        boolean(animateShotSlide),boolean(nativeShotCasings),boolean(slideInteriorCover),copy.firedCasings,copy.slideFraction,NativeWeaponRender::interiorDraws.load());
    std::fprintf(file,"\"nativeMagazineHullSetups\":%lu,",NativeMagazinePhysics::hulls.load());
    std::fprintf(file,"\"nativeHeldCartridges\":%u,\"authoredHeldCartridges\":%u,\"tubeFeedSamples\":%u,\"seatingShells\":%u,\"shellsFed\":%u,\"cylinderFed\":%u,\"cartridgeFingerAnchor\":%s,\"activeDebris\":%u,",
        copy.nativeHeldCartridges,copy.authoredHeldCartridges,copy.tubeFeedSamples,copy.seatingShellCount,copy.shellsFed,copy.cylinderFed,boolean(copy.cartridgeFingerAnchor),copy.activeDebris);
    std::fprintf(file,"\"magazineDrawRecords\":%u,\"fallbackCasings\":%u,",copy.magazineDrawRecords,copy.fallbackCasings);
    std::fprintf(file,"\"testButtonInsert\":%s,\"physicalHandBridge\":%s,\"floorMagazineCandidate\":%d,\"offhandWorld\":[%.3f,%.3f,%.3f],",
        boolean(logicConfig.testButtonInsert),boolean(copy.physicalHandBridge),copy.floorMagazine,
        copy.offhandWorld[0],copy.offhandWorld[1],copy.offhandWorld[2]);
    std::fprintf(file,"\"testAutoMagazine\":%s,\"testMagazineProxy\":%s,\"magazinePickupRadiusMeters\":%.3f,\"autoMagazinePending\":%s,\"autoMagazineAttached\":%s,",
        boolean(logicConfig.testAutoMagazine),boolean(testMagazineProxy),magazinePickupRadius,boolean(copy.logic.autoMagazinePending),boolean(copy.logic.autoMagazineAttached));
    std::fprintf(file,"\"testInfiniteMagazines\":%s,\"magazineCapacity\":%d,",boolean(logicConfig.testInfiniteMagazines),copy.logic.magCapacity);
    std::fprintf(file,"\"nativeAutomaticMagazines\":%s,",boolean(nativeAutomaticMagazines));
    std::fprintf(file,"\"nativeMagazines\":%s,\"nativeMagazineReady\":%s,\"persistentMagazines\":%u,\"magazineModelErrors\":%u,",
        boolean(nativeMagazines),boolean(copy.nativeMagazineReady),copy.persistentMagazines,copy.magazineErrors);
    std::fprintf(file,"\"completeMagazineModels\":%u,",copy.completeMagazineModels);
    std::fprintf(file,"\"magazineHandValid\":%s,\"magazinePalmWorld\":[%.3f,%.3f,%.3f],\"chestWorld\":[%.3f,%.3f,%.3f],\"chestRadiusMeters\":%.3f,",
        boolean(copy.magazineHandValid),copy.magazinePalm[0],copy.magazinePalm[1],copy.magazinePalm[2],copy.chestCenter[0],copy.chestCenter[1],copy.chestCenter[2],logicConfig.pouchRadius);
    std::fprintf(file,"\"sceneAmmoHeldRef\":%u,\"sceneAmmoHeldRounds\":%u,\"sceneAmmoCandidateRef\":%u,",copy.sceneHeldRef,copy.sceneHeldCount,copy.sceneCandidateRef);
    std::fprintf(file,"\"sceneFrameFresh\":%s,\"sceneAmmoActive\":%s,\"handsOwnOffhand\":%s,\"neutralRequired\":%s,\"reloadOwnedHands\":%u,",
        boolean(copy.sceneFrameFresh),boolean(copy.sceneAmmoActive),boolean(copy.handsOwnOffhand),boolean(copy.neutralPending),copy.ownedHands);
    std::fprintf(file,"\"pocketFrameValid\":%s,\"pocketContact\":%d,\"pocketRadiusMeters\":%.3f,\"pocketsVisible\":[%u,%u],\"pocketWorld\":[[%.3f,%.3f,%.3f],[%.3f,%.3f,%.3f]],",
        boolean(copy.pocketFrameValid),copy.pocketContact,logicConfig.pockets.radius,copy.visual.pockets[0].visible||copy.visual.sidePouches[0].visible,copy.visual.pockets[1].visible||copy.visual.sidePouches[1].visible,
        copy.pocketCenters[0][0],copy.pocketCenters[0][1],copy.pocketCenters[0][2],copy.pocketCenters[1][0],copy.pocketCenters[1][1],copy.pocketCenters[1][2]);
    std::fprintf(file,"\"ammoSupplyZone\":%u,\"ammoSupplyReady\":%s,\"ammoHandRelativeToHead\":[%.3f,%.3f,%.3f],",
        unsigned(copy.supplyZone),boolean(copy.supplyReady),copy.supplyRelative.x,copy.supplyRelative.y,copy.supplyRelative.z);
    std::fprintf(file,"\"reloadPrompt\":%u,\"outlineTargets\":[%u,%u],\"magWellWorld\":[%.3f,%.3f,%.3f],",
        unsigned(copy.visual.labels[0].prompt),0u,0u,
        copy.visual.magazineWell.center[0],copy.visual.magazineWell.center[1],copy.visual.magazineWell.center[2]);
    std::fprintf(file,"\"magazineContour\":%u,\"receiverContour\":%u,\"heldMagazineWorld\":[%.3f,%.3f,%.3f],\"feedTipWorld\":[%.3f,%.3f,%.3f],",
        copy.visual.outlines[0].visible,copy.visual.outlines[1].visible,
        copy.heldMagazineWorld[0],copy.heldMagazineWorld[1],copy.heldMagazineWorld[2],
        copy.visual.feedTip.center[0],copy.visual.feedTip.center[1],copy.visual.feedTip.center[2]);
    std::fprintf(file,"\"magazinePalmBelowFeedCm\":%.3f,\"magazineContactBelowCenterCm\":%.3f,",
        copy.magazinePalmBelowFeedCm,copy.magazineContactBelowCenterCm);
    std::fprintf(file,"\"dockedTargetPalmWorld\":[%.3f,%.3f,%.3f],",
        copy.dockedTargetPalm[0],copy.dockedTargetPalm[1],copy.dockedTargetPalm[2]);
    std::fprintf(file,"\"magazineGripMeasured\":%s,\"magazineInstalledMaterial\":%s,\"magazineGripErrorCm\":%.3f,\"magazineFaceGapCm\":%.3f,",
        boolean(copy.magazineGripMeasured),boolean(copy.magazineInstalledMaterial),copy.magazineGripErrorCm,copy.magazineFaceGapCm);
    std::fprintf(file,"\"heldMagazinePalmWorld\":[%.3f,%.3f,%.3f],\"heldMagazineContactWorld\":[%.3f,%.3f,%.3f],\"heldMagazineBasis\":[",
        copy.heldMagazinePalm[0],copy.heldMagazinePalm[1],copy.heldMagazinePalm[2],
        copy.heldMagazineContact[0],copy.heldMagazineContact[1],copy.heldMagazineContact[2]);
    for(unsigned a=0;a<9;++a)std::fprintf(file,"%s%.5f",a?",":"",copy.heldMagazineBasis[a]);
    std::fputs("],",file);
    std::fprintf(file,"\"weaponHand\":%d,\"pouchVisible\":%s,\"magazineVisible\":%s,\"holsterVisible\":%s,\"slideWorld\":[%.3f,%.3f,%.3f],",
        copy.native.weaponHand,boolean(copy.visual.pouch.visible||copy.nativePouchVisible),boolean(copy.visual.magazine.visible||copy.nativeHeldVisible),boolean(copy.visual.holster.visible),
        copy.visual.slide.center[0],copy.visual.slide.center[1],copy.visual.slide.center[2]);
    std::fprintf(file,"\"magazineLatched\":%s,\"dockedWrist\":%s,\"dockContactWorld\":[%.3f,%.3f,%.3f],\"dockAxisWorld\":[%.4f,%.4f,%.4f],\"magazineTipWorld\":[%.3f,%.3f,%.3f],\"magazineControllerTipWorld\":[%.3f,%.3f,%.3f],",
        boolean(copy.logic.magazineLatched),boolean(copy.dockedWrist.valid),copy.dockContact[0],copy.dockContact[1],copy.dockContact[2],
        copy.dockAxis[0],copy.dockAxis[1],copy.dockAxis[2],copy.magazineTipWorld[0],copy.magazineTipWorld[1],copy.magazineTipWorld[2],
        copy.magazineControllerTip[0],copy.magazineControllerTip[1],copy.magazineControllerTip[2]);
    std::fprintf(file,"\"slideContactWorld\":[%.3f,%.3f,%.3f],\"slidePullDirection\":[%.5f,%.5f,%.5f],\"slideContactReady\":%s,",
        copy.slideContactWorld[0],copy.slideContactWorld[1],copy.slideContactWorld[2],
        copy.slidePullDirection[0],copy.slidePullDirection[1],copy.slidePullDirection[2],boolean(copy.slideContactReady));
    std::fprintf(file,"\"operation\":%d,\"manualCycle\":%s,\"actionOpen\":%s,\"canTakeAmmo\":%s,\"canCycle\":%s,",
        copy.native.operation,boolean(copy.native.operation==1),boolean(copy.logic.actionOpen),boolean(copy.logic.canTakeAmmo),boolean(copy.logic.canCycle));
    std::fprintf(file,"\"availability\":\"%s\",\"weaponType\":%d,\"state\":\"%s\",\"trackingFresh\":%s,\"supported\":%s,\"gameplay\":%s,\"busy\":%s,",
        ReloadGame::AvailabilityName(copy.native.availability),copy.native.weaponType,StateName(copy.logic.state),boolean(copy.tracking),boolean(copy.native.supported),boolean(copy.native.gameplay),boolean(copy.native.busy));
    std::fprintf(file,"\"player\":\"0x%08lx\",\"weapon\":\"0x%08lx\",\"generation\":%llu,\"nativeCount\":%d,\"nativeReserve\":%d,\"nativeChamber\":%s,",
        static_cast<unsigned long>(copy.native.player),static_cast<unsigned long>(copy.native.weapon),static_cast<unsigned long long>(copy.native.generation),copy.native.count,copy.native.reserve,boolean(copy.native.chamber));
    std::fprintf(file,"\"magInserted\":%s,\"magRounds\":%d,\"chamberRounds\":%d,\"heldMagRounds\":%d,\"logicalReserve\":%d,\"paused\":%s,\"fireAllowed\":%s,",
        boolean(copy.logic.magInserted),copy.logic.magRounds,copy.logic.chamberRounds,copy.logic.heldMagRounds,copy.logic.reserve,boolean(copy.logic.paused),boolean(copy.logic.fireAllowed));
    std::fprintf(file,"\"pairedMagazinesEnabled\":%s,\"pairedMagazine\":%s,\"activeMagazineSide\":%u,\"parkedMagazineRounds\":%d,\"heldMagazineSide\":%u,\"heldMagazineBanks\":[%d,%d],",
        boolean(pairedMagazines),boolean(copy.logic.pairedMagazine),copy.logic.magazineSide,copy.logic.otherBankRounds,copy.logic.heldSide,
        copy.logic.heldBanks[0],copy.logic.heldBanks[1]);
    std::fprintf(file,"\"committed\":%lu,\"commitRejected\":%lu,\"blockedReload\":%lu,\"blockedChamber\":%lu,\"observedShots\":%lu,\"gameFrames\":%lu,\"inputFrames\":%lu,",
        accepted.load(),refused.load(),game.blockedReload,game.blockedChamber,game.shots,game.playerFrames,inputFrames.load());
    std::fprintf(file,"\"debugQueued\":%lu,\"debugConsumed\":%lu,\"debugLastAction\":%u,\"weaponPoseValid\":%s,\"headPoseValid\":%s,\"leftWristPoseValid\":%s,",
        debugQueued.load(),debugConsumed.load(),debugLastAction.load(),boolean(copy.native.weaponWorld.valid),boolean(copy.native.headWorld.valid),boolean(copy.native.wristWorld[0].valid));
    std::fprintf(file,"\"visualInstalled\":%s,\"visualFrames\":%llu,\"magazineDraws\":%llu,\"hintDraws\":%llu,\"visualErrors\":%llu,\"visualLastResult\":%ld,\"renderViewBridge\":%s}\n",
        boolean(visual.installed),static_cast<unsigned long long>(visual.framesDrawn),static_cast<unsigned long long>(visual.magazinesDrawn),
        static_cast<unsigned long long>(visual.hintsDrawn),static_cast<unsigned long long>(visual.errors),static_cast<long>(visual.lastResult),boolean(copy.bridge));
    std::fclose(file);RuntimePaths::PublishStatus(temporary,path);
}
float Number(const wchar_t* path,const wchar_t* key,float fallback,float minimum,float maximum,const wchar_t* section=L"Reload") {
    wchar_t text[64];GetPrivateProfileStringW(section,key,L"",text,64,path);
    if(!text[0])return fallback;
    wchar_t* end=nullptr;const float value=std::wcstof(text,&end);
    return end!=text&&!*end&&std::isfinite(value)&&value>=minimum&&value<=maximum?value:fallback;
}
DWORD WINAPI Worker(void*) {
    wchar_t path[MAX_PATH]{}; // INI paths remain beside the module.
    logFile=RuntimePaths::OpenLog(RuntimePaths::File(folder,L"reload.log"));
    NativeMagazine::SetLogger(Log);
    Log("Reload support module starting.");
    wchar_t exe[MAX_PATH]{};char hash[65]{};
    if(!GetModuleFileNameW(nullptr,exe,MAX_PATH)||!HashFile(exe,hash)||!GameProfile::SupportedHash(hash)) {
        Log("REFUSED: unsupported original EXE.");Status("unsupported_exe");return 1;
    }
    GameAddress::Select(GameProfile::IdentifyDigest(hash)->kind,reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    if(!GameRuntime::Wait(GetCurrentProcess())){Log("REFUSED: native runtime layout is not ready or differs; no hooks installed.");Status("runtime_layout_mismatch");return 1;}
    swprintf(path,MAX_PATH,L"%ls\\reload.ini",folder);
    ReloadConfiguration::Settings mechanics;
    if(!ReloadConfiguration::Load(path,mechanics)){
        Log("REFUSED: reload.ini is missing/unreadable or has a UTF-8 BOM. Save as UTF-8 WITHOUT BOM or UTF-16LE; the Windows INI reader otherwise disables magazine settings.");
        Status("reload_ini_invalid_encoding");return 3;
    }
    userEnabled=GetPrivateProfileIntW(L"Reload",L"Enabled",1,path)!=0;
    const auto features=ModFeatures::LoadBeside(path);
    nativeLongGunReload=features.buttonReload;
    ReloadGame::SetAutoReload(true); // Physical mode owns supported receivers; ordinary mode uses the native reload.
    nativeAutomaticMagazines=mechanics.automatics;
    interactionGeometry=GetPrivateProfileIntW(L"Reload",L"ShowInteractionGeometry",0,path)!=0;
    nativeMagazines=mechanics.magazines;
    logicConfig.testAutoMagazine=GetPrivateProfileIntW(L"Reload",L"TestAutoMagazine",0,path)!=0;
    logicConfig.testFloorMagazine=GetPrivateProfileIntW(L"Reload",L"TestFloorMagazine",0,path)!=0;
    logicConfig.testInfiniteMagazines=GetPrivateProfileIntW(L"Reload",L"TestInfiniteMagazines",0,path)!=0;
    ReloadGame::SetTestMagazineSupply(nativeMagazines&&logicConfig.testFloorMagazine&&logicConfig.testInfiniteMagazines);
    logicConfig.testButtonInsert=GetPrivateProfileIntW(L"Reload",L"TestButtonInsert",0,path)!=0;
    logicConfig.supplyConfirmation=GetPrivateProfileIntW(L"Reload",L"MagazineSupplyConfirmation",0,path)!=0;
    logicConfig.beltAmmoSupply=GetPrivateProfileIntW(L"Reload",L"BeltAmmoSupply",1,path)!=0;
    logicConfig.refundEjectedMagazines=GetPrivateProfileIntW(L"Reload",L"RefundEjectedMagazines",1,path)!=0;
    testMagazineProxy=GetPrivateProfileIntW(L"Reload",L"TestMagazineProxy",0,path)!=0;
    nativeWeaponParts=mechanics.parts;
    {char message[160]{};std::snprintf(message,sizeof(message),"Reload configuration: NativeMagazines=%d NativeAutomaticMagazines=%d NativeWeaponParts=%d",nativeMagazines,nativeAutomaticMagazines,nativeWeaponParts);Log(message);}
    animateShotSlide=GetPrivateProfileIntW(L"Reload",L"AnimateShotSlide",1,path)!=0;
    nativeLongGunCasings=GetPrivateProfileIntW(L"Reload",L"NativeLongGunCasings",1,path)!=0;
    nativeShotCasings=GetPrivateProfileIntW(L"Reload",L"NativeShotCasings",0,path)!=0;
    slideInteriorCover=GetPrivateProfileIntW(L"Reload",L"SlideInteriorCover",1,path)!=0;
    NativeMagazine::UseWeaponParts(nativeWeaponParts);
    logicConfig.requireSeatedMagazine=nativeWeaponParts;
    logicConfig.guidedMagazineInsertion=nativeWeaponParts;
    logicConfig.releaseToSeat=nativeMagazines&&nativeWeaponParts&&GetPrivateProfileIntW(L"Reload",L"ReleaseToSeatMagazine",1,path)!=0;
    logicConfig.gripInstalledMagazine=GetPrivateProfileIntW(L"Reload",L"GripInstalledMagazine",0,path)!=0;
    logicConfig.reloadSlidePriority=GetPrivateProfileIntW(L"Reload",L"ReloadSlidePriority",1,path)!=0;
    logicConfig.holdMechanismMode=GetPrivateProfileIntW(L"Reload",L"HoldMechanismMode",1,path)!=0;
    logicConfig.holdGripForMagazine=GetPrivateProfileIntW(L"Reload",L"HoldGripForMagazine",1,path)!=0;
    pairedMagazines=GetPrivateProfileIntW(L"Reload",L"PairedMagazines",0,path)!=0;
    logicConfig.magazineCatchRadius=Number(path,L"MagazineCatchRadiusMeters",.20f,.08f,.30f);
    if(nativeWeaponParts)testMagazineProxy=false;
    magazinePickupRadius=Number(path,L"MagazinePickupReachMeters",2.f,.15f,2.f);
    magazinePocketHints=GetPrivateProfileIntW(L"Reload",L"MagazinePocketHints",1,path)!=0;
    reloadPrompts=GetPrivateProfileIntW(L"Reload",L"ReloadPrompts",1,path)!=0;
    testAmmoLabels=GetPrivateProfileIntW(L"Reload",L"TestAmmoLabels",0,path)!=0;
    ReloadAudio::volume=Number(path,L"MagazineInsertVolume",.5f,0,1);
    ReloadAudio::slideVolume=Number(path,L"SlideVolume",.5f,0,1);
    ReloadAudio::releaseVolume=Number(path,L"MagazineReleaseVolume",.5f,0,1);
    ReloadAudio::impactVolume=Number(path,L"MagazineImpactVolume",.45f,0,1);
    {const unsigned loaded=ReloadAudio::LoadAssets(folder);char message[120]{};
        const bool pickup=!ReloadAudio::clips[unsigned(ReloadAudio::Effect::Pickup)].samples.empty();
        snprintf(message,sizeof(message),"Reload audio: %u loaded action clips. Pickup: %s.",loaded,
                 pickup?"native mine impact":"synthesized fallback");Log(message);}
    if(nativeMagazines&&!NativeMagazine::Initialize(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)))){
        Log("REFUSED: native magazine function verification failed.");Status("native_magazine_signature_failed");return 3;}
    enabled=userEnabled&&OptionsBridge::Current().immersiveReload;
    Log(enabled.load()?"Reload mode: physical reload. Magazine, cylinder, loose-ammo and manual-cycle interactions are enabled."
        :"Reload mode: button reload. Physical reload interactions are disabled.");
    wcscpy(configurationPath,path);
    wchar_t debugEnvironment[8]{};GetEnvironmentVariableW(L"BLOODMONEY_RELOAD_DEBUG",debugEnvironment,8);
    ReloadBootstrap::Options boot{};
    const bool debugBoot=ReloadBootstrap::Read(GetCurrentProcessId(),boot)&&(boot.flags&ReloadBootstrap::DebugFlag);
    debugMode=debugBoot||wcscmp(debugEnvironment,L"1")==0||GetPrivateProfileIntW(L"Reload",L"DebugMode",0,path)!=0;
    Log(debugMode.load()?"Keyboard debug enabled: F1-F4; source bootstrap/environment/config.":"Controller input selected; keyboard debug disabled.");
    unitsPerMeter=Number(path,L"UnitsPerMeter",100,1,1000);
    logicConfig.pouchOffset={Number(path,L"PouchRightMeters",0.f,-1,1),Number(path,L"PouchUpMeters",-0.35f,-1,1),Number(path,L"PouchForwardMeters",0.22f,-1,1)};
    logicConfig.pouchRadius=Number(path,L"PouchRadiusMeters",0.16f,0.03f,0.4f);
    logicConfig.wellEnterRadius=Number(path,L"ComfortWellRadiusMeters",.15f,0.04f,0.25f);
    logicConfig.wellExitRadius=logicConfig.wellEnterRadius+0.05f;
    logicConfig.insertionDistance=Number(path,L"InsertionTravelMeters",0.035f,0.01f,0.2f);
    logicConfig.insertionAngleDegrees=Number(path,L"InsertionAngleDegrees",75,5,80);
    logicConfig.guidedInsertionAngleDegrees=Number(path,L"GuidedInsertionAngleDegrees",100,45,120);
    logicConfig.insertionSnapRadius=Number(path,L"ComfortInsertionDepthMeters",.08f,.02f,.12f);
    logicConfig.insertionSnapMs=std::clamp<unsigned>(GetPrivateProfileIntW(L"Reload",L"InsertionSnapMs",90,path),30,1000);
    logicConfig.slidePullDistance=Number(path,L"SlidePullMeters",0.035f,0.01f,0.2f);
    logicConfig.slideRadius=Number(path,L"SlideRadiusMeters",0.22f,0.02f,0.3f);
    slideContactLift=Number(path,L"SlideContactLiftMeters",.055f,0,.15f);
    logicConfig.magazineGripOffset={Number(path,L"MagazineGripRightMeters",0,-.15f,.15f),Number(path,L"MagazineGripPalmMeters",0.f,-.15f,.15f),Number(path,L"MagazineGripUpMeters",0.f,-.15f,.15f)};
    logicConfig.magazineGripPitchDegrees=Number(path,L"MagazineGripPitchDegrees",0,-90,90);
    logicConfig.magazineGripRollDegrees=Number(path,L"MagazineGripRollDegrees",0,-180,180);
    magazineContactDrop=Number(path,L"MagazineContactDropMeters",.10f,0,.25f);
    wellOffset={Number(path,L"WellRightMeters",0,-0.3f,0.3f),Number(path,L"WellUpMeters",-0.06f,-0.3f,0.3f),Number(path,L"WellForwardMeters",-0.02f,-0.3f,0.3f)};
    slideOffset={Number(path,L"SlideRightMeters",0,-0.3f,0.3f),Number(path,L"SlideUpMeters",0.035f,-0.3f,0.3f),Number(path,L"SlideForwardMeters",0.02f,-0.3f,0.3f)};
    magazineAxis=GetPrivateProfileIntW(L"Reload",L"MagazineGripAxis",1,path);if(magazineAxis<0||magazineAxis>2)magazineAxis=1;
    showHints=GetPrivateProfileIntW(L"Reload",L"ShowHints",1,path)!=0;
    swprintf(path,MAX_PATH,L"%ls\\hands.ini",folder);
    const auto throws=ThrowConfig::Load(path);
    magazines.throwConfig.enabled=throws.enabled;
    magazines.throwConfig.minimum=throws.minimum;
    magazines.throwConfig.maximum=throws.maximum;
    magazines.throwConfig.gain=throws.gain;
    magazines.throwConfig.upwardGain=throws.upwardGain;
    logicConfig.pockets=PocketZones::Load(path);
    logicConfig.bodyPouches=ModFeatures::LoadBeside(path).bodyPouches;
    if(!logicConfig.bodyPouches){logicConfig.pockets.enabled=false;logicConfig.pockets.hints=false;}
    logicConfig.confirmMagazineStow=logicConfig.pockets.sidePouches;
    if(logicConfig.pockets.enabled){logicConfig.testAutoMagazine=false;logicConfig.testFloorMagazine=false;logicConfig.testInfiniteMagazines=false;
        ReloadGame::SetTestMagazineSupply(false);}
    headRelativeHands=GetPrivateProfileIntW(L"Hands",L"HeadRelative",1,path)!=0;
    maxHeadReach=Number(path,L"MaxReachFromHeadCentimeters",125,20,200,L"Hands")/100;
    headOffsetUp=Number(path,L"HeadOffsetUpCentimeters",0,-30,30,L"Hands")/100;
    headOffsetForward=Number(path,L"HeadOffsetForwardCentimeters",0,-30,30,L"Hands")/100;
    const float handsUnits=Number(path,L"UnitsPerMeter",100,1,1000,L"Hands");
    if(std::fabs(handsUnits-unitsPerMeter)>0.001f){headRelativeHands=false;Log("Physical poses disabled: reload and hands UnitsPerMeter differ.");}
    baseLogicConfig=logicConfig;baseWellOffset=wellOffset;baseSlideOffset=slideOffset;
    engine=ReloadLogic::Engine(logicConfig);
    const auto mh=MH_Initialize();
    if((mh!=MH_OK&&mh!=MH_ERROR_ALREADY_INITIALIZED)||!ReloadGame::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),OnFrame,OnCommit,nullptr,KnownPhysicalMagazine,RecycleCartridges)) {
        Log("REFUSED: verified native reload hook installation failed.");Status("hook_failed");return 2;
    }
    ReloadGame::SetEnabled(enabled.load());
    const auto executable=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const bool objectPhysics=(nativeWeaponParts||nativeMagazines)&&NativeMagazinePhysics::Install(executable);
    if(nativeWeaponParts&&!objectPhysics){
        ReloadGame::SetEnabled(false);enabled=false;
        Log("REFUSED: native magazine physics hook signature/installation failed.");Status("magazine_physics_hook_failed");return 3;}
    if(objectPhysics)Log("Native held object physics installed.");
    if(nativeWeaponParts||nativeMagazines){nativePoseBridge=NativeWeaponRender::Install(executable);
        Log(nativePoseBridge?"Rigid weapon part render hook installed.":"REFUSED: rigid weapon part render hook signature failed.");}
    Log("Native hooks installed. Ammo changes are limited to the current single supported firearm on the game thread.");
    bool visualInstalled=false,captureOverlayRegistered=false;
    bool staticGeometryConnected=false;
    DWORD statusAt=0;
    using ReadHeadsetOutput=BOOL(__cdecl*)();
    ReadHeadsetOutput headsetOutput=nullptr;
    bool wasDown[5]{};const int keys[5]{VK_F1,VK_F2,VK_F3,VK_F4,VK_F5};
    for(;;) {
        const DWORD now=GetTickCount();
        if(!staticGeometryConnected)
            staticGeometryConnected=NativeWeaponRender::ConnectStaticGeometry();
        if(!headsetOutput){const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");
            if(camera)headsetOutput=reinterpret_cast<ReadHeadsetOutput>(GetProcAddress(camera,"BloodMoneyCamera_HeadsetOutputRequested"));}
        const bool physicalView=!headsetOutput||headsetOutput()||debugMode.load();
        const bool wanted=userEnabled&&physicalView&&OptionsBridge::Current().immersiveReload;
        if(wanted!=enabled.load()){enabled=wanted;ClearQueue();ReloadGame::SetEnabled(wanted);}
        if(!readView.load()){const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");if(camera)readView=reinterpret_cast<CameraReload::ReadView>(GetProcAddress(camera,"BloodMoneyCamera_GetRenderView"));}
        if(!readReference.load()){const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");if(camera)readReference=reinterpret_cast<CameraHands::ReadReference>(GetProcAddress(camera,"BloodMoneyCamera_GetTrackingReference"));}
        if(!captureOverlayRegistered) {
            const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");
            const auto registerOverlay=camera?reinterpret_cast<CameraReload::RegisterOverlay>(GetProcAddress(camera,"BloodMoneyCamera_RegisterReloadOverlay")):nullptr;
            if(registerOverlay&&registerOverlay(CameraReload::Version,DrawCaptureOverlay)) {
                ReloadVisual::SetCaptureDriven(true);captureOverlayRegistered=true;
                Log("Magazine and reload hints registered before camera capture on the final backbuffer.");
            }
        }
        if(!visualInstalled) {
            std::uintptr_t wrapper=0,device=0;SIZE_T got=0;const auto base=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
            if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(GameAddress::At(base,0x50AF0C)),&wrapper,sizeof(wrapper),&got)&&wrapper&&
               ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(wrapper+4),&device,sizeof(device),&got)&&device)
                visualInstalled=ReloadVisual::Install(reinterpret_cast<IDirect3DDevice9*>(device),ReadVisual,nullptr);
        }
        for(int i=0;i<5;++i) {
            const bool down=(GetAsyncKeyState(keys[i])&0x8000)!=0;
            if(Focused()) {
                if(i==4&&down&&!wasDown[i]){userEnabled=!userEnabled;enabled=userEnabled&&physicalView&&OptionsBridge::Current().immersiveReload;ClearQueue();ReloadGame::SetEnabled(enabled.load());Log(enabled.load()?"Physical reload enabled.":"Physical reload disabled; vanilla reload/chamber restored.");}
                if(debugMode.load()&&enabled.load()) {
                    if(down&&!wasDown[i]&&i<4){Queue(i==0?ReloadLogic::DebugAction::Eject:i==1?ReloadLogic::DebugAction::TakeMagazine:i==2?ReloadLogic::DebugAction::InsertMagazine:ReloadLogic::DebugAction::PullSlide);Log(i==0?"F1: eject queued.":i==1?"F2: take magazine queued.":i==2?"F3: insert queued.":"F4: pull slide queued.");}
                    if(i==3&&!down&&wasDown[i]){Queue(ReloadLogic::DebugAction::ReleaseSlide);Log("F4 released: chamber queued.");}
                }
            }
            wasDown[i]=down;
        }
        if(static_cast<LONG>(now-statusAt)>=0){Status("running");statusAt=now+500;}
        Sleep(5);
    }
}
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetInteractionState(InteractionBridge::State* state) {
    if(!state||state->bytes!=sizeof(*state)||state->version!=InteractionBridge::Version)return FALSE;
    InteractionBridge::State out{};out.enabled=enabled.load();out.tick=interactionTick.load();
    out.ownedMask=interactionOwned.load();out.candidateMask=interactionCandidates.load();
    AcquireSRWLockShared(&stateLock);out.player=static_cast<std::uint32_t>(session.native.player);
    out.enabled=(out.enabled&&((session.logic.valid&&session.native.supported)||session.sceneAmmoActive))||session.sceneHeldRef;
    for(unsigned i=0;i<2;++i)out.zones[i]=session.zones[i];ReleaseSRWLockShared(&stateLock);
    if(GetTickCount()-out.tick>150)out.candidateMask=0;
    *state=out;return TRUE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetPickupOutline(PickupOutlineBridge::Frame* out){
    if(!out||out->bytes!=sizeof(*out)||out->version!=PickupOutlineBridge::Version)return FALSE;
    *out={};
    return FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_AuthorizeManualReload(
    std::uint32_t version,std::uintptr_t player,std::uint32_t weaponRef){
    return ReloadGame::AuthorizeManualReload(version,player,weaponRef)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_PlayDryFire(){
    if(GetCurrentThreadId()!=ReloadGame::Snapshot().gameThread)return FALSE;
    const bool playing=ReloadAudio::Play(ReloadAudio::Effect::DryFire);
    Log(playing?"Shield dry fire: click played.":"Shield dry fire: audio playback unavailable.");
    return playing?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_RegisterHandsTick(std::uint32_t version,PlayerTick::Callback callback) {
    return ReloadGame::RegisterHandsTick(version,callback)?TRUE:FALSE;
}
BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH){
        DisableThreadLibraryCalls(instance);GetModuleFileNameW(instance,folder,MAX_PATH);
        wchar_t* tail=wcsrchr(folder,L'\\');if(tail)*tail=0;
        const auto thread=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);if(!thread)return FALSE;CloseHandle(thread);
    }
    return TRUE;
}


// HandsAim wraps exactly one player's native FireRound call. Suppress only
// that managed gun's native particle cartridge when our world-space casing
// owns presentation, or when the mechanism physically retains spent cases.
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_SuppressShotCasing(std::uint32_t player,std::uint32_t weapon){
    if(!enabled.load()||!nativeMagazines||!ReloadGame::Snapshot().managed)return FALSE;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&stateLock);
    const auto context=session.native;
    const bool managed=context.player==player&&context.weapon==weapon&&context.supported&&
        session.logic.valid&&!session.logic.paused&&now-session.tick<=200;
    ReleaseSRWLockShared(&stateLock);
    if(!managed)return FALSE;
    const auto type=context.weaponType;
    const bool revolver=ReloadProfiles::ForType(type,context.detachableUpgrade).mechanism==ReloadLogic::Mechanism::Revolver;
    if(!revolver&&(!ReloadProfiles::EjectsCartridgeCase(type,context.detachableUpgrade)||NativeShotOwnsCasings(context)))return FALSE;
    // SP12 and Remington use the native world shell pool. Mask the extra
    // FireRound particle without scheduling another world shell for the shot.
    if(type!=7&&type!=26)shotCasingClaims.Claim(context,now);
    return TRUE;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_RequestDualReload(std::uint32_t player,std::uint32_t ref,unsigned hand){
    return ReloadGame::RequestDualReload(player,ref,hand)?TRUE:FALSE;
}

extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyReload_SceneAmmoHands(std::uint32_t player){
    AcquireSRWLockShared(&stateLock);const bool active=nativeMagazines&&enabled.load()&&session.native.player==player&&session.native.supported&&
        session.logic.valid&&!session.logic.paused&&GetTickCount()-session.tick<=100;
    const unsigned mask=active?1u<<(1-session.native.weaponHand):0;ReleaseSRWLockShared(&stateLock);return mask;
}
extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyReload_MechanismHands(std::uint32_t player){
    AcquireSRWLockShared(&stateLock);const bool active=enabled.load()&&session.native.player==player&&
        session.native.supported&&session.logic.valid&&!session.logic.paused&&session.logic.state==ReloadLogic::State::HoldingSlide&&
        GetTickCount()-session.tick<=100;
    const unsigned mask=active?1u<<(1-session.native.weaponHand):0;ReleaseSRWLockShared(&stateLock);return mask;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_BlockForegrip(std::uint32_t player,std::uint32_t ref){
    AcquireSRWLockShared(&stateLock);
    const bool blocked=enabled.load()&&session.native.player==player&&session.native.weaponRef==ref&&
        session.native.supported&&session.native.gameplay&&session.logic.valid&&
        session.foregripBlocked&&GetTickCount()-session.tick<=100;
    ReleaseSRWLockShared(&stateLock);return blocked?TRUE:FALSE;
}
extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyReload_GetOpaqueMagazine(){
    if(!enabled.load()||!nativeMagazines)return 0;
    AcquireSRWLockShared(&stateLock);
    const auto object=GetTickCount()-session.tick<=100&&session.native.gameplay?session.heldMagazineObject:0u;
    ReleaseSRWLockShared(&stateLock);
    return object;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetOpaqueMagazineObjects(std::uint32_t objects[2]){
    if(!objects)return FALSE;objects[0]=objects[1]=0;
    if(!nativeMagazines)return FALSE;
    AcquireSRWLockShared(&stateLock);
    const bool active=GetTickCount()-session.tick<=100&&session.heldMagazineObject&&
        (session.sceneHeldRef?session.sceneAmmoActive:(enabled.load()&&session.native.gameplay));
    if(active){
        objects[0]=session.heldMagazineObject;
        objects[1]=session.heldMagazineRenderObject?session.heldMagazineRenderObject:session.heldMagazineObject;
    }
    ReleaseSRWLockShared(&stateLock);return active?TRUE:FALSE;
}
extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyReload_GetHeldScenePickup(){
    AcquireSRWLockShared(&stateLock);
    const auto object=session.sceneHeldRef&&(session.native.gameplay||session.sceneAmmoActive)&&GetTickCount()-session.tick<=100?
        session.heldMagazineRenderObject:0u;
    ReleaseSRWLockShared(&stateLock);return object;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetOpaqueCartridgeObjects(std::uint32_t objects[2]){
    if(!objects)return FALSE;
    objects[0]=objects[1]=0;
    if(!enabled.load()||!nativeMagazines)return FALSE;
    AcquireSRWLockShared(&stateLock);
    if(session.native.gameplay&&GetTickCount()-session.tick<=100)
        std::memcpy(objects,session.cartridgeObjects,sizeof(session.cartridgeObjects));
    ReleaseSRWLockShared(&stateLock);
    return objects[0]||objects[1];
}
extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyReload_MagazineHands(std::uintptr_t player){
    if(!enabled.load()||!nativeMagazines)return 0;
    AcquireSRWLockShared(&stateLock);
    const bool active=session.native.player==player&&session.native.gameplay&&session.logic.holdingMagazine&&
        session.heldMagazineObject&&!session.logic.paused&&GetTickCount()-session.tick<=100;
    const auto hands=active?1u<<(1-session.native.weaponHand):0u;
    ReleaseSRWLockShared(&stateLock);
    return hands;
}

extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyReload_CartridgeHands(std::uintptr_t player){
    if(!enabled.load()||!nativeMagazines)return 0;
    AcquireSRWLockShared(&stateLock);
    const bool active=session.native.player==player&&session.native.gameplay&&session.logic.holdingMagazine&&
        (ReloadProfiles::TubeLoading(session.native.weaponType,session.native.detachableUpgrade)||
         session.logic.mechanism==ReloadLogic::Mechanism::Revolver)&&GetTickCount()-session.tick<=100;
    const unsigned hands=active?1u<<(1-session.native.weaponHand):0u;
    ReleaseSRWLockShared(&stateLock);
    return hands;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetDockedWrist(
    std::uint32_t player,std::uint32_t weapon,unsigned hand,const SceneAmmoBridge::Wrist* owner,SceneAmmoBridge::Wrist* output){
    if(!owner||!owner->valid||!output||hand>1||!enabled.load())return FALSE;
    AcquireSRWLockShared(&stateLock);
    const bool matched=session.dockedWrist.valid&&session.logic.magazineLatched&&
        session.native.player==player&&session.native.weaponRef==weapon&&unsigned(session.native.weaponHand)==1-hand&&GetTickCount()-session.tick<=85;
    const auto relative=session.dockedWrist;
    ReleaseSRWLockShared(&stateLock);
    if(!matched)return FALSE;
    ReloadGame::Transform frame{};
    frame.valid=true;
    std::memcpy(frame.basis,owner->basis,36);std::memcpy(frame.position,owner->position,12);
    const auto wrist=ReloadGrip::InFrame(frame,relative);
    std::memcpy(output->basis,wrist.basis,36);
    std::memcpy(output->position,wrist.position,12);
    output->valid=1;
    return TRUE;
}

extern "C" __declspec(dllexport) void __cdecl BloodMoneyReload_SyncMagazineRenderPose(
    std::uint32_t player,std::uint32_t weapon,const float* weaponBasis,const float* weaponPosition,
    const float* wristBasis,const float* wristPosition){
    if(!enabled.load()||!nativeMagazines)return;
    AcquireSRWLockShared(&stateLock);
    const bool attached=session.logic.magazineLatched;
    const auto local=attached?session.magazineInWeapon:session.magazineInHand;
    const bool holding=session.logic.holdingMagazine&&local.valid;
    const auto seating=session.seatingInWeapon;
    const bool expected=session.native.player==player&&session.native.weaponRef==weapon&&
        session.native.gameThread==GetCurrentThreadId()&&GetTickCount()-session.tick<=85;
    const auto mesh=session.native.weaponLocal;
    const unsigned offhand=1u-unsigned(session.native.weaponHand);
    const bool shell=ReloadProfiles::TubeLoading(session.native.weaponType,session.native.detachableUpgrade);
    const bool pinching=session.logic.holdingMagazine&&(shell||session.logic.mechanism==ReloadLogic::Mechanism::Revolver);
    ReleaseSRWLockShared(&stateLock);
    if(!expected||offhand>1)return;

    const auto valid=[](const float* basis,const float* position){
        return basis&&position&&HandsMath::Detail::Orthonormal(basis,false)&&HandsMath::Detail::Finite(position,3);
    };
    ReloadGame::Transform receiver{};
    if((attached||seating.valid||seatingShells.born)&&mesh.valid&&valid(weaponBasis,weaponPosition))
        receiver=WeaponMeshPose(mesh,weaponBasis,weaponPosition);
    // The simulation owns the animation progress. Both eyes attach that
    // same intermediate pose to the weapon actually rendered this frame.
    if(seating.valid&&receiver.valid&&magazines.seating.ref)
        NativeMagazine::Move(magazines.seating,ReloadGrip::InFrame(receiver,seating));

    if(receiver.valid&&seatingShells.born)
        for(unsigned i=0;i<2;++i)if(seatingShells.models[i].ref&&seatingShells.local[i].valid)
            NativeMagazine::MoveCartridge(seatingShells.models[i],ReloadGrip::InFrame(receiver,seatingShells.local[i]));

    if(pinching&&valid(wristBasis,wristPosition)){
        if(const int slot=cartridges.Held();slot>=0){
            ReloadGame::Transform wrist{};wrist.valid=true;
            std::memcpy(wrist.basis,wristBasis,36);std::memcpy(wrist.position,wristPosition,12);
            bool measured=false;
            const auto pinch=attached&&cartridgeDock.born?cartridgeDock.pinchLocal:
                CartridgePinch(player,GetModuleHandleW(L"BloodMoneyHands.dll"),offhand,measured);
            auto entry=cartridges.entries[slot];
            entry.pose=CartridgePinchPose(wrist,pinch,offhand,shell);
            ReloadGame::Transform fallback[2]{};
            for(int i=0;i<entry.rounds;++i){
                const auto pose=HandCartridge(entry,i);
                if(cartridgeModels[slot][i].ref)NativeMagazine::MoveCartridge(cartridgeModels[slot][i],pose);
                else fallback[i]=pose;
            }
            if(fallback[0].valid||fallback[1].valid){
                AcquireSRWLockExclusive(&stateLock);
                for(unsigned i=0;i<2;++i){
                    auto& box=i?session.visual.extraCartridge:session.visual.magazine;
                    if(!fallback[i].valid||!box.visible||box.cartridge!=1)continue;
                    std::memcpy(box.center,fallback[i].position,12);
                    std::memcpy(box.basis,fallback[i].basis,36);
                }
                ReleaseSRWLockExclusive(&stateLock);
            }
        }
    }

    if(!holding)return;
    if(attached){
        if(receiver.valid)magazines.MoveHeld(ReloadGrip::InFrame(receiver,local),GetTickCount64(),unitsPerMeter);
    }else if(valid(wristBasis,wristPosition)){
        ReloadGame::Transform wrist{};wrist.valid=true;
        std::memcpy(wrist.basis,wristBasis,36);std::memcpy(wrist.position,wristPosition,12);
        magazines.MoveHeld(ReloadGrip::InFrame(wrist,local),0,unitsPerMeter);
    }
}

extern "C" __declspec(dllexport) void __cdecl BloodMoneyReload_SyncSceneAmmoRenderPose(
    std::uint32_t player,const float* leftBasis,const float* leftPosition,const float* rightBasis,const float* rightPosition){
    if(!nativeMagazines)return;
    AcquireSRWLockShared(&stateLock);
    const auto ref=session.sceneHeldRef;
    const bool expected=ref&&session.native.player==player&&(session.native.gameplay||session.sceneAmmoActive)&&!session.native.busy&&
        session.native.gameThread==GetCurrentThreadId()&&GetTickCount()-session.tick<=85;
    ReleaseSRWLockShared(&stateLock);
    if(!expected||sceneHeld.ref!=ref)return;
    const unsigned hand=sceneHeldHand;
    const auto* basis=hand?rightBasis:leftBasis;
    const auto* position=hand?rightPosition:leftPosition;
    if(!basis||!position||!HandsMath::Detail::Orthonormal(basis,false)||!HandsMath::Detail::Finite(position,3))return;
    SceneAmmoBridge::Wrist wrist{};
    wrist.valid=1;
    std::memcpy(wrist.basis,basis,sizeof(wrist.basis));
    for(unsigned a=0;a<3;++a)wrist.position[a]=position[a]/unitsPerMeter;
    const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll");
    NativeMagazine::Move(sceneHeld,ScenePackGrip(wrist,hand,sceneHeld,MagazinePalmRig(player,hands,hand)));
}

extern "C" __declspec(dllexport) void __cdecl BloodMoneyReload_SyncWorldPropRenderObjects(
    std::uintptr_t left,std::uintptr_t right){
    NativeWeaponRender::PublishProps(left,right);
}

extern "C" __declspec(dllexport) SceneAmmoBridge::Offered __cdecl BloodMoneyReload_OfferSceneAmmo(
    std::uint32_t player,std::uint32_t ref,std::uint32_t object,int rounds,unsigned hand){
    using Result=SceneAmmoBridge::Offered;
    const bool sceneItem=rounds==0;
    if(!nativeMagazines)return Result::Legacy;
    if(hand>1||rounds<0||rounds>10000)return Result::Refused;
    AcquireSRWLockShared(&stateLock);const Session copy=session;ReleaseSRWLockShared(&stateLock);
    if(sceneHeld.ref||copy.logic.holdingMagazine||copy.logic.state==ReloadLogic::State::HoldingSlide||copy.native.player!=player||GetTickCount()-copy.tick>200)return Result::Refused;
    if(copy.native.gameThread&&copy.native.gameThread!=GetCurrentThreadId())return Result::Refused;
    if(copy.native.weaponHand!=int(hand)&&(copy.chargingContact||
       (copy.floorMagazine>=0&&magazines.entries[copy.floorMagazine].reusablePair)))return Result::Refused;
    SceneAmmoBridge::Frame frame{};const auto module=GetModuleHandleW(L"BloodMoneyHands.dll");
    const auto read=module?reinterpret_cast<SceneAmmoBridge::Read>(GetProcAddress(module,"BloodMoneyHands_GetSceneAmmo")):nullptr;
    if(!read||!read(&frame)||frame.bytes!=sizeof(frame)||frame.version!=SceneAmmoBridge::Version||frame.player!=player||!frame.gameplay||
       GetTickCount()-frame.tick>100||!(frame.freeHands&(1u<<hand)))return Result::Refused;
    // Mission items arrive only from the checked interaction pickup command;
    // the reload-side nearby scan still contains only ammunition.
    bool candidate=sceneItem;for(unsigned i=0;i<std::min(frame.count,SceneAmmoBridge::Capacity);++i)
        if(frame.items[i].ref==ref&&frame.items[i].object==object&&frame.items[i].rounds==rounds)candidate=true;
    if(!frame.wrist[hand].valid||!frame.head.valid||!(frame.gripMask&(1u<<hand)))return Result::Refused;
    const auto& w=frame.wrist[hand];const auto palm=ReloadGrip::Palm(w.basis,w.position,hand).position;
    auto point=palm;
    // Hands selects world pickups using the pre-IK controller target. The
    // rendered wrist can be clamped far away at arm's reach: testing it here
    // used to reject the very same pack that Hands had just selected.
    PhysicalHandBridge::State physical{};float position[3]{};
    const auto readPhysical=module?reinterpret_cast<PhysicalHandBridge::Read>(GetProcAddress(module,"BloodMoneyHands_GetPhysicalHands")):nullptr;
    if(readPhysical&&readPhysical(&physical)&&PhysicalHandBridge::Position(physical,player,hand,GetTickCount(),position))
        point={position[0],position[1],position[2]};
    if(!sceneItem){
        NativeMagazine::Model shape{};
        if(!NativeMagazine::InspectPickup(ref,object,shape)||SurfaceDistance(shape,point)>magazinePickupRadius)return Result::Refused;
    }
    // Hands already selected this exact pointed REF. Re-electing by radial
    // distance here used to reject it whenever another pack lay beside it.
    if(!candidate||!BeginSceneHold(copy.native,ref,object,rounds,hand,GetTickCount()))return Result::Refused;
    interactionOwned.fetch_or(1u<<hand);interactionTick=GetTickCount();return Result::Held;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyReload_GetContextUI(VRContextUI::Frame* out){
    if(!out||out->bytes!=sizeof(*out)||out->version!=VRContextUI::Version)return FALSE;
    AcquireSRWLockShared(&stateLock);*out=session.contextUI;ReleaseSRWLockShared(&stateLock);return TRUE;
}
