#include "gpu_buffer_profile.hpp"
#include "runtime_paths.hpp"
#include "performance_log.hpp"
#include "game_address.hpp"
#include "native_reload_action.hpp"
#include "game_layout.hpp"
#include "inventory_observer.hpp"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include "openvr.h"
#include "MinHook.h"
#include "math.hpp"
#include "profile.hpp"
#include "game_runtime.hpp"
#include "game_signature.hpp"
#include "scene_effect_cleanup.hpp"
#include "meta_tracker.hpp"
#include "vr_backend.hpp"
#include "audio_route.hpp"
#include "audio_hint.hpp"
#include "runtime_tracking.hpp"
#include "d3d9_capture.hpp"
#include "scene_pair.hpp"
#include "native_stream_buffers.hpp"
#include "bink_capture.hpp"
#include "observation_view.hpp"
#include "vr_bridge.hpp"
#include "vr_math.hpp"
#include "stereo_snapshot.hpp"
#include "vr_settings.hpp"
#include "native_modifiers.hpp"
#include "grip_editor_ui.hpp"
#include "vr_context_ui_draw.hpp"
#include "aim_ui.hpp"
#include "camera_policy.hpp"
#include "camera_hands.hpp"
#include "camera_reload.hpp"
#include "camera_scope.hpp"
#include "tracking_origin.hpp"
#include "tracking_reference.hpp"
#include "gameplay_camera.hpp"
#include "game_ui.hpp"
#include "scripted_camera.hpp"
#include "body_heading.hpp"
#include "head_locomotion.hpp"
#include "mod_features.hpp"
#include "gameplay_frame_policy.hpp"
#include "camera_anchor.hpp"
#include "gameplay_eye_anchor.hpp"
#include "elevator_transport.hpp"
#include "ammo_foreground_depth.hpp"
#include "d3d9_wgc_capture.hpp"
#include "scene_ammo_bridge.hpp"
#include "requiem_view.hpp"
#include "view_transition.hpp"
#include "render_view.hpp"
#include "optic_render.hpp"
#include "body_action_visibility.hpp"
#include "inventory_weapon_visibility.hpp"
#include "finisher_view.hpp"
#include "traversal_view.hpp"
#include "traversal_observer.hpp"
#include "traversal_controls.hpp"
#include "native_elevator_action.hpp"
#include "traversal_orbit.hpp"
#include "native_traversal_movement.hpp"
#include "action_view_controls.hpp"
#include "observer_collision.hpp"
#include "hostage_recovery.hpp"
#include "hostage_view.hpp"
#include "firstperson_torso.hpp"
#include "native_sneak_idle.hpp"
#include "stereo_pose_bridge.hpp"
#include "ui_plane.hpp"
#include "native_ui_camera.hpp"
#include "native_ui_draw.hpp"
#include "native_wrist_hud.hpp"
#include "vr_context_ui_logic.hpp"
#include "vr_quick_inventory.hpp"
#include "vr_wrist_ring.hpp"
#include "stereo_pose.hpp"
#include "world_sprite_gpu.hpp"
#include "world_sprite_shader.hpp"
#include "world_scatter_shader.hpp"
#include "world_sprite.hpp"
#include "world_billboard_native.hpp"
#include "pickup_outline.hpp"
#include "native_inventory_camera.hpp"
#include "native_inventory_mesh.hpp"
#include "post_filter_temporal.hpp"
#include "same_frame_probe.hpp"

static_assert(sizeof(void*)==4,"Blood Money prototype must be x86");
// Verified against the installed EXE, not guessed from an unfinished C++ class layout.
constexpr uintptr_t kCameraSpaceRva=0x39DE0;
constexpr unsigned char kSignature[]={0x53,0x55,0x56,0x8B,0xF1,0x57,0x8B,0x7C,0x24,0x14,0x8D,0x5E,0x24};
constexpr uintptr_t kBaseRootRva=0x33540;
constexpr unsigned char kRootSignature[]={0x8B,0x44,0x24,0x04,0x56,0x33,0xF6,0x57,0x89,0x70,0x1C,0x89,0x70,0x20};
constexpr uintptr_t kFrustumRva=0x88F00;
constexpr unsigned char kFrustumSignature[]={0x83,0xEC,0x0C,0x8B,0x44,0x24,0x18,0x8B,0x10,0x56,0x8B,0xF1};
constexpr uintptr_t kRenderScopeRva=0x68CA0;
constexpr unsigned char kRenderScopeSignature[]={0x56,0x8B,0xF1,0x8B,0x8E,0xFC,0x02,0x00,0x00,0x8B,0x01,0xFF,0x50,0x44};
constexpr uintptr_t kViewportRva=0x88CF0;
constexpr unsigned char kViewportSignature[]={0xD9,0x44,0x24,4,0x83,0xEC,0x18,0x56,0x8B,0xF1,0x8A,0x86,0xBA,2,0,0};
constexpr uintptr_t kLetterboxRva=0x68770;
constexpr unsigned char kLetterboxSignature[]={0x8A,0x44,0x24,0x04,0x88,0x81,0xBA,0x02,0,0,0xC2,4,0};
constexpr uintptr_t kPlayerVisibilityRva=0x1EB2C0;
constexpr uintptr_t kSneakQueryRva=0x1ED020;
constexpr unsigned char kSneakQuerySignature[]={0x8A,0x44,0x24,0x04,0x84,0xC0,0x74,0x11,0xF7,0x81,0x64,0x0B,0,0,0,0,0x08,0};
constexpr unsigned char kSneakIdleSelectorSignature[]={0x6A,0x01,0xE8,0xE1,0x5B,0xFC,0xFF,0x84,0xC0,0x8B,0xCE,0x74,0x32};
constexpr unsigned char kSneakUpperSelectorSignature[]={0xE8,0x8A,0x21,0xFC,0xFF,0x84,0xC0,0x74,0x07,0xBF,0x01,0,0,0};
constexpr unsigned char kPlayerVisibilitySignature[]={0x8A,0x81,0x4B,0x10,0,0,0x84,0xC0,0x75,0x05};
constexpr uintptr_t kTieVisibilityRva=0x180410;
constexpr unsigned char kTieVisibilitySignature[]={0x8A,0x81,0xB0,0,0,0,0xC2,0x08,0};
using CopyCamera=void* (__thiscall*)(void*,const void*);
using GetBaseRoot=void (__thiscall*)(void*,float*,float*);
using CreateFrustum=void (__thiscall*)(void*,float*,void*,const void*,bool,bool);
using UpdateCameras=void (__thiscall*)(void*);
using SetViewport=void (__thiscall*)(void*,float,float,float,float);
SetViewport originalViewport=nullptr;
using SetLetterbox=void (__thiscall*)(void*,unsigned char);
CopyCamera original=nullptr;
GetBaseRoot originalRoot=nullptr;
CreateFrustum originalFrustum=nullptr;
UpdateCameras originalUpdateCameras=nullptr;
SetLetterbox originalSetLetterbox=nullptr;
thread_local ScriptedCamera::LetterboxLease scriptedLetterbox;
ScriptedCamera::SceneAnchor scriptedSceneAnchor;
using PlayerVisibility=bool (__thiscall*)(void*,unsigned char,bool);
PlayerVisibility originalPlayerVisibility=nullptr;
using SneakQuery=bool (__thiscall*)(void*,bool);
SneakQuery originalSneakQuery=nullptr;
PlayerVisibility originalTieVisibility=nullptr;
thread_local unsigned renderDepth=0;
thread_local std::uintptr_t copyingCamera=0;
thread_local bool copyingPerspective=true;
thread_local bool renderFramePrepared=false;
using PlayerViewReader=BOOL (__cdecl*)(VROptions::PlayerView*);
std::atomic<PlayerViewReader> readPlayerView{nullptr};
using BodyGrabReader=BOOL (__cdecl*)(std::uint32_t);
std::atomic<BodyGrabReader> readBodyGrabActive{nullptr};
thread_local RenderView::SpaceSources projectionSources;
std::atomic<unsigned> frameGeneration{1};
thread_local PickupOutlineNative::CacheKey pickupOutlineKey{};
thread_local bool pickupOutlineRootReady=false,pickupOutlineProjectionReady=false;
struct FirstPersonClothingDraw {
    std::uintptr_t instance=0;
    FirstPersonSleeveAsset::Asset sleeves{};
    FirstPersonSleeveAsset::Collar collar{};
};
thread_local FirstPersonClothingDraw firstPersonClothing[64]{};
thread_local unsigned firstPersonClothingCount=0;
std::atomic<std::uint32_t> pickupOutlineReference{0};
SRWLOCK poseLock=SRWLOCK_INIT;
HeadPose current{}, neutral{}, renderHold{};
TraversalObserver::ReferenceHandoff traversalReferenceHandoff;
FirstPersonTorso::StandingReference torsoStanding;
ModFeatures::State modFeatures{};
bool ledgeFirstPerson=true;
bool tracePlayerVisibility=false;
// Called only with poseLock exclusive. Physical calibration is shared with hands;
// the native eye anchor and button-crouch lowering stay unchanged.
HeadPose CalibrateHead(const HeadPose& head) {
    traversalReferenceHandoff={};
    const auto reference=TrackingReference::Calibrate(head,modFeatures.seatedMode);
    pickupOutlineReference=reference.valid?reference.tick:0;
    torsoStanding.Calibrate(head.p[1],reference.valid);
    return reference;
}
std::atomic<bool> enabled{false}, testYaw{false};
std::atomic<bool> headMounted{false};
std::atomic<unsigned long> cameraCalls{0}, changedCalls{0};
std::atomic<unsigned long> rawCalls{0}, nonMainCalls{0}, orthoCalls{0}, invalidBasisCalls{0}, noPoseCalls{0};
std::atomic<unsigned long> lastHookTick{0}, lastFlags{0};
std::atomic<unsigned long> rootCalls{0};
std::atomic<uintptr_t> lastCamera{0};
std::atomic<uintptr_t> activeCamera{0},activeBaseGeom{0};
std::atomic<uintptr_t> nativeUICamera{0};
SRWLOCK inventoryObserverLock=SRWLOCK_INIT;InventoryObserver::Notify inventoryBefore=nullptr,inventoryAfter=nullptr;std::atomic<bool> inventoryObserverReady{false};
std::atomic<uintptr_t> nativeInventoryNavigator{0},nativeInventoryCamera{0};
std::atomic<unsigned long> nativeInventoryPlaneProjections{0};
using InventoryInit=void (__thiscall*)(void*);
InventoryInit originalInventoryInit=nullptr;
std::atomic<unsigned long> nativeUIPlaneProjections{0};
thread_local unsigned nativeUiDrawFrame=0;
thread_local float nativeUiAspect=1;
thread_local float nativeUiProjection[16]{};
OpticRender::Camera opticCamera{}; // Render thread, refreshed with activeCamera.
std::atomic<unsigned long> opticRootApplied{0};
wchar_t folder[MAX_PATH]; FILE* logFile=nullptr;
bool translation=true; float unitsPerMeter=100.0f;
bool worldForegroundOcclusionEnabled=false;
bool originalWgc=false;
std::atomic<unsigned long> incompleteGameplayFrames{0};
const char* trackingBackend="Auto";
std::atomic<VRBackend::Kind> runtimeBackend{VRBackend::Kind::Auto};
const char* requestedBackend="Auto";
const char* backendFallbackReason="none";
const char* vrStartupPhase="initializing";
bool allowBackendFallback=false,backendFallbackUsed=false;
float debugIpdMeters=0.063f;
std::atomic<int> selectedEye{0};
std::atomic<std::uint32_t> stereoPosePair{1};
std::atomic<bool> snapshotQueued{false},vrFrameEnabled{false};
std::atomic<bool> returnToDesktop{false};
std::atomic<bool> uiActive{false},flatFrameEnabled{false},inventoryViewActive{false};
std::atomic<bool> nativeListActive{false};
std::atomic<bool> nativeListSceneActive{false};
std::atomic<unsigned long> nativeListAnchorFrames{0};
std::atomic<bool> contextListActive{false};
std::atomic<unsigned long> nativeActionPromptDraws{0};
std::atomic<unsigned long> nativeSubtitleDraws{0};
FinisherView::Blend finisherViewBlend{};
FinisherView::Focus actionFocus{};
bool observerFinisher=false;
std::atomic<unsigned long> observerWallStops{0},observerQueryFailures{0},observerNativeFallbacks{0};
std::atomic<int> observerAutoAngle{-1};
std::atomic<unsigned> thirdPersonActionKind{0};
std::atomic<DWORD> actionViewTick{0};
std::atomic<unsigned> observerPreset[2]{},observerSave{0};
ActionViewControls::FrameSelection observerSelection;
std::atomic<bool> dialogScreenActive{false};
std::atomic<DWORD> lastD3DFrameTick{0},lastBinkFrameTick{0};
std::atomic<bool> playerDialogActive{false},observationFrameEnabled{false};
std::atomic<unsigned long> observationMonoFrames{0};
std::atomic<float> presentedAspect{0};
std::atomic<unsigned long> dialogFallbackFrames{0},binkWidth{0},binkHeight{0};
std::atomic<unsigned> nativeCutsequenceDepth{0};
std::atomic<unsigned long> cutsequenceFallbackFrames{0};
std::atomic<std::uint64_t> lastBinkFrameId{0};
// Both video and D3D share an ordered stream; the host rejects pre-UI scene eyes.
std::atomic<std::uint64_t> outputFrameId{0};
thread_local ScenePair::Pending pendingSceneCapture;
std::uint64_t NextOutputFrame(){return ScenePair::Stamp|(outputFrameId.fetch_add(2,std::memory_order_relaxed)+2);}
std::atomic<unsigned long> binkCopies{0},binkFrames{0},binkRejected{0},binkFlags{0};
std::atomic<bool> binkHookInstalled{false};
using BinkCopy=int(__stdcall*)(void*,void*,int,unsigned,unsigned,unsigned,unsigned);
BinkCopy originalBinkCopy=nullptr;
std::atomic<unsigned long> finisherBodyQueries{0},finisherArmRejects{0};
std::atomic<unsigned long> deathBodyQueries{0},deathNativeHidden{0};
std::atomic<unsigned long> inventoryArmRejects{0};
NativeActionView nativeActionView{}; // Only used by the engine render thread.
GameplayEyeAnchor gameplayEyeAnchor;
std::atomic<bool> scopeActive{false},scopeFrameEnabled{false};
std::atomic<unsigned long> scopeRootApplied{0},scopeRootNoView{0},scopeRootInvalid{0};
std::atomic<CameraScope::ReadView> scopeReadView{nullptr};
std::atomic<unsigned long> uiFrames{0},sceneFrames{0},scopeFrames{0},renderScopeCalls{0};
std::atomic<unsigned long> menuWindows{0};
std::atomic<GameUI::Mode> screenMode{GameUI::Mode::Recovery};
std::atomic<bool> hostageFrameView{false};
std::atomic<bool> foregroundActorNearby{true};
std::atomic<unsigned long> hostageEyeFrames{0};
std::atomic<float> hostageEyeMaxHorizontalMeters{0},hostageEyeHeightMeters{0};
std::atomic<std::uintptr_t> hiddenChestPlayer{0};
std::atomic<ScriptedCamera::View> scriptedFrameView{ScriptedCamera::View::None};
std::atomic<std::uint64_t> liftVictimArmPose{0};
std::atomic<bool> firstPersonTraversalActive{false};
std::atomic<DWORD> lastSinglePassAction{0};
std::atomic<std::uintptr_t> scriptedWorldCamera{0};
std::atomic<int> nativeCameraMode{0};
std::atomic<unsigned long> nativeActionType{0};
std::atomic<unsigned long> scriptedSceneViewFrames{0};
std::atomic<unsigned long> scriptedLetterboxFrames{0},scriptedLetterboxRestoreFailures{0};
std::atomic<unsigned long> stereoRootCalls{0},projectionCalls{0},clipFovCalls{0},stabilizedRootCalls{0};
std::atomic<unsigned long> reusedRenderViews{0},auxiliaryRootSkips{0};
std::atomic<unsigned long> stabilizedAnchorFailures{0},stabilizedAnchorGapFrames{0};
std::atomic<unsigned long> gameplayEyeFallbackFrames{0};
std::atomic<unsigned long> projectionSpacePeak{0},projectionSpaceInvalidations{0};
std::atomic<unsigned long> nativeActionViewFrames{0},nativeActionAnchorFailures{0};
std::atomic<unsigned long> fullBodyAnchorFailures{0};
std::atomic<unsigned long> trackedArmOverrides{0},trackedArmContainerRetains{0};
std::atomic<unsigned long> climbingArmDraws{0};
SRWLOCK frameLock=SRWLOCK_INIT;
struct ObserverInputView {
    std::uintptr_t player=0,scene=0;
    std::uint32_t reference=0,tick=0;
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    float yaw=0,nativeHeading[2]{},heading[2]{};
} observerInput;
struct LateralStick {
    std::uint32_t player=0,scene=0,reference=0,tick=0;
    NativeTraversalMovement::Kind kind=NativeTraversalMovement::Kind::None;
    float value[2]{};
} lateralStick;
std::atomic<unsigned> lateralHooks{0};
std::uintptr_t lateralExe=0,lateralGuideSlot=0,lateralPreviousGuideSlot=0;
bool lateralExitHeading=false;
struct FrameSnapshot {
    HeadPose pose{},zero{};
    float offset[3]{},fov[4]{},renderBasis[9]{},renderPosition[3]{},renderCenter[3]{};
    float worldProjection[16]{};
    ElevatorTransport::Carrier carrier{};
    int eye=0;
    bool frozen=false,stereo=false,debug=false,rootUsed=false,projectionUsed=false,anchorFailed=false;
    bool worldDepthReady=false,keepWorldDepth=false;
    RenderView::Frame view{};
} frame;
thread_local HeadPose sameFramePose{},sameFrameReference{};
thread_local bool sameFramePoseReady=false;
bool GoodBasis(const float* basis);
std::atomic<unsigned long> hostageReflectionQueries{0};
void Log(const char* message);

SRWLOCK traversalViewLock=SRWLOCK_INIT;
TraversalView::Lease traversalViewLease;
TraversalView::RenderedBody traversalBody;
SRWLOCK hostageViewLock=SRWLOCK_INIT;
HostageRecovery::ViewGrace hostageViewGrace;
template<class Reader>
bool ResolveHostageView(std::uintptr_t exe,std::uintptr_t player,std::uintptr_t scene,bool nativeHostage,unsigned char forced,
                        int mode,const GameUI::Snapshot& screen,Reader read){
    // Native controls can briefly report recovery after the victim dies.
    // Keep drawing the verified player strategy, while real UI and authored
    // perspectives still take priority.
    const auto visible=GameUI::Decide(screen).mode;
    const bool gameplay=screen.playerKnown&&screen.player==player&&player&&
        visible!=GameUI::Mode::Menu&&visible!=GameUI::Mode::Movie&&
        screen.cinematicKnown&&!screen.cinematic&&!screen.closet&&screen.requiem==Requiem::Phase::None;
    std::uintptr_t manager=0,action=0;
    std::uint32_t id=0;
    const bool pendingCleanup=!nativeHostage&&gameplay&&forced==1&&mode==1&&
        screen.camera==GameplayCamera::State::Player&&read(player+0x17C,manager)&&manager&&
        read(manager+4,action)&&(!action||(read(action+4,id)&&!id));
    AcquireSRWLockExclusive(&hostageViewLock);
    const bool resumed=!nativeHostage&&hostageViewGrace.ready&&gameplay&&!forced&&mode==2&&
        screen.camera==GameplayCamera::State::Player&&HostageRecovery::Released(exe,player,read);
    const bool held=hostageViewGrace.Update(player,scene,GetTickCount(),nativeHostage,forced!=0||mode==1,pendingCleanup,resumed);
    ReleaseSRWLockExclusive(&hostageViewLock);
    return gameplay&&held;
}
std::uintptr_t ResolveTraversalView(std::uintptr_t exe,std::uintptr_t data,std::uintptr_t player,
                                   std::uintptr_t scene,std::uint32_t reference,const GameUI::Snapshot& screen,
                                   NativeTraversalMovement::Kind* movement=nullptr,unsigned* pipePhase=nullptr,
                                   bool hostageView=false){
    const auto read=[](std::uintptr_t at,auto& value){SIZE_T got=0;return at&&
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);};
    const bool excluded=hostageView||!VRSettings::Snapshot().firstPerson||(!modFeatures.thirdPersonTraversal&&!modFeatures.firstPersonTraversal)||
        !screen.playerKnown||screen.player!=player||screen.movie||screen.ragdoll||
        screen.requiem!=Requiem::Phase::None||
        TraversalView::Excluded(exe,data,player,read);
    const bool hold=!screen.pauseKnown||screen.paused||!screen.guiKnown||screen.windows||!screen.ragdollKnown;
    const auto native=excluded||hold?TraversalView::Native{}:TraversalView::Inspect(exe,data,player,read);
    AcquireSRWLockExclusive(&traversalViewLock);
    const auto owner=traversalViewLease.Update(player,scene,reference,GetTickCount(),native,hold,excluded);
    if(movement)*movement=owner?traversalViewLease.movement:NativeTraversalMovement::Kind::None;
    if(pipePhase)*pipePhase=owner?traversalViewLease.pipePhase:0;
    ReleaseSRWLockExclusive(&traversalViewLock);
    return owner;
}

bool __fastcall SneakQueryHook(void* actor,void*,bool includeForced) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const bool native=originalSneakQuery(actor,includeForced);
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const bool physicalCrouch=VRModifiers::Enabled(VRSettings::ModifierMask(),VRModifiers::PhysicalCrouch,modFeatures.physicalCrouch);
    const bool active=modFeatures.nativeSneakIdle&&(physicalCrouch||modFeatures.crouch)&&!modFeatures.fullBody&&
        vrFrameEnabled.load()&&!flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&VRSettings::Snapshot().firstPerson;
    if(!active||!NativeSneakIdle::Selector(exe,caller))return native;
    const auto read=[](std::uintptr_t address,auto& value){SIZE_T got=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&got)&&got==sizeof(value);};
    std::uintptr_t data=0,player=0,manager=0,action=0;std::uint32_t id=0;
    const bool gameplay=read(GameAddress::At(exe,0x42083C),data)&&data&&read(data+0xA40,player)&&
        player==reinterpret_cast<std::uintptr_t>(actor)&&GameplayCamera::Allowed(exe,data,player,read);
    const bool idle=gameplay&&read(player+0x17C,manager)&&
        (!manager||(read(manager+4,action)&&(!action||(read(action+4,id)&&id==0))));
    std::uint32_t stance=0;
    const bool crouched=gameplay&&read(player+0xB64,stance)&&NativeSneakIdle::Crouching(stance);
    thread_local NativeSneakIdle::HeightZones heightZones;
    thread_local NativeSneakIdle::Zone zone=NativeSneakIdle::Zone::Native;
    thread_local unsigned zoneFrame=0;
    thread_local std::uintptr_t zonePlayer=0;
    thread_local float height=0;
    const unsigned generation=frameGeneration.load();
    if(physicalCrouch&&(zonePlayer!=player||zoneFrame!=generation)) {
        if(zonePlayer!=player)heightZones={};
        zonePlayer=player;zoneFrame=generation;
        AcquireSRWLockShared(&poseLock);
        height=current.p[1];
        zone=heightZones.Tick(height,current.valid&&GetTickCount()-current.tick<=250,
                             modFeatures.fullCrouchHeightMeters,modFeatures.crouchZoneHysteresisMeters);
        ReleaseSRWLockShared(&poseLock);
    }
    const auto poseZone=physicalCrouch?zone:NativeSneakIdle::Zone::Half;
    const bool result=NativeSneakIdle::Query(native,active,crouched,gameplay,idle,exe,player,
        reinterpret_cast<std::uintptr_t>(actor),caller,includeForced,poseZone);
    if(!tracePlayerVisibility)return result;
    thread_local DWORD last[2]{};const auto now=GetTickCount();
    const unsigned selector=caller==GameAddress::At(exe,NativeSneakIdle::UpperCallerRva)?1:0;
    if(!last[selector]||now-last[selector]>=3000) {
        char diagnostic[160]{};
        std::snprintf(diagnostic,sizeof(diagnostic),
            "PreferSneakIdle: height=%.3f zone=%u selector=%s crouched=%u gameplay=%u idle=%u result=%u",
            height,unsigned(poseZone),caller==GameAddress::At(exe,NativeSneakIdle::UpperCallerRva)?"upper":"lower",
            unsigned(crouched),unsigned(gameplay),unsigned(idle),unsigned(result));
        Log(diagnostic);last[selector]=now;
    }
    return result;
}

bool GeometryVisibility(void* geometry,unsigned char flags,bool mirror,PlayerVisibility native,
                        std::uintptr_t caller=0,std::uintptr_t control=0,unsigned indexA=0,unsigned indexB=0) {
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto read=[](std::uintptr_t address,auto& value){SIZE_T got=0;
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&value,sizeof(value),&got)&&got==sizeof(value);};
    std::uintptr_t data=0,player=0;
    // Death is presented flat by GameUI, but its background still queries
    // the original FPS suit. Restore the corpse's third-person parts there
    // too, before any scripted-view or arms-only suppression can run.
    if(vrFrameEnabled.load()&&read(GameAddress::At(exe,0x42083C),data)&&data&&read(data+0xA40,player)&&player){
        if(BodyActionVisibility::InventoryArm(inventoryViewActive.load(),mirror,
            reinterpret_cast<std::uintptr_t>(geometry)==player,caller==GameAddress::At(exe,0x76af2)||caller==GameAddress::At(exe,0x76c13),flags)){++inventoryArmRejects;return true;}
        // The separate base-suit tie must also be suppressed before observer
        // animation and death branches return their third-person policy.
        if(BodyActionVisibility::DisguiseTie(exe,player,reinterpret_cast<std::uintptr_t>(geometry),true,true,read))return true;
        thread_local unsigned checkedFrame=~0u;thread_local std::uintptr_t checkedPlayer=0,checkedData=0;
        thread_local bool dead=false;
        const unsigned generation=frameGeneration.load();
        if(checkedFrame!=generation||checkedPlayer!=player||checkedData!=data){
            checkedFrame=generation;checkedPlayer=player;checkedData=data;
            dead=BodyActionVisibility::Dead(exe,data,player,read);
        }
        if(dead&&BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read)){
            ++deathBodyQueries;if(native(geometry,flags,mirror))++deathNativeHidden;
            return BodyActionVisibility::DeathPrimitive(flags,caller==GameAddress::At(exe,0x76af2)||caller==GameAddress::At(exe,0x76c13));
        }
    }
    const auto scripted=scriptedFrameView.load();
    const bool stereoWorld=vrFrameEnabled.load()&&!flatFrameEnabled.load()&&!scopeFrameEnabled.load();
    const bool configuredFirstPerson=VRSettings::Snapshot().firstPerson;
    // Camera release grace keeps the eye anchored after the native FPS body
    // layer has already returned. Only actual pairing owns the suit mask.
    bool hostageView=false;
    if(stereoWorld&&configuredFirstPerson&&scripted!=ScriptedCamera::View::Scene&&player){
        thread_local unsigned checkedFrame=~0u;
        thread_local std::uintptr_t checkedPlayer=0;
        thread_local bool owned=false,hadView=false;
        const auto frame=frameGeneration.load();
        const bool retainedView=hostageFrameView.load();
        if(checkedFrame!=frame||checkedPlayer!=player||hadView!=retainedView){
            checkedFrame=frame;checkedPlayer=player;hadView=retainedView;
            owned=NativeHostageAction::Owns(exe,player,read);
        }
        hostageView=owned;
    }
    const bool firstPersonView=stereoWorld&&scripted!=ScriptedCamera::View::Scene&&
        (scripted!=ScriptedCamera::View::NativeAction||hostageView)&&configuredFirstPerson;
    // Console-mode traversal is rendered through the native third-person
    // pass (mirror=false). Its main-eye body must still be hidden when the
    // actual rendered view is first person, independent of that native flag.
    const bool hideTraversalBody=stereoWorld&&!hostageView&&(firstPersonView||scripted==ScriptedCamera::View::NativeAction)&&traversalBody.Hide(player);
    const bool climbingArmView=hideTraversalBody&&traversalBody.climbingArms&&reinterpret_cast<std::uintptr_t>(geometry)==player;
    if(hideTraversalBody&&!climbingArmView&&BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read))return true;
    const bool observerBody=traversalBody.Visible(player,finisherViewBlend.scene,finisherViewBlend.reference);
    const bool finisherBody=thirdPersonActionKind.load()&&finisherViewBlend.amount>=.95f&&
        finisherViewBlend.action&&finisherViewBlend.action==FinisherView::Action(exe,data,player,read);
    if(firstPersonView&&!hostageView&&finisherViewBlend.player==player&&(observerBody||finisherBody)&&
       BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read)){
        const bool hide=FinisherView::HidePrimitive(flags,caller==GameAddress::At(exe,0x76af2)||caller==GameAddress::At(exe,0x76c13));
        ++finisherBodyQueries;if(hide)++finisherArmRejects;return hide;
    }
    if(firstPersonView){
        const auto phase=Requiem::Read(exe,data,read);
        if(phase!=Requiem::Phase::None&&BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read))
            return Requiem::HidePrimitive(phase,flags,caller==GameAddress::At(exe,0x76af2)||caller==GameAddress::At(exe,0x76c13));
    }
    // The native "mirror" argument is true for the main first-person pass.
    // Only its player parts are filtered: mirrors and the held corpse keep
    // their native geometry. The optional Hands export owns fresh VR grips.
    bool draggedBodyView=false;
    if(firstPersonView&&mirror&&player&&GameplayCamera::Allowed(exe,data,player,read)){
        thread_local unsigned checkedFrame=0;thread_local std::uintptr_t checkedPlayer=0;thread_local bool held=false;
        const unsigned generation=frameGeneration.load();
        if(checkedFrame!=generation||checkedPlayer!=player){
            checkedFrame=generation;checkedPlayer=player;
            const auto query=readBodyGrabActive.load();held=query&&query(static_cast<std::uint32_t>(player));
        }
        draggedBodyView=BodyActionVisibility::PhysicalGripView(firstPersonView,mirror,true,held);
    }
    const bool armsOnly=draggedBodyView||climbingArmView;
    const bool primaryPlayerView=firstPersonView&&mirror&&!hostageView&&
        scriptedFrameView.load()==ScriptedCamera::View::None&&GameplayCamera::Allowed(exe,data,player,read);
    const bool trackedArmView=primaryPlayerView&&modFeatures.trackedArmVisibility;
    const bool filterUpperBody=primaryPlayerView&&!modFeatures.fullBody;
    const bool chestBlocked=(filterUpperBody||hostageView)&&hiddenChestPlayer.load()==player;
    // The separate animated tie can reach the near eye, including when the
    // corresponding jacket is hidden for an over-the-shoulder view.
    if(filterUpperBody&&(chestBlocked||modFeatures.cameraForwardMeters<.15f)&&
       BodyActionVisibility::OwnTie(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read))
        return true;
    const bool partQuery=caller==GameAddress::At(exe,0x76af2)||caller==GameAddress::At(exe,0x76c13);
    if(trackedArmView&&mirror&&(flags&0x80u)&&!partQuery&&reinterpret_cast<std::uintptr_t>(geometry)==player){
        // Keep the container until individual FPS arm parts are queried.
        // Geometry depth testing remains native.
        ++trackedArmContainerRetains;return false;
    }
    if(firstPersonView&&!hostageView&&!climbingArmView&&ScriptedCamera::HideThirdPersonBody(scriptedFrameView.load(),mirror,
        BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read))){
        // Hide third-person body/head/tie only in the main eye pass. Keep any
        // native first-person arm primitives and the game's animation intact.
        return true;
    }
    if(hostageView&&BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read)){
        const int nativeMirror=InventoryWeaponVisibility::MirrorPass();
        bool reflected=nativeMirror==1;
        if(nativeMirror<0&&renderDepth){
            // The simple collector omits the notify descriptor. Use the
            // native winding of the active draw to recognize its reflection.
            std::uintptr_t system=0,renderer=0;
            reflected=read(GameAddress::At(exe,0x420820),system)&&system&&
                read(system+GameLayout::SystemRendererOffset(),renderer)&&GameLayout::ReflectedDraw(renderer,read);
        }
        if(reflected){
            ++hostageReflectionQueries;
            return native(geometry,flags,false);
        }
    }
    if((armsOnly||hostageView)&&reinterpret_cast<std::uintptr_t>(geometry)!=player&&
       BodyActionVisibility::OwnGeometry(exe,player,reinterpret_cast<std::uintptr_t>(geometry),read))return true;
    const bool vrView=BodyActionVisibility::UseVRPolicy(firstPersonView,modFeatures.nativeActionFirstPerson,hostageView);
    return BodyActionVisibility::Query(exe,data,player,reinterpret_cast<std::uintptr_t>(geometry),vrView,read,
        [&](){
            // Here the native boolean means the main first-person pass, not a mirror.
            unsigned char adjusted=flags;
            bool selectedTorso=false,selectedLegs=false,selectedArms=false,partKnown=false,standing=true,hideHeadOrNeck=false;
            bool hostagePartKnown=false,bodyFallback=false,hostageFpsArms=false;
            unsigned hostageArmSides=0,hostageBodyArms=0,hostageSleeves=0,hostageBodySleeves=0,hostageReplaceHands=0;
            float torsoHeight=0,torsoReference=0;
            if((filterUpperBody||armsOnly||hostageView||trackedArmView||modFeatures.firstPersonTorso)&&
               (firstPersonView||climbingArmView)&&(!modFeatures.fullBody||armsOnly||hostageView)&&(mirror||hostageView||climbingArmView)&&
               (flags&0x81)&&!(flags&~0x81u)&&reinterpret_cast<std::uintptr_t>(geometry)==player&&partQuery) {
                std::uintptr_t base=0,skin=0,parts=0;std::uint32_t handle=0;std::uint16_t count=0;
                const unsigned index=caller==GameAddress::At(exe,0x76af2)?indexA:indexB;
                if(control&&read(player+4,base)&&base&&read(base+0x68,handle)&&
                   FirstPersonTorso::Primitive(exe,handle,skin,read)&&read(control+0x44,parts)&&
                   read(control+0x32,count)&&index<count&&index<FirstPersonTorso::PartLimit) {
                    count=std::min<unsigned>(count,FirstPersonTorso::PartLimit);
                    thread_local FirstPersonTorso::Selection selection;
                    thread_local std::uintptr_t cachedSkin=0,cachedParts=0,cachedModel=0,cachedBind=0;
                    thread_local std::uint16_t cachedCount=0;
                    thread_local unsigned checkedFrame=0;thread_local DWORD readableTick=0;
                    thread_local std::uint64_t cachedSignature=0;
                    thread_local bool cachedHostageView=false;
                    const unsigned generation=hostageView?stereoPosePair.load():frameGeneration.load();
                    if(skin!=cachedSkin||parts!=cachedParts||count!=cachedCount||generation!=checkedFrame||hostageView!=cachedHostageView) {
                        checkedFrame=generation;cachedHostageView=hostageView;
                        FirstPersonTorso::Sources sources;
                        const bool readable=FirstPersonTorso::ReadSources(exe,parts,count,sources,read,hostageView);
                        std::uintptr_t model=0,bind=0;
                        if(read(player+0x6c,model)&&model)read(model+4,bind);
                        if(!readable){
                            const bool retained=(armsOnly||hostageView)&&skin==cachedSkin&&parts==cachedParts&&
                                count==cachedCount&&model==cachedModel&&bind==cachedBind&&GetTickCount()-readableTick<=150;
                            if(!retained){selection={};cachedSignature=0;}
                        }
                        else if(skin!=cachedSkin||parts!=cachedParts||count!=cachedCount||sources.signature!=cachedSignature||
                                model!=cachedModel||bind!=cachedBind) {
                            const bool known=FirstPersonTorso::Build(exe,skin,parts,count,sources,selection,read,bind?model:0);
                            if(tracePlayerVisibility){
                                unsigned selected=0,headParts=0,sleeves=0,collars=0;
                                for(unsigned i=0;i<count;++i){
                                    selected+=selection.torso[i];headParts+=selection.headOrNeck[i];sleeves+=selection.sleeves[i].Valid();
                                    collars+=selection.collars[i].Valid();
                                }
                                char diagnostic[192]{};
                                std::snprintf(diagnostic,sizeof(diagnostic),"FirstPersonTorso: skin=%08lx parts=%u selected=%u headParts=%u sleeves=%u collars=%u layout=%s",
                                    static_cast<unsigned long>(skin),unsigned(count),known?selected:0,known?headParts:0,known?sleeves:0,
                                    known?collars:0,known?"verified":"unknown");
                                Log(diagnostic);
                            }
                            cachedSignature=sources.signature;
                        }
                        if(readable)readableTick=GetTickCount();
                        cachedSkin=skin;cachedParts=parts;cachedCount=count;
                        cachedModel=model;cachedBind=bind;
                    }
                    partKnown=selection.skin==skin&&selection.parts==parts;
                    hostagePartKnown=partKnown&&selection.known[index];
                    if(hostagePartKnown){
                        hostageArmSides=selection.armSides[index];
                        hostageBodyArms=selection.bodyArms|(chestBlocked?0u:selection.chestArms);
                        hostageSleeves=selection.armSleeves[index];
                        hostageBodySleeves=selection.bodySleeves|(chestBlocked?0u:selection.chestSleeves);
                        hostageReplaceHands=selection.replaceHands[chestBlocked?1:0];
                    }
                    selectedArms=partKnown&&selection.arms[index];
                    hostageFpsArms=partKnown&&selection.fpsArmLayer;
                    selectedTorso=partKnown&&selection.torso[index];
                    selectedLegs=partKnown&&selection.legs[index];
                    bodyFallback=(selectedTorso&&!selection.bodyTorso)||(selectedLegs&&!selection.bodyLegs);
                    hideHeadOrNeck=FirstPersonTorso::HideHeadOrNeck(filterUpperBody||hostageView,partKnown&&selection.headOrNeck[index]);
                    const bool poseSleeves=flags==0x80&&selection.sleeves[index].Valid();
                    const bool poseCollar=modFeatures.firstPersonTorso&&selectedTorso&&!chestBlocked&&selection.collars[index].Valid();
                    if((primaryPlayerView||(hostageView&&poseSleeves))&&!armsOnly&&partKnown&&!selectedLegs&&!hideHeadOrNeck&&(poseSleeves||poseCollar)) {
                        std::uintptr_t descriptor=0,instance=0,owner=0;
                        if(read(parts+4*index,descriptor)&&descriptor&&read(descriptor,instance)&&instance&&
                           read(instance+8,owner)&&owner==base) {
                            unsigned slot=0;
                            while(slot<firstPersonClothingCount&&firstPersonClothing[slot].instance!=instance)++slot;
                            if(slot<64){
                                firstPersonClothing[slot]={instance,
                                    poseSleeves?selection.sleeves[index]:FirstPersonSleeveAsset::Asset{},
                                    poseCollar?selection.collars[index]:FirstPersonSleeveAsset::Collar{}};
                                if(slot==firstPersonClothingCount)++firstPersonClothingCount;
                            }
                        }
                    }
                    if(modFeatures.torsoHideCrouch) {
                        AcquireSRWLockShared(&poseLock);
                        torsoHeight=current.p[1];torsoReference=torsoStanding.height;
                        standing=torsoStanding.Visible(torsoHeight,current.valid&&neutral.valid);
                        ReleaseSRWLockShared(&poseLock);
                    }
                    adjusted=FirstPersonTorso::ViewMask(flags,selectedTorso&&modFeatures.firstPersonTorso,
                        selectedLegs,standing,modFeatures.torsoHideCrouch);
                }
            }
            if(hostageView&&reinterpret_cast<std::uintptr_t>(geometry)==player){
                if(!partQuery)return false;
                return FirstPersonTorso::HideHostagePart(flags,hostagePartKnown,hideHeadOrNeck,selectedTorso&&chestBlocked,
                    hostageArmSides,hostageBodyArms,bodyFallback,hostageSleeves,hostageBodySleeves,hostageReplaceHands,hostageFpsArms,selectedArms);
            }
            if(armsOnly&&reinterpret_cast<std::uintptr_t>(geometry)==player){
                if(!partQuery)return false; // Container queries must not cull verified child arms.
                const bool hide=FirstPersonTorso::HideCaptivePart(flags,partKnown,selectedArms);
                if(climbingArmView&&!hide)++climbingArmDraws;
                return hide;
            }
            const bool hideChest=selectedTorso&&chestBlocked;
            const bool hidden=hideHeadOrNeck||hideChest||native(geometry,adjusted,mirror);
            if(!hideHeadOrNeck&&trackedArmView&&FirstPersonTorso::KeepTrackedArm(flags,mirror,true,partKnown,selectedArms,selectedTorso,selectedLegs)){
                if(hidden)++trackedArmOverrides;return false;
            }
            if(tracePlayerVisibility&&(selectedTorso||selectedLegs)) {
                thread_local unsigned long lastDiagnostic=0;
                thread_local bool lastStanding=false;
                const auto now=GetTickCount();
                if(!lastDiagnostic||now-lastDiagnostic>=3000||standing!=lastStanding) {
                    char diagnostic[192]{};
                    std::snprintf(diagnostic,sizeof(diagnostic),
                        "TorsoVisibility: head=%.3f reference=%.3f delta=%.3f standing=%u mask=%02x hidden=%u torso=%u legs=%u headOrNeck=%u chestBlocked=%u",
                        torsoHeight,torsoReference,torsoHeight-torsoReference,unsigned(standing),unsigned(adjusted),unsigned(hidden),
                        unsigned(selectedTorso),unsigned(selectedLegs),unsigned(hideHeadOrNeck),unsigned(hideChest));
                    Log(diagnostic);lastDiagnostic=now;lastStanding=standing;
                }
            }
            return hidden;
        },flags);
}
extern "C" __attribute__((force_align_arg_pointer)) bool __cdecl PlayerVisibilityContext(void* geometry,unsigned flags,unsigned view,
    std::uintptr_t caller,std::uintptr_t control,unsigned indexA,unsigned indexB) {
    return GeometryVisibility(geometry,static_cast<unsigned char>(flags),static_cast<unsigned char>(view)!=0,originalPlayerVisibility,
                              caller,control,indexA,indexB);
}
// Capture caller registers before a C++ prologue changes them. Verified PC
// mesh filters use ESI=control, EBP=index at 476AF2, EDI=index at 476C13.
__attribute__((naked)) bool __fastcall PlayerVisibilityHook(void*,void*,unsigned char,bool) {
    __asm__ volatile(
        "pushl %edi\n\tpushl %ebp\n\tpushl %esi\n\t"
        "pushl 12(%esp)\n\tpushl 24(%esp)\n\tpushl 24(%esp)\n\tpushl %ecx\n\t"
        "calll _PlayerVisibilityContext\n\taddl $28, %esp\n\tretl $8\n\t");
}
bool __fastcall TieVisibilityHook(void* geometry,void*,unsigned char flags,bool mirror) {
    return GeometryVisibility(geometry,flags,mirror,originalTieVisibility);
}

FrameSnapshot RenderSnapshot() {
    AcquireSRWLockExclusive(&frameLock);
    if(!frame.frozen) {
        frame={};frame.frozen=true;frame.eye=selectedEye.load();
        if(StereoSnapshot::Active()) {
            for(int i=0;i<3;++i)frame.pose.r[i][i]=1;
            frame.pose.valid=true;frame.pose.tick=GetTickCount();frame.zero=frame.pose;
            frame.offset[0]=(frame.eye?0.5f:-0.5f)*debugIpdMeters;
            frame.stereo=frame.debug=true;
        } else {
            AcquireSRWLockShared(&poseLock);frame.pose=current.valid?current:renderHold;frame.zero=neutral;ReleaseSRWLockShared(&poseLock);
            frame.stereo=vrFrameEnabled.load()&&!flatFrameEnabled.load()&&enabled.load()&&!testYaw.load()&&frame.pose.valid&&frame.zero.valid&&
                GetTickCount()-frame.pose.tick<=250&&VRBridge::EyeConfig(frame.eye,frame.offset,frame.fov);
            if(frame.stereo&&observationFrameEnabled.load()){
                float otherOffset[3]{},otherFov[4]{};
                frame.stereo=VRBridge::EyeConfig(1-frame.eye,otherOffset,otherFov)&&
                    ObservationView::CenterProjection(frame.offset,frame.fov,otherFov,presentedAspect.load());
                frame.eye=0;
            }
            struct HeadPair {HeadPose pose,zero;};
            static StereoPose::Latch<HeadPair> poses;
            HeadPair shared{frame.pose,frame.zero};
            poses.Resolve({stereoPosePair.load(),unsigned(frame.eye),frame.stereo&&!scopeFrameEnabled.load()&&!observationFrameEnabled.load()},
                          activeCamera.load(),frame.zero.tick,GetTickCount(),shared);
            frame.pose=shared.pose;frame.zero=shared.zero;
            if(SameFrameProbe::cycle.active()&&frame.eye==1&&sameFramePoseReady){
                // Both passes belong to one blocked simulation update. Keep
                // its left-eye tracking pose even if a slow proof readback
                // exceeds the legacy sequential-eye latch timeout.
                frame.pose=sameFramePose;frame.zero=sameFrameReference;
            }
        }
    }
    FrameSnapshot result=frame;ReleaseSRWLockExclusive(&frameLock);return result;
}
bool PostFilterStereoScene(){
    if(!vrFrameEnabled.load()||!VRBridge::Ready()||!enabled.load()||testYaw.load())return false;
    using View=PostFilterTemporal::View;
    const auto view=flatFrameEnabled.load()?View::Flat:scopeFrameEnabled.load()?View::Scope:
        observationFrameEnabled.load()?View::Observation:contextListActive.load()?View::ContextList:
        nativeListSceneActive.load()?View::NativeList:View::World;
    AcquireSRWLockShared(&frameLock);const auto snapshot=frame;ReleaseSRWLockShared(&frameLock);
    return PostFilterTemporal::StereoScene(view,snapshot,GetTickCount());
}
std::atomic<CameraReload::DrawOverlay> reloadOverlay{nullptr};
void RefreshActiveCamera();
template<class T> bool ReadScriptedState(std::uintptr_t at,T& value){
    SIZE_T bytes=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
}
template<class T> bool WriteScriptedState(std::uintptr_t at,const T& value){
    SIZE_T bytes=0;return at&&WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&bytes)&&bytes==sizeof(value);
}
void __fastcall ViewportHook(void* renderer,void*,float x,float y,float width,float height){
    const bool scene=scriptedFrameView.load()!=ScriptedCamera::View::None&&vrFrameEnabled.load()&&
        !flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&scriptedLetterbox.active&&
        scriptedLetterbox.renderer==reinterpret_cast<std::uintptr_t>(renderer)&&RenderSnapshot().stereo;
    if(scene){std::uintptr_t table=0,w=0,h=0;const auto object=reinterpret_cast<std::uintptr_t>(renderer);
        if(ReadScriptedState(object,table)&&ReadScriptedState(table+0xB8,w)&&ReadScriptedState(table+0xBC,h)){
            const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
            if(w>exe&&w<GameAddress::At(exe,0x340000)&&h>exe&&h<GameAddress::At(exe,0x340000)){using Size=unsigned(__thiscall*)(void*);
                ScriptedCamera::FullscreenViewport(true,reinterpret_cast<Size>(w)(renderer),reinterpret_cast<Size>(h)(renderer),x,y,width,height);}
        }
    }
    originalViewport(renderer,x,y,width,height);
}
void __fastcall SetLetterboxHook(void* renderer,void*,unsigned char requested){
    originalSetLetterbox(renderer,scriptedLetterbox.Native(reinterpret_cast<std::uintptr_t>(renderer),requested));
}
void PrepareWristInventory();
void FrameBoundary(void*) {
    if(returnToDesktop.exchange(false)){
        selectedEye=0;++stereoPosePair;sameFramePoseReady=false;
    }
    pickupOutlineKey={};pickupOutlineRootReady=pickupOutlineProjectionReady=false;
    firstPersonClothingCount=0;
    if(!scriptedLetterbox.End([](auto at,auto& v){return ReadScriptedState(at,v);},[](auto at,const auto& v){return WriteScriptedState(at,v);}))
        ++scriptedLetterboxRestoreFailures;
    nativeUiDrawFrame=0;
    if(snapshotQueued.exchange(false)){selectedEye=0;StereoSnapshot::Start();}
    AcquireSRWLockExclusive(&frameLock);frame={};ReleaseSRWLockExclusive(&frameLock);
    ++frameGeneration;
    // No simulation or native input update occurs between these two passes.
    // Keep classification (camera/UI/action state), while resetting all
    // per-eye roots/projections above. Refresh again at the next real frame.
    const bool betweenEyes=SameFrameProbe::cycle.BetweenEyes();
    renderFramePrepared=betweenEyes;
    if(betweenEyes){SameFrameProbe::ReuseClassification();return;}
    // Present may continue through results/loading without a gameplay root.
    // Read the screen state for this frame instead of waiting for the worker.
    RefreshActiveCamera();
    if(scriptedFrameView.load()!=ScriptedCamera::View::Scene)scriptedSceneAnchor.Reset();
    flatFrameEnabled=uiActive.load()||VRSettings::Snapshot().panelOpen;
    scopeFrameEnabled=scopeActive.load()&&!flatFrameEnabled.load();
    vrFrameEnabled=VRBridge::Ready()&&enabled.load()&&!testYaw.load();
    if(vrFrameEnabled.load()&&!flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&!selectedEye.load())PrepareWristInventory();
}
int __stdcall BinkCopyHook(void* movie,void* pixels,int pitch,unsigned rows,unsigned x,unsigned y,unsigned flags){
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const int result=originalBinkCopy(movie,pixels,pitch,rows,x,y,flags);
    ++binkCopies;binkFlags=flags;const DWORD now=GetTickCount();
    if(!pixels||!BinkCapture::UseFrame(enabled.load()&&!testYaw.load(),VRBridge::Ready(),now,lastD3DFrameTick.load(),caller==GameAddress::At(exe,0x19A890)))return result;
    unsigned dimensions[2]{};SIZE_T got=0;BinkCapture::Region region{};
    if(!ReadProcessMemory(GetCurrentProcess(),movie,dimensions,sizeof(dimensions),&got)||got!=sizeof(dimensions)||
       !BinkCapture::Layout(dimensions[0],dimensions[1],pitch,rows,x,y,flags,region)){++binkRejected;return result;}
    VRIPC::EyeMetadata metadata{};metadata.width=region.width;metadata.height=region.height;
    metadata.stride=region.width*4;metadata.tick=now;metadata.frameId=NextOutputFrame();metadata.poseValid=VRIPC::kUiFrame;
    binkWidth=region.width;binkHeight=region.height;lastBinkFrameId=metadata.frameId;
    const auto* source=static_cast<const std::uint8_t*>(pixels)+region.offset;
    if(VRBridge::Publish(0,metadata,source,region.stride,true)&&VRBridge::Publish(1,metadata,source,region.stride,true)){++binkFrames;lastBinkFrameTick=now;}
    else ++binkRejected;
    return result;
}
bool InstallBinkCapture(){
    const auto module=GetModuleHandleW(L"binkw32.dll");if(!module)return false;
    const auto copy=GetProcAddress(module,"_BinkCopyToBuffer@28");if(!copy)return false;
    return MH_CreateHook(reinterpret_cast<void*>(copy),reinterpret_cast<void*>(&BinkCopyHook),reinterpret_cast<void**>(&originalBinkCopy))==MH_OK&&
        MH_EnableHook(reinterpret_cast<void*>(copy))==MH_OK;
}
FrameSnapshot CapturedView(){
    AcquireSRWLockShared(&frameLock);const FrameSnapshot captured=frame;ReleaseSRWLockShared(&frameLock);
    return captured;
}
bool RecentBinkFrame(DWORD now){
    const auto last=lastBinkFrameTick.load();return last&&now-last<150;
}
void ObserveD3DFrame(std::uint32_t width,std::uint32_t height,DWORD now){
    // Capture runs under D3D9's resource lock. Publish aspect separately so
    // RenderSnapshot never needs to take that lock while holding frameLock.
    if(width&&height)presentedAspect=float(width)/height;
    lastD3DFrameTick=now;
}
bool OpticalCapture(const FrameSnapshot& captured,bool observation){
    return (scopeFrameEnabled.load()||observation)&&vrFrameEnabled.load()&&!StereoSnapshot::Active()&&
        (!observation||(captured.rootUsed&&captured.projectionUsed&&!captured.anchorFailed));
}
struct CaptureOutput {
    GameplayFramePolicy::Output mode;
    bool dialogFallback,cutsequenceFallback;
};
CaptureOutput ResolveCaptureOutput(const FrameSnapshot& captured){
    const bool scoped=scopeFrameEnabled.load(),context=contextListActive.load();
    const bool dialog=ScriptedCamera::DialogFallback(playerDialogActive.load(),captured.rootUsed,captured.projectionUsed)&&
        !scoped&&!context;
    const bool cutsequence=ScriptedCamera::CutsequenceFallback(nativeCutsequenceDepth.load(),nativeCameraMode.load(),
        thirdPersonActionKind.load()!=0,captured.rootUsed,captured.projectionUsed)&&!scoped&&!observationFrameEnabled.load()&&!context;
    return {GameplayFramePolicy::Choose(flatFrameEnabled.load()||dialog||cutsequence,captured.stereo,
        captured.rootUsed,captured.projectionUsed,modFeatures.strictFrames,captured.anchorFailed,context),dialog,cutsequence};
}
void RejectGameplayCapture(){
    SameFrameProbe::Capture(2,false,0,nullptr,nullptr,0,0,0);++incompleteGameplayFrames;
}
template<class Publish>
bool CaptureFrameImpl(const std::uint8_t* pixels,std::uint32_t width,std::uint32_t height,
                  std::uint32_t stride,std::uint32_t tick,FrameSnapshot captured,Publish publish,bool provisionalGPU=false) {
    const DWORD videoNow=GetTickCount();ObserveD3DFrame(width,height,videoNow);
    if(RecentBinkFrame(videoNow))return false;
    if(captured.debug) {
        if(!pixels)return false; // A newly queued snapshot needs CPU capture.
        if(!captured.rootUsed||!captured.projectionUsed)return false;
        if(!StereoSnapshot::Save(captured.eye,pixels,width,height,stride))return false;
        selectedEye=1-captured.eye;return true;
    }
    VRIPC::EyeMetadata metadata{};
    metadata.width=width;metadata.height=height;metadata.stride=width*4;metadata.tick=tick;
    const bool observation=observationFrameEnabled.load();
    if(OpticalCapture(captured,observation)) {
        // ScopeCamera is separate from the main gameplay camera. Keep its
        // original mouse-centred zoom and optical overlays as one binocular image.
        captured=RenderSnapshot();
        float otherOffset[3],otherFov[4];
        if(captured.pose.valid&&GetTickCount()-captured.pose.tick<=250&&
           VRBridge::EyeConfig(1-captured.eye,otherOffset,otherFov)) {
            const float horizontal=std::fmax(std::fmax(captured.fov[0],captured.fov[1]),std::fmax(otherFov[0],otherFov[1]));
            const float vertical=std::fmax(std::fmax(captured.fov[2],captured.fov[3]),std::fmax(otherFov[2],otherFov[3]));
            metadata.fov[0]=metadata.fov[1]=horizontal;
            metadata.fov[2]=metadata.fov[3]=vertical;
            metadata.frameId=NextOutputFrame();metadata.poseValid=VRIPC::kScopeFrame;metadata.sensorTime=captured.pose.sensorTime;
            RotationQuaternion(captured.pose.r,metadata.headOrientation);
            std::memcpy(metadata.headPosition,captured.pose.p,sizeof(metadata.headPosition));
            const bool accepted=publish(3u,metadata);SameFrameProbe::Capture(2,accepted,metadata.frameId,nullptr,nullptr,0,0,0,provisionalGPU);
            if(!accepted)return false;
            selectedEye=0;pendingSceneCapture={};++stereoPosePair;
            if(observation)++observationMonoFrames;else ++scopeFrames;return true;
        }
    }
    const auto output=ResolveCaptureOutput(captured);
    if(output.mode==GameplayFramePolicy::Output::Drop){RejectGameplayCapture();return false;}
    if(output.mode==GameplayFramePolicy::Output::Flat) {
        // Main menu, pause and loading screens often render through other cameras.
        // Publish the completed game image even when no gameplay camera ran.
        if(StereoSnapshot::Active()||!vrFrameEnabled.load())return false;
        metadata.frameId=NextOutputFrame();metadata.poseValid=contextListActive.load()&&!VRSettings::Snapshot().panelOpen?
            VRIPC::kContextFrame:VRIPC::kUiFrame;
        const bool accepted=publish(3u,metadata);SameFrameProbe::Capture(2,accepted,metadata.frameId,nullptr,nullptr,0,0,0,provisionalGPU);
        if(!accepted)return false;
        selectedEye=0;pendingSceneCapture={};++stereoPosePair;++uiFrames;if(output.dialogFallback)++dialogFallbackFrames;
        if(output.cutsequenceFallback)++cutsequenceFallbackFrames;return true;
    }
    const auto pair=stereoPosePair.load();
    metadata.frameId=captured.eye==0?NextOutputFrame():pendingSceneCapture.Right(pair,captured.zero.tick,tick,
        SameFrameProbe::cycle.active(),captured.view.camera,captured.view.root);
    if(!metadata.frameId){
        pendingSceneCapture={};selectedEye=0;++stereoPosePair;++incompleteGameplayFrames;
        SameFrameProbe::Capture(2,false,0,nullptr,nullptr,0,0,0,provisionalGPU);return false;
    }
    metadata.sensorTime=captured.pose.sensorTime;metadata.poseValid=VRIPC::kSceneFrame;
    RotationQuaternion(captured.pose.r,metadata.headOrientation);
    std::memcpy(metadata.headPosition,captured.pose.p,sizeof(metadata.headPosition));
    std::memcpy(metadata.fov,captured.fov,sizeof(metadata.fov));
    const bool accepted=publish(1u<<captured.eye,metadata);
    if(accepted&&SameFrameProbe::cycle.active()&&SameFrameProbe::cycle.phase()==SameFrameStereo::Pass::Left){
        sameFramePose=captured.pose;sameFrameReference=captured.zero;sameFramePoseReady=true;
    }
    SameFrameProbe::Capture(captured.eye,accepted,metadata.frameId,captured.renderPosition,pixels,width,height,stride,provisionalGPU,metadata.sensorTime,metadata.headOrientation);
    if(!accepted)return false;
    if(captured.eye==0)pendingSceneCapture={metadata.frameId,pair,captured.zero.tick,tick,captured.view.camera,captured.view.root};
    else {pendingSceneCapture={};++stereoPosePair;}
    selectedEye=1-captured.eye;++sceneFrames;return true;
}
bool CaptureFrame(const std::uint8_t* pixels,bool opaque,std::uint32_t width,std::uint32_t height,
                  std::uint32_t stride,std::uint64_t,std::uint32_t tick,void*) {
    return CaptureFrameImpl(pixels,width,height,stride,tick,CapturedView(),[&](unsigned mask,const VRIPC::EyeMetadata& meta){
        const bool paired=SameFrameProbe::cycle.active()&&!SameFrameProbe::CPUProof();
        for(unsigned eye=0;eye<2;++eye)if((mask&(1u<<eye))&&!VRBridge::Publish(eye,meta,pixels,stride,opaque,paired))return false;
        if(originalWgc&&paired&&meta.poseValid==VRIPC::kSceneFrame)BloodMoneyWgc::Metadata(mask==2,meta);
        return true;
    });
}
D3D9Capture::PairedEye CpuReadbackEye(){
    using Eye=D3D9Capture::PairedEye;
    if(!SameFrameProbe::cycle.active()||SameFrameProbe::CPUProof()||StereoSnapshot::Active()||
       scopeFrameEnabled.load()||observationFrameEnabled.load())return Eye::None;
    const auto captured=CapturedView();
    if(captured.debug||ResolveCaptureOutput(captured).mode!=GameplayFramePolicy::Output::Stereo)return Eye::None;
    const auto phase=SameFrameProbe::cycle.phase();
    if(captured.eye==0&&phase==SameFrameStereo::Pass::Left)return Eye::Left;
    if(captured.eye==1&&phase==SameFrameStereo::Pass::Right)return Eye::Right;
    return Eye::None;
}
bool StageCpuReadbackEye(D3D9Capture::PairedEye eye,std::uint32_t width,std::uint32_t height,std::uint32_t tick,
                        VRIPC::EyeMetadata& metadata){
    return CaptureFrameImpl(nullptr,width,height,width*4,tick,CapturedView(),[&](unsigned mask,const VRIPC::EyeMetadata& meta){
        if(mask!=(eye==D3D9Capture::PairedEye::Left?1u:2u)||meta.poseValid!=VRIPC::kSceneFrame)return false;
        metadata=meta;
        if(originalWgc)BloodMoneyWgc::Metadata(eye==D3D9Capture::PairedEye::Right,meta);
        return true;
    });
}
bool FinishSameFramePair(bool complete){
    const bool gpu=VRBridge::FinishScenePair(complete);
    const bool cpu=D3D9Capture::FinishPairedReadback(complete);
    const bool wgc=originalWgc&&BloodMoneyWgc::Finish(complete,D3D9Capture::PresentAuxiliary);
    return cpu||gpu||wgc;
}
int CaptureGPUFrame(IDirect3DDevice9* device,IDirect3DSurface9* back,std::uint32_t width,std::uint32_t height,std::uint32_t tick,void*) {
    thread_local DWORD sceneStart=0;
    const bool world=vrFrameEnabled.load()&&!flatFrameEnabled.load();
    if(!world)sceneStart=0;
    else if(!sceneStart)sceneStart=tick;
    // Only scene warmup showed long appends to the native dynamic rings.
    // Thereafter leave allocation and wrap cadence to the renderer.
    if(world&&DWORD(tick-sceneStart)<2200&&!scopeFrameEnabled.load()&&
       (!SameFrameProbe::cycle.active()||SameFrameProbe::cycle.phase()==SameFrameStereo::Pass::Right))
        NativeStreamBuffers::AfterDraw(device);
    const auto captured=CapturedView();
    if(originalWgc){
        using Eye=D3D9Capture::PairedEye;
        const auto eye=CpuReadbackEye();
        if(eye!=Eye::None){
            BloodMoneyWgc::Stage(device,back,eye==Eye::Right);
            if(BloodMoneyWgc::Selected()){
                VRIPC::EyeMetadata meta{};
                return StageCpuReadbackEye(eye,width,height,tick,meta)?1:0;
            }
        }else BloodMoneyWgc::Idle();
    }
    if(!VRBridge::GPUEnabled()||StereoSnapshot::Active()||SameFrameProbe::CPUProof()||captured.debug){
        // Apply the same rejection policy before a blocking D3D9 readback.
        // Preserve optical views and snapshots, which can bypass that policy.
        const DWORD now=GetTickCount();
        const bool movie=RecentBinkFrame(now);
        if(!movie&&GameplayFramePolicy::NeedsReadback(ResolveCaptureOutput(captured).mode,
            OpticalCapture(captured,observationFrameEnabled.load()),captured.debug||StereoSnapshot::Active()))return -1;
        ObserveD3DFrame(width,height,now);
        if(!movie)RejectGameplayCapture();
        return 0;
    }
    int result=0;
    CaptureFrameImpl(nullptr,width,height,width*4,tick,captured,[&](unsigned mask,const VRIPC::EyeMetadata& meta){
        result=VRBridge::PublishGPU(mask,device,back,meta,SameFrameProbe::cycle.active());return result==1;
    },true);
    return result;
}
void ResetGPUFrame(void*){if(originalWgc)BloodMoneyWgc::Reset();VRBridge::ResetGPU();VRContextUIDraw::ResetRingDevice();NativeWristHud::ResetWheelCaption();}
bool ProjectContextPoint(const float* target,float* normalized,void* context) {
    return static_cast<const OverlayProjection*>(context)->Project(target,normalized);
}
const VRContextUI::Frame& ReadContextUIFrame(unsigned generation) {
    thread_local unsigned cachedGeneration=0;
    thread_local VRContextUI::Frame cached{};
    if(cachedGeneration!=generation) {
        static VRContextUI::Read read=nullptr;
        if(!read)if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))
            read=reinterpret_cast<VRContextUI::Read>(GetProcAddress(hands,"BloodMoneyHands_GetContextUI"));
        cached={};
        if(read&&!read(&cached))cached={};
        cachedGeneration=generation;
    }
    return cached;
}
bool ReadQuickInventory(VRQuickInventory::Frame& ring,VRWristRing::Wrist* wrist,VRQuickInventory::Ammo* ammo=nullptr);
bool ReadWristHud(NativeWristHud::View& out) {
    if(!enabled.load()||!VRBridge::Ready()||CameraPolicy::NativeTransitionInProgress())return false;
    const auto mode=screenMode.load();
    const bool actionList=contextListActive.load();
    if(!actionList&&mode!=GameUI::Mode::Gameplay&&mode!=GameUI::Mode::Scripted&&mode!=GameUI::Mode::Movie)return false;
    const auto generation=frameGeneration.load();
    out.frame=generation;
    // Subtitles are part of the game view, including flat dialogue and cutscenes.
    // Their placement does not depend on hand tracking or a world-space HUD.
    if(flatFrameEnabled.load()||scopeFrameEnabled.load()||inventoryViewActive.load()||
       (!actionList&&mode!=GameUI::Mode::Gameplay))return true;
    const auto snapshot=RenderSnapshot();
    if(!snapshot.frozen||!snapshot.stereo||snapshot.debug||!snapshot.rootUsed)return true;
    const auto now=GetTickCount();
    const StereoPose::Frame eye{stereoPosePair.load(),unsigned(snapshot.eye),true};
    const auto camera=activeCamera.load();
    thread_local StereoPose::Latch<NativeWristHud::View> pairedUi;
    if(pairedUi.Read(eye,camera,snapshot.zero.tick,now,out)){
        out.frame=generation;out.eye=eye.eye;
        return true;
    }
    // Contents, visibility and placement must have the same source in both
    // eyes, even when native actions require two separate rendering updates.
    if(eye.eye!=0)return true;
    const auto& ui=ReadContextUIFrame(generation);
    if(!VRContextUILogic::Fresh(ui,now)||ui.inventoryOpen)return true;
    out.frame=generation;out.eye=0;out.ui=ui;
    out.weaponAmmo=modFeatures.weaponAmmoCards;
    out.actionPrompt=VRModifiers::Enabled(VRSettings::ModifierMask(),VRModifiers::ContextActionHints,modFeatures.contextActionHints);
    std::memcpy(out.projection.center,snapshot.renderCenter,sizeof(out.projection.center));
    std::memcpy(out.projection.basis,snapshot.renderBasis,sizeof(out.projection.basis));
    std::memcpy(out.projection.offset[0],snapshot.offset,sizeof(snapshot.offset));
    std::memcpy(out.projection.fov[0],snapshot.fov,sizeof(snapshot.fov));
    if(!VRBridge::EyeConfig(1,out.projection.offset[1],out.projection.fov[1]))return true;
    out.wristHud=true;
    std::memcpy(out.right,snapshot.renderBasis+6,sizeof(out.right));
    std::memcpy(out.up,snapshot.renderBasis+3,sizeof(out.up));
    static VRContextUI::Read readReload=nullptr;
    if(out.actionPrompt&&ui.contextHints&&!ui.menu.open&&!ui.reveal&&!VRContextUILogic::NativeActionPrompt(ui)){
        if(!readReload)if(const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll"))
            readReload=reinterpret_cast<VRContextUI::Read>(GetProcAddress(reload,"BloodMoneyReload_GetContextUI"));
        VRContextUI::Frame reload{};
        if(readReload&&readReload(&reload)&&VRContextUILogic::Fresh(reload,now))
            out.reloadHint=reload.hint.ref?reload.hint:reload.nativeHint;
    }
    VRContextUILogic::FollowCarrier(out.ui,snapshot.carrier.ref,snapshot.carrier.position);
    out.actionAnchorValid=VRContextUILogic::WristActionAnchor(out.ui.wrist[0],snapshot.renderBasis,out.ui.units,out.actionAnchor);
    if(!out.actionAnchorValid&&(ui.nativeHint.nativeCommand==51||ui.nativeHint.nativeCommand==52)){
        // Closet observation can have no native wrist pose. Use a fixed
        // binocular anchor just inside the player's current field of view.
        for(unsigned a=0;a<3;++a)out.actionAnchor[a]=snapshot.renderCenter[a]+out.ui.units*
            (.85f*snapshot.renderBasis[a]-.18f*snapshot.renderBasis[3+a]-.20f*snapshot.renderBasis[6+a]);
        out.actionAnchorValid=true;
    }
    VRQuickInventory::Frame ring{};
    VRWristRing::Wrist wrist{};
    VRQuickInventory::Ammo ringAmmo{};
    if(ReadQuickInventory(ring,&wrist,&ringAmmo)&&ring.selected<ring.count){
        const auto& entry=ring.entries[ring.selected];
        auto& hint=out.ringHint;
        VRQuickInventory::Caption(ring,hint.caption[0],ringAmmo);
        if(hint.caption[0]){
            out.ringSerial=ring.serial;
            hint.ref=entry.ref;
            hint.primary=VRContextUI::Action::PickupItem;
            if(VRQuickInventory::CanGrab(ring))hint.key[0]=VRContextUI::Key::Grip;
            if(entry.flags&VRInventoryUI::Firearm)out.ringWeaponType=entry.type;
            const auto anchor=VRWristRing::CaptionAnchor(wrist);
            for(unsigned a=0;a<3;++a)hint.position[a]=snapshot.renderCenter[a]+ui.units*
                (snapshot.renderBasis[a]*anchor.z+snapshot.renderBasis[a+3]*(anchor.y-VRWristRing::CaptionDrop)+snapshot.renderBasis[a+6]*anchor.x);
        }
    }
    pairedUi.Resolve(eye,camera,snapshot.zero.tick,now,out);
    return true;
}
SubtitleLayout::Placement ReadSubtitlePlacement() {
    if(flatFrameEnabled.load()||scopeFrameEnabled.load()||observationFrameEnabled.load())return {};
    const auto snapshot=RenderSnapshot();
    if(!snapshot.stereo||snapshot.debug||!snapshot.rootUsed||!snapshot.projectionUsed||snapshot.eye<0||snapshot.eye>1)return {};
    const unsigned eye=static_cast<unsigned>(snapshot.eye);
    float offset[2][3]{},fov[2][4]{};
    std::memcpy(offset[eye],snapshot.offset,sizeof(snapshot.offset));
    std::memcpy(fov[eye],snapshot.fov,sizeof(snapshot.fov));
    if(!VRBridge::EyeConfig(1-eye,offset[1-eye],fov[1-eye]))return {};
    return SubtitleLayout::ForEye(offset,fov,eye);
}
bool ProjectReticle(const float* target,float* normalized,void*) {
    if(flatFrameEnabled.load()||scopeFrameEnabled.load()||!enabled.load()||!VRBridge::Ready())return false;
    // BeginFrame reads every camera root before OSD sprite generation. Use
    // that frame's transformed basis; cached scene objects may be freed while
    // levels change, so UI projection must never call their native methods.
    AcquireSRWLockShared(&frameLock);FrameSnapshot snapshot=frame;ReleaseSRWLockShared(&frameLock);
    if(!snapshot.frozen||!snapshot.stereo||snapshot.debug||!snapshot.rootUsed)return false;
    return ProjectWorldTarget(snapshot.renderBasis,snapshot.renderPosition,snapshot.fov,target,normalized);
}
// The PC bone renderer can discard the highest LOD when the observer is
// inside the actor's collision volumes. The tracked view is intentionally
// inside 47 while he holds a shield. Scope to the exact live player rig.
struct BoneLodQuery {
    float scale,observer[3];
    unsigned char mirror,firstPerson,padding[2];
    float distance;
    std::uint32_t destination,mask;
};
static_assert(offsetof(BoneLodQuery,mask)==0x1C);
using BoneLod=void(__thiscall*)(void*,BoneLodQuery*);
BoneLod originalBoneLod=nullptr;
thread_local std::uintptr_t hostageRenderBody=0;
std::atomic<unsigned long> hostageLodQueries[2]{},hostageLodRestores[2]{};
std::atomic<unsigned long> hostageMirrorLodQueries{0},hostageMirrorLodRestores{0};
void __fastcall BoneLodHook(void* entry,void*,BoneLodQuery* query){
    originalBoneLod(entry,query);
    if(!hostageRenderBody||!query)return;
    // entry+8C is the base geometry dereferenced by this native function.
    const auto* bytes=static_cast<const unsigned char*>(entry);
    std::uintptr_t body=0;
    std::memcpy(&body,bytes+0x8C,sizeof(body));
    if(body!=hostageRenderBody)return;
    const unsigned eye=selectedEye.load()==1?1:0;
    if(query->mirror)++hostageMirrorLodQueries;else ++hostageLodQueries[eye];
    // These are the native inside-volume branch guards in 478E32..478E47.
    // A different LOD controller (entry+98) may intentionally return zero.
    std::uintptr_t linked=0;
    std::memcpy(&linked,bytes+0x98,sizeof(linked));
    if(!query->mask&&!linked&&(bytes[0x30]&0x80u)&&!(bytes[0x2D]&0x10u)){
        // Mirror collection can still use the player as its LOD observer.
        // Retain this exact rig so the reflection can submit its body parts.
        query->mask=1;
        if(query->mirror)++hostageMirrorLodRestores;else ++hostageLodRestores[eye];
    }
}
bool InstallHostageLod(std::uintptr_t executable){
    const auto target=reinterpret_cast<unsigned char*>(GameAddress::At(executable,0x78D50));
    const auto guards=GameAddress::At(executable,0x78E32);
    constexpr unsigned char entry[]{0x83,0xEC,0x10,0x53,0x56,0x8B,0xF1,0x8B,0x86,0x98,0,0,0};
    constexpr unsigned char volumeTest[]{0x8A,0x4E,0x30,0x84,0xC9,0x79,0x73,0x8B,0x8A,0x84,0,0,0,
                                        0x89,0x4C,0x24,0x24,0xF6,0x46,0x2D,0x10};
    // This branch has no relocated addresses. Check the member offsets in
    // the live code since the other profiles only catalogue the prologue.
    unsigned char liveVolumeTest[sizeof(volumeTest)]{};
    return GameSignature::MatchPointer(target,entry,sizeof(entry))&&
        ReadScriptedState(guards,liveVolumeTest)&&!std::memcmp(liveVolumeTest,volumeTest,sizeof(volumeTest))&&
        MH_CreateHook(target,reinterpret_cast<void*>(&BoneLodHook),reinterpret_cast<void**>(&originalBoneLod))==MH_OK&&
        MH_EnableHook(target)==MH_OK;
}
struct HostageRenderRig {
    std::uintptr_t previous=hostageRenderBody;
    ~HostageRenderRig(){hostageRenderBody=previous;}
    void Begin(){
        const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        std::uintptr_t data=0,player=0,body=0,owner=0;
        if(ReadScriptedState(GameAddress::At(exe,0x42083C),data)&&data&&ReadScriptedState(data+0xA40,player)&&player&&
           ReadScriptedState(player+4,body)&&body&&ReadScriptedState(body+0x60,owner)&&owner==player)
            hostageRenderBody=body;
    }
};
void __fastcall RenderScopeHook(void* renderer,void*) {
    if(!renderDepth&&!renderFramePrepared){
        // The game can finish loading or change strategy after the preceding
        // Present. Classify its actual render, then keep identities for all passes.
        RefreshActiveCamera();
        flatFrameEnabled=uiActive.load()||VRSettings::Snapshot().panelOpen;
        scopeFrameEnabled=scopeActive.load()&&!flatFrameEnabled.load();
        vrFrameEnabled=VRBridge::Ready()&&enabled.load()&&!testYaw.load();
        renderFramePrepared=true;
    }
    // The native letterbox changes the actual viewport before projection.
    // Temporarily remove that renderer flag for a verified scripted stereo
    // world, preserving menus, movies, optics and the native requested state.
    if(!renderDepth&&!scriptedLetterbox.active&&originalSetLetterbox&&
       scriptedFrameView.load()!=ScriptedCamera::View::None&&!flatFrameEnabled.load()&&
       !scopeFrameEnabled.load()&&vrFrameEnabled.load()&&RenderSnapshot().stereo){
        std::uintptr_t table=0,setter=0;
        const auto object=reinterpret_cast<std::uintptr_t>(renderer),exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        if(ReadScriptedState(object,table)&&ReadScriptedState(table+0x10,setter)&&setter==GameAddress::At(exe,kLetterboxRva)&&
           scriptedLetterbox.Begin(object,[](auto at,auto& v){return ReadScriptedState(at,v);},[](auto at,const auto& v){return WriteScriptedState(at,v);}))
            ++scriptedLetterboxFrames;
    }
    {
        HostageRenderRig body;
        if(!renderDepth&&hostageFrameView.load()&&vrFrameEnabled.load()&&!flatFrameEnabled.load()&&
           !scopeFrameEnabled.load()&&!CameraPolicy::NativeTransitionInProgress()&&RenderSnapshot().stereo)
            body.Begin();
        ++renderDepth;++renderScopeCalls;
        originalUpdateCameras(renderer);
    }
    if(!--renderDepth)NativeUIDraw::EndEye();
}
SameFrameProbe::Counters ReadSameFrameCounters(void* renderer){
    std::uintptr_t draw=0;unsigned views=0;
    if(ReadScriptedState(reinterpret_cast<std::uintptr_t>(renderer)+0x2FC,draw)&&draw)
        ReadScriptedState(draw+0x88,views);
    return {stereoRootCalls.load(),projectionCalls.load(),PickupOutline::seen.load(),views<=40?views:0};
}
struct HatchRenderState {
    std::uintptr_t action=0,root=0,rig=0;
};
thread_local std::uintptr_t hatchRenderPlayer=0;
thread_local HatchRenderState hatchRenderStart{};
HatchRenderState ReadHatchRenderState(){
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto read=[](auto address,auto& value){return ReadScriptedState(address,value);};
    static const bool layout=NativeTraversalMovement::VerifiedHatchClipLayout(exe,read);
    HatchRenderState hatch{};
    if(!layout||NativeTraversalMovement::ReadCameraAction(exe,hatchRenderPlayer,read,&hatch.action)!=NativeTraversalMovement::CameraAction::Hatch||
       !NativeTraversalMovement::HatchClipActive(hatch.action,read)||
       !read(hatchRenderPlayer+4,hatch.root)||!hatch.root||!read(hatchRenderPlayer+0x6C,hatch.rig)||!hatch.rig)return {};
    return hatch;
}
bool ReplayStableHatch(){
    const auto live=ReadHatchRenderState();
    return live.action&&live.action==hatchRenderStart.action&&live.root==hatchRenderStart.root&&live.rig==hatchRenderStart.rig;
}
bool PrepareSameFrame(void* renderer,SameFrameProbe::Counters& before,bool& retainLeftPresent){
    const auto singlePass=lastSinglePassAction.load();
    const bool worldActions=contextListActive.load()&&!menuWindows.load()&&screenMode.load()==GameUI::Mode::Gameplay;
    // The paired native hostage body can be culled on every other simulation
    // update. Drawing both eyes from the same update keeps the body coherent.
    const bool supportedFirstPerson=firstPersonTraversalActive.load()||hostageFrameView.load();
    if(renderDepth||!VRBridge::Ready()||!vrFrameEnabled.load()||!enabled.load()||testYaw.load()||
       flatFrameEnabled.load()||scopeFrameEnabled.load()||observationFrameEnabled.load()||uiActive.load()||
       (contextListActive.load()&&!worldActions)||inventoryViewActive.load()||
       sceneFrames.load()<30||!activeCamera.load()||!activeBaseGeom.load()||StereoSnapshot::Active()||GetTickCount()-lastBinkFrameTick.load()<150)return false;
    // Pair the steady hatch clip only. Keep the native draw for attachment
    // setup, exit, railing actions and strangling. Validate again before replay.
    if(hatchRenderPlayer){
        hatchRenderStart=ReadHatchRenderState();
        if(!hatchRenderStart.action)return false;
        retainLeftPresent=true;
    }
    if(!TraversalView::CanPair(scriptedFrameView.load(),supportedFirstPerson,!retainLeftPresent&&singlePass&&GetTickCount()-singlePass<=150))return false;
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));std::uintptr_t system=0,currentRenderer=0;
    if(!ReadScriptedState(GameAddress::At(exe,0x420820),system)||!system||
       !ReadScriptedState(system+GameLayout::SystemRendererOffset(),currentRenderer)||currentRenderer!=reinterpret_cast<std::uintptr_t>(renderer))return false;
    AcquireSRWLockShared(&frameLock);
    const bool wrongEye=frame.frozen&&(frame.eye!=0||frame.debug||frame.rootUsed||frame.projectionUsed);
    ReleaseSRWLockShared(&frameLock);
    if(selectedEye.load()!=0||wrongEye)return false;
    before=ReadSameFrameCounters(renderer);return before.views!=0;
}
void BeginSameFrameLeft(){
    sameFramePoseReady=false;selectedEye=0;
    if(SameFrameProbe::mode.load()==2&&SameFrameProbe::Snapshot().attempts==1){
        const auto transport=VRBridge::Snapshot();
        if(transport.gpuRequested&&!std::strcmp(transport.gpuReason,"gpu_ring_stalled_cpu_fallback")){
            // Menu overproduction/focus can exhaust the ring before any scene
            // pair is attempted. Rearm once at the start of this experiment;
            // do not loop retries on unsupported devices or repeated faults.
            VRBridge::ResetGPU();AcquireSRWLockExclusive(&SameFrameProbe::lock);++SameFrameProbe::result.gpuResets;ReleaseSRWLockExclusive(&SameFrameProbe::lock);
        }
    }
}
void DiscardSameFramePair(){
    // A busy right GPU slot loses this pair, not native render reentry. The
    // compositor keeps its last complete pair; start the next update at L.
    selectedEye=0;++stereoPosePair;sameFramePoseReady=false;FrameBoundary(nullptr);
}

void Log(const char* message) {
    if(logFile){RuntimePaths::Print(logFile,"[%lu] %s\n",GetTickCount(),message);}
}
bool GoodBasis(const float* m) {
    for(int i=0;i<12;++i) if(!std::isfinite(m[i]))return false;
    for(int row=0;row<3;++row){float n=0;for(int j=0;j<3;++j)n+=m[3*row+j]*m[3*row+j];if(n<0.8f||n>1.2f)return false;}
    for(int i=0;i<3;++i)for(int j=i+1;j<3;++j){float dot=0;for(int k=0;k<3;++k)dot+=m[i*3+k]*m[j*3+k];if(std::fabs(dot)>0.1f)return false;}
    return true;
}
void __fastcall InventoryInitHook(void* navigator,void*) {
    InventoryObserver::Notify before=nullptr,after=nullptr;
    AcquireSRWLockShared(&inventoryObserverLock);before=inventoryBefore;after=inventoryAfter;ReleaseSRWLockShared(&inventoryObserverLock);
    if(before)before(navigator);
    originalInventoryInit(navigator);
    if(after)after(navigator);
    nativeInventoryNavigator=reinterpret_cast<std::uintptr_t>(navigator);
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto camera=NativeInventoryCamera::Resolve(exe,nativeInventoryNavigator.load(),[](std::uintptr_t at,auto& value){
        SIZE_T got=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);
    });
    nativeInventoryCamera=camera;
    char diagnostic[128]{};std::snprintf(diagnostic,sizeof(diagnostic),"Inventory camera: navigator=%08lx camera=%08lx",
        static_cast<unsigned long>(nativeInventoryNavigator.load()),static_cast<unsigned long>(camera));Log(diagnostic);
}
void* __fastcall CameraHook(void* space,void*,const void* camera) {
    // Invalidate before the native copy: transitions and auxiliary copies can
    // reuse the same address, including while tracked root reads are disabled.
    const unsigned generation=frameGeneration.load();
    if(projectionSources.Forget(reinterpret_cast<std::uintptr_t>(space),generation))++projectionSpaceInvalidations;
    std::uint32_t flags=0;SIZE_T flagBytes=0;
    const bool flagsValid=ReadProcessMemory(GetCurrentProcess(),static_cast<const unsigned char*>(camera)+0x2C,
        &flags,sizeof(flags),&flagBytes)&&flagBytes==sizeof(flags);
    const auto previousCamera=copyingCamera;const bool previousPerspective=copyingPerspective;
    copyingCamera=reinterpret_cast<std::uintptr_t>(camera);
    const bool externalWorld=reinterpret_cast<std::uintptr_t>(camera)==scriptedWorldCamera.load();
    copyingPerspective=flagsValid&&ScriptedCamera::TrackedPerspective(copyingCamera,scriptedWorldCamera.load(),flags);
    void* result=original(space,camera);
    const bool perspective=copyingPerspective;
    copyingCamera=previousCamera;copyingPerspective=previousPerspective;
    // The main flag is inherited by some secondary cameras. Track the exact
    // camera that populated each space, allowing every pass of the active view.
    const bool uiCamera=(modFeatures.nativeListStereoDepth||contextListActive.load())&&nativeListSceneActive.load()&&
        NativeUICamera::Matches(reinterpret_cast<std::uintptr_t>(camera),nativeUICamera.load(),activeCamera.load());
    const bool itemCamera=modFeatures.nativeListStereoDepth&&nativeListSceneActive.load()&&
        NativeInventoryCamera::Matches(reinterpret_cast<std::uintptr_t>(camera),nativeInventoryCamera.load(),activeCamera.load(),nativeUICamera.load());
    if((renderDepth||uiCamera||itemCamera)&&!CameraPolicy::NativeTransitionInProgress()&&(VRBridge::Ready()||StereoSnapshot::Active())) {
        if((perspective&&reinterpret_cast<uintptr_t>(camera)==activeCamera.load())||uiCamera||itemCamera) {
            projectionSources.Remember(reinterpret_cast<std::uintptr_t>(space),reinterpret_cast<std::uintptr_t>(camera),generation);
            const auto count=static_cast<unsigned long>(projectionSources.Size());
            auto peak=projectionSpacePeak.load();
            while(count>peak&&!projectionSpacePeak.compare_exchange_weak(peak,count)){}
        }
    }
    ++rawCalls;lastHookTick=GetTickCount();
    // Copy layout: bit0 -> +0x140; bit26 -> +0x141. Proj2D confirms bit0 means orthographic.
    const auto* bytes=static_cast<const unsigned char*>(space);
    lastFlags=bytes[0x140]|(static_cast<unsigned long>(bytes[0x141])<<8);
    if(bytes[0x140]){++orthoCalls;return result;}
    if(!bytes[0x141]&&!externalWorld){++nonMainCalls;return result;}
    ++cameraCalls; lastCamera=reinterpret_cast<uintptr_t>(camera);
    if(renderDepth&&!CameraPolicy::NativeTransitionInProgress()&&reinterpret_cast<uintptr_t>(camera)==activeCamera.load()&&VRBridge::Ready()) {
        FrameSnapshot snapshot=RenderSnapshot();
        if(snapshot.stereo&&!snapshot.debug&&!scopeFrameEnabled.load()) {
            // CameraSpace culling uses copied local planes before CreateFrustum.
            // Widen these too, so geometry at the HMD view's edges is not rejected.
            auto* writable=static_cast<unsigned char*>(space);
            auto count=*reinterpret_cast<std::uint32_t*>(writable+0x138);
            if(count>=6&&count<=12) {ApplyClipFov(reinterpret_cast<float*>(writable+0x30),snapshot.fov);++clipFovCalls;}
        }
    }
    return result;
}
bool ReadQuickInventory(VRQuickInventory::Frame& ring,VRWristRing::Wrist* wrist,VRQuickInventory::Ammo* ammo){
    using ReadWrist=BOOL(__cdecl*)(VRWristRing::Wrist*);
    static VRQuickInventory::Read read=nullptr;
    static VRQuickInventory::ReadAmmo readAmmo=nullptr;
    static ReadWrist pose=nullptr;
    static bool resolved=false;
    if(!resolved)if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll")){
        read=reinterpret_cast<VRQuickInventory::Read>(GetProcAddress(hands,"BloodMoneyHands_GetQuickInventoryRing"));
        readAmmo=reinterpret_cast<VRQuickInventory::ReadAmmo>(GetProcAddress(hands,"BloodMoneyHands_GetQuickInventoryAmmo"));
        pose=reinterpret_cast<ReadWrist>(GetProcAddress(hands,"BloodMoneyHands_ReadQuickInventoryWrist"));
        resolved=true;
    }
    struct Sample {
        VRQuickInventory::Frame ring;
        VRWristRing::Wrist wrist;
        VRQuickInventory::Ammo ammo;
        std::uint32_t pair=0,tick=0;
        bool open=false,tracked=false;
    };
    thread_local Sample sample;
    const auto pair=stereoPosePair.load();
    const auto now=GetTickCount();
    if(pair!=sample.pair||now-sample.tick>100){
        sample.pair=pair;sample.tick=now;sample.ring={};sample.ammo={};
        sample.open=read&&read(&sample.ring)&&sample.ring.open&&sample.ring.bytes==sizeof(ring)&&
            sample.ring.version==VRQuickInventory::Version;
        sample.tracked=sample.open&&pose&&pose(&sample.wrist);
        const auto& contents=sample.ring;
        if(sample.open&&readAmmo&&contents.count<=VRQuickInventory::Capacity&&contents.selected<contents.count){
            const auto& entry=contents.entries[contents.selected];
            if(entry.flags&VRInventoryUI::Firearm)readAmmo(contents.serial,entry.ref,&sample.ammo);
        }
    }
    if(!sample.open||(wrist&&!sample.tracked))return false;
    ring=sample.ring;
    if(wrist)*wrist=sample.wrist;
    if(ammo)*ammo=sample.ammo;
    return true;
}
bool WorldForegroundOcclusion(){
    if(!worldForegroundOcclusionEnabled)return false;
    const auto view=scriptedFrameView.load();
    return !observationFrameEnabled.load()&&!nativeListSceneActive.load()&&
        ((view==ScriptedCamera::View::None&&screenMode.load()==GameUI::Mode::Gameplay)||hostageFrameView.load());
}
bool ActorMayOccludeForeground(std::uintptr_t exe){
    const auto read=[](auto at,auto& value){return ReadScriptedState(at,value);};
    std::uintptr_t data=0,player=0,actors[512]{};
    unsigned count=0;
    float playerBasis[9]{},playerRoot[3]{};
    if(!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,player)||
       !ReadActorWorldRoot(player,read,playerBasis,playerRoot,false)||!read(data+8,count)||count>std::size(actors))return true;
    SIZE_T bytes=0;
    if(count&&!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(data+0xC),actors,count*sizeof(*actors),&bytes))return true;
    if(bytes!=count*sizeof(*actors))return true;
    // Include the reach of both skeletons and movement until the next sample.
    const float radius=unitsPerMeter*3.f,height=unitsPerMeter*2.6f;
    for(unsigned i=0;i<count;++i){
        const auto actor=actors[i];
        float basis[9]{},point[3]{};
        if(!actor||actor==player||!ReadActorWorldRoot(actor,read,basis,point,false))continue;
        const float x=point[0]-playerRoot[0],z=point[2]-playerRoot[2];
        if(x*x+z*z<=radius*radius&&std::fabs(point[1]-playerRoot[1])<=height)return true;
    }
    return false;
}
void __fastcall FrustumHook(void* renderer,void*,float* projection,void* space,
                            const void* viewport,bool infiniteFar,bool firstPerson) {
    originalFrustum(renderer,projection,space,viewport,infiniteFar,firstPerson);
    const auto source=projectionSources.Camera(reinterpret_cast<std::uintptr_t>(space),frameGeneration.load());
    if(modFeatures.nativeListStereoDepth&&nativeListSceneActive.load()&&!CameraPolicy::NativeTransitionInProgress()&&
       NativeInventoryCamera::Matches(source,nativeInventoryCamera.load(),activeCamera.load(),nativeUICamera.load())) {
        const auto snapshot=RenderSnapshot();std::int32_t rect[4]{};SIZE_T got=0;
        if(snapshot.stereo&&!snapshot.debug&&viewport&&ReadProcessMemory(GetCurrentProcess(),viewport,rect,sizeof(rect),&got)&&
           got==sizeof(rect)&&rect[0]>=0&&rect[1]>=0&&rect[2]>rect[0]&&rect[3]>rect[1]&&rect[2]<=16384&&rect[3]<=16384){
            const auto aspect=static_cast<float>(rect[3]-rect[1])/(rect[2]-rect[0]);
            if(UIPlane::Project(projection,snapshot.fov,snapshot.offset,modFeatures.nativeListWidthMeters,
                                 modFeatures.nativeListDistanceMeters,aspect))++nativeInventoryPlaneProjections;
        }
        return;
    }
    if((modFeatures.nativeListStereoDepth||contextListActive.load())&&nativeListSceneActive.load()&&!CameraPolicy::NativeTransitionInProgress()&&
       NativeUICamera::Matches(source,nativeUICamera.load(),activeCamera.load())) {
        const auto snapshot=RenderSnapshot();
        std::int32_t rect[4]{};SIZE_T got=0;
        if(snapshot.stereo&&!snapshot.debug&&viewport&&ReadProcessMemory(GetCurrentProcess(),viewport,rect,sizeof(rect),&got)&&
           got==sizeof(rect)&&rect[0]>=0&&rect[1]>=0&&rect[2]>rect[0]&&rect[3]>rect[1]&&rect[2]<=16384&&rect[3]<=16384) {
            // Native materials upload another copy to the actual shader. Tag
            // this pass; correct c0/c1 at the draw instead of this unused copy.
            nativeUiDrawFrame=frameGeneration.load();
            nativeUiAspect=static_cast<float>(rect[3]-rect[1])/(rect[2]-rect[0]);
            std::memcpy(nativeUiProjection,projection,sizeof(nativeUiProjection));
            ++nativeUIPlaneProjections;
        }
        return;
    }
    if(!renderDepth||CameraPolicy::NativeTransitionInProgress()||(scopeFrameEnabled.load()&&!StereoSnapshot::Active()))return;
    if(!source||source!=activeCamera.load())return;
    const auto* bytes=static_cast<const unsigned char*>(space);
    const std::uint32_t copiedFlags=bytes[0x140]?1u:bytes[0x141]?0x04000000u:0u;
    if(!ScriptedCamera::TrackedPerspective(source,scriptedWorldCamera.load(),copiedFlags)||(!VRBridge::Ready()&&!StereoSnapshot::Active()))return;
    FrameSnapshot snapshot=RenderSnapshot();
    if(!snapshot.stereo||!std::isfinite(projection[11])||std::fabs(projection[11]-1)>0.01f)return;
    if(snapshot.debug) {
        float fov[4];if(!ProjectionFov(projection,fov))return;
        AcquireSRWLockExclusive(&frameLock);
        if(!frame.projectionUsed)std::memcpy(frame.fov,fov,sizeof(fov));
        frame.projectionUsed=true;ReleaseSRWLockExclusive(&frameLock);return;
    }
    ApplyEyeFov(projection,snapshot.fov);++projectionCalls;
    thread_local bool keepDepthForPair=true;
    AcquireSRWLockExclusive(&frameLock);
    frame.projectionUsed=true;
    if(!firstPerson&&!frame.worldDepthReady&&WorldForegroundOcclusion()){
        if(!frame.eye)keepDepthForPair=hostageFrameView.load()||foregroundActorNearby.load();
        frame.keepWorldDepth=keepDepthForPair;
    }
    // The native foreground render can request a different far-plane mode.
    // Use the same Z/W projection as the scene if its depth survives Clear.
    if(firstPerson&&frame.keepWorldDepth)
        for(unsigned i:{10u,11u,14u,15u})projection[i]=frame.worldProjection[i];
    if(!firstPerson||frame.worldProjection[11]==0)std::memcpy(frame.worldProjection,projection,sizeof(frame.worldProjection));
    if(!firstPerson)frame.worldDepthReady=true;
    ReleaseSRWLockExclusive(&frameLock);
    pickupOutlineProjectionReady=true;
}
PickupOutlineNative::CacheKey ReadPickupOutlineCacheKey(){
    if(!pickupOutlineRootReady||!pickupOutlineProjectionReady||
       !VRModifiers::Enabled(VRSettings::ModifierMask(),VRModifiers::PickupOutline,modFeatures.pickupOutline))return {};
    auto key=pickupOutlineKey;
    key.eligible=key.reference==pickupOutlineReference.load()&&!CameraPolicy::NativeTransitionInProgress()&&
        !flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&enabled.load();
    return key;
}
bool ReadPickupOutlineView(PickupOutline::View& view){
    if(CameraPolicy::NativeTransitionInProgress()||flatFrameEnabled.load()||scopeFrameEnabled.load()||
       !enabled.load()||!VRBridge::Ready())return false;
    AcquireSRWLockShared(&frameLock);const auto snapshot=frame;ReleaseSRWLockShared(&frameLock);
    if(!PickupOutline::CopySceneView(snapshot,view))return false;
    ++PickupOutline::sceneViews;
    return true;
}
bool ReadPickupOutline(PickupOutlineBridge::Frame& output){
    // Sample host readiness with the selection. Actual contour draws still
    // check the live host and eye view through ReadPickupOutlineView.
    if(!VRBridge::Ready())return false;
    static PickupOutlineBridge::Read reload=nullptr;
    if(!reload){const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
        if(module)reload=reinterpret_cast<PickupOutlineBridge::Read>(GetProcAddress(module,"BloodMoneyReload_GetPickupOutline"));}
    if(reload&&reload(&output)&&output.enabled&&(output.items[0].ref||output.items[1].ref))
        return output.bytes==sizeof(output)&&output.version==PickupOutlineBridge::Version;
    static PickupOutlineBridge::Read read=nullptr;
    if(!read){const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll");
        if(hands)read=reinterpret_cast<PickupOutlineBridge::Read>(GetProcAddress(hands,"BloodMoneyHands_GetPickupOutline"));}
    output={};
    return read&&read(&output)&&output.bytes==sizeof(output)&&output.version==PickupOutlineBridge::Version;
}
bool ReadNativeUiDrawView(NativeUIDraw::View& output) {
    if(!nativeUiDrawFrame||nativeUiDrawFrame!=frameGeneration.load()||(!modFeatures.nativeListStereoDepth&&!contextListActive.load())||!nativeListSceneActive.load()||flatFrameEnabled.load())return false;
    if(contextListActive.load()&&NativeWristHud::ContextPlaced(nativeUiDrawFrame))return false;
    const auto snapshot=RenderSnapshot();if(!snapshot.stereo||snapshot.debug)return false;
    std::memcpy(output.plane.fov,snapshot.fov,sizeof(output.plane.fov));
    std::memcpy(output.plane.eye,snapshot.offset,sizeof(output.plane.eye));
    output.plane.width=modFeatures.nativeListWidthMeters;output.plane.distance=modFeatures.nativeListDistanceMeters;
    output.plane.aspect=nativeUiAspect;
    std::memcpy(output.nativeProjection,nativeUiProjection,sizeof(output.nativeProjection));
    output.suppress=nativeListActive.load();return true;
}
bool ReadWorldBillboardView(const float inverse[12],float eye[3]) {
    if(CameraPolicy::NativeTransitionInProgress()||flatFrameEnabled.load()||scopeFrameEnabled.load()||
       !enabled.load()||!VRBridge::Ready())return false;
    AcquireSRWLockShared(&frameLock);const auto snapshot=frame;ReleaseSRWLockShared(&frameLock);
    if(!snapshot.frozen||!snapshot.stereo||snapshot.debug||!snapshot.rootUsed||
       !WorldSprite::MatchesView(inverse,snapshot.renderBasis,snapshot.renderPosition))return false;
    return WorldSprite::CenterEye(snapshot.renderPosition,snapshot.renderBasis,snapshot.offset,unitsPerMeter,eye);
}
bool PrimarySceneDraw(const FrameSnapshot& snapshot) {
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::uintptr_t system=0,renderer=0,context=0;float inverse[12]{};
    return ReadScriptedState(GameAddress::At(exe,0x420820),system)&&system&&
        ReadScriptedState(system+GameLayout::SystemRendererOffset(),renderer)&&renderer&&
        ReadScriptedState(renderer+0x134c,context)&&context&&ReadScriptedState(context+0x5c,inverse)&&
        WorldSprite::MatchesView(inverse,snapshot.renderBasis,snapshot.renderPosition);
}
bool AmmoDepthPass(FrameSnapshot& snapshot){
    if(!renderDepth||!vrFrameEnabled.load()||flatFrameEnabled.load()||scopeFrameEnabled.load()||
       nativeListSceneActive.load()||CameraPolicy::NativeTransitionInProgress()||
       scriptedFrameView.load()==ScriptedCamera::View::Scene||!VRSettings::Snapshot().firstPerson)return false;
    // FirstPersonBones selects the foreground palette before Glacier clears Z.
    // Reflection, shadow and room passes also run within this render loop.
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    int firstPersonBones=0;
    if(!ReadScriptedState(GameAddress::At(exe,0x4EBE50),firstPersonBones)||firstPersonBones!=1)return false;
    AcquireSRWLockShared(&frameLock);snapshot=frame;ReleaseSRWLockShared(&frameLock);
    return snapshot.frozen&&snapshot.stereo&&snapshot.rootUsed&&snapshot.worldProjection[11]!=0&&
        !snapshot.debug&&PrimarySceneDraw(snapshot);
}
struct HeldAmmoDraws {std::uint32_t magazine[2]{},cartridges[2]{},scenePickup=0;};
HeldAmmoDraws HeldAmmoDrawObjects(){
    if(!enabled.load()||!renderDepth||flatFrameEnabled.load()||CameraPolicy::NativeTransitionInProgress())return {};
    using Read=std::uint32_t (__cdecl*)();
    using ReadObjects=BOOL(__cdecl*)(std::uint32_t[2]);
    static Read reader=nullptr,readScenePickup=nullptr;
    static ReadObjects readMagazine=nullptr,readCartridges=nullptr;
    static bool resolved=false;
    struct DrawCache {unsigned generation=0;HeldAmmoDraws objects{};};
    thread_local DrawCache cache;
    const auto generation=frameGeneration.load();
    if(cache.generation!=generation){
        if(!resolved)if(const auto module=GetModuleHandleW(L"BloodMoneyReload.dll")){
            reader=reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyReload_GetOpaqueMagazine"));
            readMagazine=reinterpret_cast<ReadObjects>(GetProcAddress(module,"BloodMoneyReload_GetOpaqueMagazineObjects"));
            readCartridges=reinterpret_cast<ReadObjects>(GetProcAddress(module,"BloodMoneyReload_GetOpaqueCartridgeObjects"));
            readScenePickup=reinterpret_cast<Read>(GetProcAddress(module,"BloodMoneyReload_GetHeldScenePickup"));
            resolved=true;
        }
        cache={generation,{}};
        if(readMagazine)readMagazine(cache.objects.magazine);
        else if(reader)cache.objects.magazine[0]=reader();
        if(readCartridges)readCartridges(cache.objects.cartridges);
        const auto& magazine=cache.objects.magazine;
        cache.objects.scenePickup=readScenePickup?readScenePickup():
            (magazine[0]&&magazine[1]&&magazine[0]!=magazine[1]?magazine[1]:0u);
    }
    return cache.objects;
}
std::uint32_t HeldMagazineDrawObject(){
    const auto held=HeldAmmoDrawObjects();
    return held.magazine[0]?held.magazine[0]:held.magazine[1];
}
bool ReadDrawIdentity(std::uintptr_t address,std::uint32_t& out){
    SIZE_T bytes=0;return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),&out,4,&bytes)&&bytes==4;
}
using ResolveAmmoObject=std::uintptr_t (__cdecl*)(std::uint32_t);
ResolveAmmoObject ResolveSceneObject(){
    static const auto resolve=[]()->ResolveAmmoObject {
        const auto base=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        const auto pointer=GameAddress::At(base,0xE5BE0);
        const auto lookup=GameAddress::At(base,0x62C80);
        const auto buffer=static_cast<std::uint32_t>(GameAddress::At(base,0x4BA0C0));
        if(!pointer||!lookup||!buffer)return nullptr;
        // Hands can replace the initial MOV EAX with a five-byte JMP to its
        // native REF guard before this camera's first scene sample. All four
        // profiles retain the same remainder of the wrapper.
        unsigned char tail[]{0x85,0xc0,0x75,0x01,0xcc,0x8b,0x44,0x24,0x04,0x8b,0x0d,0,0,0,0,0x50,0xe8,0,0,0,0,0xc3};
        const auto displacement=static_cast<std::int32_t>(lookup-(pointer+26));
        std::memcpy(tail+11,&buffer,sizeof(buffer));
        std::memcpy(tail+17,&displacement,sizeof(displacement));
        unsigned char actual[5+sizeof(tail)]{};
        if(!ReadScriptedState(pointer,actual)||std::memcmp(actual+5,tail,sizeof(tail)))return nullptr;
        if(actual[0]==0xa1&&!std::memcmp(actual+1,&buffer,sizeof(buffer)))return reinterpret_cast<ResolveAmmoObject>(pointer);
        if(actual[0]!=0xe9)return nullptr;
        std::int32_t jump=0;std::memcpy(&jump,actual+1,sizeof(jump));
        const auto target=pointer+5+jump;
        HMODULE owner=nullptr;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(target),&owner)||owner!=GetModuleHandleW(L"BloodMoneyHands.dll"))return nullptr;
        return reinterpret_cast<ResolveAmmoObject>(pointer);
    }();
    return resolve;
}
struct DraggedBodyDraws {std::uint32_t objects[2]{};};
DraggedBodyDraws DraggedBodies(){
    const auto player=pickupOutlineKey.player;
    if(!pickupOutlineRootReady||!player||!renderDepth||!vrFrameEnabled.load()||
       flatFrameEnabled.load()||scopeFrameEnabled.load()||nativeListSceneActive.load()||CameraPolicy::NativeTransitionInProgress())return {};
    using Read=BOOL(__cdecl*)(std::uint32_t,std::uintptr_t*);
    static Read read=nullptr;
    thread_local unsigned previousFrame=0;
    thread_local std::uintptr_t previousPlayer=0;
    thread_local DraggedBodyDraws bodies{};
    const auto generation=frameGeneration.load();
    if(generation!=previousFrame||player!=previousPlayer){
        previousFrame=generation;previousPlayer=player;bodies={};
        if(!read)if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))
            read=reinterpret_cast<Read>(GetProcAddress(hands,"BloodMoneyHands_GetDraggedBodyObjects"));
        std::uintptr_t objects[2]{};
        if(read&&VRSettings::Snapshot().firstPerson&&read(static_cast<std::uint32_t>(player),objects))
            for(unsigned h=0;h<2;++h)bodies.objects[h]=static_cast<std::uint32_t>(objects[h]);
    }
    return bodies;
}
bool ReadAmmoVolume(std::uintptr_t executable,std::uintptr_t object,std::uintptr_t main,
                    const FrameSnapshot& snapshot,AmmoForegroundDepth::Bounds& volume) {
    if(!object)return false;
    const auto read=[](auto at,auto& value){return ReadScriptedState(at,value);};
    std::uintptr_t locator=0;
    std::uint32_t flags=0;
    float root[3]{},center[3]{},half[3]{};
    if(!read(object+4,locator)||!locator||!read(locator+0x3C,flags)||(flags&0x800u)||
       !read(locator+0x30,center)||!read(locator+0x40,half)||
       !ReadActorWorldRoot(object,read,volume.basis,root,false))return false;
    float distance=0;
    for(unsigned a=0;a<3;++a){
        const float delta=root[a]-snapshot.renderPosition[a];
        distance+=delta*delta;
    }
    if(distance>4.f*unitsPerMeter*unitsPerMeter)return false;

    if(main&&half[0]>=49&&half[1]>=49&&half[2]>=49){
        // ZItem locators can carry a dummy 50-unit extent. The shared Main
        // primitive has the actual dimensions of the pickup in item space.
        std::uintptr_t geometry=0,primitive=0;
        std::uint32_t handle=0;
        float bounds[6]{};
        if(read(main+4,geometry)&&geometry&&read(geometry+0x68,handle)&&
           FirstPersonTorso::Primitive(executable,handle,primitive,read)&&read(primitive+0x20,bounds)){
            for(unsigned a=0;a<3;++a){
                center[a]=(bounds[a]+bounds[a+3])*.5f;
                half[a]=(bounds[a+3]-bounds[a])*.5f;
            }
        }
    }
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(half[a])||half[a]<=.01f||half[a]>unitsPerMeter*.26f||
           !std::isfinite(center[a])||std::fabs(center[a])>unitsPerMeter*.28f)return false;
        volume.half[a]=half[a]+unitsPerMeter*.006f;
    }
    for(unsigned a=0;a<3;++a)
        volume.center[a]=root[a]+center[0]*volume.basis[6+a]+center[1]*volume.basis[3+a]+center[2]*volume.basis[a];
    return true;
}
bool ReadFirstPersonAmmoDepth(AmmoForegroundDepth::View& view) {
    FrameSnapshot snapshot{};
    if(!AmmoDepthPass(snapshot))return false;
    view.keepWorldDepth=snapshot.keepWorldDepth;
    std::memcpy(view.position,snapshot.renderPosition,sizeof(view.position));
    std::memcpy(view.basis,snapshot.renderBasis,sizeof(view.basis));
    std::memcpy(view.projection,snapshot.worldProjection,sizeof(view.projection));
    const auto executable=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto held=HeldAmmoDrawObjects();
    const auto carried=held.scenePickup?held.scenePickup:held.magazine[1]?held.magazine[1]:held.magazine[0];
    view.heldAmmo=carried||held.cartridges[0]||held.cartridges[1];
    const auto dragged=DraggedBodies();
    view.draggedBody=dragged.objects[0]||dragged.objects[1];
    if(view.keepWorldDepth)return true;

    static SceneAmmoBridge::Read nearby=nullptr;
    if(!nearby)if(const auto module=GetModuleHandleW(L"BloodMoneyHands.dll"))
        nearby=reinterpret_cast<SceneAmmoBridge::Read>(GetProcAddress(module,"BloodMoneyHands_GetSceneAmmo"));
    const auto resolve=ResolveSceneObject();
    SceneAmmoBridge::Frame scene{};
    if(!nearby||!resolve||!nearby(&scene)||scene.bytes!=sizeof(scene)||scene.version!=SceneAmmoBridge::Version||
       GetTickCount()-scene.tick>100||scene.count>SceneAmmoBridge::Capacity)return view.heldAmmo||view.draggedBody;
    for(unsigned i=0;i<scene.count&&view.count<view.ammo.size();++i){
        const auto& item=scene.items[i];
        std::uint32_t mainRef=0,owner=0,state=0;
        if(!item.ref||!item.object||item.object==carried||resolve(item.ref)!=item.object||
           !ReadDrawIdentity(item.object+0x58,owner)||owner||!ReadDrawIdentity(item.object+0x4C,state)||state!=1||
           !ReadDrawIdentity(item.object+0x5C,mainRef))continue;
        if(ReadAmmoVolume(executable,item.object,mainRef?resolve(mainRef):0,snapshot,view.ammo[view.count]))++view.count;
    }
    return view.heldAmmo||view.draggedBody||view.count;
}
std::uint32_t ReadHeldPackDrawObject(){
    return HeldAmmoDrawObjects().scenePickup;
}
NativeUIDraw::MagazineDraw ReadAmmoPickupDraw(std::uintptr_t instance){
    using NativeUIDraw::MagazineDraw;
    const auto held=HeldAmmoDrawObjects();
    if((held.cartridges[0]||held.cartridges[1])&&PickupOutlineNative::Match(instance,held.cartridges,ReadDrawIdentity))
        return MagazineDraw::CartridgeDepth;
    const std::uint32_t targets[]{held.magazine[0],held.scenePickup?held.scenePickup:held.magazine[1]};
    if((targets[0]||targets[1])&&PickupOutlineNative::Match(instance,targets,ReadDrawIdentity))
        return held.scenePickup?MagazineDraw::PackDepth:MagazineDraw::ExactDepth;
    const auto dragged=DraggedBodies();
    if((dragged.objects[0]||dragged.objects[1])&&PickupOutlineNative::Match(instance,dragged.objects,ReadDrawIdentity)&&
       PrimarySceneDraw(RenderSnapshot()))return MagazineDraw::BodyDepth;
    return MagazineDraw::Other;
}
bool HideViewWeapon(std::uintptr_t instance){
    if(traversalBody.jumping&&traversalBody.player&&renderDepth&&vrFrameEnabled.load()&&!flatFrameEnabled.load()&&
       !scopeFrameEnabled.load()&&!nativeListSceneActive.load()){
        const auto player=traversalBody.player;
        const auto generation=frameGeneration.load();
        struct JumpItems {unsigned generation=0;std::uintptr_t player=0;std::uint32_t object[2]{};};
        static thread_local JumpItems items;
        if(items.generation!=generation||items.player!=player){
            items={generation,player,{}};
            const auto resolve=ResolveSceneObject();
            std::uint32_t heroRef=0;
            if(resolve&&ReadDrawIdentity(player+0xB74,heroRef)&&heroRef){
                for(unsigned h=0;h<2;++h){
                    const auto slot=player+(h?0x3A8:0x328);
                    std::uint32_t ref=0,active=0,owner=0;
                    if(!ReadDrawIdentity(slot,ref)||!ref||!ReadDrawIdentity(slot+4,active)||!(active&0xff))continue;
                    const auto item=resolve(ref);
                    if(item&&ReadDrawIdentity(item+0x58,owner)&&owner==heroRef)items.object[h]=static_cast<std::uint32_t>(item);
                }
            }
        }
        if((items.object[0]||items.object[1])&&PickupOutlineNative::Match(instance,items.object,ReadDrawIdentity)&&
           PrimarySceneDraw(RenderSnapshot()))return true;
    }
    if(!scopeFrameEnabled.load()||!vrFrameEnabled.load()||flatFrameEnabled.load()||!renderDepth)return false;
    using Read=std::uint32_t(__cdecl*)(std::uint32_t*);
    static Read read=nullptr;
    thread_local unsigned generation=0;
    thread_local std::uint32_t rifle[2]{};
    const auto frame=frameGeneration.load();
    if(generation!=frame){
        if(!read)if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))
            read=reinterpret_cast<Read>(GetProcAddress(hands,"BloodMoneyHands_GetScopedRifleGeometry"));
        rifle[1]=0;
        rifle[0]=read?read(&rifle[1]):0u;
        generation=frame;
    }
    return rifle[1]&&PickupOutlineNative::Match(instance,rifle,ReadDrawIdentity);
}
bool ReadPlayerMagazineOcclusion(std::uintptr_t instance){
    static const bool diagnose=GetEnvironmentVariableW(L"BLOODMONEY_MAGAZINE_DEPTH_LOG",nullptr,0)>0;
    if(!diagnose||!HeldMagazineDrawObject())return false;
    const auto object=PickupOutlineNative::Source(instance,ReadDrawIdentity);
    if(!object)return false;
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::uintptr_t data=0,player=0;
    if(!ReadScriptedState(GameAddress::At(exe,0x42083C),data)||!data||
       !ReadScriptedState(data+0xA40,player)||object!=player)return false;
    AcquireSRWLockShared(&frameLock);const auto snapshot=frame;ReleaseSRWLockShared(&frameLock);
    return snapshot.stereo&&snapshot.rootUsed&&PrimarySceneDraw(snapshot);
}
bool ReadFirstPersonClothingView(std::uintptr_t instance,NativeUIDraw::ClothingView& output) {
    unsigned slot=0;
    while(slot<firstPersonClothingCount&&firstPersonClothing[slot].instance!=instance)++slot;
    if(slot==firstPersonClothingCount||!renderDepth||!pickupOutlineProjectionReady||
       CameraPolicy::NativeTransitionInProgress()||flatFrameEnabled.load()||scopeFrameEnabled.load()||
       scriptedFrameView.load()!=ScriptedCamera::View::None||!enabled.load())return false;
    AcquireSRWLockShared(&frameLock);const auto snapshot=frame;ReleaseSRWLockShared(&frameLock);
    // The same render loop can be drawing a reflection or a shadow right now.
    // Compare the active draw context with the tracked eye before posing.
    if(!snapshot.frozen||!snapshot.stereo||snapshot.debug||!snapshot.rootUsed||!PrimarySceneDraw(snapshot))return false;
    const float down=std::clamp((-snapshot.renderBasis[1]-.47f)/(.78f-.47f),0.f,1.f);
    const float strength=1.f-down*down*(3.f-2.f*down);
    const auto& clothing=firstPersonClothing[slot];
    for(unsigned side=0;side<2;++side)if(clothing.sleeves.side[side].Valid()){
        const auto& shoulder=clothing.sleeves.side[side];
        output.shoulder[side]={shoulder.row,strength*std::clamp(.5f/shoulder.weight,.65f,1.5f)};
    }
    output.spine=clothing.collar.spine;
    std::copy_n(clothing.collar.collar,2,output.collar);
    output.collarDrop=unitsPerMeter*FirstPersonTorso::CollarDropMeters(snapshot.renderBasis[1]);
    return clothing.collar.Valid()||strength>0;
}
bool ReadWorldSpriteGPUView(WorldSpriteGPU::View& output) {
    if(CameraPolicy::NativeTransitionInProgress()||
       flatFrameEnabled.load()||scopeFrameEnabled.load()||!enabled.load()||!VRBridge::Ready())return false;
    AcquireSRWLockShared(&frameLock);const auto snapshot=frame;ReleaseSRWLockShared(&frameLock);
    // Sprite boxes and Scatter vegetation expand their corners in the vertex
    // shader. CPU box arrays are HUD glyphs and retain their native path.
    if(!snapshot.frozen||!snapshot.stereo||snapshot.debug||!snapshot.rootUsed||!PrimarySceneDraw(snapshot))return false;
    output.roll=WorldSpriteShader::Columns(snapshot.renderBasis,snapshot.fov,output.columns);
    float center[3]{};
    return WorldSprite::CenterEye(snapshot.renderPosition,snapshot.renderBasis,snapshot.offset,unitsPerMeter,center)&&
        WorldScatterShader::Columns(snapshot.renderBasis,snapshot.renderPosition,center,output.upright);
}
// Both camera-space construction and D3D render-entry updates call this base-geom method.
// Changing only CameraSpace would leave the actual rendered view matrix unchanged.
struct ObserverWorld {
    std::uintptr_t exe=0,root=0,player=0;
    float units=100;
    bool checked=false,valid=false;
};
ObserverCollision::Hit ProbeObserver(const float* start,const float* end,void* user){
    auto& world=*static_cast<ObserverWorld*>(user);
    const auto read=[](std::uintptr_t at,auto& value){SIZE_T got=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);};
    if(!world.checked){
        std::uintptr_t table=0,method=0;world.checked=true;
        world.valid=read(world.root,table)&&table&&read(table+0x264,method)&&method==GameAddress::At(world.exe,0xFD330);
    }
    if(!world.valid){++observerQueryFailures;return {};}
    struct Collision {float origin[3]{},delta[3]{},point[3]{},fraction=1;unsigned metadata[5]{};std::uint32_t ref=0;float triangle[9]{};unsigned char enabled=1,pad[3]{};};
    static_assert(sizeof(Collision)==0x68,"Native observer COLI ABI");
    using Query=bool(__thiscall*)(void*,Collision*,int,int,int,bool,bool);
    using Resolve=std::uintptr_t(__cdecl*)(std::uint32_t);
    const auto actor=[&](std::uintptr_t object){
        std::uintptr_t t=0,fn=0;unsigned char code[6]{};std::uint32_t id=0,wanted=0,mask=0,address=0;
        if(!object||!read(object,t)||!t||!read(t+0x34,fn)||fn<world.exe||fn>=GameAddress::At(world.exe,0x352000)||!read(fn,code)||code[5]!=0xC3)return false;
        std::memcpy(&address,code+1,4);if(code[0]==0xB8)id=address;
        else if(code[0]!=0xA1||address<GameAddress::At(world.exe,0x350000)||address>=GameAddress::At(world.exe,0x5C0000)||!read(address,id))return false;
        return read(GameAddress::At(world.exe,0x59BF50),wanted)&&read(GameAddress::At(world.exe,0x59BF54),mask)&&wanted&&mask&&(id&mask)==wanted;
    };
    float origin[3];std::memcpy(origin,start,12);float direction[3],length=0;
    for(unsigned a=0;a<3;++a){
        if(!std::isfinite(start[a])||!std::isfinite(end[a]))return {};
        direction[a]=end[a]-start[a];length+=direction[a]*direction[a];
    }
    length=std::sqrt(length);if(!std::isfinite(length)||length<.001f)return {};
    for(float& value:direction)value/=length;
    for(unsigned pass=0;pass<8;++pass){Collision query{};
        for(unsigned a=0;a<3;++a){query.origin[a]=origin[a];query.delta[a]=end[a]-origin[a];}
        const bool collision=reinterpret_cast<Query>(GameAddress::At(world.exe,0xFD330))(reinterpret_cast<void*>(world.root),&query,0,0x16,-1,true,true);
        const auto native=ObserverCollision::NativeSegment(collision,query.fraction,query.point,origin,end);
        if(!native.valid||!native.hit)return native;
        const auto object=query.ref?reinterpret_cast<Resolve>(GameAddress::At(world.exe,0xE5BE0))(query.ref):0;
        if(object==world.player||actor(object)){
            float advanced=0;for(unsigned a=0;a<3;++a){origin[a]=query.point[a]+direction[a]*.05f*world.units;advanced+=(origin[a]-start[a])*direction[a];}
            if(advanced>=length)return ObserverCollision::Hit{true,false,1};continue;
        }
        float fraction=0;for(unsigned a=0;a<3;++a)fraction+=(query.point[a]-start[a])*direction[a]/length;
        if(!std::isfinite(fraction)||fraction<0||fraction>1.001f)return ObserverCollision::Hit{};
        return ObserverCollision::Hit{true,true,std::clamp(fraction,0.f,1.f)};
    }++observerQueryFailures;return {};
}
thread_local TraversalObserver::LiftViewSample lastLiftView;
thread_local NativeElevatorAction::Lease elevatorAction;
thread_local NativeElevatorAction::VictimPose elevatorVictimPose;
template<class Reader>
bool ReadLiftCabin(std::uintptr_t player,std::uintptr_t scene,std::uint32_t now,Reader read,ElevatorTransport::Carrier& carrier){
    const auto resolve=[](unsigned ref){const auto lookup=ResolveSceneObject();return lookup?lookup(ref):0;};
    if(ElevatorTransport::Hero(player,read,resolve,carrier))return true;
    if(!lastLiftView.Recent(player,scene,now,380)||!lastLiftView.carrier.ref)return false;
    // The actor can temporarily lose his cabin REF when the native action
    // reattaches him. Accept the last exact REF only while it is the same object.
    if(!ElevatorTransport::FromRef(lastLiftView.carrier.ref,read,resolve,carrier)||
       carrier.object!=lastLiftView.carrier.object){carrier={};return false;}
    return true;
}
void PublishEyeRoot(const FrameSnapshot& snapshot,std::uintptr_t baseGeom,std::uintptr_t player,
                    std::uintptr_t scene,std::uint32_t reference,bool observation,float basis[12],
                    const ElevatorTransport::Carrier* knownCarrier=nullptr){
    if(snapshot.stereo){
        ElevatorTransport::Carrier carrier{};
        if(knownCarrier)carrier=*knownCarrier;
        else ElevatorTransport::Hero(player,[](auto at,auto& value){return ReadScriptedState(at,value);},
            [](unsigned ref){const auto resolve=ResolveSceneObject();return resolve?resolve(ref):0;},carrier);
        if(!observation&&carrier.object){
            static thread_local TraversalObserver::LiftStereoView liftPair;
            const auto now=GetTickCount();
            liftPair.Apply({stereoPosePair.load(),unsigned(snapshot.eye),!snapshot.debug},player,scene,reference,
                now,carrier,unitsPerMeter,basis);
            lastLiftView.Remember(player,scene,carrier,now,basis);
        }
        float center[3];std::memcpy(center,basis+9,sizeof(center));
        if(!observation)for(unsigned a=0;a<3;++a)
            basis[9+a]+=unitsPerMeter*(basis[6+a]*snapshot.offset[0]+basis[3+a]*snapshot.offset[1]-basis[a]*snapshot.offset[2]);
        ++stereoRootCalls;
        AcquireSRWLockExclusive(&frameLock);
        frame.rootUsed=true;std::memcpy(frame.renderBasis,basis,sizeof(frame.renderBasis));
        std::memcpy(frame.renderPosition,basis+9,sizeof(frame.renderPosition));
        std::memcpy(frame.renderCenter,center,sizeof(center));
        frame.carrier=carrier;
        ReleaseSRWLockExclusive(&frameLock);
        pickupOutlineKey={frameGeneration.load(),reference,scene,player,true};
        pickupOutlineRootReady=true;
    }
    if(snapshot.frozen){
        AcquireSRWLockExclusive(&frameLock);
        frame.view.Remember(activeCamera.load(),baseGeom,basis,basis+9);
        ReleaseSRWLockExclusive(&frameLock);
    }
}
void __fastcall RootHook(void* baseGeom,void*,float* matrix,float* position) {
    originalRoot(baseGeom,matrix,position);
    if(!renderDepth||CameraPolicy::NativeTransitionInProgress())return;
    const bool lens=scopeFrameEnabled.load()&&opticCamera.Matches(copyingCamera,reinterpret_cast<std::uintptr_t>(baseGeom),activeBaseGeom.load());
    if(!lens&&!RenderView::PlayerRoot(activeCamera.load(),activeBaseGeom.load(),copyingCamera,reinterpret_cast<std::uintptr_t>(baseGeom))){
        if(copyingCamera&&reinterpret_cast<std::uintptr_t>(baseGeom)==activeBaseGeom.load())++auxiliaryRootSkips;
        return;
    }
    std::uint32_t cameraFlags=0;SIZE_T flagBytes=0;
    const auto sourceCamera=lens?opticCamera.geometry:activeCamera.load();
    if((!lens&&!copyingPerspective)||!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(sourceCamera+0x2C),
        &cameraFlags,sizeof(cameraFlags),&flagBytes)||flagBytes!=sizeof(cameraFlags)||
        (lens?(cameraFlags&1u)!=0:!ScriptedCamera::TrackedPerspective(sourceCamera,scriptedWorldCamera.load(),cameraFlags))){
        ++auxiliaryRootSkips;return;
    }
    if(flatFrameEnabled.load()&&!contextListActive.load())return;
    if(scopeFrameEnabled.load()&&!StereoSnapshot::Active()) {
        // The auto scope's render follows its physical optic. Native camera
        // reads and the game's mouse/player aim retain the original view.
        if(enabled.load()&&!testYaw.load()&&VRBridge::Ready())if(const auto readView=scopeReadView.load()) {
            CameraScope::View view{};
            if(readView(&view)&&view.bytes==sizeof(view)&&view.version==CameraScope::Version&&
               view.valid&&GetTickCount()-view.tick<=100) {
                float scopeBasis[12];std::memcpy(scopeBasis,view.basis,sizeof(view.basis));
                std::memcpy(scopeBasis+9,view.position,sizeof(view.position));
                if(GoodBasis(scopeBasis)) {
                    std::memcpy(matrix,view.basis,sizeof(view.basis));
                    std::memcpy(position,view.position,sizeof(view.position));
                    ++scopeRootApplied;
                    if(lens)++opticRootApplied;
                }else ++scopeRootInvalid;
            }else ++scopeRootNoView;
        }
        return;
    }
    ++rootCalls;
    if(!testYaw.load()&&!VRBridge::Ready()&&!StereoSnapshot::Active())return;
    if(!enabled.load()&&!StereoSnapshot::Active())return;
    HeadPose pose,zero;TraversalObserver::ReferenceHandoff referenceHandoff;
    AcquireSRWLockShared(&poseLock);pose=current.valid?current:renderHold;zero=neutral;referenceHandoff=traversalReferenceHandoff;ReleaseSRWLockShared(&poseLock);
    FrameSnapshot snapshot{};
    if(VRBridge::Ready()||StereoSnapshot::Active()) {snapshot=RenderSnapshot();if(snapshot.frozen){pose=snapshot.pose;zero=snapshot.zero;}}
    if(snapshot.frozen&&!testYaw.load()&&snapshot.view.Read(activeCamera.load(),reinterpret_cast<std::uintptr_t>(baseGeom),matrix,position)){
        ++reusedRenderViews;return;
    }
    pickupOutlineRootReady=false;
    struct TraversalCenter {float basis[12]{};std::uintptr_t player=0,scene=0;};
    static thread_local StereoPose::Latch<TraversalCenter> traversalCenter;
    const auto rootAddress=reinterpret_cast<std::uintptr_t>(baseGeom);
    const StereoPose::Frame stereoPass{stereoPosePair.load(),unsigned(snapshot.eye),
        snapshot.stereo&&!snapshot.debug&&!testYaw.load()&&SameFrameProbe::cycle.active()};
    if(stereoPass.enabled&&snapshot.eye==1&&sameFramePoseReady&&
       (firstPersonTraversalActive.load()||scriptedFrameView.load()==ScriptedCamera::View::NativeAction)){
        TraversalCenter center{};
        if(traversalCenter.Read(stereoPass,rootAddress,zero.tick,GetTickCount(),center)){
            PublishEyeRoot(snapshot,rootAddress,center.player,center.scene,zero.tick,false,center.basis);
            std::memcpy(matrix,center.basis,9*sizeof(float));
            std::memcpy(position,center.basis+9,3*sizeof(float));
            ++reusedRenderViews;
            return;
        }
    }
    float basis[12];std::memcpy(basis,matrix,9*sizeof(float));std::memcpy(basis+9,position,3*sizeof(float));
    float nativeHeading[9];std::memcpy(nativeHeading,basis,sizeof(nativeHeading));
    float nativeObserverEye[3];std::memcpy(nativeObserverEye,basis+9,sizeof(nativeObserverEye));
    float trackingOrigin[3]{},nativeEyeDrop=0;std::uint32_t originReferenceTick=0;
    const auto options=VRSettings::Snapshot();
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto readNative=[](std::uintptr_t at,auto& value){SIZE_T copied=0;return
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&copied)&&copied==sizeof(value);};
    std::uintptr_t data=0,player=0;unsigned char nativeForced=0;
    std::uintptr_t system=0,engine=0,scene=0;
    static std::uintptr_t actionScene=0;
    if(readNative(GameAddress::At(exe,0x420820),system)&&system&&readNative(system+GameLayout::SystemEngineOffset(),engine)&&engine)
        readNative(engine+0x90,scene);
    if(scene!=actionScene){nativeActionView.Reset();gameplayEyeAnchor={};traversalBody={};actionScene=scene;}
    if(readNative(GameAddress::At(exe,0x42083C),data)&&data&&readNative(data+0xA40,player)&&player)
        readNative(player+0xFF5,nativeForced);
    // A seated recenter changes the physical origin, not the avatar's eye
    // height. Carry the validated native anchor until the new pose arrives.
    if(nativeActionView.reference!=zero.tick)
        nativeActionView.Recenter(player,zero.tick);
    static ObservationView::Anchor observationView;
    const bool fixedObservation=NativeCloset::Observation(exe,data,player,readNative);
    unsigned observationCommand=0;
    if(fixedObservation)readNative(player+0x828,observationCommand);else observationView.Reset();
    const bool nativeHostage=NativeHostageAction::Owns(exe,player,readNative);
    std::uintptr_t hostageController=0;int hostageCameraMode=-1;
    if(player&&readNative(player+0xB50,hostageController)&&hostageController)readNative(hostageController+0xD0,hostageCameraMode);
    // The frame classifier and this early render hook share the same lease.
    // An action can start after BeginFrame, before ordinary FPS pose is ready.
    const auto rootScreen=GameUI::Read(exe,readNative);
    const bool hostageView=ResolveHostageView(exe,player,scene,nativeHostage,nativeForced,hostageCameraMode,rootScreen,readNative)&&options.firstPerson;
    hostageFrameView=hostageView;
    const auto requiem=GameUI::Decide(rootScreen);
    static TraversalObserver::RoofEye roofEye;
    static TraversalObserver::HatchExit hatchExit;
    const auto traversalNow=GetTickCount();
    std::uintptr_t ownedAction=0;
    const auto cameraAction=NativeTraversalMovement::ReadCameraAction(exe,player,readNative,&ownedAction);
    const bool liftView=options.firstPerson&&modFeatures.firstPersonTraversal&&!fixedObservation&&
        ScriptedCamera::Select(rootScreen,ScriptedCamera::View::NativeAction,true,false)==ScriptedCamera::View::NativeAction;
    const auto shaftAction=elevatorAction.Update(exe,player,scene,traversalNow,cameraAction,ownedAction,readNative);
    const auto liftRig=elevatorVictimPose.Update(exe,player,options.firstPerson&&modFeatures.firstPersonTraversal?scene:0,
        shaftAction,traversalNow,readNative);
    liftVictimArmPose.store(elevatorVictimPose.Sample(liftRig),std::memory_order_relaxed);
    const bool roofExit=roofEye.RecentlyApplied(player,scene,traversalNow);
    if(liftView&&shaftAction){
        ElevatorTransport::Carrier car{};
        const auto hatch=shaftAction.hatch;
        float hatchPoint[3]{};
        const bool haveHatch=ElevatorTransport::World(hatch,readNative,hatchPoint);
        if(!ReadLiftCabin(player,scene,traversalNow,readNative,car)&&haveHatch){
            car.object=hatch;std::memcpy(car.position,hatchPoint,sizeof(hatchPoint));
        }
        float actor[9]{},root[3]{},previous[12]{};
        const bool actorReady=ReadActorWorldRoot(player,readNative,actor,root,false);
        const bool recent=lastLiftView.Recent(player,scene,traversalNow,150)&&lastLiftView.Follow(car,unitsPerMeter,previous);
        const bool established=roofEye.Matches(player,scene,zero.tick,shaftAction.victim,hatch,hatch);
        const bool roof=haveHatch&&(actorReady||established)&&roofEye.Apply(player,scene,zero.tick,shaftAction.victim,hatch,hatchPoint,hatch,hatchPoint,
            actor,root,pose,unitsPerMeter,traversalNow,basis,recent?previous:nullptr);
        if(!roof){
            if(recent)std::memcpy(basis,previous,sizeof(previous));
            else {
                // An unresolved cabin must never publish the stock side shot
                // as a tracked eye. Keep the previous complete stereo image.
                AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
            }
        }
        if(actorReady)hatchExit.Remember(player,scene,traversalNow,root,basis+9,basis);
        finisherViewBlend.Reset();actionFocus.Reset();hiddenChestPlayer=0;
        traversalBody.Publish(player,scene,zero.tick,false,0,true);
        if(stereoPass.enabled&&snapshot.eye==0){
            TraversalCenter center{};
            std::memcpy(center.basis,basis,sizeof(center.basis));center.player=player;center.scene=scene;
            traversalCenter.Resolve(stereoPass,rootAddress,zero.tick,GetTickCount(),center);
        }
        PublishEyeRoot(snapshot,rootAddress,player,scene,zero.tick,false,basis,&car);
        std::memcpy(matrix,basis,9*sizeof(float));std::memcpy(position,basis+9,3*sizeof(float));
        return;
    }
    if(liftView&&roofExit&&cameraAction==NativeTraversalMovement::CameraAction::None&&hostageCameraMode==1&&!hostageView){
        ElevatorTransport::Carrier car{};
        if(ReadLiftCabin(player,scene,traversalNow,readNative,car)&&lastLiftView.Follow(car,unitsPerMeter,basis)){
            traversalBody.Publish(player,scene,zero.tick,false,0,true);
            PublishEyeRoot(snapshot,rootAddress,player,scene,zero.tick,false,basis,&car);
            std::memcpy(matrix,basis,9*sizeof(float));std::memcpy(position,basis+9,3*sizeof(float));
            return;
        }
    }
    if(!roofExit)roofEye.Reset();
    NativeTraversalMovement::Kind traversalKind=NativeTraversalMovement::Kind::None;
    unsigned pipePhase=0;
    const auto traversal=ResolveTraversalView(exe,data,player,scene,zero.tick,rootScreen,&traversalKind,&pipePhase,hostageView);
    const bool railView=liftView&&cameraAction==NativeTraversalMovement::CameraAction::RailDisposal;
    if(railView)traversalKind=NativeTraversalMovement::Kind::RailDisposal;
    const bool firstPersonTraversalView=railView||(traversal&&options.firstPerson&&
        TraversalView::FirstPerson(traversalKind,ledgeFirstPerson,pipePhase,modFeatures.firstPersonTraversal));
    const bool hatchView=firstPersonTraversalView&&traversalKind==NativeTraversalMovement::Kind::Hatch;
    const bool balconyJump=firstPersonTraversalView&&traversalKind==NativeTraversalMovement::Kind::Balcony;
    const bool constrainedTraversal=traversal&&!firstPersonTraversalView&&NativeTraversalMovement::Continuous(traversalKind);
    const auto personal=options.firstPerson&&modFeatures.nativeActionFirstPerson&&!fixedObservation?
        GameplayCamera::Personal(exe,player,readNative):GameplayCamera::PersonalAction::None;
    const bool personalView=personal!=GameplayCamera::PersonalAction::None&&
        ScriptedCamera::Select(rootScreen,ScriptedCamera::Inspect(exe,data,player,readNative,personal),true,false,false,true)==
            ScriptedCamera::View::FirstPerson;
    const auto scripted=TraversalView::Select(traversal,
        (personalView||hostageView)?ScriptedCamera::View::FirstPerson:scriptedFrameView.load());
    const bool scriptedScene=scripted==ScriptedCamera::View::Scene;
    const bool rifleCaseView=scripted==ScriptedCamera::View::FirstPerson&&modFeatures.firstPersonRifleCases&&ScriptedCamera::RifleCase(player,readNative);
    const bool dialogueView=scripted==ScriptedCamera::View::FirstPerson&&modFeatures.firstPersonDialogue&&playerDialogActive.load();
    if(!scriptedScene)scriptedSceneAnchor.Reset();
    if(scriptedScene)nativeActionView.Reset(); // A later action must not reuse an eye anchor from before the scene.
    // Resolve ownership before the ordinary FPS anchor gate. At the start of
    // a jump the native animation can suspend arm publication before the
    // worker's scripted-camera classification catches up.
    const bool observerEligible=options.firstPerson&&!fixedObservation&&!scriptedScene&&!hostageView;
    const bool pickingLock=!hatchView&&GameplayCamera::PickingLock(player,readNative);
    const auto finisher=observerEligible&&!hatchView&&modFeatures.finisherView?FinisherView::Action(exe,data,player,readNative):0;
    const bool actionView=options.firstPerson&&!fixedObservation&&
        (hostageView||finisher||traversal||railView||scripted==ScriptedCamera::View::FirstPerson||(modFeatures.nativeActionFirstPerson&&
        (GameplayCamera::NativeActionViewAllowed(exe,data,player,readNative)||
         GameplayCamera::NativeConsoleViewAllowed(exe,data,player,readNative))));
    const bool requiemView=options.firstPerson&&requiem.requiemView;
    static Requiem::View funeralView;
    if(!requiemView)funeralView.Reset();
    bool anchored=false;
    std::uint32_t anchorTick=0;
    if(!requiemView&&!scriptedScene&&!fixedObservation&&!hatchView){
        if(const auto read=readPlayerView.load()) {
            VROptions::PlayerView anchor{};
            if(read(&anchor)&&anchor.bytes==sizeof(anchor)&&anchor.version==VROptions::PlayerView::Version&&anchor.valid&&
               anchor.referenceTick==zero.tick&&GetTickCount()-anchor.tick<=100) {
                float clean[12];std::memcpy(clean,anchor.basis,36);std::memcpy(clean+9,anchor.position,12);
                if(GoodBasis(clean)){
                    anchored=true;anchorTick=anchor.tick;
                    // FullBody retains the native third-person renderer, not
                    // its orbit camera. Its VR view always needs the eyes
                    // anchor, including with head translation disabled.
                    if(options.firstPerson&&(hostageView||options.stabilizeCamera||modFeatures.fullBody)){std::memcpy(basis,clean,sizeof(clean));++stabilizedRootCalls;}
                    else {BodyHeading::Compensate(basis,anchor.bodyYaw);if(translation||options.firstPerson)std::memcpy(basis+9,anchor.position,12);}
                    std::memcpy(trackingOrigin,anchor.trackingOrigin,sizeof(trackingOrigin));nativeEyeDrop=anchor.eyeDrop;originReferenceTick=anchor.referenceTick;}
            }
        }
    }
    static TrackingReference::SessionReference sessionHeight;
    const bool heightReady=anchored&&!nativeForced&&!actionView&&!scriptedScene&&!fixedObservation&&
        headMounted.load()&&!nativeListSceneActive.load()&&GameUI::Decide(rootScreen).mode==GameUI::Mode::Gameplay;
    bool newHeight=false;
    AcquireSRWLockExclusive(&poseLock);
    if(neutral.tick==zero.tick)newHeight=sessionHeight.Tick(player,scene,heightReady,current,neutral);
    if(newHeight)pickupOutlineReference=neutral.tick;
    ReleaseSRWLockExclusive(&poseLock);
    if(newHeight){
        // Hands must acknowledge the same physical origin before publishing
        // a new camera frame. Do not mix old wrists with the new eye height.
        AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
    }
    if(!firstPersonTraversalView&&!personalView&&referenceHandoff.Hold(player,scene,zero.tick,GetTickCount(),anchored)){
        AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
    }
    // Freeze the calibrated body/room origin for the whole selection, not
    // only after its pose expires: input suspension can clear room offsets
    // while the last native hands pose is still reported as fresh.
    const bool heldListView=nativeListSceneActive.load();
    const bool diagnostic=testYaw.load()&&!snapshot.debug;
    const bool stabilizedBridge=options.stabilizeCamera&&readPlayerView.load()&&player;
    const bool stabilizedView=options.firstPerson&&(modFeatures.fullBody||stabilizedBridge);
    const bool ordinaryEye=stabilizedView&&snapshot.stereo&&!snapshot.debug&&!actionView&&!heldListView&&
        !scriptedScene&&!nativeForced&&!fixedObservation&&!pickingLock&&requiem.mode==GameUI::Mode::Gameplay&&
        (hostageCameraMode==2||(modFeatures.fullBody&&hostageCameraMode==1));
    const auto readGameplayEye=[&](std::uintptr_t& root,bool& crouched){
        std::uint32_t stance=0;
        if(!ordinaryEye||!player||!scene||!readNative(player+4,root)||!root||!readNative(player+0xB64,stance))return false;
        crouched=NativeSneakIdle::Crouching(stance);
        return true;
    };
    float railRoot[3]{},railActor[9]{};
    const bool railAnchor=railView&&!diagnostic&&ReadActorWorldRoot(player,readNative,railActor,railRoot,false);
    if(railAnchor&&(nativeActionView.player!=player||!nativeActionView.NearRoot(railRoot,unitsPerMeter))){
        // The saved eye may predate teleporting or attaching to the actor.
        // Seed over the actual railing before locking to the disposal heading.
        float eye[12]{};
        std::memcpy(eye+9,railRoot,sizeof(railRoot));
        eye[10]+=TrackingReference::EyeReferenceMeters*unitsPerMeter;
        if(TraversalObserver::MovementFrame(railActor,eye))
            nativeActionView.RememberRoot(player,zero.tick,eye,trackingOrigin,0,0,railActor,railRoot);
    }
    if(fixedObservation||actionView||heldListView||nativeForced)nativeActionView.liveTick=0;
    if(fixedObservation){
        anchored=observationView.Apply(player,scene,observationCommand,zero.tick,pose,basis);
        if(!anchored)return;
    }else if(scriptedScene){
        HeadPose sceneReference{};float fixed[12]{};
        if(!scriptedSceneAnchor.Apply(scene,activeCamera.load(),zero.tick,pose,basis,fixed,sceneReference)){
            AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
        }
        std::memcpy(basis,fixed,sizeof(fixed));zero=sceneReference;
        float carrierBasis[9]{},carrierPosition[3]{};
        if(ReadActorWorldRoot(player,readNative,carrierBasis,carrierPosition))
            scriptedSceneAnchor.FollowCarrier(carrierPosition[1],unitsPerMeter,basis);
        std::memset(trackingOrigin,0,sizeof(trackingOrigin));
        originReferenceTick=zero.tick;nativeEyeDrop=0;
    }else if(requiemView) {
        nativeActionView.Reset();
        if(!funeralView.Apply(requiem.requiemWake?Requiem::Phase::Lying:Requiem::Phase::Rising,
            player,zero.tick,GetTickCount(),pose.p,zero.p,readNative,basis,trackingOrigin,unitsPerMeter)) {
            AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
        }
        anchored=true;originReferenceTick=zero.tick;nativeEyeDrop=0;
    }else if((hostageView&&anchored&&!heldListView)||
             NativeReloadAction::SharedView(anchored,heldListView,nativeForced!=0,hostageCameraMode,player,readNative)) {
        // The free tracked arm keeps publishing a real player eye anchor.
        // Do not replace it with the pre-grab cached eye after paired movement
        // has repositioned the hero. Inventory still retains its frozen view.
        nativeActionView.Remember(player,zero.tick,readNative,basis,trackingOrigin,nativeEyeDrop);
        ++nativeActionViewFrames;
    }else if(actionView||heldListView) {
        const bool followHeading=!hostageView&&!firstPersonTraversalView&&!personalView;
        bool usable=nativeActionView.Apply(player,zero.tick,readNative,unitsPerMeter,basis,trackingOrigin,nativeEyeDrop,followHeading);
        if(!usable&&heldListView&&anchored&&originReferenceTick==zero.tick) {
            usable=nativeActionView.Remember(player,zero.tick,readNative,basis,trackingOrigin,nativeEyeDrop)&&
                nativeActionView.Apply(player,zero.tick,readNative,unitsPerMeter,basis,trackingOrigin,nativeEyeDrop,followHeading);
        }
        if(!usable) {
            // Entry/recenter without a normal view seeds one floor anchor.
            // Native list pauses can suspend hands pose publication too;
            // neither list nor action frames follow an animated orbit/head.
            float clean[12];
            float actor[9]{},point[3]{};
            const bool actorFrame=(rifleCaseView||dialogueView)&&ReadActorWorldRoot(player,readNative,actor,point,false)&&
                TraversalObserver::MovementFrame(actor,clean);
            if(NativeActionCameraAnchor(player,readNative,actorFrame?clean:basis,unitsPerMeter,clean,clean+9,!firstPersonTraversalView)) {
                clean[10]-=nativeEyeDrop;
                usable=nativeActionView.Remember(player,zero.tick,readNative,clean,trackingOrigin,nativeEyeDrop,0,!firstPersonTraversalView)&&
                    nativeActionView.Apply(player,zero.tick,readNative,unitsPerMeter,basis,trackingOrigin,nativeEyeDrop,followHeading);
            }
        }
        // An unavailable held-view anchor must not publish the native orbit camera
        // as a tracked player frame. Strict capture keeps the last complete view.
        if(!usable){
            if(actionView)++nativeActionAnchorFailures;
            else ++stabilizedAnchorFailures;
            AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);
            return;
        }
        if(actionView)++nativeActionViewFrames;
        else ++nativeListAnchorFrames;
        originReferenceTick=zero.tick;
    }else if(anchored&&!nativeForced&&player&&originReferenceTick==zero.tick&&!scriptedScene) {
        if(nativeActionView.Remember(player,zero.tick,readNative,basis,trackingOrigin,nativeEyeDrop,anchorTick)){
            std::uintptr_t root=0;bool crouched=false;
            if(readGameplayEye(root,crouched))gameplayEyeAnchor.Remember(nativeActionView,scene,root,crouched,unitsPerMeter);
        }
    }else if(!player||nativeActionView.player!=player) {
        nativeActionView.Reset();
    }
    if(stabilizedView&&!anchored&&!actionView&&!heldListView&&!scriptedScene){
        const bool shortGap=!nativeForced&&nativeActionView.BridgeGap(player,zero.tick,GetTickCount(),readNative,
            unitsPerMeter,basis,trackingOrigin,nativeEyeDrop);
        std::uintptr_t root=0;bool crouched=false;
        const bool actorEye=!shortGap&&readGameplayEye(root,crouched)&&
            gameplayEyeAnchor.Follow(player,scene,zero.tick,root,crouched,readNative,basis,trackingOrigin,nativeEyeDrop);
        if(shortGap||actorEye){
            originReferenceTick=zero.tick;
            ++stabilizedAnchorGapFrames;
            if(actorEye)++gameplayEyeFallbackFrames;
        }else{
            // A stale anchor cannot authorize the native orbit as a tracked view.
            if(modFeatures.fullBody)++fullBodyAnchorFailures;
            else ++stabilizedAnchorFailures;
            AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);
            return;
        }
    }
    if(!GoodBasis(basis)){++invalidBasisCalls;return;}
    float r[3][3]={{1,0,0},{0,1,0},{0,0,1}};
    if(diagnostic) {
        float a=10.0f*3.14159265359f/180.0f;
        r[0][0]=r[2][2]=std::cos(a); r[0][2]=std::sin(a);r[2][0]=-std::sin(a);
    } else {
        if(!pose.valid || !zero.valid || GetTickCount()-pose.tick>250){++noPoseCalls;return;}
        RelativeRotation(zero,pose,r);
    }
    static TraversalObserver::EntryLook traversalLook;
    static TraversalObserver::FirstPersonEye ledgeEye;
    static TraversalObserver::AnimatedEyeFollow hatchEye;
    static TraversalObserver::CheckedActionEye checkedEye;
    static TraversalObserver::HatchExit hatchClimbExit;
    static std::uintptr_t hatchClimbCarrier=0;
    if(!hatchView)hatchEye.Reset();
    static TraversalObserver::Orbit traversalOrbit;
    static bool wasConstrainedTraversal=false;
    // Only continuous, owned pipe/ledge/wall-hug movements get this observer
    // policy. Short authored actions keep their own eye anchors.
    if(constrainedTraversal&&!wasConstrainedTraversal)actionFocus.Reset();
    wasConstrainedTraversal=constrainedTraversal;
    bool constrainedEye=false;
    float observerTarget[3]{},observerClearance[3]{},observerSide[3]{},observerNativeFrame[9]{};
    std::memcpy(observerNativeFrame,nativeHeading,sizeof(observerNativeFrame));
    const bool mountEye=firstPersonTraversalView&&(traversalKind==NativeTraversalMovement::Kind::ClimbOnto||
        traversalKind==NativeTraversalMovement::Kind::Obstacle||traversalKind==NativeTraversalMovement::Kind::PullUp||
        (traversalKind==NativeTraversalMovement::Kind::Fence&&NativeTraversalMovement::FenceTransition(pipePhase))||
        (traversalKind==NativeTraversalMovement::Kind::Pipe&&pipePhase>=1&&pipePhase<=2));
    const auto personalPose=NativeTraversalMovement::PersonalPose(personal);
    const auto eyePose=rifleCaseView?NativeTraversalMovement::Kind::RifleCase:
        personalView?personalPose:mountEye?traversalKind:NativeTraversalMovement::Kind::None;
    checkedEye.Begin(player,scene,zero.tick,eyePose);
    float eyeBeforeAnimation[3];std::memcpy(eyeBeforeAnimation,basis+9,sizeof(eyeBeforeAnimation));
    const auto animatedEye=[&](NativeTraversalMovement::Kind kind,float (&offset)[3],float (&facing)[3]){
        using ReadTraversalPose=BOOL(__cdecl*)(std::uintptr_t,unsigned,float*,float*);
        static ReadTraversalPose readPose=nullptr;
        if(!readPose)if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))
            readPose=reinterpret_cast<ReadTraversalPose>(GetProcAddress(hands,"BloodMoneyHands_ReadTraversalPose"));
        return readPose&&readPose(player,static_cast<unsigned>(kind),offset,facing);
    };
    if(pickingLock){finisherViewBlend.Reset();actionFocus.Reset();}
    if((personalView||rifleCaseView)&&!diagnostic){
        float root[9]{},point[3]{},eyeOffset[3]{},facing[3]{};
        const bool animated=animatedEye(eyePose,eyeOffset,facing);
        if(ReadActorWorldRoot(player,readNative,root,point,false))
            checkedEye.follow.Apply(player,point,point,animated?eyeOffset:nullptr,unitsPerMeter,traversalNow,basis,eyeBeforeAnimation);
        finisherViewBlend.Reset();actionFocus.Reset();
    }else if(railView&&!diagnostic){
        // Use the same tracked root anchor as container disposal. The rail
        // animation takes the shoulders and head with the thrown body.
        finisherViewBlend.Reset();actionFocus.Reset();
    }else if(firstPersonTraversalView&&!diagnostic){
        float actor[9]{},point[3]{},eyeOffset[3]{},facing[3]{};
        const bool animated=!hatchView&&animatedEye(traversalKind,eyeOffset,facing);
        const bool authoredTurn=animated&&traversalKind!=NativeTraversalMovement::Kind::Hatch&&!NativeTraversalMovement::Lateral(traversalKind)&&
            (!NativeTraversalMovement::Continuous(traversalKind)||NativeTraversalMovement::PipeTransition(pipePhase));
        const bool actorReady=ReadActorWorldRoot(player,readNative,actor,point,false);
        if(balconyJump){
            // The root carries translation through the jump. Keep the entry
            // heading and the unfiltered HMD rotation while the suit animates.
            float authored[12];std::memcpy(authored,basis,sizeof(authored));
            if(actorReady&&animated&&TraversalObserver::AnimatedEye(point,eyeOffset,unitsPerMeter,authored)){
                ObserverWorld world{exe,scene,player,unitsPerMeter};
                if(TraversalObserver::ClearBalconyEye(authored+9,unitsPerMeter,basis,
                    [&](const float* a,const float* b){return ProbeObserver(a,b,&world);}))++observerWallStops;
            }
        }else{
            if(!actorReady||
               !ledgeEye.Apply(player,scene,zero.tick,traversalKind,pose,actor,basis,r,GetTickCount(),authoredTurn?facing:nullptr)||
               !TraversalObserver::MovementFrame(actor,observerNativeFrame)){
                AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
            }
            if(NativeTraversalMovement::ActionPose(traversalKind)){
                if(traversalKind==NativeTraversalMovement::Kind::Hatch){
                    ElevatorTransport::Carrier car{};
                    const bool attached=ReadLiftCabin(player,scene,traversalNow,readNative,car);
                    const float* support=attached?car.position:point;
                    float previous[12]{};
                    const bool recent=attached&&lastLiftView.Recent(player,scene,traversalNow,150)&&
                        lastLiftView.Follow(car,unitsPerMeter,previous);
                    // Use the climb root and the moving cabin. The skull's
                    // repeated dips and the landing turn are animation only.
                    if(hatchEye.Apply(attached?car.object:player,support,point,nullptr,
                                      unitsPerMeter,traversalNow,basis,recent?previous+9:basis+9)){
                        hatchClimbCarrier=attached?car.object:0;
                        hatchClimbExit.Remember(player,scene,traversalNow,support,basis+9,nullptr,340);
                    }
                }else TraversalObserver::ActionEye(point,animated?eyeOffset:nullptr,unitsPerMeter,basis);
                nativeActionView.RememberRoot(player,zero.tick,basis,trackingOrigin,nativeEyeDrop,traversalNow,actor,point);
            }else if(animated)TraversalObserver::AnimatedEye(point,eyeOffset,unitsPerMeter,basis);
            if(traversalKind==NativeTraversalMovement::Kind::Pipe){
                static const auto guideSlot=NativeTraversalMovement::GuideSlot(exe,readNative);
                const auto pipe=NativeTraversalMovement::ReadPipeGuide(exe,guideSlot,readNative);
                if(TraversalObserver::ClearPipeEye(pipe,pipePhase,unitsPerMeter,basis+9))++observerWallStops;
            }
        }
        finisherViewBlend.Reset();actionFocus.Reset();
    }else if(!hostageView&&!requiemView&&!scriptedScene&&!fixedObservation&&!diagnostic&&options.firstPerson&&!roofExit){
        // Retain the established .152 framing. Collision query failures and
        // cached clearance from another preset must not pull this view into
        // the actor or alter previously working dressing/lockpicking shots.
        const auto owned=finisher?finisher:traversal;
        observerSelection.Update(frameGeneration.load(),observerPreset[0].load(),observerPreset[1].load());
        if(!finisherViewBlend.amount){actionFocus.Reset();observerFinisher=finisher!=0;}
        const float blend=finisherViewBlend.Update(player,scene,zero.tick,owned,frameGeneration.load(),GetTickCount());
        if(blend>0){
            bool applied=false;
            if(observerFinisher){
                const auto offset=ActionViewControls::Preset(false,observerSelection.selected[0],
                    {modFeatures.finisherBackMeters,modFeatures.finisherRightMeters,modFeatures.finisherUpMeters});
                // Restore .131/.132: keep the tracked heading, move only the eye.
                applied=FinisherView::Offset(basis+9,basis,unitsPerMeter,blend,
                    offset.back,offset.right,offset.up);
            }else{
                const auto offset=ActionViewControls::Preset(true,observerSelection.selected[1],
                    {modFeatures.traversalBackMeters,modFeatures.traversalRightMeters,modFeatures.traversalUpMeters});
                float root[9]{},point[3]{};
                applied=ReadActorWorldRoot(player,readNative,root,point,false)&&
                    actionFocus.Apply(player,zero.tick,point,unitsPerMeter,blend,
                        offset.back,offset.right,offset.up,basis,constrainedTraversal?nativeHeading:nullptr);
                if(applied&&constrainedTraversal){
                    constrainedEye=true;
                    for(unsigned a=0;a<3;++a){
                        observerTarget[a]=point[a]+unitsPerMeter*(.3f*actionFocus.forward[a]+(a==1?1.05f:0));
                        // The actor's body is the sight target. Collision paths
                        // begin at the native camera, not at this point: a pipe
                        // animation may place the actor's root inside a wall.
                        observerClearance[a]=point[a]+(a==1?1.25f*unitsPerMeter:0);
                        observerSide[a]=actionFocus.side[a];
                    }
                    if(NativeTraversalMovement::Lateral(traversalKind)){
                        TraversalObserver::MovementFrame(root,observerNativeFrame);
                    }
                }
            }
            if(!applied){finisherViewBlend.Reset();actionFocus.Reset();}
        }
    }else {finisherViewBlend.Reset();actionFocus.Reset();}
    if(!firstPersonTraversalView||balconyJump||railView)ledgeEye.Reset();
    traversalLook.Apply(player,scene,zero.tick,constrainedEye,pose,finisherViewBlend.amount,r);
    if(!constrainedEye){traversalOrbit.Reset();observerAutoAngle=-1;}
    const bool publishObserverInput=firstPersonTraversalView||(traversal&&!observerFinisher&&finisherViewBlend.amount>0&&
        (constrainedEye||hostageCameraMode==4||hostageCameraMode==5));
    float observerControlFrame[9];std::memcpy(observerControlFrame,basis,sizeof(observerControlFrame));
    if(translation&&!fixedObservation&&!diagnostic&&(!firstPersonTraversalView||railView)&&!constrainedEye) {
        float displacement[3]{};
        float origin[3];for(unsigned a=0;a<3;++a)origin[a]=zero.p[a]+(originReferenceTick==zero.tick?trackingOrigin[a]:0);
        if(HorizontalHeadDisplacement(basis,&zero.r[0][0],origin,pose.p,unitsPerMeter,displacement))
            for(int i=0;i<3;++i)basis[9+i]+=displacement[i];
    }
    if(!fixedObservation)ApplyHeadRotation(basis,r); ++changedCalls;
    if((personalView||mountEye||rifleCaseView)&&!diagnostic){
        ObserverWorld world{exe,scene,player,unitsPerMeter};
        if(checkedEye.Clip(eyeBeforeAnimation,unitsPerMeter,traversalNow,basis,
            [&](const float* a,const float* b){return ProbeObserver(a,b,&world);}))++observerWallStops;
    }
    if(railAnchor)hatchExit.Remember(player,scene,traversalNow,railRoot,basis+9,basis);
    if(constrainedEye){
        // Check the path from the actual native camera, visibility of the
        // actor, and free eye volume. Keep the chosen angle until blocked.
        // Observer scenes retain angular head look without positional orbit.
        float candidates[9][3]{},side=0;
        float beforeEye[3];std::memcpy(beforeEye,basis+9,sizeof(beforeEye));
        for(unsigned a=0;a<3;++a)side+=(basis[9+a]-observerTarget[a])*observerSide[a];
        for(unsigned a=0;a<3;++a){candidates[0][a]=basis[9+a];candidates[1][a]=basis[9+a]-2*side*observerSide[a];}
        // Right/left, overhead and raised diagonals, then front/back. Every
        // alternative looks at the same actor and has its own volume test.
        constexpr float offsets[7][3]{{0,1.8f,.45f},{0,-1.8f,.45f},{-.65f,0,1.9f},
            {-.5f,1.35f,1.4f},{-.5f,-1.35f,1.4f},{1.8f,0,.5f},{-2,0,.65f}};
        for(unsigned n=0;n<7;++n)for(unsigned a=0;a<3;++a)
            candidates[n+2][a]=observerClearance[a]+unitsPerMeter*(offsets[n][0]*actionFocus.forward[a]+
                offsets[n][1]*observerSide[a]+(a==1?offsets[n][2]:0));
        ObserverWorld world{exe,scene,player,unitsPerMeter};
        if(!traversalOrbit.Apply(player,scene,zero.tick,observerSelection.selected[1],static_cast<unsigned>(traversalKind),
            frameGeneration.load(),GetTickCount(),observerTarget,nativeObserverEye,candidates,9,unitsPerMeter,
            ProbeObserver,&world,basis+9)||
           !TraversalObserver::Retarget(observerTarget,beforeEye,basis+9,basis)||
           !TraversalObserver::Retarget(observerTarget,beforeEye,basis+9,observerControlFrame)){
            // A pipe's clearance origin can remain inside a wall throughout
            // this pose. Keeping the last VR frame would freeze the headset.
            // Retain the native camera already rendering this scene instead;
            // only its orientation receives the same entry-relative HMD look.
            if(!TraversalObserver::NativeView(nativeHeading,nativeObserverEye,r,basis,observerControlFrame)){
                AcquireSRWLockExclusive(&frameLock);frame.anchorFailed=true;ReleaseSRWLockExclusive(&frameLock);return;
            }
            ++observerNativeFallbacks;observerAutoAngle=-1;
        }else{
            observerAutoAngle=traversalOrbit.selected;
            if(traversalOrbit.selected>0)++observerWallStops;
        }
    }
    bool hatchHandoff=false;
    if(hostageCameraMode==2&&!firstPersonTraversalView&&!hostageView&&!finisher&&!pickingLock&&!heldListView&&
       !scriptedScene&&!requiemView&&!fixedObservation&&!diagnostic&&options.firstPerson){
        if(hatchClimbExit.Available(player,scene,traversalNow)){
            ElevatorTransport::Carrier car{};
            float actor[9]{},point[3]{};
            if(hatchClimbCarrier){
                if(ReadLiftCabin(player,scene,traversalNow,readNative,car)&&car.object==hatchClimbCarrier)
                    hatchHandoff=hatchClimbExit.Apply(car.position,unitsPerMeter,traversalNow,basis+9);
            }else if(ReadActorWorldRoot(player,readNative,actor,point,false))
                hatchHandoff=hatchClimbExit.Apply(point,unitsPerMeter,traversalNow,basis+9);
        }else if(hatchExit.Available(player,scene,traversalNow)){
            float actor[9]{},point[3]{};
            hatchHandoff=ReadActorWorldRoot(player,readNative,actor,point,false)&&
                hatchExit.Apply(point,unitsPerMeter,traversalNow,basis+9,basis);
        }
    }
    traversalBody.Publish(player,scene,zero.tick,!observerFinisher&&!firstPersonTraversalView,finisherViewBlend.amount,
        firstPersonTraversalView||hatchHandoff||personalView||rifleCaseView||dialogueView,
        personalView||rifleCaseView||(firstPersonTraversalView&&TraversalView::LeftClimbingAttachment(player,traversalKind,readNative)),balconyJump);
    if(publishObserverInput&&NativeTraversalMovement::Lateral(traversalKind)){
        float yaw=0;
        if(ObserverMovementYaw(observerNativeFrame,observerControlFrame,yaw)){
            AcquireSRWLockExclusive(&frameLock);
            observerInput={player,scene,zero.tick,GetTickCount(),traversalKind,yaw,
                {nativeHeading[0],nativeHeading[2]},{observerControlFrame[0],observerControlFrame[2]}};
            ReleaseSRWLockExclusive(&frameLock);
        }
    }
    if(scriptedScene)++scriptedSceneViewFrames;
    if(snapshot.stereo&&!diagnostic) {
        struct CentralView {float basis[12];};
        static thread_local StereoPose::Latch<CentralView> center;
        CentralView shared{};std::memcpy(shared.basis,basis,sizeof(shared.basis));
        // A sequential pair can include two native movement updates.
        // Only freeze the world camera between draws of the same simulation.
        center.Resolve({stereoPosePair.load(),unsigned(snapshot.eye),
                        SameFrameProbe::cycle.active()&&!scopeFrameEnabled.load()&&!fixedObservation},
                       reinterpret_cast<std::uintptr_t>(baseGeom),zero.tick,GetTickCount(),shared);
        std::memcpy(basis,shared.basis,sizeof(shared.basis));
        if(firstPersonTraversalView&&stereoPass.enabled&&snapshot.eye==0){
            TraversalCenter sample{};
            std::memcpy(sample.basis,basis,sizeof(sample.basis));sample.player=player;sample.scene=scene;
            traversalCenter.Resolve(stereoPass,rootAddress,zero.tick,GetTickCount(),sample);
        }
    }
    if(!diagnostic){
        ElevatorTransport::Carrier continuing{};
        const bool useCarrier=roofExit&&hatchHandoff&&ReadLiftCabin(player,scene,traversalNow,readNative,continuing);
        PublishEyeRoot(snapshot,rootAddress,player,scene,zero.tick,fixedObservation,basis,useCarrier?&continuing:nullptr);
        if(snapshot.stereo&&hostageView&&!scriptedScene&&!fixedObservation&&!requiemView){
            ++hostageEyeFrames;
            if(nativeActionView.player==player&&nativeActionView.reference==zero.tick){
                const auto& root=nativeActionView.rootPosition;
                const float horizontal=std::hypot(basis[9]-root[0],basis[11]-root[2])/unitsPerMeter;
                hostageEyeMaxHorizontalMeters=std::max(hostageEyeMaxHorizontalMeters.load(),horizontal);
                hostageEyeHeightMeters=(basis[10]-root[1])/unitsPerMeter;
            }
        }
    }
    bool torsoOccluded=false;
    if((heightReady&&options.firstPerson&&!modFeatures.fullBody)||hostageView){
        float actor[9]{},ground[3]{};
        const bool haveActor=ReadActorWorldRoot(player,readNative,actor,ground);
        // Actor geometry faces local -Z. Native camera heading follows the
        // controls and can lead the suit while the wearer turns their head.
        const float bodyForward[]{-actor[0],-actor[1],-actor[2]};
        torsoOccluded=FirstPersonTorso::TorsoOccludesView(basis,haveActor?bodyForward:nativeHeading,
            hostageView,hiddenChestPlayer.load()==player);
    }
    if(!hostageView||!snapshot.stereo||snapshot.eye==0)hiddenChestPlayer=torsoOccluded?player:0;
    std::memcpy(matrix,basis,9*sizeof(float));std::memcpy(position,basis+9,3*sizeof(float));
}
void RefreshActiveCamera() {
    uintptr_t data=0,camera=0,baseGeom=0;SIZE_T got=0;
    uintptr_t exe=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // Addresses and pointer chain verified from original gameplay-camera constructor.
    if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(GameAddress::At(exe,0x42083C)),&data,sizeof(data),&got)&&data &&
       ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(data+0x6978),&camera,sizeof(camera),&got)&&camera &&
       ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(camera+4),&baseGeom,sizeof(baseGeom),&got)) {
        activeCamera=camera;activeBaseGeom=baseGeom;
    } else {activeCamera=0;activeBaseGeom=0;}
    uintptr_t hitman=0,control=0;
    std::uint32_t mode=0;
    auto read=[&](uintptr_t address,void* out,SIZE_T size) {
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),out,size,&got)&&got==size;
    };
    opticCamera=OpticRender::Resolve(exe,[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    // IsInScopeMode also includes player+B70, a native reload-resume marker.
    // It stays set while mode2 is rendering: treating it as an optical view
    // bypasses the normal headset projection and leaves reload magnified.
    if(data&&read(data+0xA40,&hitman,sizeof(hitman))&&hitman&&
       read(hitman+0xB50,&control,sizeof(control))&&control) {
        read(control+0xD0,&mode,sizeof(mode));
    }
    scopeActive=control&&OpticRender::MagnifiedView(mode);
    observationFrameEnabled=NativeCloset::Observation(exe,data,hitman,[](std::uintptr_t at,auto& value){SIZE_T got=0;
        return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&got)&&got==sizeof(value);});
    nativeCameraMode=static_cast<int>(mode);
    std::uintptr_t actionManager=0,action=0;std::uint32_t actionType=0;
    if(hitman&&read(hitman+0x17C,&actionManager,sizeof(actionManager))&&actionManager&&
       read(actionManager+4,&action,sizeof(action))&&action)read(action+4,&actionType,sizeof(actionType));
    nativeActionType=actionType;
    nativeUICamera=NativeUICamera::Resolve(exe,data,[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    nativeInventoryCamera=NativeInventoryCamera::Resolve(exe,nativeInventoryNavigator.load(),[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    const auto uiSnapshot=GameUI::Read(exe,[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    inventoryViewActive=uiSnapshot.inventoryWindow;
    playerDialogActive=ScriptedCamera::PlayerDialog(exe,data,hitman,[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    nativeCutsequenceDepth=ScriptedCamera::CutsequenceDepth(exe,[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    const auto screen=GameUI::Decide(uiSnapshot);
    const auto readValue=[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));};
    const auto personal=modFeatures.nativeActionFirstPerson&&VRSettings::Snapshot().firstPerson?
        GameplayCamera::Personal(exe,hitman,readValue):GameplayCamera::PersonalAction::None;
    const bool personalView=personal!=GameplayCamera::PersonalAction::None;
    const auto nativeScripted=ScriptedCamera::Inspect(exe,data,hitman,readValue,personal);
    const auto external=ScriptedCamera::ExternalScene(exe,data,hitman,[&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    // Authored gameplay actions retain the first-person policy. External
    // cutsequence/dialogue cameras own only the real-time scene view.
    const bool observerEligible=VRSettings::Snapshot().firstPerson&&uiSnapshot.playerKnown&&hitman&&
        uiSnapshot.pauseKnown&&!uiSnapshot.paused&&uiSnapshot.guiKnown&&!uiSnapshot.windows&&
        uiSnapshot.ragdollKnown&&!uiSnapshot.ragdoll&&!uiSnapshot.movie&&uiSnapshot.requiem==Requiem::Phase::None;
    std::uintptr_t system=0,engine=0,scene=0;std::uint32_t reference=0;
    if(readValue(GameAddress::At(exe,0x420820),system)&&system&&readValue(system+GameLayout::SystemEngineOffset(),engine)&&engine)
        readValue(engine+0x90,scene);
    AcquireSRWLockShared(&poseLock);reference=neutral.tick;ReleaseSRWLockShared(&poseLock);
    unsigned char forced=0;
    if(hitman)readValue(hitman+0xFF5,forced);
    const bool hostageView=ResolveHostageView(exe,hitman,scene,NativeHostageAction::Owns(exe,hitman,readValue),
        forced,mode,uiSnapshot,readValue)&&VRSettings::Snapshot().firstPerson;
    hostageFrameView=hostageView;
    const bool finisher=observerEligible&&!hostageView&&modFeatures.finisherView&&FinisherView::Action(exe,data,hitman,readValue);
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    unsigned pipePhase=0;
    const auto traversal=ResolveTraversalView(exe,data,hitman,scene,reference,uiSnapshot,&movement,&pipePhase,hostageView);
    firstPersonTraversalActive=traversal&&VRSettings::Snapshot().firstPerson&&
        TraversalView::FirstPerson(movement,ledgeFirstPerson,pipePhase,modFeatures.firstPersonTraversal);
    thirdPersonActionKind=finisher?1u:traversal?2u:0u;
    actionViewTick=GetTickCount();
    const bool dialogScreen=ScriptedCamera::DialogOnScreen(uiSnapshot,nativeScripted,int(mode),modFeatures.dialogScenesOnScreen,finisher||traversal);
    std::uintptr_t ownedAction=0;
    const auto cameraAction=NativeTraversalMovement::ReadCameraAction(exe,hitman,readValue,&ownedAction);
    hatchRenderPlayer=firstPersonTraversalActive.load()&&movement==NativeTraversalMovement::Kind::Hatch&&
        cameraAction==NativeTraversalMovement::CameraAction::Hatch?hitman:0;
    const auto now=GetTickCount();
    const auto shaftAction=elevatorAction.Update(exe,hitman,scene,now,cameraAction,ownedAction,readValue);
    const bool nativeLift=modFeatures.firstPersonTraversal&&VRSettings::Snapshot().firstPerson&&shaftAction&&
        ScriptedCamera::Select(uiSnapshot,ScriptedCamera::View::NativeAction,true,false)==ScriptedCamera::View::NativeAction;
    const auto liftRig=elevatorVictimPose.Update(exe,hitman,modFeatures.firstPersonTraversal&&VRSettings::Snapshot().firstPerson?scene:0,
        shaftAction,now,readValue);
    liftVictimArmPose.store(elevatorVictimPose.Sample(liftRig),std::memory_order_relaxed);
    const bool nativeRail=modFeatures.firstPersonTraversal&&VRSettings::Snapshot().firstPerson&&
        cameraAction==NativeTraversalMovement::CameraAction::RailDisposal&&
        ScriptedCamera::Select(uiSnapshot,ScriptedCamera::View::NativeAction,true,false)==ScriptedCamera::View::NativeAction;
    const bool keepNativeAction=nativeLift||nativeRail;
    const bool localDialogue=modFeatures.firstPersonDialogue&&!dialogScreen&&playerDialogActive.load()&&
        (mode==8||external.camera)&&nativeScripted!=ScriptedCamera::View::FirstPerson;
    const bool localRifleCase=modFeatures.firstPersonRifleCases&&ScriptedCamera::RifleCase(hitman,readValue);
    const bool localFirstPerson=observerEligible&&!hostageView&&!keepNativeAction&&!traversal&&!finisher&&
        (localDialogue||localRifleCase)&&ScriptedCamera::Select(uiSnapshot,ScriptedCamera::View::FirstPerson,true,false,false,true)==
            ScriptedCamera::View::FirstPerson;
    // These actions update native animation attachments during the render
    // pass. The same-update second draw can re-enter the rig at action exit.
    // Retain sequential eyes briefly while the ordinary skeleton takes over.
    if(keepNativeAction||(localRifleCase&&localFirstPerson)||NativeTraversalMovement::ActionPose(movement))lastSinglePassAction=GetTickCount();
    dialogScreenActive=dialogScreen&&!keepNativeAction;
    const bool externalScene=external.camera&&nativeScripted!=ScriptedCamera::View::FirstPerson&&!finisher&&!traversal&&!dialogScreen&&!keepNativeAction;
    const auto scripted=keepNativeAction?ScriptedCamera::View::NativeAction:(hostageView||localFirstPerson)?ScriptedCamera::View::FirstPerson:dialogScreen?ScriptedCamera::View::None:
        finisher?ScriptedCamera::View::FirstPerson:TraversalView::Select(traversal,
        ScriptedCamera::Select(uiSnapshot,externalScene?ScriptedCamera::View::Scene:nativeScripted,
        (modFeatures.firstPersonTraversal||personalView)&&VRSettings::Snapshot().firstPerson,
        modFeatures.scriptedScenesInVr,externalScene,personalView));
    scriptedFrameView=scripted;
    scriptedWorldCamera=((scripted==ScriptedCamera::View::Scene&&externalScene)||(localFirstPerson&&localDialogue))?external.camera:0;
    if(scriptedWorldCamera.load()){activeCamera=external.camera;activeBaseGeom=external.root;}
    if(modFeatures.firstPersonTraversal||modFeatures.scriptedScenesInVr){
        static int previousMode=-1;static auto previousView=ScriptedCamera::View::None;
        static std::uint32_t previousType=0;
        if(previousMode!=static_cast<int>(mode)||previousView!=scripted||previousType!=actionType){
            char diagnostic[192]{};std::snprintf(diagnostic,sizeof(diagnostic),
                "ScriptedView: cameraMode=%u actionType=%08lx screen=%s view=%s",
                unsigned(mode),static_cast<unsigned long>(actionType),GameUI::Name(screen.mode),ScriptedCamera::Name(scripted));
            Log(diagnostic);previousMode=static_cast<int>(mode);previousView=scripted;previousType=actionType;
        }
    }
    // Native lists may have no XML window. Retain their native HUD while
    // publishing ordinary tracked eyes, rather than replacing the world by a quad.
    using ReadNativeList=BOOL (__cdecl*)();
    static ReadNativeList nativeList=nullptr,contextList=nullptr;
    static bool listsResolved=false;
    if(!listsResolved)if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll")){
        nativeList=reinterpret_cast<ReadNativeList>(GetProcAddress(hands,"BloodMoneyHands_NativeListActive"));
        contextList=reinterpret_cast<ReadNativeList>(GetProcAddress(hands,"BloodMoneyHands_ContextListActive"));
        listsResolved=true;
    }
    const bool listActive=nativeList&&nativeList();nativeListActive=listActive;
    contextListActive=!uiSnapshot.mapVisible&&listActive&&contextList&&contextList();
    const bool listScene=modFeatures.nativeListsInVr&&GameUI::NativeListScene(uiSnapshot,listActive);
    nativeListSceneActive=listScene;
    const bool actionView=modFeatures.nativeActionFirstPerson&&VRSettings::Snapshot().firstPerson&&
        !dialogScreen&&screen.mode==GameUI::Mode::Scripted&&GameplayCamera::NativeActionViewAllowed(exe,data,hitman,
            [&](uintptr_t address,auto& value){return read(address,&value,sizeof(value));});
    const bool scriptedWorld=scripted!=ScriptedCamera::View::None;
    menuWindows=screen.windows;screenMode=screen.mode;uiActive=(!keepNativeAction&&dialogScreen)||(!listScene&&((screen.flat&&!actionView&&!scriptedWorld)||listActive));
}
std::string JsonAudio(const std::string& value) {
    std::string result;for(const auto c:value){if(c=='"'||c=='\\')result+='\\';
        if(static_cast<unsigned char>(c)<32)result+=' ';else result+=c;}return result;
}
void Status(const char* vrStatus,int initError,bool installed=true,const char* phase="running") {
    std::wstring path,temporary;FILE* f=RuntimePaths::OpenStatus(folder,L"camera-status.json",path,temporary);if(!f)return;
    DWORD activePid=0;GetWindowThreadProcessId(GetForegroundWindow(),&activePid);
    unsigned long hookAge=lastHookTick?GetTickCount()-lastHookTick.load():0;
    std::fprintf(f,"{\"version\":\"stable-0.1-candidate\",\"phase\":\"%s\",\"pid\":%lu,\"updatedTick\":%lu,\"gameFocused\":%s,\"hookInstalled\":%s,\"enabled\":%s,\"testYaw\":%s,\"cameraCalls\":%lu,\"modifiedCalls\":%lu,\"camera\":\"0x%08lx\",\"tracking\":\"%s\",\"trackingBackend\":\"%s\",\"trackingErrorCode\":%d,\"rawCalls\":%lu,\"nonMainCalls\":%lu,\"orthoCalls\":%lu,\"invalidBasisCalls\":%lu,\"noPoseCalls\":%lu,\"lastCameraFlags\":%lu,\"lastHookAgeMs\":%lu,\"rootCalls\":%lu,\"activeCamera\":\"0x%08lx\",\"activeBaseGeom\":\"0x%08lx\"",
      phase,GetCurrentProcessId(),GetTickCount(),activePid==GetCurrentProcessId()?"true":"false",installed?"true":"false",
      enabled.load()?"true":"false",testYaw.load()?"true":"false",cameraCalls.load(),changedCalls.load(),
      static_cast<unsigned long>(lastCamera.load()),vrStatus,trackingBackend,initError,
      rawCalls.load(),nonMainCalls.load(),orthoCalls.load(),invalidBasisCalls.load(),noPoseCalls.load(),lastFlags.load(),hookAge,
      rootCalls.load(),static_cast<unsigned long>(activeCamera.load()),static_cast<unsigned long>(activeBaseGeom.load()));
    const auto dual=SameFrameProbe::Snapshot();
    std::fprintf(f,",\"sameFrameViewTransitionDiscards\":%u,\"sameFrameViewTransitionStreak\":%u",dual.viewTransitionDiscards,dual.viewTransitionStreak);
    const auto pairTiming=SameFrameProbe::TimingSnapshot();
    std::fprintf(f,",\"sameFrameClassificationReuses\":%llu,\"sameFrameTimingPairs\":%u,\"sameFrameTimingIntervals\":%u,\"sameFrameTimingCpuSamples\":%u,\"sameFrameTimingTotalPairs\":%llu,\"sameFrameTimingWallTotalMs\":%.3f,\"sameFrameTimingCpuTotalMs\":%.3f,\"sameFrameTimingTotalCpuSamples\":%llu",
        static_cast<unsigned long long>(SameFrameProbe::ClassificationReuses()),pairTiming.pairs,pairTiming.intervals,pairTiming.cpuSamples,
        static_cast<unsigned long long>(pairTiming.totalPairs),pairTiming.totalWallUs/1000.0,pairTiming.totalCpuUs/1000.0,
        static_cast<unsigned long long>(pairTiming.totalCpuSamples));
    const auto writePairTiming=[&](const char* name,const FramePacing::Distribution& value){
        std::fprintf(f,",\"%s\":{\"medianMs\":%.3f,\"p95Ms\":%.3f,\"p99Ms\":%.3f,\"maxMs\":%.3f}",
            name,value.medianUs/1000.0,value.p95Us/1000.0,value.p99Us/1000.0,value.maxUs/1000.0);
    };
    writePairTiming("sameFramePairWall",pairTiming.pair);writePairTiming("sameFrameLeftWall",pairTiming.left);
    writePairTiming("sameFrameRightWall",pairTiming.right);writePairTiming("sameFrameBetweenEyes",pairTiming.between);
    writePairTiming("sameFramePairReadyInterval",pairTiming.interval);writePairTiming("sameFramePairStartInterval",pairTiming.startInterval);
    writePairTiming("sameFramePairThreadCpu",pairTiming.cpu);
    std::fprintf(f,",\"sameFrameProbeBypassed\":%u,\"sameFrameProbeDiscardedPairs\":%u,\"sameFrameProbeGpuResets\":%u,\"sameFrameLastAttemptComplete\":%s",
        dual.bypassed,dual.discardedPairs,dual.gpuResets,dual.lastAttemptComplete?"true":"false");
    std::fprintf(f,",\"sameFrameProbeFaulted\":%s,\"sameFrameHeadTimes\":[%.9f,%.9f],\"sameFrameHeadOrientations\":[[%.7f,%.7f,%.7f,%.7f],[%.7f,%.7f,%.7f,%.7f]]",
        dual.faulted?"true":"false",dual.sensorTime[0],dual.sensorTime[1],
        dual.orientation[0][0],dual.orientation[0][1],dual.orientation[0][2],dual.orientation[0][3],
        dual.orientation[1][0],dual.orientation[1][1],dual.orientation[1][2],dual.orientation[1][3]);
    std::fprintf(f,",\"sameFrameProbeMode\":%u,\"sameFrameProbeInstalled\":%s,\"sameFrameProbeAttempts\":%u,\"sameFrameProbeCompleted\":%u,\"sameFrameProbeFailed\":%u,"
        "\"sameFrameOuterCalls\":%llu,\"sameFrameAttemptOuter\":%llu,\"sameFrameLeftId\":%llu,\"sameFrameRightId\":%llu,"
        "\"sameFramePresentCalls\":%u,\"sameFrameSuppressedPresents\":%u,\"sameFrameNativePresents\":%u,\"sameFrameImagesWritten\":%s,"
        "\"sameFrameHashes\":[%llu,%llu],\"sameFrameViews\":[%u,%u,%u],\"sameFrameRoots\":[%llu,%llu,%llu],"
        "\"sameFrameProjections\":[%llu,%llu,%llu],\"sameFrameDraws\":[%llu,%llu,%llu],\"sameFrameEyePositions\":[[%.5f,%.5f,%.5f],[%.5f,%.5f,%.5f]]",
        dual.mode,dual.installed?"true":"false",dual.attempts,dual.completed,dual.failed,
        static_cast<unsigned long long>(dual.outerFrames),static_cast<unsigned long long>(dual.attemptOuter),
        static_cast<unsigned long long>(dual.leftId),static_cast<unsigned long long>(dual.rightId),dual.presents,dual.suppressed,dual.nativePresents,dual.imagesWritten?"true":"false",
        static_cast<unsigned long long>(dual.leftHash),static_cast<unsigned long long>(dual.rightHash),dual.before.views,dual.left.views,dual.right.views,
        static_cast<unsigned long long>(dual.before.roots),static_cast<unsigned long long>(dual.left.roots),static_cast<unsigned long long>(dual.right.roots),
        static_cast<unsigned long long>(dual.before.projections),static_cast<unsigned long long>(dual.left.projections),static_cast<unsigned long long>(dual.right.projections),
        static_cast<unsigned long long>(dual.before.draws),static_cast<unsigned long long>(dual.left.draws),static_cast<unsigned long long>(dual.right.draws),
        dual.position[0][0],dual.position[0][1],dual.position[0][2],dual.position[1][0],dual.position[1][1],dual.position[1][2]);
    std::fprintf(f,",\"playerDialogActive\":%s,\"dialogFallbackFrames\":%lu,\"binkWidth\":%lu,\"binkHeight\":%lu,\"lastBinkFrameId\":%llu,\"lastBinkFrameTick\":%lu",
        playerDialogActive.load()?"true":"false",dialogFallbackFrames.load(),binkWidth.load(),binkHeight.load(),
        static_cast<unsigned long long>(lastBinkFrameId.load()),lastBinkFrameTick.load());
    std::fprintf(f,",\"observationMonoFrames\":%lu,\"observationMonoActive\":%s",observationMonoFrames.load(),observationFrameEnabled.load()?"true":"false");
    std::fprintf(f,",\"nativeCutsequenceDepth\":%u,\"cutsequenceFallbackFrames\":%lu",nativeCutsequenceDepth.load(),cutsequenceFallbackFrames.load());
    const auto vr=VRBridge::Snapshot();const auto capture=D3D9Capture::Snapshot();
    const auto audio=AudioRoute::Snapshot();
    std::fprintf(f,",\"audioState\":\"%s\",\"audioMessage\":\"%s\",\"audioDevice\":\"%s\",\"audioDevices\":%u,\"audioActiveDevices\":%u,\"audioSessions\":%u,\"audioVerifiedSessions\":%u,\"audioPolicyAvailable\":%s,\"audioApplied\":%s,\"audioVerified\":%s,\"audioError\":%ld",
        audio.state.c_str(),JsonAudio(audio.message).c_str(),JsonAudio(audio.deviceName).c_str(),audio.devices,audio.active,audio.sessions,audio.verifiedSessions,
        audio.policyAvailable?"true":"false",audio.applied?"true":"false",audio.verified?"true":"false",static_cast<long>(audio.error));
    const auto postFilter=PostFilterTemporal::Snapshot();
    std::fprintf(f,",\"postFilterTemporalInstalled\":%s,\"postFilterTemporalCalls\":%llu,\"postFilterTemporalSuppressed\":%llu,\"postFilterTemporalRestored\":%llu,\"postFilterTemporalRejected\":%llu,\"postFilterTemporalFailures\":%llu",
        postFilter.installed?"true":"false",postFilter.calls,postFilter.suppressed,postFilter.restored,postFilter.rejected,postFilter.failures);
    const auto aim=AimUI::Snapshot();
    const auto policy=CameraPolicy::Snapshot();
    std::fprintf(f,",\"incompleteGameplayFrames\":%lu,\"fullBody\":%s,\"cameraForwardMeters\":%.3f",
        incompleteGameplayFrames.load(),modFeatures.fullBody?"true":"false",modFeatures.cameraForwardMeters);
    std::fprintf(f,",\"uiActive\":%s,\"menuWindows\":%lu,\"uiFrames\":%lu,\"sceneFrames\":%lu,\"renderScopeCalls\":%lu,\"aimObserved\":%lu,\"reticleAdjusted\":%lu,\"aimStale\":%lu",
        uiActive.load()?"true":"false",menuWindows.load(),uiFrames.load(),sceneFrames.load(),renderScopeCalls.load(),aim.observed,aim.adjusted,aim.stale);
    std::fprintf(f,",\"nativeLeftReticleDraws\":%lu",aim.nativeLeftDraws);
    std::fprintf(f,",\"screenMode\":\"%s\"",GameUI::Name(screenMode.load()));
    std::fprintf(f,",\"nativeListSceneActive\":%s,\"nativeListAnchorFrames\":%lu",
        nativeListSceneActive.load()?"true":"false",nativeListAnchorFrames.load());
    std::fprintf(f,",\"nativeUICamera\":\"0x%08lx\",\"nativeUIPlaneProjections\":%lu,\"nativeListWidthMeters\":%.3f,\"nativeListDistanceMeters\":%.3f",
        static_cast<unsigned long>(nativeUICamera.load()),nativeUIPlaneProjections.load(),
        modFeatures.nativeListWidthMeters,modFeatures.nativeListDistanceMeters);
    std::fprintf(f,",\"pickupOutlineMatched\":%lu,\"pickupOutlineDraws\":%lu,\"pickupOutlineErrors\":%lu",
        PickupOutline::matched.load(),PickupOutline::drawn.load(),PickupOutline::errors.load());
    std::fprintf(f,",\"pickupOutlineSeen\":%lu,\"pickupOutlineSceneViews\":%lu,\"pickupOutlineCandidates\":%lu,\"pickupOutlineOpaque\":%lu",
        PickupOutline::seen.load(),PickupOutline::sceneViews.load(),PickupOutline::candidates.load(),PickupOutline::opaque.load());
    std::fprintf(f,",\"pickupOutlineNativeScopes\":%lu,\"pickupOutlineNativeSources\":%lu,\"pickupOutlineNativeMatched\":%lu,\"pickupOutlineShaderRejected\":%lu",
        PickupOutlineNative::scopes.load(),PickupOutlineNative::sources.load(),PickupOutline::nativeMatched.load(),PickupOutline::shaderRejected.load());
    std::fprintf(f,",\"pickupOutlineSnapshotReads\":%lu,\"pickupOutlineSnapshotReuses\":%lu,\"pickupOutlineSnapshotInvalidations\":%lu",
        PickupOutlineNative::snapshotReads.load(),PickupOutlineNative::snapshotReuses.load(),PickupOutlineNative::snapshotInvalidations.load());
    const auto uiDraw=NativeUIDraw::Snapshot();
    std::fprintf(f,",\"opaqueMagazineDraws\":%llu",static_cast<unsigned long long>(uiDraw.opaqueMagazineDraws));
    std::fprintf(f,",\"magazineCapTriangles\":%llu",static_cast<unsigned long long>(uiDraw.magazineCapTriangles));
    std::fprintf(f,",\"magazineAlphaDraws\":%llu",static_cast<unsigned long long>(uiDraw.magazineAlphaDraws));
    std::fprintf(f,",\"ammoDepthClears\":%llu",static_cast<unsigned long long>(uiDraw.ammoDepthClears));
    std::fprintf(f,",\"worldForegroundDepthClears\":%llu",static_cast<unsigned long long>(uiDraw.worldForegroundDepthClears));
    const auto wgc=BloodMoneyWgc::ProducerSnapshot();
    std::fprintf(f,",\"wgcRequested\":%s,\"wgcActive\":%s,\"wgcPairs\":%llu,\"wgcFailures\":%llu,\"wgcFallbacks\":%llu,\"wgcFault\":%u,\"wgcResult\":%ld",
        originalWgc?"true":"false",wgc.active?"true":"false",static_cast<unsigned long long>(wgc.submitted),
        static_cast<unsigned long long>(wgc.failed),static_cast<unsigned long long>(wgc.fallbacks),unsigned(wgc.fault),static_cast<long>(wgc.result));
    std::fprintf(f,",\"magazineDepthReplays\":%llu",static_cast<unsigned long long>(uiDraw.magazineDepthReplays));
    std::fprintf(f,",\"bodyDepthDraws\":%llu,\"bodyDepthReplays\":%llu",
        static_cast<unsigned long long>(uiDraw.bodyDepthDraws),static_cast<unsigned long long>(uiDraw.bodyDepthReplays));
    const auto sprites=WorldSpriteGPU::Snapshot();
    const auto billboards=WorldBillboardNative::Snapshot();
    std::fprintf(f,",\"worldBillboardSeen\":%llu",static_cast<unsigned long long>(billboards.seen));
    std::fprintf(f,",\"worldBillboardRecognized\":%llu,\"worldBillboardCorrected\":%llu,\"worldBillboardViewRejected\":%llu,\"worldBillboardFailed\":%llu",
        static_cast<unsigned long long>(billboards.recognized),static_cast<unsigned long long>(billboards.corrected),
        static_cast<unsigned long long>(billboards.viewRejected),static_cast<unsigned long long>(billboards.failed));
    std::fprintf(f,",\"worldSpriteGPURecognized\":%llu,\"worldSpriteGPUDraws\":%llu,\"worldSpriteGPURestored\":%llu,\"worldSpriteGPUFailed\":%llu,\"worldSpriteGPUViewRejected\":%llu",
        static_cast<unsigned long long>(sprites.recognized),static_cast<unsigned long long>(sprites.draws),
        static_cast<unsigned long long>(sprites.restored),static_cast<unsigned long long>(sprites.failed),
        static_cast<unsigned long long>(sprites.viewRejected));
    std::fprintf(f,",\"worldScatterAmbientRecognized\":%llu,\"worldScatterZPassRecognized\":%llu,\"worldScatterAmbientDraws\":%llu,\"worldScatterZPassDraws\":%llu,\"worldScatterAmbientRestored\":%llu,\"worldScatterZPassRestored\":%llu",
        static_cast<unsigned long long>(sprites.scatterAmbientRecognized),static_cast<unsigned long long>(sprites.scatterZPassRecognized),
        static_cast<unsigned long long>(sprites.scatterAmbientDraws),static_cast<unsigned long long>(sprites.scatterZPassDraws),
        static_cast<unsigned long long>(sprites.scatterAmbientRestored),static_cast<unsigned long long>(sprites.scatterZPassRestored));
    const auto vrContext=VRContextUIDraw::Snapshot();
    std::fprintf(f,",\"vrContextFrames\":%llu,\"vrContextVitals\":%llu,\"vrWatchDraws\":%llu,\"vrHintDraws\":%llu",
        vrContext.frames,vrContext.vitals,vrContext.watch,vrContext.hints);
    std::fprintf(f,",\"vrLeftWristFrames\":%llu,\"vrPalmDraws\":%llu",vrContext.leftWristFrames,vrContext.palmDraws);
    std::fprintf(f,",\"nativeActionMenus\":%llu,\"nativeActionPromptDraws\":%lu",vrContext.nativeMenus,nativeActionPromptDraws.load());
    std::fprintf(f,",\"nativeSubtitleDraws\":%lu",nativeSubtitleDraws.load());
    std::fprintf(f,",\"nativeWeaponIcons\":[%llu,%llu]",vrContext.weaponIcons[0],vrContext.weaponIcons[1]);
    std::fprintf(f,",\"nativeWeaponAmmo\":[%llu,%llu]",vrContext.weaponAmmo[0],vrContext.weaponAmmo[1]);
    std::fprintf(f,",\"vrPDADraws\":%llu,\"vrPDAPreviews\":%llu",vrContext.pdaDraws,vrContext.pdaPreviews);
    std::fprintf(f,",\"vrInventoryStatusDraws\":%llu,\"vrWristRingFrames\":%llu,\"vrWristRingModels\":%llu,\"vrWristRingTextured\":%llu",
        vrContext.inventoryDraws,vrContext.ringFrames,vrContext.ringModels,vrContext.ringTextured);
    std::fprintf(f,",\"nativeInventoryCamera\":\"0x%08lx\",\"nativeInventoryPlaneProjections\":%lu",
        static_cast<unsigned long>(nativeInventoryCamera.load()),nativeInventoryPlaneProjections.load());
    std::fprintf(f,",\"nativeUIDrawSeen\":%llu,\"nativeUIDrawCorrected\":%llu,\"nativeUIDrawUnsupported\":%llu,\"nativeUIDrawFailed\":%llu,\"nativeUIDrawRestored\":%llu,\"nativeUIDrawProjectionRejected\":%llu",
        static_cast<unsigned long long>(uiDraw.seen),static_cast<unsigned long long>(uiDraw.corrected),
        static_cast<unsigned long long>(uiDraw.unsupported),static_cast<unsigned long long>(uiDraw.failed),static_cast<unsigned long long>(uiDraw.restored),
        static_cast<unsigned long long>(uiDraw.projectionRejected));
    std::fprintf(f,",\"nativeUIDrawSuppressed\":%llu",static_cast<unsigned long long>(uiDraw.suppressed));
    std::fprintf(f,",\"firstPersonSleeveAdjusted\":%llu",static_cast<unsigned long long>(uiDraw.sleeveAdjusted));
    std::fprintf(f,",\"firstPersonCollarAdjusted\":%llu",static_cast<unsigned long long>(uiDraw.collarAdjusted));
    std::fprintf(f,",\"scopeRootApplied\":%lu,\"scopeRootNoView\":%lu,\"scopeRootInvalid\":%lu",
        scopeRootApplied.load(),scopeRootNoView.load(),scopeRootInvalid.load());
    std::fprintf(f,",\"opticRootApplied\":%lu",opticRootApplied.load());
    std::fprintf(f,",\"controllerMarkerDraws\":[%lu,%lu],\"markerProjectionRejected\":%lu",
        aim.markerDraws[0],aim.markerDraws[1],aim.markerProjectionRejected);
    std::fprintf(f,",\"scopeActive\":%s,\"scopeFrames\":%lu,\"firstPerson\":%s,\"cameraMode\":%d,\"firstPersonForced\":%lu,\"viewTogglesBlocked\":%lu",
        scopeActive.load()?"true":"false",scopeFrames.load(),policy.firstPerson?"true":"false",policy.mode,
        static_cast<unsigned long>(policy.forced),static_cast<unsigned long>(policy.blocked));
    std::fprintf(f,",\"cameraPolicyRequested\":%s,\"cameraPolicyUpdates\":%lu,\"cameraPolicySkipped\":%lu,\"cameraRestored\":%lu",
        policy.requested?"true":"false",policy.updates,policy.skipped,policy.restored);
    const auto snapshot=StereoSnapshot::Snapshot();
    std::fprintf(f,",\"snapshotActive\":%s,\"snapshotLeftSaved\":%lu,\"snapshotRightSaved\":%lu,\"snapshotError\":%ld",
        snapshot.active?"true":"false",static_cast<unsigned long>(snapshot.leftSaved),static_cast<unsigned long>(snapshot.rightSaved),static_cast<long>(snapshot.error));
    const auto options=VRSettings::Snapshot();
    std::fprintf(f,",\"vrOptionsOpen\":%s,\"stabilizeCamera\":%s,\"stabilizedViews\":%lu,\"panelWidthMm\":%u,\"panelDistanceMm\":%u,\"showCrosshair\":%s,\"showAimMarkers\":%s",
        options.panelOpen?"true":"false",options.stabilizeCamera?"true":"false",stabilizedRootCalls.load(),options.panelWidthMm,options.panelDistanceMm,options.showCrosshair?"true":"false",options.showAimMarkers?"true":"false");
    std::fprintf(f,",\"reusedRenderViews\":%lu,\"auxiliaryRootSkips\":%lu",reusedRenderViews.load(),auxiliaryRootSkips.load());
    std::fprintf(f,",\"stabilizedAnchorFailures\":%lu,\"stabilizedAnchorGapFrames\":%lu,\"leftLaserDraws\":%lu",stabilizedAnchorFailures.load(),stabilizedAnchorGapFrames.load(),aim.leftLaserDraws);
    std::fprintf(f,",\"gameplayEyeFallbackFrames\":%lu",gameplayEyeFallbackFrames.load());
    std::fprintf(f,",\"projectionSpacePeak\":%lu,\"projectionSpaceInvalidations\":%lu,\"contextListActive\":%s",
        projectionSpacePeak.load(),projectionSpaceInvalidations.load(),contextListActive.load()?"true":"false");
    std::fprintf(f,",\"nativeActionViewFrames\":%lu,\"nativeActionAnchorFailures\":%lu,\"fullBodyAnchorFailures\":%lu",
        nativeActionViewFrames.load(),nativeActionAnchorFailures.load(),fullBodyAnchorFailures.load());
    std::fprintf(f,",\"finisherBodyQueries\":%lu,\"finisherArmRejects\":%lu,\"thirdPersonActionKind\":%u",finisherBodyQueries.load(),finisherArmRejects.load(),thirdPersonActionKind.load());
    std::fprintf(f,",\"deathBodyQueries\":%lu,\"deathNativeHidden\":%lu",deathBodyQueries.load(),deathNativeHidden.load());
    std::fprintf(f,",\"inventoryArmRejects\":%lu",inventoryArmRejects.load());
    const auto inventoryWeapons=InventoryWeaponVisibility::Snapshot();
    std::fprintf(f,",\"inventoryWeaponQueries\":%lu,\"inventoryWeaponRejects\":%lu",inventoryWeapons.queries,inventoryWeapons.rejected);
    std::fprintf(f,",\"observerWallStops\":%lu,\"observerQueryFailures\":%lu,\"observerNativeFallbacks\":%lu",
        observerWallStops.load(),observerQueryFailures.load(),observerNativeFallbacks.load());
    std::fprintf(f,",\"observerAutoAngle\":%d",observerAutoAngle.load());
    std::fprintf(f,",\"dialogScreenActive\":%s",dialogScreenActive.load()?"true":"false");
    std::fprintf(f,",\"binkHookInstalled\":%s,\"binkCopies\":%lu,\"binkFrames\":%lu,\"binkRejected\":%lu,\"binkFlags\":%lu",
        binkHookInstalled.load()?"true":"false",binkCopies.load(),binkFrames.load(),binkRejected.load(),binkFlags.load());
    std::fprintf(f,",\"nativeCameraMode\":%d,\"nativeActionType\":%lu,\"scriptedView\":\"%s\",\"scriptedSceneViewFrames\":%lu",
        nativeCameraMode.load(),nativeActionType.load(),ScriptedCamera::Name(scriptedFrameView.load()),scriptedSceneViewFrames.load());
    std::fprintf(f,",\"hostageView\":%s,\"hostageEyeFrames\":%lu,\"hostageEyeMaxHorizontalMeters\":%.3f,\"hostageEyeHeightMeters\":%.3f",
        hostageFrameView.load()?"true":"false",hostageEyeFrames.load(),hostageEyeMaxHorizontalMeters.load(),hostageEyeHeightMeters.load());
    std::fprintf(f,",\"hostageLodQueries\":[%lu,%lu],\"hostageLodRestores\":[%lu,%lu],\"hostageReflectionQueries\":%lu,\"hostageMirrorLodQueries\":%lu,\"hostageMirrorLodRestores\":%lu",
        hostageLodQueries[0].load(),hostageLodQueries[1].load(),hostageLodRestores[0].load(),hostageLodRestores[1].load(),
        hostageReflectionQueries.load(),hostageMirrorLodQueries.load(),hostageMirrorLodRestores.load());
    std::fprintf(f,",\"scriptedLetterboxFrames\":%lu,\"scriptedLetterboxRestoreFailures\":%lu",scriptedLetterboxFrames.load(),scriptedLetterboxRestoreFailures.load());
    std::fprintf(f,",\"scriptedWorldCamera\":\"0x%08lx\"",static_cast<unsigned long>(scriptedWorldCamera.load()));
    std::fprintf(f,",\"trackedArmOverrides\":%lu,\"trackedArmContainerRetains\":%lu,\"climbingArmDraws\":%lu",
        trackedArmOverrides.load(),trackedArmContainerRetains.load(),climbingArmDraws.load());
    AcquireSRWLockShared(&poseLock);const bool freshHead=current.valid&&GetTickCount()-current.tick<=250;ReleaseSRWLockShared(&poseLock);
    const bool headset=vr.ready&&!vr.error&&vr.submitted>0&&freshHead&&enabled.load()&&!testYaw.load();
    std::fprintf(f,",\"requestedBackend\":\"%s\",\"allowBackendFallback\":%s,\"backendFallbackUsed\":%s,\"backendFallbackReason\":\"%s\",\"vrStartupPhase\":\"%s\",\"vrStartupReady\":%s",
        requestedBackend,allowBackendFallback?"true":"false",backendFallbackUsed?"true":"false",backendFallbackReason,vrStartupPhase,headset&&vr.visible?"true":"false");
    const bool stereo=headset&&!uiActive.load()&&!scopeActive.load()&&!observationFrameEnabled.load()&&sceneFrames.load()>0;
    std::fprintf(f,",\"stereo\":%s,\"stereoMode\":\"%s\",\"output\":\"%s\",\"vrRequested\":%s,\"vrHostRunning\":%s,\"vrHostReady\":%s,\"vrHostError\":%ld,\"vrSubmittedFrames\":%ld,\"vrVisible\":%ld,\"ipdMeters\":%.5f,\"leftSequence\":%lu,\"rightSequence\":%lu,\"stereoRootCalls\":%lu,\"projectionCalls\":%lu,\"clipFovCalls\":%lu,\"captureInstalled\":%s,\"captureFrames\":%llu,\"captureDrops\":%llu,\"captureFailures\":%llu,\"captureResult\":%ld,\"captureWidth\":%lu,\"captureHeight\":%lu",
      stereo?"true":"false",dual.mode==2&&dual.installed&&!dual.faulted?"same simulation stereo pairs (research)":"sequential game frames",
      headset?(vr.visible?(runtimeBackend.load()==VRBackend::Kind::OpenXR?"OpenXR headset":"Meta headset"):"waiting for headset focus"):"desktop window",vr.requested?"true":"false",vr.running?"true":"false",vr.ready?"true":"false",
      vr.error,vr.submitted,vr.visible,vr.ipdMeters,static_cast<unsigned long>(vr.leftSequence),static_cast<unsigned long>(vr.rightSequence),
      stereoRootCalls.load(),projectionCalls.load(),clipFovCalls.load(),capture.installed?"true":"false",
      static_cast<unsigned long long>(capture.captured),static_cast<unsigned long long>(capture.callbackDrops),static_cast<unsigned long long>(capture.failures),
      static_cast<long>(capture.lastCaptureResult),static_cast<unsigned long>(capture.width),static_cast<unsigned long>(capture.height));
    std::fprintf(f,",\"capturePresentCalls\":%llu,\"captureDevicePresentCalls\":%llu,\"captureSwapPresentCalls\":%llu,\"captureSourceChanges\":%llu,\"captureSourceDevice\":\"0x%08lx\"",
        static_cast<unsigned long long>(capture.presents),static_cast<unsigned long long>(capture.devicePresents),static_cast<unsigned long long>(capture.swapPresents),
        static_cast<unsigned long long>(capture.sourceChanges),static_cast<unsigned long>(capture.sourceDevice));
    std::fprintf(f,",\"captureSourceWidth\":%lu,\"captureSourceHeight\":%lu,\"captureSourceFormat\":%lu,\"captureSourceMultisample\":%lu",
        static_cast<unsigned long>(capture.sourceWidth),static_cast<unsigned long>(capture.sourceHeight),
        static_cast<unsigned long>(capture.sourceFormat),static_cast<unsigned long>(capture.sourceMultisample));
    const double samples=capture.timedAttempts?double(capture.timedAttempts):1;
    const auto& pacing=capture.framePacing;
    std::fprintf(f,",\"presentIntervalSamples\":%u,\"presentWaitSamples\":%u,\"presentTimingAgeMs\":%lu,"
        "\"presentIntervalMedianMs\":%.3f,\"presentIntervalP95Ms\":%.3f,\"presentIntervalP99Ms\":%.3f,\"presentIntervalMaxMs\":%.3f,"
        "\"nativePresentWaitMedianMs\":%.3f,\"nativePresentWaitP95Ms\":%.3f,\"nativePresentWaitMaxMs\":%.3f",
        pacing.intervals,pacing.waits,static_cast<unsigned long>(capture.framePacingAgeMs),
        pacing.interval.medianUs/1000.0,pacing.interval.p95Us/1000.0,pacing.interval.p99Us/1000.0,pacing.interval.maxUs/1000.0,
        pacing.wait.medianUs/1000.0,pacing.wait.p95Us/1000.0,pacing.wait.maxUs/1000.0);
    const auto& gpu=capture.gpuInteropProbe;
    std::fprintf(f,",\"gpuProbeOnly\":%s,\"gpuTransportActive\":%s,\"gpuInteropProbeEnabled\":%s,"
        "\"gpuInteropProbeAttempted\":%s,\"gpuInteropProbeAttempts\":%llu,\"gpuInteropProbeSupported\":%s,"
        "\"gpuInteropProbeReason\":\"%s\",\"gpuInteropProbeMs\":%.3f,\"gpuInteropDevice9Ex\":%s,"
        "\"gpuInteropQuery9ExResult\":%ld,\"gpuInteropCreateSharedResult\":%ld,\"gpuInteropSharedHandle\":%s,"
        "\"gpuInteropSystemD3D11\":%s,\"gpuInteropCreateNativeResult\":%ld,\"gpuInteropOpenSharedResult\":%ld,"
        "\"gpuInteropDescriptionValid\":%s,\"gpuInteropOpenedWidth\":%u,\"gpuInteropOpenedHeight\":%u,"
        "\"gpuInteropOpenedFormat\":%u,\"gpuInteropAdapterMatch\":\"not_verified_default_adapter\"",
        capture.gpuInteropProbeEnabled&&!vr.gpuRequested?"true":"false",vr.gpuActive?"true":"false",
        capture.gpuInteropProbeEnabled?"true":"false",gpu.attempted?"true":"false",
        static_cast<unsigned long long>(gpu.attempts),gpu.supported?"true":"false",
        capture.gpuInteropProbeEnabled?GPUInteropProbe::Reason(gpu):"disabled",gpu.elapsedUs/1000.0,gpu.device9Ex?"true":"false",
        static_cast<long>(gpu.query9Ex),static_cast<long>(gpu.createShared),gpu.sharedHandle?"true":"false",
        gpu.systemD3D11?"true":"false",static_cast<long>(gpu.createNative),static_cast<long>(gpu.openShared),
        gpu.descriptionValid?"true":"false",gpu.openedWidth,gpu.openedHeight,gpu.openedFormat);
    AcquireSRWLockShared(&poseLock);const auto loggedHead=current;const auto loggedReference=neutral;ReleaseSRWLockShared(&poseLock);
    std::fprintf(f,",\"floorTracking\":true,\"seatedMode\":%s,\"headFloorMeters\":%.4f,\"referenceHeightMeters\":%.4f,\"referenceTick\":%lu",
        modFeatures.seatedMode?"true":"false",std::isfinite(loggedHead.p[1])?loggedHead.p[1]:0,loggedReference.p[1],loggedReference.tick);
    std::fprintf(f,",\"gpuTransportRequested\":%s,\"gpuTransportReason\":\"%s\",\"gpuTransportCopies\":%llu,\"gpuTransportBusyDrops\":%llu,\"gpuTransportFailures\":%llu",
        vr.gpuRequested?"true":"false",vr.gpuReason,static_cast<unsigned long long>(vr.gpuCopies),static_cast<unsigned long long>(vr.gpuBusyDrops),static_cast<unsigned long long>(vr.gpuFailures));
    std::fprintf(f,",\"gpuShared9Reason\":\"%s\",\"gpuShared9Queued\":%llu,\"gpuShared9Ready\":%llu,\"gpuShared9Published\":%llu,\"gpuShared9EventQueries\":%llu,"
        "\"gpuShared9Busy\":%llu,\"gpuShared9ProducerBusy\":%llu,\"gpuShared9ConsumerBusy\":%llu,\"gpuShared9ProtectedBusy\":%llu",
        vr.shared9Reason,static_cast<unsigned long long>(vr.shared9Queued),static_cast<unsigned long long>(vr.shared9Ready),
        static_cast<unsigned long long>(vr.shared9Published),
        static_cast<unsigned long long>(vr.shared9EventQueries),
        static_cast<unsigned long long>(vr.shared9Busy),
        static_cast<unsigned long long>(vr.shared9ProducerBusy),static_cast<unsigned long long>(vr.shared9ConsumerBusy),
        static_cast<unsigned long long>(vr.shared9ProtectedBusy));
    std::fprintf(f,",\"captureFastPath\":%s,\"captureHz\":%.2f,\"directReadbacks\":%llu,\"borrowedFrames\":%llu,\"pairedCpuReadbacks\":%llu,"
        "\"captureCpuMs\":%.3f,\"captureCpuMeanMs\":%.3f,\"captureCpuMaxMs\":%.3f,"
        "\"readbackCpuMeanMs\":%.3f,\"normalizePublishCpuMeanMs\":%.3f}\n",
        capture.fastPath?"true":"false",capture.captureHz,
        static_cast<unsigned long long>(capture.directReadbacks),static_cast<unsigned long long>(capture.borrowedFrames),
        static_cast<unsigned long long>(capture.pairedReadbacks),
        capture.captureUs/1000.0,capture.captureTotalUs/(1000*samples),capture.captureMaxUs/1000.0,
        capture.readbackTotalUs/(1000*samples),capture.publishTotalUs/(1000*samples));
    std::fclose(f);
    RuntimePaths::PublishStatus(temporary,path);
}
VROptions::State ReadAimOptions() {
    auto options=VRSettings::Snapshot();
    if(!VRBridge::Ready())options.showCrosshair=1;
    return options;
}
NativeInventoryMesh::Source InventoryAssets(){
    NativeInventoryMesh::Source assets{};
    assets.exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::uintptr_t sys=0,engine=0,refs=0;
    if(ReadScriptedState(GameAddress::At(assets.exe,0x420820),sys)&&sys&&
       ReadScriptedState(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&
       ReadScriptedState(engine+0x90,assets.scene)&&assets.scene&&
       ReadScriptedState(GameAddress::At(assets.exe,0x4BA0C0),refs)&&refs)assets.resolve=ResolveSceneObject();
    return assets;
}
void PrepareWristInventory(){
    if(screenMode.load()!=GameUI::Mode::Gameplay)return;
    thread_local VRQuickInventory::Frame ring;
    if(!ReadQuickInventory(ring,nullptr))return;
    const auto assets=InventoryAssets();
    if(assets.resolve)VRContextUIDraw::PrepareInventory(ring,assets,stereoPosePair.load());
}
void DrawOverlays(IDirect3DDevice9* device,IDirect3DSurface9* target,void* user) {
    if(NativeWristHud::Submitted(frameGeneration.load())&NativeWristHud::Subtitles)++nativeSubtitleDraws;
    if(VRSettings::Snapshot().panelOpen)VRSettings::Draw(device,target);
    else {
        if(const auto draw=reloadOverlay.load())draw(device,target);
        AimUI::DrawSecondary(device,target,user);
        AcquireSRWLockShared(&frameLock);auto preview=frame;ReleaseSRWLockShared(&frameLock);
        if(preview.frozen&&preview.stereo&&preview.rootUsed&&!preview.debug){
            float head[3]{};for(int a=0;a<3;++a)head[a]=preview.renderPosition[a]-unitsPerMeter*(
                preview.renderBasis[6+a]*preview.offset[0]+preview.renderBasis[3+a]*preview.offset[1]-preview.renderBasis[a]*preview.offset[2]);
            GripEditorUI::Draw(device,target,ProjectReticle,nullptr,preview.renderBasis,head);
            if(preview.projectionUsed&&!flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&!CameraPolicy::NativeTransitionInProgress()){
                const auto generation=frameGeneration.load();
                const auto submitted=NativeWristHud::Submitted(generation);
                if(submitted&NativeWristHud::ActionPrompt)++nativeActionPromptDraws;
                auto ui=ReadContextUIFrame(generation);
                VRContextUILogic::FollowCarrier(ui,preview.carrier.ref,preview.carrier.position);
                const auto pair=preview.carrier.ref&&!SameFrameProbe::cycle.active()?0u:stereoPosePair.load();
                thread_local VRQuickInventory::Frame ring;
                VRWristRing::Wrist wrist{};
                const bool drawRing=screenMode.load()==GameUI::Mode::Gameplay&&ReadQuickInventory(ring,&wrist);
                auto assets=drawRing?InventoryAssets():NativeInventoryMesh::Source{};
                if(drawRing&&!VRContextUILogic::Fresh(ui,GetTickCount())){
                    ui.enabled=1;ui.tick=GetTickCount();ui.units=unitsPerMeter;
                }
                OverlayProjection projection(preview.renderBasis,preview.renderPosition,preview.fov);
                VRContextUIDraw::Draw(device,target,ProjectContextPoint,&projection,preview.renderBasis,head,
                    ui,nativeListSceneActive.load(),pair,unsigned(preview.eye),submitted,
                    drawRing?&ring:nullptr,drawRing?&wrist:nullptr,drawRing?&assets:nullptr);
                NativeWristHud::RetireWidgetTextures(generation);
            }
        }
    }
}
IDirect3DDevice9* DeviceForHookDiscovery() {
    // The supported EXE's initial device locates the shared hook targets.
    // Actual capture uses the device/backbuffer of each presented swapchain.
    static const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::uintptr_t wrapper=0,device=0;SIZE_T copied=0;
    if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(GameAddress::At(exe,0x50AF0C)),&wrapper,sizeof(wrapper),&copied)||
       copied!=sizeof(wrapper)||!wrapper||
       !ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(wrapper+4),&device,sizeof(device),&copied)||copied!=sizeof(device))return nullptr;
    return reinterpret_cast<IDirect3DDevice9*>(device);
}
using LateralMove=void(__thiscall*)(void*,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t);
LateralMove originalLateral[2]{};
template<unsigned index> void __fastcall LateralMoveHook(void* movement,void*,std::uintptr_t a,std::uintptr_t b,
        std::uintptr_t c,std::uintptr_t d,std::uintptr_t e){
    const auto originalMove=originalLateral[index];
    if(!VRBridge::Ready()||!enabled.load())return originalMove(movement,a,b,c,d,e);
    AcquireSRWLockShared(&frameLock);const auto stick=lateralStick;ReleaseSRWLockShared(&frameLock);
    constexpr auto kind=index==0?NativeTraversalMovement::Kind::Ledge:NativeTraversalMovement::Kind::WallHug;
    const auto now=GetTickCount();
    std::uintptr_t owner=0;
    const auto native=reinterpret_cast<std::uintptr_t>(movement);
    if(!ReadScriptedState(native+0x38,owner)||
       NativeTraversalMovement::Read(lateralExe,owner,[](auto at,auto& value){return ReadScriptedState(at,value);})!=kind)
        return originalMove(movement,a,b,c,d,e);
    const auto read=[](auto at,auto& value){return ReadScriptedState(at,value);};
    const auto guide=NativeTraversalMovement::GuideOfType(lateralExe,lateralGuideSlot,index,read);
    std::uintptr_t previous=0;
    if(lateralPreviousGuideSlot)read(lateralPreviousGuideSlot,previous);
    static thread_local TraversalControls::PipeArrival arrival;
    const bool changed=arrival.owner!=owner||arrival.guide!=guide||arrival.previous!=previous;
    if(changed)arrival={owner,guide,previous};
    if(!guide)return originalMove(movement,a,b,c,d,e);
    const bool fresh=stick.kind==kind&&owner==stick.player&&now-stick.tick<=100;
    // The engine publishes the outgoing guide before the first wall-hug move.
    // The controller sample still belongs to the pipe on that same tick.
    const auto pipeGuide=!arrival.resolved&&previous?NativeTraversalMovement::GuideOfType(lateralExe,lateralPreviousGuideSlot,7,read):0;
    if(!pipeGuide)arrival.resolved=true;
    if(!fresh&&!pipeGuide&&!arrival.towardPipe)return originalMove(movement,a,b,c,d,e);
    float tangent[3]{},root[9]{},point[3]{},body[9]{};
    if(!read(guide+0x28,tangent))return originalMove(movement,a,b,c,d,e);
    const bool bodyReady=ReadActorWorldRoot(owner,read,root,point,false)&&TraversalObserver::MovementFrame(root,body);
    int endpoint=0;
    if constexpr(kind==NativeTraversalMovement::Kind::Ledge){
        float origin[3]{},lower=0,upper=0;
        // The native ledge solver clamps guide-local X at these bounds.
        if(bodyReady&&fresh&&stick.value[0]&&read(guide+0x34,origin)&&read(guide+0x5C,lower)&&read(guide+0x64,upper)&&
           std::isfinite(lower)&&std::isfinite(upper)&&lower<upper){
            float progress=0;
            for(unsigned i=0;i<3;++i)progress+=(point[i]-origin[i])*tangent[i];
            const float margin=std::min(unitsPerMeter*.08f,(upper-lower)*.15f);
            if(progress>=upper-margin)endpoint=1;
            else if(progress<=lower+margin)endpoint=-1;
        }
    }
    if(pipeGuide&&bodyReady){
        float pipe[3]{};
        if(read(pipeGuide+0x6C,pipe)){
            float separation=0;
            for(unsigned i=0;i<3;++i)separation+=(pipe[i]-point[i])*tangent[i];
            // A traversable end may have no clamp bound. Use the side of the
            // actual incoming pipe, independent of the guide's end flags.
            if(std::isfinite(separation)&&std::fabs(separation)>=unitsPerMeter*.08f){
                if(std::fabs(separation)<=unitsPerMeter*1.5f)
                    arrival.towardPipe=TraversalControls::SideBits(kind,separation>0);
                arrival.resolved=true;
            }
        }
    }
    const bool acquiring=pipeGuide&&!arrival.resolved;
    if((!fresh||!bodyReady)&&!arrival.towardPipe&&!acquiring)return originalMove(movement,a,b,c,d,e);
    const unsigned direction=fresh&&bodyReady?TraversalControls::NativeAxes{}.Direction(kind,stick.value,tangent,body+6,endpoint):0;
    const unsigned bits=acquiring?0:arrival.Filter(direction,fresh&&bodyReady,!stick.value[0]&&!stick.value[1]);
    const auto flags=owner+0x3D8;
    unsigned before=0,after=0;
    if(!read(flags,before)||!WriteScriptedState(flags,(before&~TraversalControls::DirectionBits)|bits))
        return originalMove(movement,a,b,c,d,e);
    float requested[3]{},aligned[3]{};bool replaced=false;
    if constexpr(kind==NativeTraversalMovement::Kind::WallHug){
        // The step-off clip validates the actor's world-space request as well
        // as the side flags. Keep both in the same authored guide direction.
        std::uintptr_t source=0;
        replaced=lateralExitHeading&&(bits&0x18u)&&read(native+0x4D8,source)&&source==owner&&
            read(owner+0x79C,requested)&&TraversalControls::WallHugHeading(bits,tangent,requested,aligned)&&
            WriteScriptedState(owner+0x79C,aligned);
    }
    originalMove(movement,a,b,c,d,e);
    float currentHeading[3]{};
    if(replaced&&read(owner+0x79C,currentHeading)&&!std::memcmp(aligned,currentHeading,sizeof(aligned)))
        WriteScriptedState(owner+0x79C,requested);
    std::uintptr_t active=0;
    if(read(flags,after)&&read(owner+0x654,active)&&active==native)
        WriteScriptedState(flags,(after&~TraversalControls::DirectionBits)|(before&TraversalControls::DirectionBits));
}

void InstallLateralMovement(std::uintptr_t exe){
    const auto read=[](auto at,auto& value){return ReadScriptedState(at,value);};
    lateralExe=exe;lateralGuideSlot=NativeTraversalMovement::GuideSlot(exe,read);
    if(!lateralGuideSlot)return;
    // Wall-hug entry copies the current guide into the previous-guide slot.
    // Read the operand from this build rather than assuming the legacy VA.
    unsigned char store[6]{};std::uint32_t previous=0;
    if(read(GameAddress::At(exe,0x229A70),store)&&store[0]==0x89&&store[1]==0x0D){
        std::memcpy(&previous,store+2,sizeof(previous));
        if(previous==lateralGuideSlot+sizeof(previous))lateralPreviousGuideSlot=previous;
    }
    constexpr unsigned char checkHeading[]{0x83,0xEC,0x18,0x8B,0x41,0x04,0xD9,0x80,0xA0,0x07,0,0,0x05,0x9C,0x07,0,0};
    unsigned char checkEntry[sizeof(checkHeading)]{};
    lateralExitHeading=read(GameAddress::At(exe,0x219BC0),checkEntry)&&!std::memcmp(checkEntry,checkHeading,sizeof(checkEntry));
    constexpr unsigned rvas[]{0x22B5D0,0x228CE0};
    constexpr unsigned char suffixes[][10]{{0x85,0xC0,0x56,0x8B,0xF1,0x75,0x35,0x8B,0x54,0x24},
        {0x81,0xEC,0xA8,0,0,0,0x85,0xC0,0x56,0x8B}};
    void* detours[]{reinterpret_cast<void*>(&LateralMoveHook<0>),reinterpret_cast<void*>(&LateralMoveHook<1>)};
    for(unsigned i=0;i<2;++i){
        const auto entry=GameAddress::At(exe,rvas[i]);
        unsigned char prefix[15]{};std::uint32_t operand=0;
        if(!read(entry,prefix)||prefix[0]!=0xA1||std::memcmp(prefix+5,suffixes[i],sizeof(suffixes[i])))continue;
        std::memcpy(&operand,prefix+1,sizeof(operand));
        if(operand!=lateralGuideSlot)continue;
        auto* target=reinterpret_cast<void*>(entry);
        if(MH_CreateHook(target,detours[i],reinterpret_cast<void**>(&originalLateral[i]))==MH_OK){
            if(MH_EnableHook(target)==MH_OK)lateralHooks.fetch_or(1u<<i);
            else MH_RemoveHook(target);
        }
    }
    if(lateralHooks.load())Log("Native lateral movement adapter installed.");
}

DWORD WINAPI Worker(void*) {
    PerformanceLog::Recorder performance;
    wchar_t path[MAX_PATH]{}; // INI paths remain beside the module.
    logFile=RuntimePaths::OpenLog(RuntimePaths::File(folder,L"camera.log"));
    Log("Blood Money VR stable 0.1 candidate: preserved floor/body tracking, configurable eye offset and strict gameplay frames. F6 options, F7 recenter, F9 headset output.");
    VRSettings::Initialize(folder);
    modFeatures=ModFeatures::Load(folder);
    tracePlayerVisibility=RuntimePaths::Verbose(folder);
    const std::wstring featurePath=std::wstring(folder)+L"\\mod.ini";
    ledgeFirstPerson=GetPrivateProfileIntW(L"Camera",L"LedgeFirstPerson",1,featurePath.c_str())!=0;
    {
        char message[160]{};
        std::snprintf(message,sizeof(message),"Crouch input: physical=%u button=%u. Recenter maps the current headset height to the native eye.",
            unsigned(modFeatures.physicalCrouch),unsigned(modFeatures.crouch));
        Log(message);
    }
    CameraPolicy::SetFullBody(modFeatures.fullBody);
    VRBridge::Initialize(folder,Log);
    StereoSnapshot::Initialize(folder,Log);
    Status("not_connected",0,false,"starting");
    wchar_t exe[MAX_PATH];GetModuleFileNameW(nullptr,exe,MAX_PATH);char digest[65]{};
    if(!HashFile(exe,digest)||!GameProfile::SupportedHash(digest)) {Log("REFUSED: unsupported executable hash; no hook installed.");Status("not_connected",0,false,"unsupported_exe");return 1;}
    GameAddress::Select(GameProfile::IdentifyDigest(digest)->kind,reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    if(!GameRuntime::Wait(GetCurrentProcess())){Log("REFUSED: native runtime layout is not ready or differs from supported profile; no hooks installed.");Status("not_connected",0,false,"runtime_layout_mismatch");return 1;}
    if(GameAddress::IsSteam())
        Log(SceneEffectCleanup::Install(GameAddress::SelectedBase())?
            "Steam scene effect cleanup guard installed.":
            "Steam scene effect cleanup guard unavailable; native instructions retained.");
    auto target=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kCameraSpaceRva));
    auto rootTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kBaseRootRva));
    auto frustumTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kFrustumRva));
    auto renderScopeTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kRenderScopeRva));
    auto letterboxTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kLetterboxRva));
    auto visibilityTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kPlayerVisibilityRva));
    auto tieVisibilityTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kTieVisibilityRva));
    auto sneakQueryTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kSneakQueryRva));
    auto inventoryInitTarget=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),NativeInventoryCamera::InitRva));
    if(modFeatures.nativeListStereoDepth&&!GameSignature::MatchPointer(inventoryInitTarget,NativeInventoryCamera::InitSignature,sizeof(NativeInventoryCamera::InitSignature))) {
        Log("REFUSED: native inventory camera initialization signature mismatch.");Status("not_connected",0,false,"inventory_signature_mismatch");return 2;
    }
    const auto sneakSelector=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),0x227438));
    const auto sneakUpperSelector=reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),0x22AE91));
    if(modFeatures.nativeSneakIdle&&
       (!GameSignature::MatchPointer(sneakQueryTarget,kSneakQuerySignature,sizeof(kSneakQuerySignature))||
        !GameSignature::MatchPointer(sneakSelector,kSneakIdleSelectorSignature,sizeof(kSneakIdleSelectorSignature))||
        !GameSignature::MatchPointer(sneakUpperSelector,kSneakUpperSelectorSignature,sizeof(kSneakUpperSelectorSignature)))) {
        Log("REFUSED: native sneak idle selector signature mismatch.");return 2;
    }
    if(!GameSignature::MatchPointer(target,kSignature,sizeof(kSignature))||!GameSignature::MatchPointer(rootTarget,kRootSignature,sizeof(kRootSignature))||!GameSignature::MatchPointer(frustumTarget,kFrustumSignature,sizeof(kFrustumSignature))||
       !GameSignature::MatchPointer(renderScopeTarget,kRenderScopeSignature,sizeof(kRenderScopeSignature))||
       !GameSignature::MatchPointer(letterboxTarget,kLetterboxSignature,sizeof(kLetterboxSignature))||
       !GameSignature::MatchPointer(reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kViewportRva)),kViewportSignature,sizeof(kViewportSignature))||
       !GameSignature::MatchPointer(visibilityTarget,kPlayerVisibilitySignature,sizeof(kPlayerVisibilitySignature))||
       !GameSignature::MatchPointer(tieVisibilityTarget,kTieVisibilitySignature,sizeof(kTieVisibilitySignature))) {Log("REFUSED: camera entry signature mismatch.");Status("not_connected",0,false,"signature_mismatch");return 2;}
    swprintf(path,MAX_PATH,L"%ls\\camera.ini",folder);
    observerPreset[0]=GetPrivateProfileIntW(L"ObserverViews",L"FinisherPreset",0,path)%ActionViewControls::Count;
    observerPreset[1]=GetPrivateProfileIntW(L"ObserverViews",L"TraversalPreset",0,path)%ActionViewControls::Count;
    wchar_t backend[32]{};GetPrivateProfileStringW(L"Tracking",L"Backend",L"Meta",backend,32,path);
    wchar_t offline[8]{};GetEnvironmentVariableW(L"BLOODMONEY_VR_OFFLINE",offline,8);
    const bool noTracking=_wcsicmp(backend,L"None")==0||wcscmp(offline,L"1")==0;
    auto selectedBackend=VRBackend::Load(folder);
    if(selectedBackend==VRBackend::Kind::Invalid){Log("Invalid [VR] Backend; expected Auto, Meta or OpenXR. No runtime started.");Status("not_connected",0,false,"invalid_backend");return 2;}
    if(selectedBackend==VRBackend::Kind::Auto&&!_wcsicmp(backend,L"SteamVR"))selectedBackend=VRBackend::Kind::OpenXR;
    requestedBackend=VRBackend::Name(selectedBackend);
    allowBackendFallback=VRBackend::AllowFallback(folder,selectedBackend);
    const bool metaInstalled=VRBackend::MetaInstalled(),xrConfigured=VRBackend::OpenXRConfigured(folder);
    if(selectedBackend==VRBackend::Kind::Auto){
        selectedBackend=metaInstalled?VRBackend::Kind::Meta:VRBackend::Kind::OpenXR;
        if(!metaInstalled){backendFallbackReason="meta_runtime_not_installed";backendFallbackUsed=true;}
    }
    if(!noTracking&&selectedBackend!=VRBackend::Kind::Auto){VRBridge::SetBackend(selectedBackend);runtimeBackend=selectedBackend;}
    trackingBackend=noTracking?"None":VRBackend::Name(selectedBackend);
    Log(noTracking?"Offline debug mode: Ctrl+Shift+F8 for test yaw, Ctrl+Shift+F10 for stereo BMPs.":"VR backend follows vr.ini [VR] Backend=Auto|Meta|OpenXR; Auto probes connected Meta before the active x64 OpenXR runtime.");
    translation=GetPrivateProfileIntW(L"Camera",L"Translation",1,path)!=0;
    worldForegroundOcclusionEnabled=GetPrivateProfileIntW(L"Rendering",L"WorldForegroundOcclusion",0,path)!=0;
    originalWgc=BloodMoneyWgc::Requested((std::wstring(folder)+L"\\launcher.ini").c_str());
    D3D9Capture::SetFastPath(GetPrivateProfileIntW(L"Rendering",L"CaptureFastPath",1,path)!=0);
    D3D9Capture::SetGPUInteropProbe(GetPrivateProfileIntW(L"Rendering",L"GPUInteropProbe",0,path)!=0);
    VRBridge::SetGPUTransport(GetPrivateProfileIntW(L"Rendering",L"GPUTransport",0,path)!=0,
        GetPrivateProfileIntW(L"Rendering",L"GPUSharedD3D9",1,path)!=0);
    unsigned sameFrameMode=GetPrivateProfileIntW(L"Rendering",L"SameFrameStereoProbe",0,path);if(sameFrameMode>2)sameFrameMode=0;
    if(originalWgc&&!sameFrameMode)sameFrameMode=2;
    if(sameFrameMode)D3D9Capture::SetPresentPolicy(SameFrameProbe::PresentNative,SameFrameProbe::PresentResult);
    if(sameFrameMode==2&&(originalWgc||GetPrivateProfileIntW(L"Rendering",L"PairedCpuReadback",1,path)!=0))
        D3D9Capture::SetPairedReadback({CpuReadbackEye,StageCpuReadbackEye,VRBridge::PublishCpuScenePair});
    D3D9Capture::SetGPUCallbacks(CaptureGPUFrame,ResetGPUFrame);
    unitsPerMeter=static_cast<float>(GetPrivateProfileIntW(L"Camera",L"UnitsPerMeter",100,path));
    if(unitsPerMeter<1||unitsPerMeter>1000)unitsPerMeter=100;
    int debugIpdMm=GetPrivateProfileIntW(L"Camera",L"DebugIPDMillimeters",63,path);
    if(debugIpdMm<45||debugIpdMm>85)debugIpdMm=63;
    debugIpdMeters=debugIpdMm/1000.0f;
    if(MH_Initialize()!=MH_OK){
        Log("Hook initialization failed.");Status("not_connected",0,false,"hook_failed");return 3;
    }
    const auto menuLog=[](const char* message){Log(message);OutputDebugStringA(message);};
    menuLog(NativeModifiers::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),menuLog)?
        "Native Options menu hooks installed.":"Native VR Modifiers menu unavailable.");
    if(MH_CreateHook(target,reinterpret_cast<void*>(&CameraHook),reinterpret_cast<void**>(&original))!=MH_OK||
       MH_CreateHook(rootTarget,reinterpret_cast<void*>(&RootHook),reinterpret_cast<void**>(&originalRoot))!=MH_OK||
       MH_CreateHook(frustumTarget,reinterpret_cast<void*>(&FrustumHook),reinterpret_cast<void**>(&originalFrustum))!=MH_OK||
       MH_CreateHook(renderScopeTarget,reinterpret_cast<void*>(&RenderScopeHook),reinterpret_cast<void**>(&originalUpdateCameras))!=MH_OK||
       MH_CreateHook(reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kViewportRva)),reinterpret_cast<void*>(&ViewportHook),reinterpret_cast<void**>(&originalViewport))!=MH_OK||
       MH_CreateHook(letterboxTarget,reinterpret_cast<void*>(&SetLetterboxHook),reinterpret_cast<void**>(&originalSetLetterbox))!=MH_OK||
       MH_CreateHook(visibilityTarget,reinterpret_cast<void*>(&PlayerVisibilityHook),reinterpret_cast<void**>(&originalPlayerVisibility))!=MH_OK||
       MH_CreateHook(tieVisibilityTarget,reinterpret_cast<void*>(&TieVisibilityHook),reinterpret_cast<void**>(&originalTieVisibility))!=MH_OK||
       (modFeatures.nativeSneakIdle&&
        MH_CreateHook(sneakQueryTarget,reinterpret_cast<void*>(&SneakQueryHook),reinterpret_cast<void**>(&originalSneakQuery))!=MH_OK)||
       (modFeatures.nativeListStereoDepth&&
        MH_CreateHook(inventoryInitTarget,reinterpret_cast<void*>(&InventoryInitHook),reinterpret_cast<void**>(&originalInventoryInit))!=MH_OK)||
       MH_EnableHook(target)!=MH_OK||MH_EnableHook(rootTarget)!=MH_OK||MH_EnableHook(frustumTarget)!=MH_OK||MH_EnableHook(renderScopeTarget)!=MH_OK||MH_EnableHook(letterboxTarget)!=MH_OK||MH_EnableHook(reinterpret_cast<unsigned char*>(GameAddress::At(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),kViewportRva)))!=MH_OK||MH_EnableHook(visibilityTarget)!=MH_OK||MH_EnableHook(tieVisibilityTarget)!=MH_OK||
       (modFeatures.nativeSneakIdle&&MH_EnableHook(sneakQueryTarget)!=MH_OK)||
       (modFeatures.nativeListStereoDepth&&MH_EnableHook(inventoryInitTarget)!=MH_OK)) {
        MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
        Log("Hook installation failed.");Status("not_connected",0,false,"hook_failed");return 3;
    }
    InstallLateralMovement(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
    if(!InstallHostageLod(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr))))
        Log("Hostage body LOD hook unavailable.");
    if(!AimUI::Install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),ProjectReticle,nullptr)) {
        MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
        Log("REFUSED: mouse reticle hook installation failed.");Status("not_connected",0,false,"aim_hook_failed");return 4;
    }
    AimUI::RegisterOptions(ReadAimOptions);
    AimUI::RegisterTrackedReticles([](){return VRBridge::Ready()&&enabled.load();});
    AimUI::RegisterNativeReticleView([](unsigned& renderPass){
        renderPass=frameGeneration.load();
        AcquireSRWLockShared(&frameLock);
        const bool stereo=frame.frozen&&frame.stereo&&!frame.debug;
        const float h=frame.fov[0]+frame.fov[1],v=frame.fov[2]+frame.fov[3];
        ReleaseSRWLockShared(&frameLock);
        return stereo&&h>0?v/h:0.f;
    });
    if(!CameraPolicy::Install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)))) {
        MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
        Log("REFUSED: first-person policy hook installation failed.");Status("not_connected",0,false,"camera_policy_failed");return 5;
    }
    if(!InventoryWeaponVisibility::Install(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),
        [](){return vrFrameEnabled.load()&&inventoryViewActive.load();})) {
        MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
        Log("REFUSED: inventory held-item visibility hook failed.");Status("not_connected",0,false,"inventory_visibility_failed");return 5;
    }
    if(modFeatures.nativeWristHud) {
        const bool wristHud=NativeWristHud::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),ReadWristHud,ReadSubtitlePlacement);
        if(wristHud)Log(NativeWristHud::MenuTextAvailable()?"Native wrist HUD and menu font adapter installed.":
            "Native wrist HUD installed. Menu texture release hook unavailable.");
        else Log("Native wrist HUD layout unavailable.");
    }
    if(PostFilterTemporal::Install(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),PostFilterStereoScene))
        Log("Post Filter: cross-eye temporal history suppressed in tracked stereo scenes; bloom and colour passes preserved.");
    else Log("Post Filter temporal signature/hook unavailable; native postprocessing retained.");
    Log("Render-only camera scope and mouse-target reticle hooks installed. Automatic output follows vr.ini; waiting for valid tracking.");
    bool renderHooksReady=false;
    auto initializeRenderer=[&](){
        if(renderHooksReady)return true;
        auto* device=DeviceForHookDiscovery();
        // The packed game can publish its native layout before creating D3D9.
        // A two-second deadline used the capture fixture's temporary-device
        // fallback, then passed the still-null game device to NativeUIDraw and
        // tore down every camera hook. Keep this launch pending until the same
        // real device is available to both installers; backend selection and
        // tracking continue while the renderer is starting.
        if(!device)return true;
        const bool capture=D3D9Capture::Install(CaptureFrame,nullptr,FrameBoundary,device,DrawOverlays);
        if(!capture||!NativeUIDraw::Install(device,ReadNativeUiDrawView,ReadFirstPersonClothingView,ReadAmmoPickupDraw,ReadPlayerMagazineOcclusion,ReadFirstPersonAmmoDepth,HideViewWeapon)){
            MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
            Log(capture?"REFUSED: native UI draw hooks failed on the game D3D9 device.":"REFUSED: D3D9 capture hooks failed on the game device.");
            Status("not_connected",0,false,capture?"ui_draw_hook_failed":"capture_hook_failed");return false;
        }
        renderHooksReady=true;
        if(sameFrameMode){
            std::uintptr_t system=0,renderer=0;const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
            const bool probe=ReadScriptedState(GameAddress::At(exe,0x420820),system)&&system&&
                ReadScriptedState(system+GameLayout::SystemRendererOffset(),renderer)&&renderer&&
                SameFrameProbe::Install(renderer,sameFrameMode,PrepareSameFrame,ReadSameFrameCounters,
                    BeginSameFrameLeft,DiscardSameFramePair,FinishSameFramePair,ReplayStableHatch);
            Log(probe?"Same-frame stereo research armed: two native render passes per game update; first desktop Present suppressed.":
                "Same-frame stereo research REFUSED: native frame wrapper signature/object mismatch; baseline rendering retained.");
        }
        Log("D3D9 capture and native UI hooks installed on the game device.");
        return true;
    };
    if(!initializeRenderer())return 6;
    if(!renderHooksReady)Log("Waiting for the game D3D9 device; VR startup will resume when its renderer is ready.");
    binkHookInstalled=InstallBinkCapture();
    Log(binkHookInstalled.load()?"Bink buffer capture installed for video without D3D9 presents.":"Bink buffer capture unavailable.");
    PickupOutline::reader=ReadPickupOutline;
    PickupOutline::viewReader=ReadPickupOutlineView;
    if(PickupOutlineNative::Install(ReadPickupOutlineCacheKey,ReadHeldPackDrawObject))Log("Pickup outline native mesh identity hooks installed; selection sampled once per scene frame.");
    else Log("Pickup outline native mesh hooks unavailable; matrix matching fallback only.");
    WorldSpriteGPU::Configure(modFeatures.uprightWorldSprites?ReadWorldSpriteGPUView:nullptr);
    const bool staticGeometryDraw=WorldBillboardNative::Install(modFeatures.uprightWorldSprites?ReadWorldBillboardView:nullptr);
    if(modFeatures.uprightWorldSprites) {
        if(!staticGeometryDraw) {
            MH_DisableHook(MH_ALL_HOOKS);MH_Uninitialize();
            Log("REFUSED: vegetation billboard transform hook failed.");Status("not_connected",0,false,"billboard_hook_failed");return 7;
        }
        Log("UprightWorldSprites: native vegetation billboard transform correction installed (477AB0).");
    }
    Log(modFeatures.uprightWorldSprites?
        "UprightWorldSprites: world-facing Scatter colour/depth and SpriteBox roll correction enabled; CPU HUD/particle paths unchanged.":
        "UprightWorldSprites: disabled by mod.ini.");
    inventoryObserverReady=modFeatures.nativeListStereoDepth;
    AudioRoute::Initialize(folder,GetCurrentProcessId(),Log);
    AudioHint::Reader audioHint;
    DWORD nextInit=GetTickCount(),nextStatus=nextInit;const char* tracking=noTracking?"disabled":"not_connected";
    VRBackend::FallbackPolicy fallback(allowBackendFallback,nextInit);
    if(backendFallbackUsed)fallback.MarkUsed();
    bool switchingBackend=false,stopTimeoutLogged=false;DWORD switchStarted=0;
    MetaTracker meta;
    RuntimeTracking::Reader xrTracking(GetCurrentProcessId(),std::wstring(folder)+L"\\OpenXRVRHost.exe");
    DWORD xrProducer=0;
    bool wasDown[5]={false,false,false,false,false};int keys[]={VK_F6,VK_F7,VK_F8,VK_F9,VK_F10};
    bool autoStartPending=!noTracking&&VRSettings::Snapshot().autoStart;
    bool outputWanted=autoStartPending;
    int initError=0,previousInitError=-1;const char* previousTracking="";
    DWORD nextForegroundActors=0;
    DWORD wgcForegroundPid=0;
    int wgcWindowState=-1;
    const auto executable=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    for(;;) {
        DWORD now=GetTickCount();
        if(const unsigned save=observerSave.exchange(0)){
            wchar_t file[MAX_PATH]{},value[16]{};swprintf(file,MAX_PATH,L"%ls\\camera.ini",folder);
            for(unsigned i=0;i<2;++i)if(save&(1u<<i)){
                swprintf(value,16,L"%u",observerPreset[i].load()%ActionViewControls::Count);
                WritePrivateProfileStringW(L"ObserverViews",i?L"TraversalPreset":L"FinisherPreset",value,file);
            }
        }
        // Camera identity and render mode are updated on the render thread.
        // A worker-side refresh could switch the source halfway through a frame.
        if(VRSettings::Snapshot().panelOpen&&!uiActive.load())VRSettings::Command(VROptions::TogglePanel);
        VRSettings::Tick();
        if(!initializeRenderer())return 6;
        if(!readPlayerView.load())if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))readPlayerView=reinterpret_cast<PlayerViewReader>(GetProcAddress(hands,"BloodMoneyHands_GetPlayerView"));
        if(!readBodyGrabActive.load())if(const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll"))readBodyGrabActive=reinterpret_cast<BodyGrabReader>(GetProcAddress(hands,"BloodMoneyHands_BodyGrabActive"));
        const auto options=VRSettings::Snapshot();
        if(options.firstPerson&&vrFrameEnabled.load()&&WorldForegroundOcclusion()){
            if(!nextForegroundActors||static_cast<LONG>(now-nextForegroundActors)>=0){
                foregroundActorNearby=ActorMayOccludeForeground(executable);
                nextForegroundActors=now+100;
            }
        }else if(nextForegroundActors){
            foregroundActorNearby=true;nextForegroundActors=0;
        }
        if(autoStartPending&&selectedBackend!=VRBackend::Kind::Auto&&D3D9Capture::Snapshot().installed) {
            AcquireSRWLockShared(&poseLock);const bool fresh=current.valid&&GetTickCount()-current.tick<=250;ReleaseSRWLockShared(&poseLock);
            if(fresh||selectedBackend==VRBackend::Kind::OpenXR){enabled=true;testYaw=false;VRBridge::Request(true);autoStartPending=false;Log("Automatic VR startup requested.");}
        }
        if(VRSettings::ConsumeRecenter()) {
            AcquireSRWLockExclusive(&poseLock);const bool fresh=current.valid&&now-current.tick<=250;if(fresh)neutral=CalibrateHead(current);ReleaseSRWLockExclusive(&poseLock);
            if(fresh){testYaw=false;enabled=true;Log("Head centered from VR options/controller.");}
        }
        if(!noTracking&&selectedBackend==VRBackend::Kind::Meta) {
            if(!meta.Connected()&&static_cast<LONG>(now-nextInit)>=0) {
                nextInit=now+5000;bool connected=meta.Connect();initError=meta.ErrorCode();
                if(connected) {
                    AcquireSRWLockExclusive(&poseLock);current.valid=false;renderHold={};neutral.valid=false;ReleaseSRWLockExclusive(&poseLock);
                    Log(meta.ErrorText());previousInitError=-1;
                }
                else if(initError!=previousInitError){Log(meta.ErrorText());previousInitError=initError;}
            }
            HeadPose p{};
            if(meta.Connected()) {
                bool valid=meta.Sample(p);initError=meta.ErrorCode();tracking=valid?"valid":(meta.Connected()?"lost":"not_connected");
                if(!valid&&initError!=previousInitError){Log(meta.ErrorText());previousInitError=initError;}
            } else tracking="not_connected";
            headMounted=p.valid&&meta.Flags().mounted;
            AcquireSRWLockExclusive(&poseLock);current=p;if(p.valid&&!neutral.valid)neutral=CalibrateHead(p);ReleaseSRWLockExclusive(&poseLock);
        }
        if(switchingBackend&&VRBridge::Stopped()) {
            const auto hands=GetModuleHandleW(L"BloodMoneyHands.dll");
            using ReadStopped=BOOL(__cdecl*)();
            const auto read=hands?reinterpret_cast<ReadStopped>(GetProcAddress(hands,"BloodMoneyHands_BackendStopped")):nullptr;
            // The old Active mapping must be released by hands and the relay
            // before OpenXR creates its controller publisher with the same name.
            const bool handsStopped=!hands||(read&&read());
            if(handsStopped&&VRBridge::SetBackend(VRBackend::Kind::OpenXR)) {
                selectedBackend=VRBackend::Kind::OpenXR;runtimeBackend=selectedBackend;
                trackingBackend=VRBackend::Name(selectedBackend);switchingBackend=false;
                initError=0;autoStartPending=outputWanted;
                Log("Fallback selected OpenXR for head, controllers and rendering; the active Windows runtime was left unchanged.");
            }
        }
        if(!noTracking&&selectedBackend==VRBackend::Kind::OpenXR) {
            HeadPose p{};const bool valid=xrTracking.Sample(p);tracking=valid?"valid":"not_connected";initError=0;
            const bool canHold=!valid&&xrTracking.SameLiveProducer(xrProducer);
            headMounted=valid&&xrTracking.Mounted();
            AcquireSRWLockExclusive(&poseLock);
            if(valid&&xrProducer!=xrTracking.ProducerPid()){xrProducer=xrTracking.ProducerPid();neutral={};pickupOutlineReference=0;Log("OpenXR tracking origin renewed for a new compositor process.");}
            renderHold=RuntimeTracking::KeepRenderPose(renderHold,p,GetTickCount(),canHold);
            current=p;if(p.valid&&!neutral.valid)neutral=CalibrateHead(p);ReleaseSRWLockExclusive(&poseLock);
        }
        for(int i=0;i<5;++i) {
            const bool diagnostic=keys[i]==VK_F8||keys[i]==VK_F10;
            if(diagnostic&&!noTracking)continue;
            const bool down=(GetAsyncKeyState(keys[i])&0x8000)!=0;
            HWND active=GetForegroundWindow();DWORD activePid=0;GetWindowThreadProcessId(active,&activePid);
            if(down&&!wasDown[i]&&activePid==GetCurrentProcessId()&&
               (!diagnostic||((GetAsyncKeyState(VK_CONTROL)&0x8000)&&(GetAsyncKeyState(VK_SHIFT)&0x8000)))) {
                if(i==0){if(uiActive.load()||VRSettings::Snapshot().panelOpen)VRSettings::Command(VROptions::TogglePanel);else Log("Pause or open the game menu before opening VR options.");}
                if(i==1){AcquireSRWLockExclusive(&poseLock);bool valid=current.valid&&GetTickCount()-current.tick<=250;if(valid)neutral=CalibrateHead(current);ReleaseSRWLockExclusive(&poseLock);if(valid){testYaw=false;enabled=true;}Log(valid?"Horizontal head reference centered; floor height and gravity preserved.":"Recenter ignored: headset pose unavailable. Enter Quest Link or connect SteamVR first.");}
                if(i==2){snapshotQueued=false;StereoSnapshot::Cancel();testYaw=!testYaw.load();if(testYaw)enabled=true;Log(testYaw?"Diagnostic yaw ON; desktop camera enabled.":"Diagnostic yaw OFF.");}
                if(i==3) {
                    const bool queued=autoStartPending;
                    autoStartPending=false;
                    snapshotQueued=false;
                    StereoSnapshot::Cancel();
                    if(noTracking||!D3D9Capture::Snapshot().installed)Log("Headset output requires a tracking backend and installed D3D9 capture hooks.");
                    else if(queued&&!VRBridge::Requested()){
                        outputWanted=false;VRBridge::Request(false);Log("Queued headset output canceled.");
                    }
                    else if(selectedBackend==VRBackend::Kind::Auto){
                        outputWanted=!outputWanted;autoStartPending=outputWanted;
                        Log(outputWanted?"Headset output queued while Auto selects a runtime.":"Queued headset output canceled.");
                    }
                    else {
                        bool start=!VRBridge::Requested();
                        if(start) {
                            AcquireSRWLockExclusive(&poseLock);bool valid=current.valid&&GetTickCount()-current.tick<=250;if(valid)neutral=CalibrateHead(current);ReleaseSRWLockExclusive(&poseLock);
                            if(!valid&&selectedBackend!=VRBackend::Kind::OpenXR) {
                                outputWanted=true;autoStartPending=true;testYaw=false;
                                Log(allowBackendFallback&&xrConfigured?"Headset output queued while Meta connects; OpenXR fallback remains available if Meta fails.":"Headset output queued; connect Quest Link and wear the headset. Press F9 again to cancel.");
                                wasDown[i]=down;continue;
                            }
                            enabled=true;testYaw=false;
                        }
                        outputWanted=start;VRBridge::Request(start);
                        if(!start){
                            vrFrameEnabled=false;returnToDesktop=true;
                            D3D9Capture::SetEnabled(false);D3D9Capture::RequestResourceRelease();
                        }
                        Log(start?"Headset output requested; head centered and camera enabled.":"Headset output disabled.");
                    }
                }
                if(i==4) {
                    if(!activeBaseGeom.load()||!D3D9Capture::Snapshot().installed)Log("Stereo snapshot ignored: load a mission first.");
                    else {StereoSnapshot::Cancel();snapshotQueued=true;Log("Offline stereo snapshot queued for the next full game frame.");}
                }
            }
            wasDown[i]=down;
        }
        VRBridge::Tick();
        if(!noTracking&&!switchingBackend) {
            const auto host=VRBridge::Snapshot();
            AcquireSRWLockShared(&poseLock);const bool fresh=current.valid&&GetTickCount()-current.tick<=250;ReleaseSRWLockShared(&poseLock);
            const VRBackend::StartupSample sample{selectedBackend,fresh,host.ready,host.submitted>0,host.visible!=0,meta.Connected(),meta.Flags().present,initError,static_cast<int>(host.error)};
            const auto failure=fallback.Observe(now,sample,xrConfigured);
            if(failure!=VRBackend::Failure::None){
                backendFallbackUsed=true;backendFallbackReason=VRBackend::FailureName(failure);
                char message[180]{};std::snprintf(message,sizeof(message),"Meta -> OpenXR fallback: %s. Stopping Meta ownership before switching.",backendFallbackReason);Log(message);
                switchingBackend=true;switchStarted=now;selectedBackend=VRBackend::Kind::Auto;runtimeBackend=VRBackend::Kind::Auto;trackingBackend="Switching";
                VRBridge::Request(false);meta.Disconnect();
                AcquireSRWLockExclusive(&poseLock);current={};neutral={};renderHold={};pickupOutlineReference=0;ReleaseSRWLockExclusive(&poseLock);
                vrFrameEnabled=false;frameGeneration.fetch_add(1);StereoSnapshot::Cancel();snapshotQueued=false;
                VRBridge::Tick();
            }
            vrStartupPhase=switchingBackend?"stopping_meta":!renderHooksReady?"waiting_for_renderer":VRBackend::StartupReady(sample)?"ready":
                host.error?"runtime_failed":!outputWanted?"output_disabled":host.ready&&!host.visible?"waiting_for_headset_focus":host.ready?"waiting_for_tracking_or_frames":host.running?"starting_runtime":
                selectedBackend==VRBackend::Kind::Meta?"waiting_for_meta_tracking":"starting_openxr";
        }else {
            const bool timedOut=switchingBackend&&now-switchStarted>=10000;
            vrStartupPhase=noTracking?"offline":timedOut?"backend_stop_timeout":"stopping_meta";
            if(timedOut&&!stopTimeoutLogged){stopTimeoutLogged=true;Log("Backend fallback is waiting for Meta processes/controller ownership to stop. OpenXR will not start over a live Meta owner; close the game and retry if this persists.");}
        }
        const auto audioBackend=runtimeBackend.load();std::wstring endpoint;
        const auto audioHost=audioBackend==VRBackend::Kind::Meta?L"MetaVRHost.exe":L"OpenXRVRHost.exe";
        audioHint.Read(GetCurrentProcessId(),static_cast<unsigned>(audioBackend),std::wstring(folder)+L"\\"+audioHost,endpoint);
        AudioRoute::Tick(endpoint,VRBackend::Name(audioBackend),!noTracking&&enabled.load()&&!testYaw.load()&&VRBridge::Ready());
        VRBridge::SetPanelSize(options.panelWidthMm,options.panelDistanceMm);
        StereoSnapshot::Tick();
        // A HUD list/pause is not a request to restore the native third-person
        // mode. CameraPolicy already gates transitions while menus/actions own it.
        CameraPolicy::SetVrEnabled(options.firstPerson&&VRBridge::Ready()&&enabled.load()&&!testYaw.load());
        D3D9Capture::SetEnabled(options.panelOpen||StereoSnapshot::Active()||(VRBridge::Ready()&&enabled.load()&&!testYaw.load()));
        if(std::strcmp(tracking,previousTracking)){Log(tracking);previousTracking=tracking;}
        if(static_cast<LONG>(now-nextStatus)>=0){
            if(originalWgc)if(const auto game=BloodMoneyWgc::GameWindow();game&&IsWindow(game)){
                const auto foreground=GetForegroundWindow();
                DWORD foregroundPid=0;
                GetWindowThreadProcessId(foreground,&foregroundPid);
                const bool focused=foreground&&foreground==GetAncestor(game,GA_ROOT);
                const bool minimized=IsIconic(GetAncestor(game,GA_ROOT))!=FALSE;
                const int state=(focused?1:0)|(minimized?2:0)|(IsWindowVisible(game)?4:0);
                if(state!=wgcWindowState||foregroundPid!=wgcForegroundPid){
                    const auto capture=BloodMoneyWgc::ProducerSnapshot();
                    char message[192]{};
                    std::snprintf(message,sizeof(message),
                        "WGC window: focused=%u minimized=%u visible=%u foregroundPid=%lu active=%u fault=%u pairs=%llu",
                        unsigned(focused),unsigned(minimized),unsigned(state&4?1:0),foregroundPid,
                        unsigned(capture.active),unsigned(capture.fault),static_cast<unsigned long long>(capture.submitted));
                    Log(message);
                    wgcWindowState=state;wgcForegroundPid=foregroundPid;
                }
            }
            SameFrameProbe::WriteImages(folder);
            SameFrameProbe::DrainStalls([](const SameFrameTiming::Stall& stall){
                char message[256]{};
                std::snprintf(message,sizeof(message),
                    "stereo-stall tick=%u gapMs=%u beforeMs=%u leftMs=%u betweenMs=%u rightMs=%u finishMs=%u nativePresentMs=%u outer=%llu skipped=%llu complete=%u",
                    stall.tick,stall.gap,stall.before,stall.left,stall.between,stall.right,stall.finish,stall.present,
                    static_cast<unsigned long long>(stall.outer),static_cast<unsigned long long>(stall.skipped),unsigned(stall.complete));
                Log(message);
            });
            const bool performanceLogging=GetPrivateProfileIntW(L"Diagnostics",L"PerformanceLogging",0,(std::wstring(folder)+L"\\mod.ini").c_str())!=0;
            D3D9Capture::SetFrameTiming(performanceLogging);SameFrameProbe::SetTiming(performanceLogging);
            GPUBufferProfile::Configure(folder,"Hitman Blood Money",GetPrivateProfileIntW(L"Diagnostics",L"BufferProfiling",0,(std::wstring(folder)+L"\\mod.ini").c_str())!=0);GPUBufferProfile::Tick();
            Status(tracking,initError);performance.Tick(folder,GetCurrentProcessId());nextStatus=now+1000;
        }
        Sleep(5);
    }
}
extern "C" __declspec(dllexport) unsigned __cdecl BloodMoneyCamera_GetVRBackend() {return static_cast<unsigned>(runtimeBackend.load());}
extern "C" __declspec(dllexport) std::uint32_t __cdecl BloodMoneyCamera_GetModifiers(){return VRSettings::ModifierMask();}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_GetVROptions(VROptions::State* output) {
    if(!output||output->bytes!=sizeof(*output)||output->version!=VROptions::Version)return FALSE;
    *output=VRSettings::Snapshot();return TRUE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_AlignHeading(std::uint32_t who,std::uint32_t level){
    if(!who||!level||!enabled.load()||!VRBridge::Ready()||!VRSettings::Snapshot().firstPerson)return FALSE;
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto read=[](std::uintptr_t at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    std::uintptr_t data=0,player=0,system=0,engine=0,scene=0,control=0;int mode=0;
    if(!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,player)||player!=who||
       !read(GameAddress::At(exe,0x420820),system)||!system||!read(system+GameLayout::SystemEngineOffset(),engine)||!engine||!read(engine+0x90,scene)||scene!=level||
       !read(player+0xB50,control)||!control||!read(control+0xD0,mode)||mode!=2||
       !GameplayCamera::Allowed(exe,data,player,read))return FALSE;
    AcquireSRWLockExclusive(&poseLock);
    const bool fresh=current.valid&&GetTickCount()-current.tick<=100;
    const bool aligned=fresh&&ViewTransition::Align(current,neutral);
    if(aligned)traversalReferenceHandoff={player,scene,neutral.tick,GetTickCount()};
    ReleaseSRWLockExclusive(&poseLock);return aligned?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_SetTraversalStick(std::uint32_t player,std::uint32_t scene,
        std::uint32_t reference,unsigned movement,const float* stick){
    const auto kind=static_cast<NativeTraversalMovement::Kind>(movement);
    if(!player||!scene||!reference||!stick||!std::isfinite(stick[0])||!std::isfinite(stick[1])||
       !NativeTraversalMovement::Lateral(kind)||!(lateralHooks.load()&(kind==NativeTraversalMovement::Kind::Ledge?1u:2u)))return FALSE;
    AcquireSRWLockExclusive(&frameLock);
    lateralStick={player,scene,reference,GetTickCount(),kind,{stick[0],stick[1]}};
    ReleaseSRWLockExclusive(&frameLock);
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_GetObserverYaw(std::uint32_t who,std::uint32_t level,std::uint32_t reference,float* yaw){
    if(!who||!level||!reference||!yaw||!enabled.load()||!VRBridge::Ready())return FALSE;
    AcquireSRWLockShared(&frameLock);const auto view=observerInput;ReleaseSRWLockShared(&frameLock);
    if(view.player!=who||view.scene!=level||view.reference!=reference||GetTickCount()-view.tick>100||!std::isfinite(view.yaw))return FALSE;
    // A camera sample from the preceding movement may survive the turn or climb.
    std::uint32_t active=0,owned=0;SIZE_T copied=0;
    const auto read=[&](std::uintptr_t at,auto& value){
        return ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&copied)&&copied==sizeof(value);
    };
    if(!read(who+0x654,active)||!active||!read(who+0x5D0+4*static_cast<unsigned>(view.movement),owned)||active!=owned)return FALSE;
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    static const auto guideSlot=NativeTraversalMovement::GuideSlot(exe,read);
    float axis[3]{};
    if(NativeTraversalMovement::ReadLateralAxis(exe,guideSlot,view.movement,read,axis)&&
       TraversalObserver::GuideMovementYaw(axis,view.nativeHeading,view.heading,*yaw))return TRUE;
    *yaw=view.yaw;return TRUE;
}
extern "C" __declspec(dllexport) unsigned __cdecl BloodMoneyCamera_GetTraversalMovement(std::uint32_t who,std::uint32_t level){
    if(!who||!level||!enabled.load()||!VRBridge::Ready())return 0;
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const auto read=[](std::uintptr_t at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    std::uintptr_t data=0,player=0,sys=0,engine=0,scene=0;
    if(!read(GameAddress::At(exe,0x42083C),data)||!data||!read(data+0xA40,player)||player!=who||
       !read(GameAddress::At(exe,0x420820),sys)||!sys||!read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||
       !read(engine+0x90,scene)||scene!=level)return 0;
    std::uint32_t reference=0;AcquireSRWLockShared(&poseLock);reference=neutral.tick;ReleaseSRWLockShared(&poseLock);
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    ResolveTraversalView(exe,data,player,scene,reference,GameUI::Read(exe,read),&movement);
    return static_cast<unsigned>(movement);
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_VRCommand(std::uint32_t version,std::uint32_t commands) {
    if(version!=VROptions::Version)return FALSE;
    if((commands&VROptions::TogglePanel)&&!uiActive.load()&&!VRSettings::Snapshot().panelOpen)return FALSE;
    return VRSettings::Command(commands)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_ActionViewInput(std::uint32_t version,std::uint32_t next){
    const unsigned kind=thirdPersonActionKind.load();
    if(version!=ActionViewControls::Version||next>1||!kind||kind>2||
       !vrFrameEnabled.load()||GetTickCount()-actionViewTick.load()>200)return FALSE;
    if(next){observerPreset[kind-1].fetch_add(1);observerSave.fetch_or(1u<<(kind-1));}
    return TRUE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_HeadsetOutputRequested(){
    return VRBridge::Requested()?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_GetTrackingReference(CameraHands::Reference* output) {
    if(!output||output->bytes!=sizeof(*output)||output->version!=CameraHands::Version)return FALSE;
    CameraHands::Reference reference{};reference.bytes=sizeof(reference);reference.version=CameraHands::Version;
    AcquireSRWLockShared(&poseLock);
    const bool valid=current.valid&&neutral.valid&&GetTickCount()-current.tick<=250;
    if(valid) {
        std::memcpy(reference.rotation,neutral.r,sizeof(reference.rotation));
        std::memcpy(reference.position,neutral.p,sizeof(reference.position));reference.tick=neutral.tick;
    }
    ReleaseSRWLockShared(&poseLock);
    reference.ready=valid&&enabled.load()&&!testYaw.load()&&VRBridge::Ready();
    reference.translation=translation;
    *output=reference;return reference.ready?TRUE:FALSE;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterInventoryObserver(std::uint32_t version,InventoryObserver::Notify before,InventoryObserver::Notify after){
    if(version!=InventoryObserver::Version||!inventoryObserverReady.load()||bool(before)!=bool(after))return FALSE;
    AcquireSRWLockExclusive(&inventoryObserverLock);
    const bool available=(!inventoryBefore&&!inventoryAfter)||(!before&&!after)||(inventoryBefore==before&&inventoryAfter==after);
    if(available){inventoryBefore=before;inventoryAfter=after;}
    ReleaseSRWLockExclusive(&inventoryObserverLock);return available?TRUE:FALSE;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterScopeUpdate(std::uint32_t version,CameraScope::Update update,CameraScope::ReadView readView) {
    if(version!=CameraScope::Version||!update||!readView)return FALSE;
    scopeReadView=readView;
    CameraPolicy::SetScopeUpdate(update);return TRUE;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterScopeTransition(std::uint32_t version,CameraScopeTransition::Filter filter) {
    return CameraPolicy::RegisterScopeTransition(version,filter)?TRUE:FALSE;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterBoneRender(std::uint32_t version,CameraBones::Render render) {
    return CameraPolicy::RegisterBoneRender(version,render)?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_IsLiftVictimModel(std::uintptr_t model){
    return model&&model==std::uint32_t(liftVictimArmPose.load(std::memory_order_relaxed))?TRUE:FALSE;
}
extern "C" __declspec(dllexport) std::uintptr_t __cdecl BloodMoneyCamera_GetLiftVictimModel(){
    return std::uint32_t(liftVictimArmPose.load(std::memory_order_relaxed));
}
extern "C" __declspec(dllexport) std::uint64_t __cdecl BloodMoneyCamera_GetLiftVictimArmPose(){
    return liftVictimArmPose.load(std::memory_order_relaxed);
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterStaticGeometryDraw(
    std::uint32_t version,WorldBillboardNative::Draw draw){
    return version==WorldBillboardNative::DrawVersion&&WorldBillboardNative::SetDraw(draw);
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterAimTargets(std::uint32_t version,CameraAim::ReadTargets read) {
    return version==CameraAim::Version&&AimUI::RegisterTargets(read)?TRUE:FALSE;
}

extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RegisterReloadOverlay(std::uint32_t version,CameraReload::DrawOverlay draw) {
    if(version!=CameraReload::Version||!draw)return FALSE;
    CameraReload::DrawOverlay expected=nullptr;
    return reloadOverlay.compare_exchange_strong(expected,draw)||expected==draw;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_GetRenderView(CameraReload::View* output) {
    if(!output||output->bytes!=sizeof(*output)||output->version!=CameraReload::Version)return FALSE;
    CameraReload::View view{};
    AcquireSRWLockShared(&frameLock);
    if(frame.frozen&&frame.stereo&&!frame.debug&&frame.rootUsed&&frame.projectionUsed&&
       !flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&GetTickCount()-frame.pose.tick<=250) {
        std::memcpy(view.basis,frame.renderBasis,sizeof(view.basis));
        std::memcpy(view.position,frame.renderPosition,sizeof(view.position));
        std::memcpy(view.fov,frame.fov,sizeof(view.fov));
        view.tick=frame.pose.tick;view.generation=frameGeneration.load();view.valid=1;
    }
    ReleaseSRWLockShared(&frameLock);
    *output=view;return view.valid?TRUE:FALSE;
}
extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_GetStereoPose(StereoPoseBridge::State* output){
    if(!output||output->bytes!=sizeof(*output)||output->version!=StereoPoseBridge::Version)return FALSE;
    StereoPoseBridge::State state{};state.tick=GetTickCount();state.pair=stereoPosePair.load();state.eye=unsigned(selectedEye.load());
    if(vrFrameEnabled.load()&&enabled.load()&&!flatFrameEnabled.load()&&!scopeFrameEnabled.load()&&!testYaw.load())
        state.enabled=StereoPoseBridge::Enabled|(SameFrameProbe::cycle.active()?StereoPoseBridge::SameSimulation:0);
    *output=state;return TRUE;
}

BOOL WINAPI DllMain(HINSTANCE instance,DWORD reason,LPVOID) {
    if(reason==DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);GetModuleFileNameW(instance,folder,MAX_PATH);
        wchar_t* slash=wcsrchr(folder,L'\\');if(slash)*slash=0;
        HANDLE thread=CreateThread(nullptr,0,Worker,nullptr,0,nullptr);if(thread)CloseHandle(thread);
    }
    // Hooks live until process exit; manual DLL unloading is unsupported.
    return TRUE;
}


extern "C" __declspec(dllexport) BOOL __cdecl BloodMoneyCamera_RequiemWake() {
    return CameraPolicy::RequestRequiemWake()?TRUE:FALSE;
}
