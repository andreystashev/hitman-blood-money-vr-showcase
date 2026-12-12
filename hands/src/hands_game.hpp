#pragma once

#include <cstdint>
#include "hands_math.hpp"
#include "hands_aim.hpp"
#include "../../src/captive_animation.hpp"
#include "../../src/game_ui.hpp"
#include "../../src/weapon_model_pose.hpp"
#include "../../src/camera_bones.hpp"
#include "../../src/native_traversal_movement.hpp"
#include "../../src/stereo_pose.hpp"
#include "../../src/vr_options.hpp"

namespace HandsGame {
using CaptivePoseFn=int (*)(uintptr_t model); // -1 inactive; bit 0 right, bit 2 stationary; read-only game-thread lease.
void SetCaptivePoseCallback(CaptivePoseFn callback);
void SetCaptiveAnimationCallback(CaptiveAnimation::Read callback);
void SetImpactAnimationCallback(CaptiveAnimation::ReadOverlay callback);
void SetWeaponModelPoseCallback(WeaponModelPose::Callback callback);
bool ReadWeaponModelPose(WeaponModelPose::State* state);
bool ReadTraversalPose(std::uintptr_t player,unsigned movement,float eyeOffset[3],float facing[3]);

struct Context {
    float cameraBasis[9];
    // Human forward/up/right frame and real skeleton anchors, independent of a
    // third person camera orbit. Actor rest-space forward/right are reversed.
    float bodyBasis[9];
    float headPosition[3];
    float bodyPosition[3];
    float shoulderPosition[2][3];
    float elbowPosition[2][3]{};bool elbowValid[2]{};
    HandsMath::Transform wrist[2];
    // Fixed Touch-to-wrist grip axes. They come from mirrored anatomy or the
    // held weapon attachment, never this frame's animated wrist orientation.
    float gripAxes[2][9];
    bool weaponGrip[2];
    int weaponType[2]{};
    float weaponReach[2]{};
    HandsMath::Transform weaponModelGrip[2]{};bool weaponModelGripValid[2]{};
    float weaponTriggerGripOffset[2][3]{};
    HandsAim::ForegripModel weaponForegrip[2]{};
    bool actionBusy=false;
    bool reloadView=false; // Exact FPS firearm animation; arms remain actionBusy.
    int cameraMode=0;
    uintptr_t player;
    std::uint32_t weaponVariant[2]{};
    // Immutable wrist-to-attachment translation, in wrist-local game units.
    float wristAttacherOffset[2][3]{};bool wristAttacherOffsetValid[2]{};
    // Final native holding pose, sampled after the native arm/attacher blend
    // and before VR writes. Owner is the rest-chain wrist that preserves the
    // actual native weapon attachment, not the earlier StateFit wrist.
    HandsMath::Transform nativeSupportOwner{},nativeSupportWrist{};
    std::uint32_t nativeSupportRef=0;
    VROptions::PlayerView trackedView{};
    StereoPose::Frame stereo{};
    float buttonCrouchScale=0;
    float torsoSight=0;
};

using TargetFn = bool (*)(const Context&, HandsMath::Transform output[2], bool active[2], void*);
using FinalPoseFn = void (*)(const Context&, void*);
// Optional physical grip displacement in ordinary wrist-local XYZ axes.
// Runs on the animation thread; read-only, without native item mutations.
using AttachmentOffsetFn = bool (*)(uintptr_t player,int hand,std::uint32_t ref,
                                   float wristLocalOffset[3],void*);
using AttachmentPoseFn = bool (*)(uintptr_t player,int hand,std::uint32_t ref,float offset[3],float basis[9],void*);
using GripPoseFn = bool (*)(uintptr_t player,int hand,float* curl,float* elbow,bool* triggerFinger,void*);
void SetGripCalibrationCallbacks(AttachmentPoseFn,GripPoseFn,void*);


struct Stats {
    bool installed;
    unsigned long calls;
    unsigned long playerCalls;
    unsigned long applied[2];
    unsigned long orientationApplied[2];
    unsigned long contextRejected;
    unsigned long lateCalls;
    unsigned long orientationRejected;
    unsigned long armSolved[2];
    unsigned long armRejected[2];
    unsigned long reachClamped[2];
    unsigned long skipped;
    uintptr_t player;
    unsigned long torsoUprightApplied=0,torsoUprightRejected=0;
    unsigned long captiveFiltered=0,captiveMirrored=0,captiveMirrorRejected=0;
    unsigned long armRootAdjusted[2]{};
    float wristTargetErrorUnits[2]{};
    bool mirrorHooksReady=false;
    unsigned long mirrorArmPoses=0,mirrorArmRestores=0,mirrorArmRejected=0;
    unsigned long armRenderRestores=0,armRenderRejected=0;
    unsigned long shieldArmRenderRestores=0,shieldArmRenderMisses=0;
};

// The caller initializes MinHook. This module owns StateFit and ModelSpaceBones.
bool Install(uintptr_t exeBase, TargetFn target, void* user);
// Retry from the worker after camera initialization. Only draw commands are
// detoured here; first-person conversions remain owned by the camera.
bool ConnectMirrorHooks(CameraBones::Register registerRender);
void PublishTrackingView(std::uintptr_t player,const VROptions::PlayerView& view,float buttonCrouchScale,float torsoSight=0);
// Configure before enabling gameplay. Callback runs after native conversion,
// only for a freshly solved player pose, never for other models.
// Capture data only: native item/fire events may invalidate the primitive
// traversal that called ModelSpaceBones. Dispatch them from PlayerTick.
void SetFinalPoseCallback(FinalPoseFn callback,void* user);
// Read-only, called from FinalPose after ModelSpaceBones. Reconstruct the
// rendered item from its registered attachment and final skeleton; held item
// geometry roots can retain the position at which the item was picked up.
bool ReadHeldRenderPose(const Context&,unsigned hand,std::uint32_t& reference,HandsMath::Transform& pose);
bool ReadMagazinePalm(std::uintptr_t player,unsigned hand,float point[3]);
bool ReadCartridgePinch(std::uintptr_t player,unsigned hand,float point[3]);
void SetAttachmentOffsetCallback(AttachmentOffsetFn callback,void* user);
// Legacy/untracked mode only: 1.0 keeps native arm lengths, 1.15 allows up to
// 15% extension. Tracked VR always retains native segment lengths and reaches
// the controller through a visual shoulder offset. No collider move.
void ConfigureReach(float maximumStretch,float trackedLengthScale=1.f);
void ConfigureNativeArmReach(bool enabled);
void ConfigureFirstPersonReach(bool enabled);
// Keep the tracked wrist authoritative; distribute excess reach at the visual
// shoulder rather than pulling a controller back to the native skeleton.
void ConfigureTrackedHands(bool enabled);
// Render-command scope only: native-length world/mirror arms; exact FPS pose
// and attached render palettes restored before gameplay can consume them.
void ConfigureMirrorArmReach(bool enabled);
// Visual arm roots only; native actor/collision and paired NPC remain unchanged.
void ConfigureHostageArmOffset(float setbackGameUnits);
// Called only inside TargetFn; consumed once with that animation request.
void PublishVisualShoulders(uintptr_t player,const float world[2][3],int contactHand=-1);
// Called inside TargetFn after the final two-handed pose is chosen.
void PublishCoupledGrip(uintptr_t player);
void ConfigureCrouchTorso(bool enabled,float fullHeight,float hysteresis);
void PublishHeadHeight(float height,bool valid,std::uint32_t tick);
Stats Snapshot();
// Fresh native gameplay gate for the controller input worker. Read-only.
bool InputAllowed();
struct NativeControlState {
    bool known=false,forcedCamera=false;
    bool traversal=false,movementTraversal=false;
    NativeTraversalMovement::Kind movement=NativeTraversalMovement::Kind::None;
    bool firstPersonAllowed=false,containerDisposal=false;
    std::uintptr_t player=0,scene=0;
    int cameraMode=-1;
    std::uint32_t action=0;
};
NativeControlState ReadNativeControlState();
// Main/menu UI gate also works before a mission has created a player.
bool MenuAllowed();
bool CutsceneAllowed();
GameUI::State ScreenState();
void PublishGrip(float left,float right,std::uint32_t tick);
void PublishTriggers(float left,float right);
#if defined(HANDS_GAME_TEST)
bool LowerLiftRenderPaletteForTest(uintptr_t model,float weight=1.f);
void StereoFrameForTest(StereoPose::Frame frame);
bool CurlFingersForTest(uintptr_t model,int hand,float amount);
bool WeaponFingersForTest(uintptr_t model,int hand,float trigger);
void UpdateSleeveHelpersForTest(uintptr_t player,uintptr_t model,int hand);
bool UprightTorsoForTest(uintptr_t model);
void MirrorFirstPersonForTest(int enable);
void MirrorDrawForTest(void(__cdecl* firstPerson)(int),void(__thiscall* draw)(void*,void*),bool useMirror=true,bool reflected=true);
bool LocalBonesForTest(uintptr_t model);
#endif
constexpr bool SupportsOrientation() { return true; }

} // namespace HandsGame
