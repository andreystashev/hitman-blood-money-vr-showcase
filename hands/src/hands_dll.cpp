#include "hands_hostage_pose.hpp"
#include "../../src/runtime_paths.hpp"
#include <windows.h>
#include "../../src/view_transition.hpp"
#include "../../src/traversal_controls.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
#include "MinHook.h"
#include "profile.hpp"
#include "../../src/vr_backend.hpp"
#include "game_runtime.hpp"
#include "hands_tracking.hpp"
#include "hands_ipc.hpp"
#include "hands_math.hpp"
#include "hand_contact.hpp"
#include "hands_game.hpp"
#include "weapon_grip_editor.hpp"
#include "hands_aim.hpp"
#include "../../interaction/src/item_policy.hpp"
#include "hands_native_laser.hpp"
#include "hands_scope.hpp"
#include "hands_input.hpp"
#include "../../src/native_map_input.hpp"
#include "../../src/requiem.hpp"
#include "options_bridge.hpp"
#include "action_view_controls.hpp"
#include "controller_gestures.hpp"
#include "camera_anchor.hpp"
#include "head_locomotion.hpp"
#include "tracking_reference.hpp"
#include "tracking_origin.hpp"
#include "mod_features.hpp"
#include "crouch_policy.hpp"
#include "hands_input_ipc.hpp"
#include "camera_hands.hpp"
#include "../../interaction/src/interaction_runtime.hpp"
#include "../../interaction/src/native_body_disposal.hpp"
#include "../../interaction/src/body_grab.hpp"
#include "../../interaction/src/npc_loot.hpp"
#include "../../interaction/src/prop_grab.hpp"
#include "../../interaction/src/physical_melee.hpp"
#include "../../interaction/src/melee_debug_inventory.hpp"
#include "../../interaction/src/native_knife_throw.hpp"
#include "../../interaction/src/native_hostage.hpp"
#include "../../interaction/src/native_elevator.hpp"
#include "../../interaction/src/native_context_menu.hpp"
#include "../../src/throw_flight_bridge.hpp"
#include "../../src/native_hostage_action.hpp"
#include "../../src/stereo_pose_bridge.hpp"
#include "../../src/vr_wrist_ring.hpp"
#include "../../src/vr_context_ui_logic.hpp"
#include "../../interaction/src/melee_audio.hpp"

static_assert(sizeof(void*)==4,"Hands companion must be compiled for x86");
namespace {
wchar_t folder[MAX_PATH]{};
FILE* logFile=nullptr;
SRWLOCK trackingLock=SRWLOCK_INIT;
Hands::TrackingFrame current{},neutral{};
bool calibrated=false;
bool calibrationPending=false;
std::atomic<std::uint32_t> calibrationEpoch{1};
std::atomic<bool> enabled{false};
bool diagnostic=false;
bool headRelative=true;
bool handWorldCollision=false;
int handCollisionMode=0;
std::atomic<float> contactPitch[2]{};
std::atomic<unsigned long> visualCollisionStops[2]{};
std::atomic<unsigned long> stereoPoseReuses{0};
bool physicalCrouch=false;
ModFeatures::State modFeatures{};
bool controllerAim=true;
std::atomic<bool> aimInstalled{false};
float unitsPerMeter=100,maxDisplacement=0.65f,maxHeadReach=2.0f;
float headOffsetUp=0,headOffsetForward=0;
HandsInput::Stats inputStats{};
GameUI::State controlScreen{};
bool nativeListSelecting=false,playerControlsAllowed=false;
bool inputAvailable=false;
bool inputEnabled=true;
HANDLE inputMapHandle=nullptr;
HandsInputIPC::SharedInput* inputShared=nullptr;
PROCESS_INFORMATION inputHost{};
DWORD inputNativeError=0,inputExitReason=0,inputReleaseCount=0;
unsigned long inputStarts=0;
HANDLE mappingHandle=nullptr;
HandsIPC::SharedTracking* shared=nullptr;
PROCESS_INFORMATION host{};
PROCESS_INFORMATION relay{};
HANDLE activeMapHandle=nullptr,activeProducerHandle=nullptr;
HandsIPC::SharedTracking* activeShared=nullptr;
DWORD activeProducerPid=0,nextActiveOpen=0;
const char* trackingSource="none";
VRBackend::Kind runtimeBackend=VRBackend::Kind::Auto;
std::atomic<bool> backendStopped{true};
bool backendStopping=false;
std::atomic<bool> compositorSelected{false};
CameraHands::ReadReference cameraReference=nullptr;
std::atomic<bool> cameraReferenceReady{true};
std::atomic<bool> listOverlayActive{false};
std::atomic<bool> contextOverlayActive{false};
std::atomic<DWORD> listOverlayTick{0};
std::atomic<bool> positionalTracking{true};
Hands::TrackingFrame activeCached{},backgroundCached{};
DWORD activeCacheTick=0,backgroundCacheTick=0,activeCacheProducer=0,backgroundCacheProducer=0;
unsigned long hostStarts=0;
std::atomic<unsigned long> targetCalls{0},freshTargets[2]{},staleTargets[2]{};
int trackingError=0;
char trackingMessage[512]="Hands module starting.";
DWORD lastHostTick=0;

void Log(const char* message) {
    RuntimePaths::Print(logFile,"[%lu] %s\n",GetTickCount(),message);
}
bool Focused() {
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);
    return pid==GetCurrentProcessId();
}
bool ValidHand(const Hands::Hand& hand,DWORD now) {
    return hand.pose.orientationValid&&hand.pose.positionValid&&now-hand.pose.tick<=100;
}
HandsMath::Transform Transform(const Hands::Pose& pose) {
    HandsMath::Transform out{};
    std::memcpy(out.rotation,pose.rotation,sizeof(out.rotation));
    std::memcpy(out.position,pose.position,sizeof(out.position));return out;
}
bool Targets(const HandsGame::Context& context,HandsMath::Transform out[2],bool active[2],void*) {
    ++targetCalls;active[0]=active[1]=false;
    if(context.actionBusy||!enabled.load()||!Focused()||(!diagnostic&&(!compositorSelected.load()||!cameraReferenceReady.load())))return false;
    Hands::TrackingFrame live{},zero{};bool ready=false;unsigned long epoch=0;
    const DWORD now=GetTickCount();
    AcquireSRWLockShared(&trackingLock);
    live=current;zero=neutral;ready=calibrated;epoch=calibrationEpoch.load();
    ReleaseSRWLockShared(&trackingLock);
    const auto captive=NativeHostage::Snapshot();
    const auto readNative=[](uintptr_t at,auto& value){SIZE_T size=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&size)&&size==sizeof(value);};
    const bool paired=captive.nativeMode&&captive.grip.ownedMask&&
        NativeHostageAction::Owns(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),context.player,readNative);
    if(!ready||!live.present||!live.mounted||!live.head.orientationValid||now-live.head.tick>(paired?180u:100u))return false;
    if(headRelative&&!diagnostic&&!live.head.positionValid)return false;
    // Share the controller sample across the eyes. Map it through the
    // current actor/view on every animation pass, even if locomotion advanced.
    static thread_local StereoPose::Latch<Hands::TrackingFrame> handPair;
    const auto stereo=context.stereo;
    if(handPair.Resolve(stereo,context.player,epoch,now,live))++stereoPoseReuses;
    float headAnchor[3]{};
    HandsGame::Context mappingContext=context;
    const auto options=OptionsBridge::Current();
    if(options.firstPerson&&options.stabilizeCamera)
        BuildCameraAnchor(context.cameraBasis,context.headPosition,mappingContext.bodyBasis,mappingContext.headPosition);
    VROptions::PlayerView playerView{};
    const bool hasPlayerView=InteractionRuntime::ReadPlayerView(&playerView)&&playerView.valid&&playerView.referenceTick==zero.head.tick;
    if((context.cameraMode==3||options.firstPerson||playerView.bodyYaw!=0)&&hasPlayerView)
        std::memcpy(mappingContext.bodyBasis,playerView.basis,sizeof(mappingContext.bodyBasis));
    if(positionalTracking.load()&&!diagnostic)
        TrackingReference::EyeAnchor(context.bodyPosition,context.headPosition,unitsPerMeter,modFeatures.seatedMode,mappingContext.headPosition);
    const bool sharedAnchor=hasPlayerView&&playerView.referenceTick==zero.head.tick;
    if(sharedAnchor&&options.firstPerson){
        mappingContext.headPosition[0]=playerView.position[0];mappingContext.headPosition[2]=playerView.position[2];
        mappingContext.headPosition[1]=playerView.position[1];
    }
    if(positionalTracking.load()&&!diagnostic&&sharedAnchor&&!options.firstPerson)mappingContext.headPosition[1]-=playerView.eyeDrop;
    const auto& body=mappingContext.bodyBasis;
    HandsAim::Ray rays[2]{};
    float aimUp[2][3]{};
    if(positionalTracking.load()&&!diagnostic) {
        float displacement[3]{};
        float origin[3];for(unsigned a=0;a<3;++a)origin[a]=zero.head.position[a]+(sharedAnchor?playerView.trackingOrigin[a]:0);
        if(!HorizontalHeadDisplacement(body,zero.head.rotation,origin,live.head.position,unitsPerMeter,displacement))return false;
        for(int axis=0;axis<3;++axis)mappingContext.headPosition[axis]+=displacement[axis];
    }
    for(int axis=0;axis<3;++axis)headAnchor[axis]=mappingContext.headPosition[axis]+unitsPerMeter*(
        headOffsetUp*body[3+axis]+headOffsetForward*body[axis]);
    // The world eye height is fixed by the game. Keep the wrists relative
    // to the live headset so standing up does not lift them in that view.
    for(int i=0;i<2;++i) {
        if(!ValidHand(live.hands[i],now)||!zero.hands[i].pose.orientationValid||!zero.hands[i].pose.positionValid) {
            ++staleTargets[i];continue;
        }
        if(headRelative&&!diagnostic)
            active[i]=HandsMath::ApplyTrackedGrip(body,zero.head.rotation,
                live.head.position,Transform(live.hands[i].pose),context.gripAxes[i],
                headAnchor,unitsPerMeter,maxHeadReach,out[i]);
        else active[i]=HandsMath::ApplyControllerDelta(context.cameraBasis,zero.head.rotation,
            Transform(zero.hands[i].pose),Transform(live.hands[i].pose),context.wrist[i],
            unitsPerMeter,maxDisplacement,HandsGame::SupportsOrientation(),out[i]);
        if(active[i])++freshTargets[i];else ++staleTargets[i];
        if(active[i]) {
            const bool pointing=HandsMath::ControllerAim(body,zero.head.rotation,
                Transform(live.hands[i].pose),rays[i].direction,aimUp[i]);
            rays[i].active=pointing&&controllerAim&&aimInstalled;
            std::memcpy(rays[i].origin,out[i].position,sizeof(rays[i].origin));
        }
    }
    float rawWrist[2][9]{};
    for(unsigned h=0;h<2;++h)std::memcpy(rawWrist[h],out[h].rotation,sizeof(rawWrist[h]));
    const bool ordinaryView=context.cameraMode==2&&!captive.grip.ownedMask&&!captive.nativeActive;
    const bool trackedView=sharedAnchor&&options.firstPerson&&options.stabilizeCamera&&headRelative&&!diagnostic&&
        (ordinaryView||paired)&&(active[0]||active[1]);
    if(trackedView){
        const bool buttonCrouch=modFeatures.crouch&&!modFeatures.seatedMode&&
            !VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::PhysicalCrouch,modFeatures.physicalCrouch);
        float sight[3]{},vertical[3]{};
        const float down=HandsMath::ControllerAim(playerView.basis,zero.head.rotation,Transform(live.head),sight,vertical)?
            std::clamp((-sight[1]-.36f)/.38f,0.f,1.f):0;
        HandsGame::PublishTrackingView(context.player,playerView,buttonCrouch?unitsPerMeter:0,down*down*(3.f-2.f*down));
    }
    unsigned bodyContactMask=0;
    InteractionRuntime::AdjustTargets(context,out,active,rays,aimUp,now,headAnchor,mappingContext.bodyBasis,live.head.rotation,stereo,&bodyContactMask);
    HandContact::CaptiveBody captiveBody{};
    float collisionShoulders[2][3];std::memcpy(collisionShoulders,context.shoulderPosition,sizeof(collisionShoulders));
    static thread_local struct {
        uintptr_t player=0;
        unsigned ref=0,hand=0;
        DWORD start=0;
    } gripApproach;
    if(!paired)gripApproach={};
    if(paired){
        const unsigned owner=(captive.grip.ownedMask&1)?0:1;
        HandsGame::PublishVisualShoulders(context.player,collisionShoulders,static_cast<int>(owner));

        float captiveBasis[9]{},captiveRoot[3]{},palm[3]{},wristYaw=0;
        if(NativeHostage::ContactFrame(context.player,captiveBasis,captiveRoot)&&
           NativeHostage::BackContact(context.player,palm,&wristYaw)){
            std::memcpy(captiveBody.basis,captiveBasis,sizeof(captiveBasis));
            std::memcpy(captiveBody.back,palm,sizeof(palm));
            captiveBody.units=unitsPerMeter;
            if(gripApproach.player!=context.player||gripApproach.ref!=captive.grip.ref||gripApproach.hand!=owner)
                gripApproach={context.player,captive.grip.ref,owner,now};
            HandsMath::Transform contact{};
            if(active[owner])HandsHostagePose::AdjustContact(captiveBasis,out[owner],unitsPerMeter,palm);
            if(HandsHostagePose::Grip(captiveBasis,palm,owner,unitsPerMeter,contact,wristYaw)){
                out[owner]=active[owner]?HandsHostagePose::Approach(out[owner],contact,now-gripApproach.start):contact;
                active[owner]=true;
            }
        }
        rays[owner].active=false;
    }
    // Apply level geometry after interaction has captured physical targets.
    // Authored actions return before this stage; retained back contact is exempt.
    const int coupledOwner=captive.grip.ownedMask?-1:InteractionRuntime::ReadSupportOwner(context.player,now);
    if(coupledOwner>=0)HandsGame::PublishCoupledGrip(context.player);
    const int supportOwner=handWorldCollision&&handCollisionMode==2?coupledOwner:-1;
    const int supportHand=supportOwner>=0&&active[0]&&active[1]?1-supportOwner:-1;
    struct ContactPair {
        HandsMath::Transform wrists[2]{};
        HandsAim::Ray rays[2]{};
        unsigned activeMask=0;
    } contact;
    static thread_local StereoPose::Latch<ContactPair> pairedContacts;
    auto contactFrame=stereo;
    contactFrame.enabled=handWorldCollision&&stereo.enabled&&stereo.sameSimulation;
    const unsigned activeMask=(active[0]?1u:0u)|(active[1]?2u:0u);
    const auto contactKey=(std::uint64_t(epoch)<<32)|(paired?captive.grip.ref:0u);
    const bool reuseContact=pairedContacts.Read(contactFrame,context.player,contactKey,now,contact)&&
        contact.activeMask==activeMask;
    if(reuseContact){
        std::copy_n(contact.wrists,2,out);
        std::copy_n(contact.rays,2,rays);
    }
    if(!reuseContact)for(unsigned h=0;h<2;++h){
        if(!handWorldCollision||!active[h]||(bodyContactMask&(1u<<h))||
           (paired&&(captive.grip.ownedMask&(1u<<h))))continue;
        if(static_cast<int>(h)==supportHand)continue;
        RuntimeCost::Scope contactCost(InteractionRuntime::HandContactCost());
        if(handCollisionMode==2||paired){float pitch=0,contactUp[3];std::memcpy(contactUp,aimUp[h],sizeof(contactUp));
            HandContact::Pose before{};
            if(supportHand>=0&&static_cast<int>(h)==supportOwner){
                std::memcpy(before.position,out[h].position,sizeof(before.position));std::memcpy(before.rotation,out[h].rotation,sizeof(before.rotation));
                std::memcpy(before.forward,rays[h].direction,sizeof(before.forward));std::memcpy(before.up,contactUp,sizeof(before.up));
            }
            const bool stopped=InteractionGame::ConstrainHandContact(context.player,h,out[h].position,out[h].rotation,
                rays[h].direction,contactUp,context.weaponReach[h],unitsPerMeter,now,&pitch,collisionShoulders[h],paired?captive.grip.ref:0,paired?&captiveBody:nullptr);
            contactPitch[h]=pitch;
            if(stopped){std::memcpy(rays[h].origin,out[h].position,sizeof(rays[h].origin));++visualCollisionStops[h];}
            if(stopped&&supportHand>=0&&static_cast<int>(h)==supportOwner){
                HandContact::Pose after{},support{};
                std::memcpy(after.position,out[h].position,sizeof(after.position));std::memcpy(after.rotation,out[h].rotation,sizeof(after.rotation));
                std::memcpy(after.forward,rays[h].direction,sizeof(after.forward));std::memcpy(after.up,contactUp,sizeof(after.up));
                std::memcpy(support.position,out[supportHand].position,sizeof(support.position));std::memcpy(support.rotation,out[supportHand].rotation,sizeof(support.rotation));
                std::memcpy(support.forward,rays[supportHand].direction,sizeof(support.forward));std::memcpy(support.up,aimUp[supportHand],sizeof(support.up));
                if(HandContact::FollowCorrection(before,after,support)){
                    std::memcpy(out[supportHand].position,support.position,sizeof(support.position));std::memcpy(out[supportHand].rotation,support.rotation,sizeof(support.rotation));
                    std::memcpy(rays[supportHand].origin,support.position,sizeof(support.position));std::memcpy(rays[supportHand].direction,support.forward,sizeof(support.forward));
                    contactPitch[supportHand]=pitch;++visualCollisionStops[supportHand];
                }
            }
            continue;
        }
        if(InteractionGame::ConstrainVisual(context.player,collisionShoulders[h],out[h].position,rays[h].direction,context.weaponReach[h],unitsPerMeter))
            {std::memcpy(rays[h].origin,out[h].position,sizeof(rays[h].origin));++visualCollisionStops[h];}
    }
    if(!reuseContact&&contactFrame.enabled&&contactFrame.eye==0){
        std::copy_n(out,2,contact.wrists);std::copy_n(rays,2,contact.rays);
        contact.activeMask=activeMask;
        pairedContacts.Resolve(contactFrame,context.player,contactKey,now,contact);
    }
    // A snapped magazine is a second contact on the same weapon. Fit
    // both arms together so reach limits cannot pull the palm off it.
    if(!paired&&InteractionRuntime::ApplyReloadDock(context,out,active,now))HandsGame::PublishCoupledGrip(context.player);
    float scopeUp[2][3]{};
    for(unsigned h=0;h<2;++h)if(rays[h].active)for(int row=0;row<3;++row){
        float localUp=0;for(int axis=0;axis<3;++axis)localUp+=rawWrist[h][row*3+axis]*aimUp[h][axis];
        for(int axis=0;axis<3;++axis)scopeUp[h][axis]+=out[h].rotation[row*3+axis]*localUp;
    }
    if(headRelative&&!diagnostic)HandsScope::PublishContext(mappingContext,zero.head,unitsPerMeter,
        headOffsetUp,headOffsetForward,&live,rays[Hands::Right].active?rays[Hands::Right].direction:nullptr,
        rays[Hands::Right].active?scopeUp[Hands::Right]:nullptr,InteractionRuntime::RightGunSupported(),
        rays[Hands::Left].active?rays[Hands::Left].direction:nullptr,rays[Hands::Left].active?scopeUp[Hands::Left]:nullptr);
    // Preserve the age of the source poses instead of granting them a new
    // freshness window at the point of animation evaluation.
    DWORD poseAge=now-live.head.tick;
    for(unsigned hand=0;hand<2;++hand)if(rays[hand].active)
        poseAge=(std::max)(poseAge,now-live.hands[hand].pose.tick);
    if(controllerAim&&aimInstalled) {
        AcquireSRWLockShared(&trackingLock);
        if(calibrated&&epoch==calibrationEpoch.load())
            HandsAim::Publish(context.player,rays,true,now-poseAge,
                InteractionRuntime::Enabled()?InteractionRuntime::FireMask(now):3u,
                ((context.weaponGrip[0]?1u:0u)|(context.weaponGrip[1]?2u:0u))&
                    (InteractionRuntime::Enabled()?InteractionRuntime::FirearmMask(now):3u),
                (CameraAim::Shotgun(context.weaponType[0])?1u:0u)|(CameraAim::Shotgun(context.weaponType[1])?2u:0u));
        ReleaseSRWLockShared(&trackingLock);
    }
    return active[0]||active[1];
}
void ResetCalibration() {
    ++calibrationEpoch;
    AcquireSRWLockExclusive(&trackingLock);calibrated=false;neutral={};
    if(controllerAim&&aimInstalled)HandsAim::Publish(0,nullptr,enabled.load(),GetTickCount());
    ReleaseSRWLockExclusive(&trackingLock);
}
bool Calibrate() {
    if(!HandsGame::InputAllowed()||(!diagnostic&&!compositorSelected.load()))return false;
    CameraHands::Reference cameraZero{};cameraZero.bytes=sizeof(cameraZero);cameraZero.version=CameraHands::Version;
    if(!diagnostic&&cameraReference&&!cameraReference(&cameraZero))return false;
    const DWORD now=GetTickCount();bool valid=false;
    AcquireSRWLockExclusive(&trackingLock);
    valid=current.present&&current.mounted&&current.head.orientationValid&&now-current.head.tick<=100&&
        ValidHand(current.hands[0],now)&&ValidHand(current.hands[1],now);
    if(valid&&headRelative&&!diagnostic)valid=current.head.positionValid;
    if(valid){
        const Hands::Pose previousHead=neutral.head;
        neutral=current;
        // F12 changes the grip reference. Keep the camera's head alignment;
        // F7/source changes clear it explicitly before the next calibration.
        if(calibrated&&previousHead.orientationValid)neutral.head=previousHead;
        if(!diagnostic&&cameraReference) {
            std::memcpy(neutral.head.rotation,cameraZero.rotation,sizeof(neutral.head.rotation));
            std::memcpy(neutral.head.position,cameraZero.position,sizeof(neutral.head.position));
            neutral.head.tick=cameraZero.tick;neutral.head.orientationValid=neutral.head.positionValid=true;
        }
        calibrated=true;
        ++calibrationEpoch;
    }
    ReleaseSRWLockExclusive(&trackingLock);return valid;
}
void SyncCameraReference(std::uintptr_t preserveRoomPlayer=0) {
    if(diagnostic||!cameraReference)return;
    CameraHands::Reference reference{};reference.bytes=sizeof(reference);reference.version=CameraHands::Version;
    cameraReferenceReady=cameraReference(&reference)!=FALSE;
    if(!cameraReferenceReady.load())return;
    positionalTracking=reference.translation!=0;
    std::uint32_t previousCalibration=0,nextCalibration=0;
    AcquireSRWLockExclusive(&trackingLock);
    if(calibrated&&neutral.head.tick!=reference.tick){
        const bool samePosition=!std::memcmp(neutral.head.position,reference.position,sizeof(reference.position));
        if(preserveRoomPlayer&&samePosition)previousCalibration=calibrationEpoch.load();
        nextCalibration=++calibrationEpoch;
    }
    // The stabilized view uses the head reference even before the controllers calibrate.
    std::memcpy(neutral.head.rotation,reference.rotation,sizeof(neutral.head.rotation));
    std::memcpy(neutral.head.position,reference.position,sizeof(neutral.head.position));
    neutral.head.tick=reference.tick;neutral.head.orientationValid=neutral.head.positionValid=true;
    ReleaseSRWLockExclusive(&trackingLock);
    if(previousCalibration)InteractionRuntime::PreserveRoomScaleHeading(preserveRoomPlayer,
        previousCalibration,nextCalibration,reference.tick);
}
bool CreateTrackingMapping() {
    wchar_t name[96];HandsIPC::MappingName(GetCurrentProcessId(),name,96);
    mappingHandle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsIPC::SharedTracking),name);
    const DWORD error=GetLastError();
    if(!mappingHandle||error==ERROR_ALREADY_EXISTS) {
        if(mappingHandle)CloseHandle(mappingHandle);mappingHandle=nullptr;
        trackingError=error?static_cast<int>(error):-92001;
        std::snprintf(trackingMessage,sizeof(trackingMessage),"Hands IPC allocation failed or name already occupied.");return false;
    }
    shared=static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(mappingHandle,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::SharedTracking)));
    if(!shared){trackingError=static_cast<int>(GetLastError());CloseHandle(mappingHandle);mappingHandle=nullptr;return false;}
    std::memset(shared,0,sizeof(*shared));
    shared->magic=HandsIPC::Magic;shared->version=HandsIPC::Version;
    shared->bytes=sizeof(*shared);shared->gamePid=GetCurrentProcessId();
    InterlockedExchange(&shared->consumerHeartbeatTick,static_cast<LONG>(GetTickCount()));return true;
}
bool StartHost() {
    if(!shared)return false;
    wchar_t exe[MAX_PATH]{};wchar_t command[MAX_PATH+80]{};
    if(swprintf(exe,MAX_PATH,L"%ls\\MetaTouchTracking.exe",folder)<0)return false;
    swprintf(command,MAX_PATH+80,L"\"%ls\" --serve %lu",exe,GetCurrentProcessId());
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    if(!CreateProcessW(exe,command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,folder,&startup,&host)) {
        trackingError=static_cast<int>(GetLastError());
        std::snprintf(trackingMessage,sizeof(trackingMessage),"Cannot launch separate Meta Touch tracker (Win32 %d).",trackingError);
        Log(trackingMessage);return false;
    }
    CloseHandle(host.hThread);host.hThread=nullptr;++hostStarts;
    Log("Separate Meta Touch tracking process started; game camera runtime untouched.");return true;
}
bool HostRunning() {
    return host.hProcess&&WaitForSingleObject(host.hProcess,0)==WAIT_TIMEOUT;
}
bool RelayRunning() {
    return relay.hProcess&&WaitForSingleObject(relay.hProcess,0)==WAIT_TIMEOUT;
}
bool StartRelay() {
    wchar_t exe[MAX_PATH]{};wchar_t command[MAX_PATH+80]{};
    if(swprintf(exe,MAX_PATH,L"%ls\\HandsRelay.exe",folder)<0)return false;
    swprintf(command,MAX_PATH+80,L"\"%ls\" --serve %lu",exe,GetCurrentProcessId());
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    if(!CreateProcessW(exe,command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,folder,&startup,&relay)) {
        char message[256];std::snprintf(message,sizeof(message),"Cannot launch compositor Touch relay (Win32 %lu).",GetLastError());
        Log(message);return false;
    }
    CloseHandle(relay.hThread);relay.hThread=nullptr;
    Log("Compositor Touch relay started; waiting for the game's F9 MetaVRHost session.");return true;
}
bool InputRunning() {
    return inputHost.hProcess&&WaitForSingleObject(inputHost.hProcess,0)==WAIT_TIMEOUT;
}
bool CreateInputMapping() {
    wchar_t name[96]{};if(!HandsInputIPC::MappingName(GetCurrentProcessId(),name,96))return false;
    inputMapHandle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsInputIPC::SharedInput),name);
    const DWORD error=GetLastError();
    if(!inputMapHandle||error==ERROR_ALREADY_EXISTS) {
        if(inputMapHandle)CloseHandle(inputMapHandle);inputMapHandle=nullptr;
        inputNativeError=error?error:ERROR_INVALID_HANDLE;Log("Cannot create the Touch input helper channel.");return false;
    }
    inputShared=static_cast<HandsInputIPC::SharedInput*>(MapViewOfFile(inputMapHandle,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsInputIPC::SharedInput)));
    if(!inputShared){inputNativeError=GetLastError();CloseHandle(inputMapHandle);inputMapHandle=nullptr;return false;}
    HandsInputIPC::Initialize(*inputShared,GetCurrentProcessId(),GetTickCount());return true;
}
bool StartInputHost() {
    if(!inputShared)return false;
    wchar_t exe[MAX_PATH]{},command[MAX_PATH+80]{};
    if(swprintf(exe,MAX_PATH,L"%ls\\TouchInput.exe",folder)<0)return false;
    swprintf(command,MAX_PATH+80,L"\"%ls\" --serve %lu",exe,GetCurrentProcessId());
    STARTUPINFOW startup{};startup.cb=sizeof(startup);startup.dwFlags=STARTF_USESHOWWINDOW;startup.wShowWindow=SW_HIDE;
    if(!CreateProcessW(exe,command,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,folder,&startup,&inputHost)) {
        inputNativeError=GetLastError();Log("Cannot start TouchInput.exe; keep it beside the camera/hands launcher.");return false;
    }
    CloseHandle(inputHost.hThread);inputHost.hThread=nullptr;++inputStarts;
    Log("Touch input helper started; it owns keyboard/mouse holds and releases them on game exit.");return true;
}
void ReadInputStatus() {
    inputAvailable=false;if(!inputShared||!inputHost.hProcess)return;
    if(!InterlockedCompareExchange(&inputShared->hostHeartbeatTick,0,0))return;
    HandsInputIPC::StatsPayload stats{};if(!HandsInputIPC::ReadStats(*inputShared,stats))return;
    if(stats.reserved[0]!=inputHost.dwProcessId)return;
    inputStats.events=stats.events;inputStats.failures=stats.failures;inputStats.gatedTicks=stats.gatedTicks;
    inputStats.menuHeldMask=stats.reserved[1];inputStats.menuActive=stats.reserved[2]!=0;
    inputStats.mouseSteps=stats.mouseSteps;inputStats.releasesPreservingPhysical=stats.releasesPreservingPhysical;
    for(int hand=0;hand<2;++hand)inputStats.armed[hand]=(stats.armedMask&(1u<<hand))!=0;
    for(size_t i=0;i<HandsInput::ActionCount;++i)inputStats.held[i]=(stats.heldMask&(1u<<i))!=0;
    inputNativeError=stats.nativeError;inputExitReason=stats.exitReason;inputReleaseCount=stats.releaseCount;
    const DWORD heartbeat=static_cast<DWORD>(InterlockedCompareExchange(&inputShared->hostHeartbeatTick,0,0));
    const DWORD owner=static_cast<DWORD>(InterlockedCompareExchange(&inputShared->hostPid,0,0));
    inputAvailable=stats.inputReady&&InputRunning()&&owner==inputHost.dwProcessId&&heartbeat&&
        GetTickCount()-heartbeat<=HandsInputIPC::HostTimeoutMs;
}
bool ActiveProducerRunning(DWORD pid) {
    if(!pid)return false;
    if(pid!=activeProducerPid) {
        if(activeProducerHandle)CloseHandle(activeProducerHandle);
        activeProducerHandle=nullptr;activeProducerPid=0;
        HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,pid);
        if(!process)return false;
        wchar_t path[32768]{},expected[MAX_PATH]{};DWORD count=32768;
        swprintf(expected,MAX_PATH,L"%ls\\%ls",folder,runtimeBackend==VRBackend::Kind::OpenXR?L"OpenXRVRHost.exe":L"MetaVRHost.exe");
        if(!QueryFullProcessImageNameW(process,0,path,&count)||_wcsicmp(path,expected)){CloseHandle(process);return false;}
        activeProducerHandle=process;activeProducerPid=pid;
        ResetCalibration();calibrationPending=enabled.load();
        Log("Active VR compositor session changed; controller calibration will be renewed.");
    }
    return activeProducerHandle&&WaitForSingleObject(activeProducerHandle,0)==WAIT_TIMEOUT;
}
bool OpenActiveStream() {
    if(activeShared)return true;
    const DWORD now=GetTickCount();
    if(static_cast<LONG>(now-nextActiveOpen)<0)return false;nextActiveOpen=now+1000;
    wchar_t name[96];if(!HandsIPC::ActiveMappingName(GetCurrentProcessId(),name,96))return false;
    activeMapHandle=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,name);
    if(!activeMapHandle)return false;
    activeShared=static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(activeMapHandle,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::SharedTracking)));
    if(!activeShared||!HandsIPC::Compatible(*activeShared,GetCurrentProcessId())) {
        if(activeShared)UnmapViewOfFile(activeShared);activeShared=nullptr;
        CloseHandle(activeMapHandle);activeMapHandle=nullptr;return false;
    }
    Log("Controller channel from the active VR compositor session connected.");return true;
}
Hands::TrackingFrame ReadStream(HandsIPC::SharedTracking* stream,bool compositor) {
    Hands::TrackingFrame next{};
    if(!stream)return next;
    auto& cached=compositor?activeCached:backgroundCached;
    auto& cachedTick=compositor?activeCacheTick:backgroundCacheTick;
    auto& cachedProducer=compositor?activeCacheProducer:backgroundCacheProducer;
    const DWORD expectedProducer=static_cast<DWORD>(InterlockedCompareExchange(&stream->hostPid,0,0));
    if(cachedProducer!=expectedProducer){cached={};cachedTick=0;cachedProducer=expectedProducer;}
    const DWORD now=GetTickCount();
    InterlockedExchange(&stream->consumerHeartbeatTick,static_cast<LONG>(now));
    for(int attempt=0;attempt<3;++attempt) {
        const LONG before=InterlockedCompareExchange(&stream->sequence,0,0);
        if(before&1)continue;
        Hands::TrackingFrame copy{};char message[512]{};
        const LONG connected=stream->connected,error=stream->error,heartbeat=stream->heartbeatTick;
        const DWORD producer=static_cast<DWORD>(InterlockedCompareExchange(&stream->hostPid,0,0));
        std::memcpy(&copy,&stream->frame,sizeof(copy));std::memcpy(message,stream->errorText,sizeof(message));
        MemoryBarrier();const LONG after=InterlockedCompareExchange(&stream->sequence,0,0);
        if(before!=after||(after&1)||producer!=expectedProducer)continue;
        lastHostTick=static_cast<DWORD>(heartbeat);
        // Sample age after the stable copy: the writer may have published its
        // tick a millisecond after our entry tick, across a clock boundary.
        if(!heartbeat||GetTickCount()-lastHostTick>100||
           !(compositor?ActiveProducerRunning(producer):HostRunning()))break;
        trackingError=error;message[511]=0;
        std::snprintf(trackingMessage,sizeof(trackingMessage),"%s",message);
        if(connected)next=copy;
        cached=next;cachedTick=lastHostTick;
        return next;
    }
    // A writer can overlap all three copy attempts. Preserve the last accepted
    // pose through this brief contention, but never beyond either freshness bound.
    const DWORD fallbackNow=GetTickCount();
    const bool running=compositor?ActiveProducerRunning(static_cast<DWORD>(InterlockedCompareExchange(&stream->hostPid,0,0))):HostRunning();
    if(running&&cachedTick&&fallbackNow-cachedTick<=100) {
        if(cached.head.orientationValid&&fallbackNow-cached.head.tick<=100)return cached;
    }
    cached={};cachedTick=0;
    trackingError=-92002;
    std::snprintf(trackingMessage,sizeof(trackingMessage),"%s has no fresh controller sample.",compositor?"Active VR compositor session":"Background Touch session");return next;
}
Hands::TrackingFrame ReadTracking() {
    // Prefer the session which owns controller input. A fresh invalid compositor
    // frame must remain invalid; never substitute Dash/background controller data.
    if(runtimeBackend==VRBackend::Kind::Auto){compositorSelected=false;return {};}
    const bool compositor=OpenActiveStream()&&ActiveProducerRunning(
        static_cast<DWORD>(InterlockedCompareExchange(&activeShared->hostPid,0,0)));
    compositorSelected=compositor;
    const bool openxr=runtimeBackend==VRBackend::Kind::OpenXR;
    const char* selected=openxr?"OpenXR compositor":(compositor?"Meta compositor relay":"Meta background diagnostic");
    if(std::strcmp(trackingSource,selected)!=0) {
        trackingSource=selected;ResetCalibration();
        calibrationPending=enabled.load();Log(compositor?"Using controller poses from the active VR application.":"Waiting for headset output; background tracking is diagnostic only.");
    }
    return ReadStream(compositor?activeShared:(openxr?nullptr:shared),compositor);
}
void BeginBackendStop() {
    backendStopped=false;backendStopping=true;runtimeBackend=VRBackend::Kind::Auto;
    compositorSelected=false;cameraReferenceReady=false;
    ResetCalibration();calibrationPending=enabled.load();HandsAim::Clear();
    AcquireSRWLockExclusive(&trackingLock);current={};neutral={};ReleaseSRWLockExclusive(&trackingLock);
    activeCached={};backgroundCached={};activeCacheTick=backgroundCacheTick=0;
    activeCacheProducer=backgroundCacheProducer=0;lastHostTick=0;
    if(shared)InterlockedExchange(&shared->shutdown,1);
    // Even if the compositor has not created a stream yet, give the watching
    // relay launcher a compatible shutdown channel instead of waiting for its
    // startup lease to expire. We own only channels for this game PID.
    if(!activeShared&&RelayRunning()) {
        wchar_t name[96]{};HandsIPC::ActiveMappingName(GetCurrentProcessId(),name,96);
        activeMapHandle=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(HandsIPC::SharedTracking),name);
        if(activeMapHandle){
            const bool fresh=GetLastError()!=ERROR_ALREADY_EXISTS;
            activeShared=static_cast<HandsIPC::SharedTracking*>(MapViewOfFile(activeMapHandle,FILE_MAP_ALL_ACCESS,0,0,sizeof(HandsIPC::SharedTracking)));
            if(activeShared&&fresh){std::memset(activeShared,0,sizeof(*activeShared));activeShared->magic=HandsIPC::Magic;activeShared->version=HandsIPC::Version;activeShared->bytes=sizeof(*activeShared);activeShared->gamePid=GetCurrentProcessId();}
        }
    }
    if(activeShared&&HandsIPC::Compatible(*activeShared,GetCurrentProcessId()))InterlockedExchange(&activeShared->shutdown,1);
    trackingSource="backend transition";trackingError=0;
    std::snprintf(trackingMessage,sizeof(trackingMessage),"Stopping Meta tracking and releasing its controller channel before OpenXR.");
    Log(trackingMessage);
}
bool FinishBackendStop() {
    if(host.hProcess){if(HostRunning())return false;CloseHandle(host.hProcess);host={};}
    if(relay.hProcess){if(RelayRunning())return false;CloseHandle(relay.hProcess);relay={};}
    if(activeShared){
        const LONG owner=InterlockedCompareExchange(&activeShared->hostPid,0,0);
        if(owner){
            const auto process=OpenProcess(SYNCHRONIZE,FALSE,static_cast<DWORD>(owner));
            const bool running=process?WaitForSingleObject(process,0)==WAIT_TIMEOUT:GetLastError()!=ERROR_INVALID_PARAMETER;
            if(process)CloseHandle(process);if(running)return false;
        }
        UnmapViewOfFile(activeShared);activeShared=nullptr;
    }
    if(activeMapHandle){CloseHandle(activeMapHandle);activeMapHandle=nullptr;}
    if(activeProducerHandle){CloseHandle(activeProducerHandle);activeProducerHandle=nullptr;}activeProducerPid=0;
    if(shared){UnmapViewOfFile(shared);shared=nullptr;}
    if(mappingHandle){CloseHandle(mappingHandle);mappingHandle=nullptr;}
    // The injected relay drops its writer claim just before closing its last
    // mapping handle. Wait until the shutdown object itself is gone; otherwise
    // OpenXR could inherit that shutdown=1 instead of a fresh channel.
    wchar_t name[96]{};HandsIPC::ActiveMappingName(GetCurrentProcessId(),name,96);
    const auto lingering=OpenFileMappingW(FILE_MAP_READ,FALSE,name);
    if(lingering){CloseHandle(lingering);return false;}
    if(GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
    nextActiveOpen=0;backendStopping=false;backendStopped=true;
    Log("Meta controller helpers stopped; tracking ownership is ready for the replacement compositor.");return true;
}
Hands::TrackingFrame DiagnosticFrame(DWORD now) {
    Hands::TrackingFrame next{};next.tick=now;next.present=next.mounted=true;
    next.head.tick=now;next.head.orientationValid=next.head.positionValid=true;
    for(int axis=0;axis<3;++axis)next.head.rotation[axis*3+axis]=1;
    const float t=now/1000.0f;
    for(int hand=0;hand<2;++hand) {
        auto& pose=next.hands[hand].pose;pose=next.head;
        pose.position[0]=(hand?-0.2f:0.2f)+0.12f*std::sin(t*(hand?1.1f:0.8f));
        pose.position[1]=-0.3f+0.08f*std::sin(t*(hand?0.9f:1.3f));
        pose.position[2]=-0.4f+0.08f*std::sin(t*(hand?1.2f:0.7f));
        const float angle=0.6f*std::sin(t*(hand?1.0f:0.75f));
        pose.rotation[0]=pose.rotation[4]=std::cos(angle);pose.rotation[1]=-std::sin(angle);pose.rotation[3]=std::sin(angle);
    }
    trackingSource="offline diagnostic";trackingError=0;std::snprintf(trackingMessage,sizeof(trackingMessage),"Offline diagnostic translation and wrist rotation.");return next;
}
void StoreTracking(const Hands::TrackingFrame& next) {
    AcquireSRWLockExclusive(&trackingLock);current=next;
    // A brief occlusion pauses the affected hand but preserves its grip and
    // head alignment. Re-zeroing both hands on recovery would snap the weapon
    // and disagree with the camera, whose neutral head pose has not changed.
    ReleaseSRWLockExclusive(&trackingLock);
}
void JsonString(FILE* f,const char* value) {
    std::fputc('"',f);
    for(const unsigned char* p=reinterpret_cast<const unsigned char*>(value);*p;++p) {
        if(*p=='"'||*p=='\\'){std::fputc('\\',f);std::fputc(*p,f);}
        else if(*p<0x20)std::fprintf(f,"\\u%04x",*p);else std::fputc(*p,f);
    }
    std::fputc('"',f);
}
void Status(const char* phase) {
    std::wstring path,temporary;FILE* f=RuntimePaths::OpenStatus(folder,L"hands-status.json",path,temporary);if(!f)return;
    Hands::TrackingFrame live{};bool ready=false;
    AcquireSRWLockShared(&trackingLock);live=current;ready=calibrated;ReleaseSRWLockShared(&trackingLock);
    const auto game=HandsGame::Snapshot();const DWORD now=GetTickCount();
    VROptions::PlayerView roomView{};InteractionRuntime::ReadPlayerView(&roomView);
    std::fprintf(f,"{\"version\":\"hands-0.4.5\",\"pid\":%lu,\"updatedTick\":%lu,\"phase\":",GetCurrentProcessId(),now);
    JsonString(f,phase);
    std::fprintf(f,",\"requiemWake\":%s,\"requiemStick\":[[%.3f,%.3f],[%.3f,%.3f]],\"requiemInputValid\":[%s,%s]",
        controlScreen.requiemWake?"true":"false",live.hands[0].stick[0],live.hands[0].stick[1],
        live.hands[1].stick[0],live.hands[1].stick[1],live.hands[0].inputValid?"true":"false",live.hands[1].inputValid?"true":"false");
    std::fprintf(f,",\"floorTracking\":true,\"headFloorMeters\":%.4f,\"bodyYawDegrees\":%.3f,\"bodyYawErrorDegrees\":%.3f,\"bodyTurnInput\":%.4f,\"bodyPitchInput\":%.4f",
        std::isfinite(live.head.position[1])?live.head.position[1]:0,
        roomView.bodyYaw*57.2957795f,roomView.bodyYawError*57.2957795f,roomView.bodyTurn,roomView.bodyPitch);
    std::fprintf(f,",\"roomScaleActive\":%s,\"trackingOriginMeters\":[%.4f,%.4f,%.4f],\"nativeEyeDrop\":%.3f,\"physicalCrouch\":%s",
        roomView.roomActive?"true":"false",roomView.trackingOrigin[0],roomView.trackingOrigin[1],roomView.trackingOrigin[2],roomView.eyeDrop,physicalCrouch?"true":"false");
    const auto elevator=NativeElevator::Snapshot();
    std::fprintf(f,",\"elevatorNpcObserved\":%u,\"elevatorNpcRecoveries\":%u,\"elevatorNpcCorrections\":%u,\"elevatorNpcRejected\":%u",elevator.observed,elevator.recoveries,elevator.corrections,elevator.rejected);
    const auto referenceState=InteractionRuntime::CameraReferenceDiagnostics();
    std::fprintf(f,",\"actionHeadingRebases\":%u,\"actionHeadingPending\":%s,\"clothesYRequests\":%u,\"clothesSelectedRef\":%u,\"clothesDispatched\":%u",
        referenceState.actionRebases,referenceState.actionPending?"true":"false",referenceState.clothesRequests,referenceState.clothesSelected,referenceState.clothesDispatched);
    std::fprintf(f,",\"hookInstalled\":%s,\"enabled\":%s,\"calibrated\":%s,\"calibrationPending\":%s,\"diagnosticMotion\":%s,\"gameFocused\":%s,\"orientationSupported\":%s,\"wristOrientationApplied\":%s,\"unitsPerMeter\":%.3f,\"maxDisplacementMeters\":%.3f,\"hostRunning\":%s,\"hostPid\":%lu,\"hostStarts\":%lu,\"hostAgeMs\":%lu,\"trackingError\":%d,\"trackingMessage\":",
        game.installed?"true":"false",enabled.load()?"true":"false",ready?"true":"false",calibrationPending?"true":"false",diagnostic?"true":"false",Focused()?"true":"false",
        HandsGame::SupportsOrientation()?"true":"false",(game.orientationApplied[0]||game.orientationApplied[1])?"true":"false",
        unitsPerMeter,maxDisplacement,HostRunning()?"true":"false",host.dwProcessId,hostStarts,lastHostTick?now-lastHostTick:0,trackingError);
    JsonString(f,trackingMessage);
    const auto aim=HandsAim::Snapshot();
    const auto nativeLaser=HandsNativeLaser::Snapshot();
    std::fprintf(f,",\"nativeLaserInstalled\":%s,\"nativeLaserDraws\":%lu,\"nativeLaserRays\":[%lu,%lu],\"nativeLaserRejected\":%lu",
        nativeLaser.installed?"true":"false",nativeLaser.draws,nativeLaser.rays[0],nativeLaser.rays[1],nativeLaser.rejected);
    const auto interaction=InteractionRuntime::Snapshot();
    std::fprintf(f,",\"runtimeCosts\":{");
    const auto outputCost=[&](const char* separator,const char* name,const RuntimeCost::Values& c){
        std::fprintf(f,"%s\"%s\":{\"samples\":%llu,\"lastMs\":%.3f,\"recentMs\":%.3f,\"peakMs\":%.3f,\"over2ms\":%llu}",
            separator,name,static_cast<unsigned long long>(c.samples),c.lastUs/1000.,c.recentUs/1000.,c.peakUs/1000.,static_cast<unsigned long long>(c.overBudget));
    };
    for(unsigned i=0;i<InteractionRuntime::CostSections;++i)
        outputCost(i?",":"",InteractionRuntime::CostNames[i],interaction.cost[i]);
    const auto scan=InteractionGame::Snapshot();
    for(unsigned i=0;i<InteractionGame::NativeCostCount;++i)
        outputCost(",",InteractionGame::NativeCostNames[i],scan.nativeCost[i]);
    std::fprintf(f,"}");
    if(RuntimeCost::traceSpikes.load(std::memory_order_relaxed)){
        std::fprintf(f,",\"runtimeSpikes\":{");
        bool first=true;
        const auto outputSpikes=[&](const char* name,const RuntimeCost::Spikes& spikes){
            std::fprintf(f,"%s\"%s\":[",first?"":",",name);first=false;
            bool entry=true;
            for(const auto& spike:spikes)if(spike.endUs){
                std::fprintf(f,"%s[%llu,%llu]",entry?"":",",
                    static_cast<unsigned long long>(spike.endUs),static_cast<unsigned long long>(spike.durationUs));
                entry=false;
            }
            std::fprintf(f,"]");
        };
        for(unsigned i=0;i<InteractionRuntime::CostSections;++i){
            RuntimeCost::Spikes spikes{};InteractionRuntime::ReadCostSpikes(static_cast<InteractionRuntime::CostSection>(i),spikes);
            outputSpikes(InteractionRuntime::CostNames[i],spikes);
        }
        for(unsigned i=0;i<InteractionGame::NativeCostCount;++i){
            RuntimeCost::Spikes spikes{};InteractionGame::ReadCostSpikes(static_cast<InteractionGame::NativeCostSection>(i),spikes);
            outputSpikes(InteractionGame::NativeCostNames[i],spikes);
        }
        std::fprintf(f,"}");
    }
    std::fprintf(f,",\"snapTurnEnabled\":%s,\"snapTurnDegrees\":%.3f,\"snapTurns\":%u,\"snapTurnLastDegrees\":%.3f",
        interaction.snapTurnEnabled?"true":"false",interaction.snapTurnDegrees,interaction.snapTurns,interaction.snapTurnLastDegrees);
    std::fprintf(f,",\"pocketHeadingMapped\":%s,\"pocketHeadingSource\":%u,\"pocketHeadingTurns\":%u,\"pocketTrackingYaw\":%.5f",
        interaction.pocketHeadingMapped?"true":"false",interaction.pocketHeadingSource,interaction.pocketHeadingTurns,interaction.pocketTrackingYaw);
    const auto bodySearch=BodyGrab::Snapshot();const auto lootSearch=NpcLoot::Snapshot();const auto actionSearch=BodyDisposal::DiscoverySnapshot();
    std::fprintf(f,",\"bodySearch\":{\"acquisitionActors\":%u,\"previewActors\":%u,\"physicsInspections\":%u,\"previewReuses\":%u}",
        bodySearch.acquisitionActors,bodySearch.previewActors,bodySearch.physicsInspections,bodySearch.previewReuses);
    std::fprintf(f,",\"lootSearch\":{\"actors\":%u,\"inventoryProbes\":%u,\"spills\":%u,\"itemsReleased\":%u,\"emptySkips\":%u,\"lastActors\":%u,\"lastSpills\":%u}",
        lootSearch.actorVisits,lootSearch.inventoryProbes,lootSearch.spills,lootSearch.itemsReleased,lootSearch.emptySkips,lootSearch.lastActors,lootSearch.lastSpills);
    std::fprintf(f,",\"actionSearch\":{\"calls\":%u,\"owners\":%u,\"eventLists\":%u,\"events\":%u,\"nativeLookups\":%u,\"fallbacks\":%u,\"usabilityChecks\":%u,\"generatedLists\":%u,\"generatedEvents\":%u,\"generatedFailures\":%u}",
        actionSearch.nearbyCalls,actionSearch.owners,actionSearch.eventLists,actionSearch.events,actionSearch.nativeLookups,actionSearch.fallbacks,actionSearch.usabilityChecks,
        actionSearch.generatedLists,actionSearch.generatedEvents,actionSearch.generatedFailures);
    std::fprintf(f,",\"sceneScanSlices\":%lu,\"sceneScanCompleted\":%lu,\"sceneScanLastUs\":%lu,\"sceneScanMaxUs\":%lu,\"sceneScanLastSteps\":%lu,\"sceneScanItems\":%lu,\"sceneScanActive\":%s",
        scan.sceneScanSlices,scan.sceneScanCompleted,scan.sceneScanLastUs,scan.sceneScanMaxUs,scan.sceneScanLastSteps,scan.sceneScanItems,scan.sceneScanActive?"true":"false");
    std::fprintf(f,",\"performDropHookReady\":%s,\"performDropCalls\":%lu,\"blockedPerformDrops\":[%lu,%lu],\"dropTraceEvents\":%lu",
        interaction.performDropHookReady?"true":"false",interaction.performDropCalls,interaction.blockedPerformDrops[0],interaction.blockedPerformDrops[1],interaction.dropTraceEvents);
    std::fprintf(f,",\"nativeDropHookReady\":[%s,%s],\"blockedNativeDrops\":[%lu,%lu],\"lastNativeDropCaller\":[%u,%u]",
        interaction.nativeDropHookReady[0]?"true":"false",interaction.nativeDropHookReady[1]?"true":"false",
        interaction.blockedNativeDrops[0],interaction.blockedNativeDrops[1],interaction.lastNativeDropCaller[0],interaction.lastNativeDropCaller[1]);
    std::fprintf(f,",\"discardActionHookReady\":%s,\"blockedDiscardActions\":[%lu,%lu],\"lastBlockedDiscard\":[%u,%u]",
        interaction.discardActionHookReady?"true":"false",interaction.blockedDiscardActions[0],interaction.blockedDiscardActions[1],
        interaction.lastBlockedDiscard[0],interaction.lastBlockedDiscard[1]);
    std::fprintf(f,",\"nativeKnifeStarted\":%lu,\"nativeKnifeRejected\":%lu,\"nativeKnifeUpdates\":%lu,\"nativeKnifeCaught\":%lu",
        interaction.knifeStarted,interaction.knifeRejected,interaction.knifeUpdates,interaction.knifeCaught);
    std::fprintf(f,",\"renderReleases\":%lu,\"releaseBodiesSynced\":%lu,\"releaseBodiesExpired\":%lu",interaction.renderReleases,interaction.releaseBodiesSynced,interaction.releaseBodiesExpired);
    std::fprintf(f,",\"dartPickupNotifications\":%lu",interaction.dartPickupNotifications);
    std::fprintf(f,",\"heldItemTypes\":[%d,%d],\"heldItemNativeFlags\":[%u,%u],\"dropAttempts\":%lu,\"dropAccepted\":%lu,\"lastDropFailure\":%u,\"throwImpulses\":%lu,\"throwExpired\":%lu,\"lastThrowMetersPerSecond\":%.3f",
        interaction.heldType[0],interaction.heldType[1],interaction.nativeFlags[0],interaction.nativeFlags[1],
        interaction.dropAttempts,interaction.dropAccepted,interaction.lastDropFailure,interaction.throwApplied,
        interaction.throwExpired,interaction.lastThrowSpeed);
    GripBridge::State gripEditor;GripEditor::Read(&gripEditor);
    std::fprintf(f,",\"gripEditorLegacyUI\":%s",gripEditor.legacyUI?"true":"false");
    std::fprintf(f,",\"gripEditorDirect\":%s,\"gripEditorDirectReady\":%s,\"gripEditorDirectValid\":%s,\"gripEditorHand\":%u,\"gripEditorSocket\":%u",
        gripEditor.direct?"true":"false",gripEditor.directReady?"true":"false",gripEditor.directValid?"true":"false",gripEditor.hand,gripEditor.socket);
    std::fprintf(f,",\"gripEditorOpen\":%s,\"gripEditorType\":%d,\"gripEditorValid\":%s,\"gripEditorDirty\":%s,\"gripEditorSaveStatus\":%u,\"gripEditorModelMeasured\":%s",
        gripEditor.open?"true":"false",gripEditor.type,gripEditor.valid?"true":"false",gripEditor.dirty?"true":"false",gripEditor.status,gripEditor.profile.modelValid?"true":"false");
    std::fprintf(f,",\"guardedScriptReferences\":%lu,\"lastGuardedScriptReference\":%u",interaction.guardedReferences,interaction.lastGuardedReference);
    const auto melee=PhysicalMelee::Snapshot();
    const auto knife=NativeKnifeThrow::Snapshot();
    std::fprintf(f,",\"knifeAttachments\":%lu,\"knifeDeferredAttachments\":%lu,\"knifeRecoveredAttachments\":%lu,\"knifeWitnessSnapshots\":%lu,\"knifeWitnessSignals\":%lu,\"knifeLastRecoveryFailure\":%u,\"knifeLastWatcherCount\":%u",
        knife.attachments,knife.deferredAttachments,knife.recoveredAttachments,knife.witnessSnapshots,knife.witnessSignals,knife.lastRecoveryFailure,knife.lastWatcherCount);
    std::fprintf(f,",\"knifePerceptionWindows\":%lu,\"knifePerceptionObserved\":%lu,\"knifeLastPerceptionEvent\":%u",
        knife.perceptionWindows,knife.perceptionObserved,knife.lastPerceptionEvent);
    std::fprintf(f,",\"knifeFlagBuilds\":%lu,\"knifeFlagWindows\":%lu,\"knifePerceptionCalls\":%lu",
        knife.flagBuilds,knife.flagWindows,knife.perceptionCalls);
    std::fprintf(f,",\"knifeThrowQueryCalls\":%lu,\"knifeThrowQueryNative\":%lu,\"knifeThrowQueryPhysical\":%lu",
        knife.throwQueryCalls,knife.throwQueryNative,knife.throwQueryPhysical);
    std::fprintf(f,",\"throwEyewitnessReleases\":%lu,\"throwEyewitnessCaptured\":%lu,\"throwEyewitnessHits\":%lu,\"throwEyewitnessConfirmed\":%lu,\"throwEyewitnessSignals\":%lu,\"throwEyewitnessOccluded\":%lu,\"throwEyewitnessLastRef\":%u",
        knife.eyewitnessReleases,knife.eyewitnessCaptured,knife.eyewitnessHits,knife.eyewitnessConfirmed,knife.eyewitnessSignals,knife.eyewitnessOccluded,knife.eyewitnessLastRef);
    std::fprintf(f,",\"assaultIdentityAccepted\":%lu,\"assaultIdentityRetries\":%lu,\"assaultIdentityUnconfirmed\":%lu,\"assaultIdentityUnavailable\":%lu,\"assaultIdentityLastVictim\":%u",
        knife.identityAccepted,knife.identityRetries,knife.identityUnconfirmed,knife.identityUnavailable,knife.identityLastVictim);
    const auto hostage=NativeHostage::Snapshot();
    std::fprintf(f,",\"hostageCandidates\":%u",hostage.candidates);
    std::fprintf(f,",\"hostageNPCPerceptionFrames\":%u,\"hostageRestrainedFrames\":%u",hostage.npcFrames,hostage.restrainedFrames);
    std::fprintf(f,",\"hostageReleaseReactions\":%u",hostage.releaseReactions);
    std::fprintf(f,",\"hostageNativeMode\":%s,\"hostagePeacefulReleases\":%u",hostage.nativeMode?"true":"false",hostage.peacefulReleases);
    std::fprintf(f,",\"hostageImpactMessages\":%u,\"hostageRestrainedAnimations\":%u",hostage.impactMessages,hostage.restrainedAnimations);
    std::fprintf(f,",\"hostageBlockedScriptMessages\":%u,\"hostageSkippedPairedIK\":%u,\"hostageFacingUpdates\":%u",
        hostage.blockedScriptMessages,hostage.skippedPairedIK,hostage.facingUpdates);
    std::fprintf(f,",\"hostageDirectMoves\":%u,\"hostageBlockedMoves\":%u,\"hostageGripGapMeters\":%.3f,\"hostageVictimState\":%u,\"hostageVictimHealth\":%.3f",
        hostage.directMoves,hostage.blockedMoves,hostage.gripGap,hostage.victimState,hostage.victimHealth);
    std::fprintf(f,",\"hostageGrabInstalled\":%s,\"hostageGrabEnabled\":%s,\"hostageOwnedMask\":%u,\"hostageRef\":%u,\"hostageGrabs\":%u,\"hostageReleases\":%u,\"hostageRejected\":%u,\"hostageReleaseReason\":%u,\"hostageBeginSignals\":%u,\"hostageEndSignals\":%u,\"hostagePaths\":%u,\"hostagePoseStarted\":%u,\"hostagePoseMissing\":%u,\"hostageQueries\":%u,\"hostageQuerySignals\":%u,\"hostageNearestRef\":%u,\"hostageNearestMeters\":%.3f",
        hostage.installed?"true":"false",hostage.enabled?"true":"false",hostage.grip.ownedMask,hostage.grip.ref,
        hostage.grip.grabs,hostage.grip.releases,hostage.grip.rejected,hostage.grip.reason,hostage.beginSignals,hostage.endSignals,
        hostage.paths,hostage.poseStarted,hostage.poseMissing,hostage.queries,hostage.querySignals,hostage.nearestRef,hostage.nearestMeters);
    std::fprintf(f,",\"physicalMelee\":{\"installed\":%s,\"enabled\":%s,\"frames\":%lu,\"shapes\":%lu,\"shapeRejected\":%lu,\"casts\":%lu,\"swings\":%lu,\"hits\":%lu,\"blocked\":%lu,\"rejected\":%lu,\"lastPart\":%u,\"lastActor\":%u,\"lastType\":%d,\"speed\":%.3f,\"damage\":%.3f,\"healthBefore\":%.3f,\"healthAfter\":%.3f}",
        melee.installed?"true":"false",melee.enabled?"true":"false",melee.frames,melee.shapes,melee.shapeRejected,melee.casts,melee.swings,melee.hits,melee.blocked,melee.rejected,
        melee.lastPart,melee.lastActor,melee.lastType,melee.lastSpeed,melee.lastDamage,melee.healthBefore,melee.healthAfter);
    std::fprintf(f,",\"meleeCorpseHits\":%lu,\"meleeAudioPlayed\":%lu,\"stunAudioAsset\":%s",melee.corpseHits,melee.audioPlayed,melee.stunAudioAsset?"true":"false");
    std::fprintf(f,",\"physicalPunchesEnabled\":%s,\"physicalGunButtEnabled\":%s",melee.punchesEnabled?"true":"false",melee.gunButtEnabled?"true":"false");
    std::fprintf(f,",\"meleeCompactReactions\":%lu,\"meleeCorpseImpulse\":%.5f",melee.compactReactions,melee.lastCorpseImpulse);
    std::fprintf(f,",\"meleeFlinchStarts\":%lu,\"meleeFlinchFailures\":%lu",melee.flinchStarts,melee.flinchFailures);
    std::fprintf(f,",\"stunHits\":%lu,\"stunKnockoutRequests\":%lu,\"stunKnockoutFallbacks\":%lu,\"stunPending\":%u,\"stunPercent\":%.2f",
        melee.stunHits,melee.stunKnockoutRequests,melee.stunKnockoutFallbacks,melee.stunPending,melee.stunPercent);
    std::fprintf(f,",\"meleeImpactAudioAssets\":%u",melee.impactAudioAssets);
    std::fprintf(f,",\"physicalAssaultHits\":%lu,\"physicalAssaultSignals\":%lu",melee.assaultHits,melee.assaultSignals);
    const auto meleeInventory=MeleeDebugInventory::Snapshot();
    std::fprintf(f,",\"meleeDebugInventory\":{\"enabled\":%s,\"ready\":%s,\"templates\":%u,\"given\":%u,\"existing\":%u,\"failed\":%u,\"pending\":%u,\"lastType\":%d,\"lastFailure\":%u}",
        meleeInventory.enabled?"true":"false",meleeInventory.ready?"true":"false",meleeInventory.templates,meleeInventory.given,meleeInventory.existing,meleeInventory.failed,meleeInventory.pending,meleeInventory.lastType,meleeInventory.lastFailure);
    std::fprintf(f,",\"meleeRenderSamples\":%lu,\"meleeRenderRejected\":%lu,\"meleeLastContactRef\":%u,\"meleeLastContactTable\":%u",melee.renderSamples,melee.renderRejected,melee.lastContactRef,melee.lastContactTable);
    std::fprintf(f,",\"interactionPlayerTickConnected\":%s",interaction.playerTickConnected?"true":"false");
    std::fprintf(f,",\"pdaOwnedMask\":%u,\"pdaLocation\":%u,\"pdaPositionMeters\":[%.4f,%.4f,%.4f],\"pdaQueries\":%u,\"pdaHits\":%u,\"pdaFloorHits\":%u,\"pdaQueryFailures\":%u,\"pdaRecoveries\":%u",interaction.pdaOwnedMask,interaction.pdaLocation,interaction.pdaPosition[0],interaction.pdaPosition[1],interaction.pdaPosition[2],interaction.pdaQueries,interaction.pdaHits,interaction.pdaFloorHits,interaction.pdaQueryFailures,interaction.pdaRecoveries);
    std::fprintf(f,",\"bodyGrabInstalled\":%s,\"bodyGrabEnabled\":%s,\"bodyOwnedMask\":%u,\"bodyGrabs\":%u,\"bodyReleases\":%u,\"bodyRejected\":%u",
        interaction.bodyGrabInstalled?"true":"false",interaction.bodyGrabEnabled?"true":"false",interaction.bodyOwnedMask,
        interaction.bodyGrabs,interaction.bodyReleases,interaction.bodyRejected);
    std::fprintf(f,",\"bodyWakeAttempts\":%u,\"bodyWakeFailures\":%u,\"bodyNoCandidate\":%u",
        interaction.bodyWakeAttempts,interaction.bodyWakeFailures,interaction.bodyNoCandidate);
    std::fprintf(f,",\"bodyReleaseReason\":%u,\"bodyPoseHolds\":%u,\"bodyLeadLimited\":%u",
        interaction.bodyReleaseReason,interaction.bodyPoseHolds,interaction.bodyLeadLimited);
    std::fprintf(f,",\"bodyReleaseReasons\":[");
    for(unsigned r=0;r<16;++r)std::fprintf(f,"%s%u",r?",":"",interaction.bodyReleaseReasons[r]);
    std::fprintf(f,"]");
    std::fprintf(f,",\"bodyPinFailures\":[%u,%u,%u,%u],\"bodySolverRefreshes\":%u,\"bodyDisposals\":%u,\"bodyDisposalRejected\":%u,\"bodyDisposalAvailable\":%s",
        interaction.bodyPinFailures[0],interaction.bodyPinFailures[1],interaction.bodyPinFailures[2],interaction.bodyPinFailures[3],
        interaction.bodySolverRefreshes,interaction.bodyDisposals,interaction.bodyDisposalRejected,interaction.bodyDisposalAvailable?"true":"false");
    std::fprintf(f,",\"bodyPhysicsRecoveries\":%u,\"bodyLeaseCleanups\":%u",interaction.bodyPhysicsRecoveries,interaction.bodyLeaseCleanups);
    const auto crime=BodyDisposal::CrimeSnapshot();
    const auto props=PropGrab::Snapshot();
    std::fprintf(f,",\"propGrabInstalled\":%s,\"propGrabEnabled\":%s,\"propOwnedMask\":%u,\"propGrabs\":%u,\"propReleases\":%u,\"propTransfers\":%u,\"propLost\":%u,\"propScanned\":%u,\"propPhysical\":%u,\"propEligible\":%u,\"propNearestRef\":%u,\"propNearestMeters\":%.3f,\"propNearestReason\":%u",
        props.installed?"true":"false",props.enabled?"true":"false",props.grip.ownedMask,props.grip.grabs,props.grip.releases,
        props.grip.transfers,props.grip.lost,props.scanned,props.physical,props.eligible,props.nearestRef,props.nearestMeters,props.nearestReason);
    std::fprintf(f,",\"bodyCrimeHookReady\":%s,\"bodyCrimeQueries\":%u,\"bodyCrimeSignals\":%u,\"bodyCrimeRef\":%u,\"bodyCrimeNativeMatches\":%u",
        crime.installed?"true":"false",crime.calls,crime.signals,crime.bodyRef,crime.nativeMatches);
    std::fprintf(f,",\"pairSplitAttempts\":%lu,\"pairSplitAccepted\":%lu,\"pairSplitFailed\":%lu,\"lastPairSplitFailure\":%u",
        interaction.pairSplitAttempts,interaction.pairSplitAccepted,interaction.pairSplitFailed,interaction.lastPairSplitFailure);
    std::fprintf(f,",\"interactionInstalled\":%s,\"interactionEnabled\":%s,\"interactionTicks\":%lu,\"interactionAccepted\":%lu,\"interactionRejected\":%lu,\"twoHandSupportTicks\":%lu,\"heldItemRefs\":[%u,%u],\"handOwners\":[%u,%u]",
        interaction.installed?"true":"false",interaction.enabled?"true":"false",interaction.ticks,
        interaction.accepted,interaction.rejected,interaction.supportTicks,interaction.held[0],interaction.held[1],interaction.owner[0],interaction.owner[1]);
    std::fprintf(f,",\"foregripErrorCm\":%.3f",interaction.foregripErrorCm);
    std::fprintf(f,",\"interactionGameplay\":%s,\"interactionSupported\":%s,\"interactionBusy\":%s,\"interactionTrackingFresh\":%s,\"interactionPaused\":%s,\"interactionCandidateCount\":%u,\"interactionNearestMeters\":[%.4f,%.4f]",
        interaction.gameplay?"true":"false",interaction.supported?"true":"false",interaction.busy?"true":"false",
        interaction.trackingFresh?"true":"false",interaction.paused?"true":"false",interaction.candidateCount,
        interaction.nearestMeters[0],interaction.nearestMeters[1]);
    std::fprintf(f,",\"interactionHandFresh\":[%s,%s],\"interactionArmed\":[%s,%s],\"interactionGripDown\":[%s,%s],\"interactionGrabAllowed\":[%s,%s],\"interactionNativeHandValid\":[%s,%s]",
        interaction.handFresh[0]?"true":"false",interaction.handFresh[1]?"true":"false",
        interaction.armed[0]?"true":"false",interaction.armed[1]?"true":"false",
        interaction.gripDown[0]?"true":"false",interaction.gripDown[1]?"true":"false",
        interaction.grabAllowed[0]?"true":"false",interaction.grabAllowed[1]?"true":"false",
        interaction.nativeHandValid[0]?"true":"false",interaction.nativeHandValid[1]?"true":"false");
    std::fprintf(f,",\"hostageNativeActive\":%s",hostage.nativeActive?"true":"false");
    const auto grip=HandsAim::SnapshotGrip();
    std::fprintf(f,",\"fireMask\":%u,\"triggerStarts\":[%lu,%lu],\"triggerEnds\":[%lu,%lu],\"triggerTypes\":[%d,%d],\"triggerCounts\":[%d,%d],\"triggerStates\":[%d,%d],\"triggerChambers\":[%d,%d],\"triggerReasons\":[%d,%d]",
        aim.fireMask,aim.triggerStarts[0],aim.triggerStarts[1],aim.triggerEnds[0],aim.triggerEnds[1],
        aim.triggerType[0],aim.triggerType[1],aim.triggerCount[0],aim.triggerCount[1],aim.triggerState[0],aim.triggerState[1],
        aim.triggerChamber[0],aim.triggerChamber[1],aim.triggerReason[0],aim.triggerReason[1]);
    std::fprintf(f,",\"scopeAimRefreshes\":[%lu,%lu]",aim.scopeAimRefreshes[0],aim.scopeAimRefreshes[1]);
    static HandsAim::Stats lastFire{};
    for(int h=0;h<2;++h)if(aim.triggerStarts[h]!=lastFire.triggerStarts[h]||aim.triggerReason[h]!=lastFire.triggerReason[h]){
        char message[160]{};std::snprintf(message,sizeof(message),"Trigger hand=%d type=%d count=%d chamber=%d state=%d reason=%d starts=%lu mask=%u",
            h,aim.triggerType[h],aim.triggerCount[h],aim.triggerChamber[h],aim.triggerState[h],aim.triggerReason[h],aim.triggerStarts[h],aim.fireMask);
        Log(message);
    }
    lastFire=aim;
    std::fprintf(f,",\"leftWeaponBarrelAxis\":%d,\"rightWeaponBarrelAxis\":%d,\"leftGripResolved\":%lu,\"rightGripResolved\":%lu,\"leftGripRejected\":%lu,\"rightGripRejected\":%lu",
        grip.barrelAxis[0],grip.barrelAxis[1],grip.resolved[0],grip.resolved[1],grip.rejected[0],grip.rejected[1]);
    const auto scope=HandsScope::Snapshot();
    std::fprintf(f,",\"scopeBlockReason\":\"%s\",\"scopeUpdates\":%lu,\"scopeContextRejected\":%lu,\"scopeEligibleTicks\":%lu,\"scopeCameraMode\":%d",
        scope.blockReason,scope.updates,scope.contextRejected,scope.eligibleTicks,scope.cameraMode);
    std::fprintf(f,",\"scopeModeStack\":[%d,%d,%d,%d,%d,%d]",scope.stack[0],scope.stack[1],scope.stack[2],scope.stack[3],scope.stack[4],scope.stack[5]);
    std::fprintf(f,",\"scopeWeaponType\":%d,\"scopeHand\":%u,\"scopeCapable\":%s",scope.weaponType,scope.hand,scope.capable?"true":"false");
    // Persist why a real attempt was rejected; end-of-session snapshots often
    // contain only invalid hands after the user takes off the headset.
    static const char* lastScopeReason=nullptr;
    static DWORD lastScopeApproachLog=0;
    const bool scopeApproach=scope.eyeDistanceMeters>0&&scope.eyeDistanceMeters<=.4f&&
        now-lastScopeApproachLog>=1000;
    if(scope.installed&&(lastScopeReason!=scope.blockReason||scopeApproach)) {
        char message[256]{};
        std::snprintf(message,sizeof(message),"Scope: %s; eye=%.3fm angle=%.1f mode=%d eligibleTicks=%lu entries=%lu contextRejected=%lu type=%d hand=%u capable=%d",
            scope.blockReason,scope.eyeDistanceMeters,scope.alignmentDegrees,scope.cameraMode,
            scope.eligibleTicks,scope.entered,scope.contextRejected,scope.weaponType,scope.hand,int(scope.capable));
        Log(message);lastScopeReason=scope.blockReason;lastScopeApproachLog=now;
    }
    std::fprintf(f,",\"immersiveScopeInstalled\":%s,\"immersiveScopeEnabled\":%s,\"immersiveScopeOwned\":%s,\"immersiveScopeEligible\":%s,\"immersiveScopeDesired\":%s,\"scopeEyeDistanceMeters\":%.4f,\"scopeAlignmentDegrees\":%.2f,\"scopeAutoEntered\":%lu,\"scopeAutoExited\":%lu,\"scopeRejected\":%lu",
        scope.installed?"true":"false",scope.enabled?"true":"false",scope.owned?"true":"false",
        scope.eligible?"true":"false",scope.desired?"true":"false",scope.eyeDistanceMeters,
        scope.alignmentDegrees,scope.entered,scope.exited,scope.rejected);
    std::fprintf(f,",\"controllerAimEnabled\":%s,\"aimHooksInstalled\":%s,\"aimTargets\":%lu,\"aimCollisionRays\":%lu,\"aimShots\":%lu,\"aimRejected\":%lu,\"leftAimShots\":%lu,\"rightAimShots\":%lu,\"inputMenuActive\":%s,\"inputMenuHeldMask\":%u",
        controllerAim?"true":"false",aim.installed?"true":"false",aim.targets,aim.rays,aim.shots,aim.rejected,
        aim.handShots[0],aim.handShots[1],inputStats.menuActive?"true":"false",inputStats.menuHeldMask);
    std::fprintf(f,",\"inputHelperRunning\":%s,\"inputHelperPid\":%lu,\"inputHelperStarts\":%lu,\"inputNativeError\":%lu,\"inputExitReason\":%lu,\"inputReleaseCount\":%lu",
        InputRunning()?"true":"false",inputHost.dwProcessId,inputStarts,inputNativeError,inputExitReason,inputReleaseCount);
    std::fprintf(f,",\"headAlignedToCamera\":%s,\"cameraReferenceReady\":%s",
        cameraReference?"true":"false",cameraReferenceReady.load()?"true":"false");
    std::fprintf(f,",\"inputScreenMode\":\"%s\",\"nativeListSelecting\":%s,\"nativeListsAllowed\":%s,\"nativeInventoryAllowed\":%s,\"playerControlsAllowed\":%s",
        GameUI::Name(controlScreen.mode),nativeListSelecting?"true":"false",controlScreen.nativeListsAllowed?"true":"false",
        controlScreen.nativeInventoryAllowed?"true":"false",playerControlsAllowed?"true":"false");
    const auto nativeControl=HandsGame::ReadNativeControlState();
    std::fprintf(f,",\"nativeControlKnown\":%s,\"nativeForcedCamera\":%s,\"nativeCameraMode\":%d,\"nativeActionId\":%lu",
        nativeControl.known?"true":"false",nativeControl.forcedCamera?"true":"false",nativeControl.cameraMode,
        static_cast<unsigned long>(nativeControl.action));
    std::fprintf(f,",\"nativeTraversalView\":%s,\"nativeMovementTraversal\":%s",nativeControl.traversal?"true":"false",nativeControl.movementTraversal?"true":"false");
    static HandsGame::NativeControlState lastNativeControl{};
    if(nativeControl.known&&(!lastNativeControl.known||nativeControl.action!=lastNativeControl.action||
       nativeControl.cameraMode!=lastNativeControl.cameraMode||nativeControl.forcedCamera!=lastNativeControl.forcedCamera)){
        char message[160]{};std::snprintf(message,sizeof(message),"Native control: action=0x%08lx camera=%d forced=%d input=%d list=%d",
            static_cast<unsigned long>(nativeControl.action),nativeControl.cameraMode,nativeControl.forcedCamera,
            playerControlsAllowed,nativeListSelecting);Log(message);
    }
    lastNativeControl=nativeControl;
    std::fprintf(f,",\"leftArmSolved\":%lu,\"rightArmSolved\":%lu,\"leftArmRejected\":%lu,\"rightArmRejected\":%lu,\"leftReachClamped\":%lu,\"rightReachClamped\":%lu",
        game.armSolved[0],game.armSolved[1],game.armRejected[0],game.armRejected[1],game.reachClamped[0],game.reachClamped[1]);
    std::fprintf(f,",\"mirrorHooksReady\":%s,\"mirrorArmPoses\":%lu,\"mirrorArmRestores\":%lu,\"mirrorArmRejected\":%lu",game.mirrorHooksReady?"true":"false",game.mirrorArmPoses,game.mirrorArmRestores,game.mirrorArmRejected);
    std::fprintf(f,",\"armRenderRestores\":%lu,\"armRenderRejected\":%lu",game.armRenderRestores,game.armRenderRejected);
    std::fprintf(f,",\"shieldArmRenderRestores\":%lu,\"shieldArmRenderMisses\":%lu",game.shieldArmRenderRestores,game.shieldArmRenderMisses);
    std::fprintf(f,",\"trackedWrists\":%s,\"armRootAdjusted\":[%lu,%lu],\"wristTargetErrorCentimeters\":[%.4f,%.4f],\"handWorldCollision\":%s,\"visualCollisionStops\":[%lu,%lu]",
        headRelative&&!diagnostic?"true":"false",game.armRootAdjusted[0],game.armRootAdjusted[1],
        game.wristTargetErrorUnits[0]*100/unitsPerMeter,game.wristTargetErrorUnits[1]*100/unitsPerMeter,
        handWorldCollision?"true":"false",visualCollisionStops[0].load(),visualCollisionStops[1].load());
    std::fprintf(f,",\"stereoPoseReuses\":%lu",stereoPoseReuses.load());
    std::fprintf(f,",\"handCollisionMode\":%d,\"weaponContactPitchDegrees\":[%.3f,%.3f]",handCollisionMode,contactPitch[0].load(),contactPitch[1].load());
    std::fprintf(f,",\"captiveFiltered\":%lu,\"captiveMirrored\":%lu,\"captiveMirrorRejected\":%lu",game.captiveFiltered,game.captiveMirrored,game.captiveMirrorRejected);
    std::fprintf(f,",\"torsoUprightApplied\":%lu,\"torsoUprightRejected\":%lu",game.torsoUprightApplied,game.torsoUprightRejected);
    std::fprintf(f,",\"headRelative\":%s,\"maxReachFromHeadMeters\":%.3f,\"inputEnabled\":%s,\"inputReady\":%s,\"inputEvents\":%lu,\"inputFailures\":%lu,\"inputGatedTicks\":%lu,\"inputMouseSteps\":%lu,\"inputLeftArmed\":%s,\"inputRightArmed\":%s",
        headRelative?"true":"false",maxHeadReach,inputEnabled?"true":"false",inputAvailable?"true":"false",
        inputStats.events,inputStats.failures,inputStats.gatedTicks,inputStats.mouseSteps,
        inputStats.armed[0]?"true":"false",inputStats.armed[1]?"true":"false");
    std::fputs(",\"trackingSource\":",f);JsonString(f,trackingSource);
    std::fprintf(f,",\"relayRunning\":%s,\"relayPid\":%lu,\"compositorPid\":%lu,\"solverCalls\":%lu,\"playerCalls\":%lu,\"leftApplied\":%lu,\"rightApplied\":%lu,\"leftRotationApplied\":%lu,\"rightRotationApplied\":%lu,\"contextRejected\":%lu,\"lateCalls\":%lu,\"orientationRejected\":%lu,\"skipped\":%lu,\"player\":\"0x%08lx\",\"targetCalls\":%lu,\"hands\":[",
        RelayRunning()?"true":"false",relay.dwProcessId,activeProducerPid,game.calls,game.playerCalls,game.applied[0],game.applied[1],game.orientationApplied[0],game.orientationApplied[1],game.contextRejected,game.lateCalls,game.orientationRejected,game.skipped,static_cast<unsigned long>(game.player),targetCalls.load());
    for(int hand=0;hand<2;++hand) {
        const auto& h=live.hands[hand];
        std::fprintf(f,"%s{\"tracked\":%s,\"inputValid\":%s,\"positionMeters\":[%.5f,%.5f,%.5f],\"trigger\":%.4f,\"grip\":%.4f,\"buttons\":%u,\"stick\":[%.4f,%.4f],\"freshTargets\":%lu,\"staleTargets\":%lu}",
            hand?",":"",ValidHand(h,now)?"true":"false",h.inputValid?"true":"false",h.pose.position[0],h.pose.position[1],h.pose.position[2],h.trigger,h.grip,h.buttons,h.stick[0],h.stick[1],freshTargets[hand].load(),staleTargets[hand].load());
    }
    std::fputs("]}\n",f);std::fclose(f);RuntimePaths::PublishStatus(temporary,path);
}
DWORD WINAPI Worker(void*) {
    wchar_t path[MAX_PATH]{}; // INI paths remain beside the module.
    logFile=RuntimePaths::OpenLog(RuntimePaths::File(folder,L"hands.log"));
    Log("Hands 0.4: absolute mirrored grip, controller firearm rays, full arm IK and Touch gameplay/menu controls. F11 toggles VR controls; F7 recenters.");
    wchar_t exe[MAX_PATH]{};char digest[65]{};GetModuleFileNameW(nullptr,exe,MAX_PATH);
    if(!HashFile(exe,digest)||!GameProfile::SupportedHash(digest)) {
        Log("REFUSED: unsupported EXE; no hooks installed.");Status("unsupported_exe");return 1;
    }
    GameAddress::Select(GameProfile::IdentifyDigest(digest)->kind,reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    if(!GameRuntime::Wait(GetCurrentProcess())){Log("REFUSED: native runtime layout is not ready or differs; no hooks installed.");Status("runtime_layout_mismatch");return 1;}
    swprintf(path,MAX_PATH,L"%ls\\hands.ini",folder);
    modFeatures=ModFeatures::Load(folder);
    GripEditor::Initialize(folder);
    NativeKnifeThrow::ConfigureWitnesses(GetPrivateProfileIntW(L"Interaction",L"ThrowWitnesses",1,path)!=0);
    unitsPerMeter=static_cast<float>(GetPrivateProfileIntW(L"Hands",L"UnitsPerMeter",100,path));
    if(unitsPerMeter<1||unitsPerMeter>1000)unitsPerMeter=100;
    int centimeters=GetPrivateProfileIntW(L"Hands",L"MaxDisplacementCentimeters",65,path);
    if(centimeters<1||centimeters>100)centimeters=65;maxDisplacement=centimeters/100.0f;
    diagnostic=GetPrivateProfileIntW(L"Hands",L"DiagnosticMotion",0,path)!=0;
    if(!diagnostic) {
        HMODULE cameraModule=GetModuleHandleW(L"BloodMoneyCamera.dll");
        if(cameraModule)cameraReference=reinterpret_cast<CameraHands::ReadReference>(
            GetProcAddress(cameraModule,"BloodMoneyCamera_GetTrackingReference"));
        cameraReferenceReady=cameraReference==nullptr;
        Log(cameraReference?"Camera and hands share the camera's calibrated head reference.":"Camera reference bridge unavailable; use F7 with hands enabled to align legacy camera builds.");
    }
    headRelative=GetPrivateProfileIntW(L"Hands",L"HeadRelative",1,path)!=0;
    controllerAim=GetPrivateProfileIntW(L"Hands",L"ControllerAim",1,path)!=0&&headRelative&&!diagnostic;
    int reach=GetPrivateProfileIntW(L"Hands",L"MaxReachFromHeadCentimeters",200,path);
    if(reach<20||reach>200)reach=200;maxHeadReach=reach/100.0f;
    const int stretch=GetPrivateProfileIntW(L"Hands",L"MaxArmStretchPercent",100,path);
    HandsGame::ConfigureHostageArmOffset(modFeatures.hostageBackMeters*unitsPerMeter);
    const int armLength=GetPrivateProfileIntW(L"Hands",L"TrackedArmLengthPercent",100,path);
    HandsGame::ConfigureReach((stretch>=100&&stretch<=125?stretch:100)/100.0f,(armLength>=85&&armLength<=100?armLength:100)/100.f);
    HandsGame::ConfigureNativeArmReach(GetPrivateProfileIntW(L"Hands",L"NativeArmReach",1,path)!=0);
    handCollisionMode=GetPrivateProfileIntW(L"Hands",L"HandWorldCollision",0,path);
    if(handCollisionMode<0||handCollisionMode>2)handCollisionMode=0;
    handWorldCollision=handCollisionMode!=0;
    HandsGame::ConfigureTrackedHands(headRelative&&!diagnostic);
    HandsGame::ConfigureFirstPersonReach(headRelative&&!diagnostic);
    HandsGame::ConfigureMirrorArmReach(GetPrivateProfileIntW(L"Hands",L"MirrorArmReach",1,path)!=0);
    bool physicalCrouchEnabled=modFeatures.physicalCrouch;
    HandsGame::ConfigureCrouchTorso(physicalCrouchEnabled&&modFeatures.nativeSneakIdle&&modFeatures.uprightCrouchTorso,
        modFeatures.fullCrouchHeightMeters,modFeatures.crouchZoneHysteresisMeters);
    int up=GetPrivateProfileIntW(L"Hands",L"HeadOffsetUpCentimeters",0,path);
    int forward=GetPrivateProfileIntW(L"Hands",L"HeadOffsetForwardCentimeters",0,path);
    headOffsetUp=(up>=-30&&up<=30?up:0)/100.0f;
    headOffsetForward=(forward>=-30&&forward<=30?forward:0)/100.0f;
    HandsInput::Config inputConfig;HandsInput::LoadConfig(path,inputConfig);inputEnabled=inputConfig.enabled&&!diagnostic;
    enabled=GetPrivateProfileIntW(L"Hands",L"Enabled",1,path)!=0;calibrationPending=enabled.load();
    if(MH_Initialize()!=MH_OK||!HandsGame::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),Targets,nullptr)) {
        Log("REFUSED: skeletal hook installation/signature check failed.");Status("hook_failed");return 2;
    }
    Log(enabled.load()?"Skeletal hooks installed; waiting for a mission and fresh Touch poses to calibrate.":"Skeletal hooks installed; F11 enables hands and controls.");
    if(controllerAim) {
        aimInstalled=HandsAim::Install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
        Log(HandsNativeLaser::Installed()?"Both VR lasers use the native rLaserAim effect; screen-space left dot disabled.":"Native laser adapter unavailable; legacy left-dot fallback retained.");
        if(aimInstalled)if(const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll")) {
            const auto registerTargets=reinterpret_cast<CameraAim::RegisterTargets>(GetProcAddress(camera,"BloodMoneyCamera_RegisterAimTargets"));
            Log(registerTargets&&registerTargets(CameraAim::Version,HandsAim::ReadReticles)?
                "Dual firearm collision targets registered: left cyan reticle, right native reticle.":
                "Dual reticle bridge unavailable in this camera DLL.");
        }
        Log(aimInstalled?"Controller firearm collision/target hooks installed.":"Controller aim hook verification failed; Touch firing is disabled while native mouse controls remain available.");
    }
    if(!diagnostic) {
        const bool interaction=InteractionRuntime::Install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),path,unitsPerMeter);
        Log(NativeContextMenu::Failure());
        HandsGame::SetFinalPoseCallback(InteractionRuntime::AfterPose,nullptr);
        HandsGame::SetCaptivePoseCallback(NativeHostage::VisualHand);
        HandsGame::SetCaptiveAnimationCallback(NativeHostage::UpperAnimation);
        HandsGame::SetImpactAnimationCallback(PhysicalMelee::FaceReactionPose);
        Log(interaction?"Physical grip pickup/drop/chest storage installed; both hands share native item ownership.":"Physical grip adapter verification failed; native controls retained.");
    }
    if(headRelative&&!diagnostic&&controllerAim&&aimInstalled)
        Log(HandsScope::Install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),path)?
            "Immersive scope installed: raise a scoped firearm to either eye; lower it to leave native zoom.":
            "Immersive scope unavailable: native signature or camera scope bridge check failed.");
    if(inputEnabled&&CreateInputMapping())StartInputHost();
    if(diagnostic)Log("Offline diagnostic motion selected; physical Meta runtime will not be initialized.");
    else Log("Waiting for the camera to select the VR backend before starting controller tracking.");
    DWORD nextStatus=0,nextMirror=0,nextHost=GetTickCount()+5000,nextRelay=GetTickCount()+5000,nextInput=GetTickCount()+2000;
    ControllerGestures::Engine controllerGestures;bool pendingOptions=false;DWORD optionsAt=0;
    bool gripKeyDown=false,gripDirectDown=false,gripSwitchDown=false,gripChordLatched=false;DWORD gripChordAt=0;
    bool panelArmed=false;unsigned panelButtons=0;int panelDirection=0;DWORD panelRepeat=0;
    bool keyDown[2]{},recenterDown=false;
    for(;;) {
        const DWORD now=GetTickCount();
        if(static_cast<LONG>(now-nextMirror)>=0&&!HandsGame::Snapshot().mirrorHooksReady){
            nextMirror=now+1000;
            const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");
            const auto registerRender=camera?reinterpret_cast<CameraBones::Register>(GetProcAddress(camera,"BloodMoneyCamera_RegisterBoneRender")):nullptr;
            if(HandsGame::ConnectMirrorHooks(registerRender))Log("Tracked arms connected to the camera-owned bone conversion hook.");
        }
        if(!diagnostic&&InteractionRuntime::Enabled()&&InteractionRuntime::ConnectPlayerTick()) {
            static bool reported=false;
            if(!reported){Log("Physical interaction and firearm triggers connected to the shared native player update.");reported=true;}
        }
        if(!diagnostic) {
            const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");
            using ReadBackend=unsigned(__cdecl*)();
            const auto read=camera?reinterpret_cast<ReadBackend>(GetProcAddress(camera,"BloodMoneyCamera_GetVRBackend")):nullptr;
            const auto selected=read?static_cast<VRBackend::Kind>(read()):VRBackend::Kind::Auto;
            if(selected!=runtimeBackend&&runtimeBackend==VRBackend::Kind::Meta)BeginBackendStop();
            if(backendStopping)FinishBackendStop();
            if(!backendStopping&&selected!=runtimeBackend&&(selected==VRBackend::Kind::Meta||selected==VRBackend::Kind::OpenXR)) {
                runtimeBackend=selected;backendStopped=false;
                if(selected==VRBackend::Kind::Meta){if(CreateTrackingMapping())StartHost();StartRelay();}
                Log(selected==VRBackend::Kind::Meta?"Meta controllers selected.":"OpenXR controllers selected; poses and input come directly from the rendering session.");
            }
        }
        if(!diagnostic&&runtimeBackend==VRBackend::Kind::Meta&&shared) {
            InterlockedExchange(&shared->consumerHeartbeatTick,static_cast<LONG>(now));
            if(host.hProcess&&!HostRunning()) {
                const LONG exitedPid=static_cast<LONG>(host.dwProcessId);
                CloseHandle(host.hProcess);host={};
                if(std::strcmp(trackingSource,"Meta background diagnostic")==0)ResetCalibration();
                // Release only this dead process's claim. A different --serve
                // process may own the mapping; its publication must stay intact.
                InterlockedCompareExchange(&shared->hostPid,0,exitedPid);
                Log("Touch tracking process exited; waiting to reconnect.");
            }
            if(!host.hProcess&&static_cast<LONG>(now-nextHost)>=0) {
                nextHost=now+5000;
                if(InterlockedCompareExchange(&shared->hostPid,0,0)==0)StartHost();
            }
        }
        StoreTracking(diagnostic?DiagnosticFrame(now):ReadTracking());
        SyncCameraReference();
        const bool recenter=(GetAsyncKeyState(VK_F7)&0x8000)!=0;
        if(recenter&&!recenterDown&&Focused()) {
            ResetCalibration();calibrationPending=enabled.load();Log("Camera recenter requested; controller calibration queued with the new head origin.");
        }
        recenterDown=recenter;
        if(!diagnostic&&runtimeBackend==VRBackend::Kind::Meta) {
            if(relay.hProcess&&!RelayRunning()) {CloseHandle(relay.hProcess);relay={};Log("Compositor relay helper exited; waiting to reconnect.");}
            if(!relay.hProcess&&static_cast<LONG>(now-nextRelay)>=0){nextRelay=now+5000;StartRelay();}
        }
        const int keys[2]={VK_F11,VK_F12};
        for(int key=0;key<2;++key) {
            const bool down=(GetAsyncKeyState(keys[key])&0x8000)!=0;
            // Shift+F11 stops the recorder without toggling hands.
            if(down&&!keyDown[key]&&(key!=0||!(GetAsyncKeyState(VK_SHIFT)&0x8000))&&Focused()) {
                if(key==0) {
                    enabled=!enabled.load();
                    if(enabled.load()) {
                        const bool ok=Calibrate();
                        calibrationPending=!ok;
                        Log(ok?"Hands enabled and controllers calibrated.":"Hands enabled; calibration queued until both Touch controllers are tracked in the focused game.");
                    } else {calibrationPending=false;HandsAim::Clear();Log("Hands and controller aim disabled; native animation and aiming selected.");}
                } else {
                    const bool ok=Calibrate();calibrationPending=!ok;
                    Log(ok?"Both controllers calibrated. Position and orientation follow controller motion.":"Calibration queued: enable F9 output, wear the headset and wake both Touch controllers.");
                }
            }
            keyDown[key]=down;
        }
        if(calibrationPending&&Focused()&&Calibrate()) {
            calibrationPending=false;Log("Queued calibration completed; both Touch controllers are tracked.");
        }
        Hands::TrackingFrame inputFrame{};
        bool inputCalibrated=false;
        AcquireSRWLockShared(&trackingLock);inputFrame=current;inputCalibrated=calibrated;ReleaseSRWLockShared(&trackingLock);
        const auto vrOptions=OptionsBridge::Current();
        controlScreen=HandsGame::ScreenState();
        static bool closetReady=false,closetDown=false;
        static bool closetYReady=false;
        static std::uint32_t closetYPressed=0;
        const bool exitDown=inputFrame.hands[Hands::Right].inputValid&&(inputFrame.hands[Hands::Right].buttons&2u)!=0;
        if(!controlScreen.closet){closetReady=false;closetDown=false;}
        else {
            if(!exitDown)closetReady=true;
            if(closetReady&&exitDown&&!closetDown&&Focused()&&!vrOptions.panelOpen&&GetTickCount()-inputFrame.tick<=100)
                NativeContextMenu::RequestClosetExit();
            closetDown=exitDown;inputFrame.hands[Hands::Right].buttons&=~2u;
        }
        if(!controlScreen.closet||!inputFrame.hands[Hands::Left].inputValid||!Focused()||
           vrOptions.panelOpen||now-inputFrame.tick>100){
            closetYReady=false;closetYPressed=0;
        }else if(inputFrame.hands[Hands::Left].buttons&0x200u){
            if(closetYReady){closetYReady=false;closetYPressed=now;}
        }else{
            if(closetYPressed&&now-closetYPressed<ContextMenuLogic::HoldMs)NativeContextMenu::RequestClosetExit();
            closetYReady=true;closetYPressed=0;
        }
        const auto nativeControl=HandsGame::ReadNativeControlState();
        const auto leasedMovement=static_cast<NativeTraversalMovement::Kind>(OptionsBridge::TraversalMovement(nativeControl.player,nativeControl.scene));
        const bool nativeGameplay=controlScreen.mode==GameUI::Mode::Gameplay&&HandsGame::InputAllowed();
        const bool ordinary=nativeGameplay&&nativeControl.known&&nativeControl.cameraMode==2&&nativeControl.firstPersonAllowed&&
            !nativeControl.forcedCamera;
        const auto controlMovement=NativeTraversalMovement::Control(nativeControl.movementTraversal?
            nativeControl.movement:NativeTraversalMovement::Kind::None,leasedMovement,ordinary);
        const bool nativeTraversal=nativeControl.known&&(nativeControl.traversal||controlMovement!=NativeTraversalMovement::Kind::None);
        // Scripted/native forced views can bypass StateFit/AfterPose entirely.
        // Retain the pre-action room heading through that gap; the next native
        // FPS pose resumes it once, without resetting HMD/controller tracking.
        if(nativeControl.known&&(nativeControl.forcedCamera||nativeTraversal||
            controlScreen.mode==GameUI::Mode::Scripted||controlScreen.mode==GameUI::Mode::Movie))
            InteractionRuntime::SuspendCameraReference(nativeControl.player);
        static ViewTransition::Gate viewTransition;
        if(!vrOptions.firstPerson)viewTransition={};
        const float move=std::hypot(inputFrame.hands[Hands::Left].stick[0],inputFrame.hands[Hands::Left].stick[1]);
        const bool freshMove=Focused()&&compositorSelected.load()&&inputFrame.present&&inputFrame.mounted&&
            inputFrame.hands[Hands::Left].inputValid&&now-inputFrame.tick<=100&&
            now-inputFrame.hands[Hands::Left].pose.tick<=100&&!vrOptions.panelOpen;
        // Retain the shared tracking reference across actions. Native FPS
        // returning owns the exit even while the renderer blends its observer.
        // Authored clothes/key-card/switch actions also lock the console
        // camera. They must not inherit the window's release-to-walk gate.
        const bool traversalExit=nativeControl.known&&!nativeControl.containerDisposal&&
            controlMovement!=NativeTraversalMovement::Kind::None;
        if(vrOptions.firstPerson)viewTransition.Tick(nativeControl.player,nativeControl.scene,traversalExit,ordinary,freshMove,move,now);
        if(viewTransition.Align(nativeControl.player,nativeControl.scene,ordinary&&freshMove,
            [](auto player,auto scene){return OptionsBridge::AlignHeading(player,scene);})){
            // Share this yaw-only reference with hands in the same iteration.
            // No standing-height or room-position calibration is changed.
            SyncCameraReference(nativeControl.player);
        }
        if(viewTransition.blockMove){
            inputFrame.hands[Hands::Left].stick[0]=inputFrame.hands[Hands::Left].stick[1]=0;
        }
        static Requiem::WakeButton wakeButton,wakeKey;
        const bool wakeActive=controlScreen.requiemWake&&enabled.load()&&Focused()&&!vrOptions.panelOpen;
        const auto& wakeHand=inputFrame.hands[Hands::Right];
        const bool wakeFresh=compositorSelected.load()&&inputFrame.present&&inputFrame.mounted&&
            now-inputFrame.tick<=100&&wakeHand.inputValid&&now-wakeHand.pose.tick<=100;
        const bool wakeA=wakeButton.Tick(wakeActive,wakeFresh,(wakeHand.buttons&1u)!=0);
        const bool wakeF5=wakeKey.Tick(wakeActive,true,(GetAsyncKeyState(VK_F5)&0x8000)!=0);
        if(wakeA||wakeF5){
            const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll");
            using Wake=BOOL(__cdecl*)();
            const auto wake=camera?reinterpret_cast<Wake>(GetProcAddress(camera,"BloodMoneyCamera_RequiemWake")):nullptr;
            Log(wake&&wake()?"Requiem wake button: native recovery queued.":"Requiem wake button: native recovery unavailable.");
        }

        HandsGame::PublishHeadHeight(inputFrame.head.position[1],enabled.load()&&compositorSelected.load()&&
            nativeGameplay&&inputFrame.head.positionValid&&inputFrame.head.orientationValid&&
            now-inputFrame.head.tick<=100,inputFrame.head.tick);
        // Rebase the shared camera/hands/room origin once the authored get-up
        // ends. Do not carry lateral room offsets or HMD-follow yaw from the
        // previous mission/casket into the first standing controller pose.
        static bool requiemPendingRecenter=false;
        if(controlScreen.requiemView)requiemPendingRecenter=true;
        if(requiemPendingRecenter&&nativeGameplay&&Focused()&&compositorSelected.load()) {
            if(OptionsBridge::Command(VROptions::Recenter)){
                requiemPendingRecenter=false;Log("Requiem get-up complete: shared VR origin recentered.");
            }
        }
        playerControlsAllowed=nativeGameplay&&cameraReferenceReady.load();
        const bool controllerReady=Focused()&&compositorSelected.load()&&inputFrame.present&&inputFrame.mounted&&
            inputFrame.hands[0].inputValid&&inputFrame.hands[1].inputValid&&now-inputFrame.tick<=100;
        static NativeMapInput::Pulse mapKey;
        mapKey.Tick(NativeContextMenu::ConsumeMapRequest(),controllerReady&&enabled.load()&&!vrOptions.panelOpen,now,
            [](bool down){INPUT key{};const HandsInput::Event event{HandsInput::Event::Kind::Digital,0x32,down};
                const bool sent=HandsInput::EncodeEvent(event,key)&&SendInput(1,&key,sizeof(key))==1;
                if(sent)Log(down?"MAP: native M pressed.":"MAP: native M released.");return sent;});
        static NativeMapInput::Pulse briefingKey;
        briefingKey.Tick(NativeContextMenu::ConsumeBriefingRequest(),controllerReady&&enabled.load()&&!vrOptions.panelOpen,now,
            [](bool down){INPUT key{};const HandsInput::Event event{HandsInput::Event::Kind::Digital,0x30,down};
                const bool sent=HandsInput::EncodeEvent(event,key)&&SendInput(1,&key,sizeof(key))==1;
                if(sent)Log(down?"BRIEFING: native B pressed.":"BRIEFING: native B released.");return sent;});
        const bool gripKey=(GetAsyncKeyState(VK_F4)&0x8000)!=0;
        const bool directKey=(GetAsyncKeyState(VK_F3)&0x8000)!=0;
        const bool switchKey=(GetAsyncKeyState(VK_F2)&0x8000)!=0;
        if(Focused()&&nativeGameplay){
            if(directKey&&!gripDirectDown)GripEditor::Command(GripBridge::Version,GripBridge::Direct);
            if(switchKey&&!gripSwitchDown)GripEditor::Command(GripBridge::Version,GripBridge::SwitchHand);
        }else GripEditor::SuspendDirect();
        gripDirectDown=directKey;gripSwitchDown=switchKey;
        const bool gripChord=GripEditor::LegacyUI()&&controllerReady&&(inputFrame.hands[0].buttons&0x200u)&&(inputFrame.hands[1].buttons&2u);
        if(!gripChord){gripChordAt=0;gripChordLatched=false;}
        else if(!gripChordAt)gripChordAt=now;
        if((gripKey&&!gripKeyDown&&Focused()&&(GripEditor::LegacyUI()||GripEditor::Open()))||(gripChord&&!gripChordLatched&&now-gripChordAt>=650)){
            GripEditor::Command(GripBridge::Version,GripBridge::Toggle);gripChordLatched=true;
            if(vrOptions.panelOpen)OptionsBridge::Command(VROptions::Close);
        }
        gripKeyDown=gripKey;
        GripEditor::Input(inputFrame.hands[0].stick[0],inputFrame.hands[0].stick[1],inputFrame.hands[1].buttons&3u,
            controllerReady&&nativeGameplay&&!gripChord&&!vrOptions.panelOpen,now);
        GripEditor::Tick();
        const bool gripEditing=GripEditor::Open()&&nativeGameplay;
        HandsGame::PublishGrip(controllerReady&&enabled.load()?inputFrame.hands[0].grip:0,
            controllerReady&&enabled.load()?inputFrame.hands[1].grip:0,now);
        HandsGame::PublishTriggers(controllerReady&&enabled.load()?inputFrame.hands[0].trigger:0,
            controllerReady&&enabled.load()?inputFrame.hands[1].trigger:0);
        const auto gesture=controllerGestures.Tick((inputFrame.hands[0].buttons&0x400)!=0,(inputFrame.hands[1].buttons&4)!=0,controllerReady,now);
        static ActionViewControls::Button observerButton;
        const auto observerInput=observerButton.Tick(controllerReady&&!gripEditing&&OptionsBridge::ActionView(),
            (inputFrame.hands[1].buttons&4)!=0,gesture.rightTap);
        if(observerInput.next)OptionsBridge::ActionView(true);
        if(observerInput.consume)inputFrame.hands[1].buttons&=~4u;
        if(!gripEditing&&gesture.recenter)OptionsBridge::Command(VROptions::Recenter);
        if(!gripEditing&&gesture.options){pendingOptions=true;optionsAt=now;}
        if(pendingOptions&&now-optionsAt>1500)pendingOptions=false;
        if(pendingOptions&&controlScreen.mode==GameUI::Mode::Menu&&OptionsBridge::Command(VROptions::TogglePanel))pendingOptions=false;
        if(!controllerReady){pendingOptions=false;panelArmed=false;}
        const unsigned buttons=(inputFrame.hands[1].buttons&3)|(inputFrame.hands[0].buttons&0x100000);
        if(vrOptions.panelOpen&&controllerReady) {
            const float x=inputFrame.hands[0].stick[0],y=inputFrame.hands[0].stick[1];
            if(!panelArmed){if(!buttons&&std::fabs(x)<.25f&&std::fabs(y)<.25f)panelArmed=true;}
            else {
                const int direction=std::max(std::fabs(x),std::fabs(y))<.6f?0:
                    std::fabs(y)>=std::fabs(x)?(y>0?1:2):(x<0?3:4);
                if(direction&&(direction!=panelDirection||now-panelRepeat>=250)){
                    OptionsBridge::Command(direction==1?VROptions::Previous:direction==2?VROptions::Next:direction==3?VROptions::Decrease:VROptions::Increase);panelRepeat=now;
                }
                panelDirection=direction;
                if((buttons&1)&&!(panelButtons&1))OptionsBridge::Command(VROptions::Accept);
                if((buttons&(2|0x100000))&&!(panelButtons&(2|0x100000)))OptionsBridge::Command(VROptions::Close);
            }
        } else {panelArmed=false;panelDirection=0;}
        panelButtons=buttons;
        const bool contextSelecting=NativeContextMenu::Active()||(inputAvailable&&(inputStats.held[static_cast<unsigned>(HandsInput::Action::Use)]||
            inputStats.held[static_cast<unsigned>(HandsInput::Action::Pickup)]));
        // Elevator/context lists may pause the game just like inventory.
        // Keep only an already-owned selection across that pause; opening
        // still requires ordinary nativeListsAllowed gameplay below.
        nativeListSelecting=controlScreen.nativeInventoryAllowed&&contextSelecting;
        Hands::TrackingFrame contextFrame=inputFrame;
        InteractionRuntime::FilterInput(contextFrame,false,now);
        const bool listOpening=!gripEditing&&!gripChord&&controlScreen.nativeListsAllowed&&inputFrame.hands[Hands::Left].inputValid&&
            now-inputFrame.hands[Hands::Left].pose.tick<=100&&(contextFrame.hands[Hands::Left].buttons&0x300);
        const bool listInput=nativeListSelecting||listOpening;
        listOverlayActive=listInput&&Focused()&&!vrOptions.panelOpen;
        contextOverlayActive=(contextSelecting||listOpening)&&controlScreen.nativeInventoryAllowed&&
            Focused()&&!vrOptions.panelOpen;
        listOverlayTick=now;
        Hands::Pose neutralHead{};
        AcquireSRWLockShared(&trackingLock);neutralHead=neutral.head;ReleaseSRWLockShared(&trackingLock);
        bool scopeCalibrated=false;
        AcquireSRWLockShared(&trackingLock);scopeCalibrated=calibrated;ReleaseSRWLockShared(&trackingLock);
        float physicalHeight=0;
        for(unsigned a=0;a<3;++a)physicalHeight+=neutralHead.rotation[a*3+1]*(inputFrame.head.position[a]-neutralHead.position[a]);
        const bool wantPhysicalCrouch=VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::PhysicalCrouch,modFeatures.physicalCrouch);
        if(physicalCrouchEnabled!=wantPhysicalCrouch){
            physicalCrouchEnabled=wantPhysicalCrouch;
            HandsGame::ConfigureCrouchTorso(physicalCrouchEnabled&&modFeatures.nativeSneakIdle&&modFeatures.uprightCrouchTorso,
                modFeatures.fullCrouchHeightMeters,modFeatures.crouchZoneHysteresisMeters);
        }
        physicalCrouch=CrouchPolicy::Physical(physicalCrouchEnabled&&positionalTracking.load()&&!nativeTraversal,
            scopeCalibrated&&inputFrame.head.positionValid&&nativeGameplay&&!listInput,
            physicalHeight,physicalCrouch);
        const bool roomApplied=inputAvailable&&(inputStats.held[0]||inputStats.held[1]||inputStats.held[2]||inputStats.held[3]);
        InteractionRuntime::Observe(inputFrame,enabled.load()&&!diagnostic&&compositorSelected.load()&&cameraReferenceReady.load()&&
            (controlScreen.nativeListsAllowed||NativeContextMenu::Active()||NativeContextMenu::QuickInventoryActive()),
            Focused()&&!vrOptions.panelOpen,inputCalibrated,calibrationEpoch.load(),
            &neutralHead,inputAvailable&&inputStats.armed[Hands::Left]&&!viewTransition.blockMove,roomApplied,
            inputAvailable&&inputStats.armed[Hands::Right]&&!(inputFrame.hands[Hands::Left].buttons&(InteractionRuntime::Enabled()?0x200u:0x300u)),physicalCrouch,
            false,positionalTracking.load(),controlScreen.utilityView?InteractionRuntime::UtilityScreen::Active:
            nativeGameplay?InteractionRuntime::UtilityScreen::Gameplay:InteractionRuntime::UtilityScreen::Other);
        const bool opticReady=enabled.load()&&!diagnostic&&controllerAim&&aimInstalled&&
            scopeCalibrated&&compositorSelected.load()&&cameraReferenceReady.load()&&Focused()&&!vrOptions.panelOpen&&!gripEditing;
        HandsScope::PublishTracking(inputFrame,opticReady&&!listInput,opticReady);
        if(inputShared) {
            const bool gameplay=playerControlsAllowed;
            static ViewTransition::ContainerResume containerResume;
            const bool disposalRearm=containerResume.Tick(nativeControl.player,nativeControl.scene,
                nativeControl.containerDisposal,gameplay&&ordinary,freshMove,now);
            const bool menu=controlScreen.mode==GameUI::Mode::Menu;
            const bool cutscene=controlScreen.mode==GameUI::Mode::Movie||controlScreen.mode==GameUI::Mode::Scripted;
            float bodyTurn=0,bodyPitch=0;
            // Traversal W/S and A/D are authored axes (up/down a pipe or
            // along a ledge), not world-relative walking. Head yaw must never
            // rotate these commands or reverse climbing when looking back.
            static TraversalControls::Axes traversalAxes;
            if(!NativeTraversalMovement::Lateral(controlMovement))traversalAxes={};
            if(gameplay&&!menu&&!listInput&&scopeCalibrated&&controlMovement!=NativeTraversalMovement::Kind::None){
                const bool lateral=NativeTraversalMovement::Lateral(controlMovement);
                if(lateral)TraversalControls::SnapStick(inputFrame.hands[Hands::Left].stick);
                const float neutralStick[2]{};
                const bool nativeLateral=lateral&&OptionsBridge::TraversalStick(nativeControl.player,nativeControl.scene,
                    neutralHead.tick,static_cast<unsigned>(controlMovement),viewTransition.blockMove||!Focused()?
                    neutralStick:inputFrame.hands[Hands::Left].stick);
                float observerYaw=0;
                const bool observer=!nativeLateral&&lateral&&
                    OptionsBridge::ObserverYaw(nativeControl.player,nativeControl.scene,neutralHead.tick,&observerYaw);
                traversalAxes.Apply(nativeControl.player,nativeControl.scene,neutralHead.tick,
                    controlMovement,observer,observerYaw,inputFrame.hands[Hands::Left].stick);
            }else if(gameplay&&!menu&&!listInput&&scopeCalibrated&&!nativeTraversal&&!viewTransition.alignPending){
                VROptions::PlayerView anchor{};
                const bool shared=InteractionRuntime::ReadPlayerView(&anchor)&&anchor.referenceTick==neutralHead.tick;
                float movementYaw=shared?anchor.bodyYaw:0;
                if(!shared)InteractionRuntime::ReadMovementYaw(nativeControl.player,neutralHead.tick,&movementYaw);
                const bool room=shared&&anchor.roomActive;
                if(shared)bodyTurn=anchor.bodyTurn;
                if(shared&&vrOptions.firstPerson&&vrOptions.stabilizeCamera)bodyPitch=anchor.bodyPitch;
                if(room&&std::hypot(inputFrame.hands[Hands::Left].stick[0],inputFrame.hands[Hands::Left].stick[1])<=.15f)
                    std::memcpy(inputFrame.hands[Hands::Left].stick,anchor.roomStick,sizeof(anchor.roomStick));
                else HeadRelativeMovement(neutralHead.rotation,inputFrame.head.rotation,inputFrame.hands[Hands::Left].stick,movementYaw);
            }
            if(viewTransition.blockMove||disposalRearm){
                // Room-scale assistance must not bypass the neutral rearm.
                inputFrame.hands[Hands::Left].stick[0]=inputFrame.hands[Hands::Left].stick[1]=0;
                bodyTurn=bodyPitch=0;
            }
            unsigned fireAllowed=3;
            if(gameplay&&!menu&&controllerAim)for(unsigned hand=0;hand<2;++hand)
                if(!scopeCalibrated||!aimInstalled||!HandsAim::Ready(hand))fireAllowed&=~(1u<<hand);
            const bool nativeThrow=gameplay&&!menu&&!listInput&&InteractionRuntime::NativeThrowActive(GetTickCount());
            if(nativeThrow&&scopeCalibrated)fireAllowed|=2u;
            InteractionRuntime::FilterInput(inputFrame,menu||cutscene||listInput||!gameplay,GetTickCount(),controlScreen.nativeInventoryAllowed);
            if(gameplay&&!menu&&!listInput&&VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::SnapTurn,modFeatures.snapTurn))
                inputFrame.hands[Hands::Right].stick[0]=0;
            const auto opticMode=HandsScope::Snapshot().cameraMode;
            if(!menu&&!listInput&&(opticMode==3||opticMode==9)){
                inputFrame.hands[Hands::Right].stick[0]=0;
                inputFrame.hands[Hands::Right].stick[1]=0;
            }
            if(controlScreen.nativeListsAllowed)
                inputFrame.hands[Hands::Left].buttons=(inputFrame.hands[Hands::Left].buttons&~0x300u)|(contextFrame.hands[Hands::Left].buttons&0x300u);
            if(listInput)inputFrame.hands[Hands::Right].grip=0;
            if(gameplay&&!menu&&!listInput&&!modFeatures.crouch)inputFrame.hands[Hands::Right].buttons&=~2u;
            // UI and the recovery Escape path need fresh controller input,
            // not a calibrated gameplay camera/IK anchor.
            const HandsInput::Gates gates{inputEnabled&&enabled.load()&&!diagnostic&&compositorSelected.load()&&!vrOptions.panelOpen&&!gripEditing&&!gripChord,Focused(),gameplay,menu,cutscene,fireAllowed,nativeListSelecting,bodyTurn,bodyPitch,physicalCrouch,nativeThrow,controlScreen.requiemWake,InteractionRuntime::Snapshot().bodyOwnedMask!=0||NativeHostage::Snapshot().grip.ownedMask!=0,(contextFrame.hands[Hands::Left].buttons&0x200u)!=0,controlScreen.map};
            HandsInputIPC::PublishFrame(*inputShared,inputFrame,gates,GetTickCount());
            ReadInputStatus();
            if(inputHost.hProcess&&!InputRunning()) {
                const LONG exitedPid=static_cast<LONG>(inputHost.dwProcessId);
                CloseHandle(inputHost.hProcess);inputHost={};inputAvailable=false;
                InterlockedCompareExchange(&inputShared->hostPid,0,exitedPid);
                Log("Touch input helper exited; waiting to reconnect with neutral controller input.");
            }
            if(!inputHost.hProcess&&static_cast<LONG>(now-nextInput)>=0) {
                nextInput=now+2000;
                if(InterlockedCompareExchange(&inputShared->hostPid,0,0)==0)StartInputHost();
            }
        }
        if(static_cast<LONG>(now-nextStatus)>=0){Status("running");nextStatus=now+1000;}
        Sleep(5);
    }
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetGripEditor(GripBridge::State* output){return GripEditor::Read(output)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_BackendStopped(){return backendStopped.load()?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GripEditorCommand(std::uint32_t version,std::uint32_t commands){return GripEditor::Command(version,commands)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetPlayerView(VROptions::PlayerView* output) {return InteractionRuntime::ReadPlayerView(output)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_ReadTraversalPose(
    std::uintptr_t player,unsigned movement,float eyeOffset[3],float facing[3]){
    return HandsGame::ReadTraversalPose(player,movement,eyeOffset,facing)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_BodyGrabActive(std::uint32_t player){return InteractionRuntime::BodyGrabActive(player)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetDraggedBodyRefs(std::uint32_t player,std::uint32_t* refs){return refs&&InteractionRuntime::ReadDraggedBodies(player,refs)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetDraggedBodyObjects(std::uint32_t player,std::uintptr_t* objects){
    return objects&&InteractionRuntime::ReadDraggedBodies(player,nullptr,objects)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_NativeListActive() {
    return listOverlayActive.load()&&GetTickCount()-listOverlayTick.load()<=100?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_ContextListActive() {
    return contextOverlayActive.load()&&GetTickCount()-listOverlayTick.load()<=100?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetInteractionState(InteractionBridge::State* state) {
    return InteractionRuntime::ReadOwnership(state)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetPhysicalHands(PhysicalHandBridge::State* state){
    return InteractionRuntime::ReadPhysicalHands(state)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetPhysicalTracking(std::uintptr_t player,unsigned hand,unsigned bytes,Hands::TrackingFrame* state){
    return bytes==sizeof(*state)&&InteractionRuntime::ReadTrackingForHand(player,hand,state)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_RegisterWeaponModelPose(std::uint32_t version,WeaponModelPose::Callback callback){
    if(version!=WeaponModelPose::Version)return FALSE;
    HandsGame::SetWeaponModelPoseCallback(callback);return TRUE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetWeaponModelPose(WeaponModelPose::State* state){return HandsGame::ReadWeaponModelPose(state)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetContextUI(VRContextUI::Frame* state){return InteractionRuntime::ReadContextUI(state)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_QuickInventoryActive(){return NativeContextMenu::QuickInventoryActive()?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetQuickInventoryRing(VRQuickInventory::Frame* frame){
    return NativeContextMenu::ReadQuickInventory(frame)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetQuickInventoryAmmo(std::uint32_t serial,std::uint32_t ref,VRQuickInventory::Ammo* ammo){
    return ammo&&NativeContextMenu::ReadQuickInventoryAmmo(serial,ref,*ammo)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_ReadQuickInventoryWrist(VRWristRing::Wrist* out){
    if(!out||!NativeContextMenu::QuickInventoryActive())return FALSE;
    const auto captive=NativeHostage::Snapshot();
    const auto wrist=captive.nativeMode&&captive.grip.ownedMask==(1u<<Hands::Left)?Hands::Right:Hands::Left;
    AcquireSRWLockShared(&trackingLock);
    const auto head=current.head;
    const auto hand=current.hands[wrist].pose;
    const bool valid=calibrated&&current.present&&current.mounted;
    ReleaseSRWLockShared(&trackingLock);
    const auto now=GetTickCount();
    if(!valid||!head.orientationValid||!head.positionValid||!hand.orientationValid||!hand.positionValid||
       now-head.tick>100||now-hand.tick>100)return FALSE;
    VRWristRing::TrackedWrist(head.position,head.rotation,hand.position,hand.rotation,*out);
    return VRContextUILogic::Finite(out->position)&&VRContextUILogic::ValidBasis(out->axes);
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_ReadQuickInventoryPosition(float out[3]){
    VRWristRing::Wrist wrist{};
    if(!out||!BloodMoneyHands_ReadQuickInventoryWrist(&wrist))return FALSE;
    std::copy_n(wrist.position,3,out);
    return TRUE;
}
extern "C" __declspec(dllexport) void __cdecl BloodMoneyHands_PlayAmmoReach(unsigned hand){
    MeleeAudio::PlayInventoryCue(hand,MeleeAudio::InventoryCue::AmmoReach);
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetPickupOutline(PickupOutlineBridge::Frame* state){
    return InteractionRuntime::ReadPickupOutline(state)?TRUE:FALSE;
}
}
BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        const DWORD length=GetModuleFileNameW(instance,folder,MAX_PATH);
        wchar_t* tail=wcsrchr(folder,L'\\');if(!length||length>=MAX_PATH||!tail)return FALSE;*tail=0;
        HANDLE thread=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);
        if(thread)CloseHandle(thread);else return FALSE;
    }
    // Hooks and IPC live until process exit. The tracker watches process and heartbeat.
    // Explicit DLL unloading while the game is running is unsupported.
    return TRUE;
}


extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_GetSceneAmmo(SceneAmmoBridge::Frame* state){return InteractionRuntime::ReadSceneAmmo(state)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_SceneItemStow(std::uint32_t player,unsigned hand){
    return InteractionRuntime::SceneItemStow(player,hand)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) int __cdecl BloodMoneyHands_SceneItemStowSlot(std::uint32_t player,unsigned hand){
    return InteractionRuntime::SceneItemStowSlot(player,hand);
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_ReadMagazinePalm(std::uintptr_t player,unsigned hand,float point[3]){
    return HandsGame::ReadMagazinePalm(player,hand,point)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_ReadCartridgePinch(std::uintptr_t player,unsigned hand,float point[3]){
    return HandsGame::ReadCartridgePinch(player,hand,point)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_CollectSceneAmmo(std::uint32_t player,std::uint32_t ref){return InteractionGame::CollectSceneAmmo(player,ref)?TRUE:FALSE;}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_CollectSceneItemInHolster(std::uint32_t player,std::uint32_t ref,int side){
    return InteractionGame::CollectSceneAmmo(player,ref,side)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) void __cdecl BloodMoneyHands_ForgetScenePickup(std::uint32_t player,std::uint32_t ref){
    InteractionGame::ForgetScenePickup(player,ref);
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyHands_RegisterThrownGeometry(std::uint32_t version,std::uint32_t player,std::uint32_t ref,std::uint32_t object){
    return version==ThrowFlightBridge::Version&&InteractionGame::RegisterThrownGeometry(player,ref,object)?TRUE:FALSE;
}

extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyHands_GetScopedRifleGeometry(std::uint32_t* item){
    return HandsScope::ScopedRifleGeometry(item);
}
