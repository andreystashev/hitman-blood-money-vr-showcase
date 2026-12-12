#define WIN32_LEAN_AND_MEAN
#include "../../src/scene_ammo_bridge.hpp"
#include "../../src/runtime_paths.hpp"
#include "interaction_runtime.hpp"
#include "../../src/seated_eye.hpp"
#include "../../src/native_sneak_idle.hpp"
#include "interaction_game.hpp"
#include "../../src/pocket_config.hpp"
#include "../../src/throw_config.hpp"
#include "../../src/hand_palm.hpp"
#include "../../src/pouch_controls.hpp"
#include "../../src/pouch_heading.hpp"
#include "../../src/inventory_grip.hpp"
#include "interaction_logic.hpp"
#include "../../reload/src/reload_profiles.hpp"
#include "../../reload/src/reload_button.hpp"
#include "interaction_math.hpp"
#include "body_grab.hpp"
#include "native_body_disposal.hpp"
#include "../../src/elevator_transport.hpp"
#include "native_context_menu.hpp"
#include "../../src/pda_logic.hpp"
#include "../../src/pda_physics.hpp"
#include "npc_loot.hpp"
#include "prop_grab.hpp"
#include "physical_melee.hpp"
#include "melee_audio.hpp"
#include "immersive_tool_logic.hpp"
#include "native_hostage.hpp"
#include "native_elevator.hpp"
#include "item_policy.hpp"
#include "../../src/vr_context_ui_logic.hpp"
#include "../../src/game_ui.hpp"
#include "../../hands/src/weapon_grip_editor.hpp"
#include "../../hands/src/weapon_grip_direct.hpp"
#include "../../src/crouch_policy.hpp"
#include "../../hands/src/hands_weapon_grip.hpp"
#include "../../src/player_tick.hpp"
#include "../../src/camera_anchor.hpp"
#include "../../src/camera_eye_offset.hpp"
#include "../../src/room_scale.hpp"
#include "../../src/body_heading.hpp"
#include "../../src/snap_turn.hpp"
#include "../../src/action_heading.hpp"
#include "../../src/hostage_view.hpp"
#include "../../src/hostage_walk.hpp"
#include "../../src/head_locomotion.hpp"
#include "../../src/tracking_origin.hpp"
#include "../../src/shoulder_zone.hpp"
#include "../../src/mod_features.hpp"
#include "../../src/dry_fire_hint.hpp"
#include "../../src/interaction_focus.hpp"
#include "../../src/options_bridge.hpp"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <string>

namespace InteractionRuntime { namespace {
namespace L=InteractionLogic;
RuntimeCost::Counter costs[CostSections];
SRWLOCK stateLock=SRWLOCK_INIT;
std::atomic<bool> installed{false};
std::atomic<bool> playerTickConnected{false};
HandsGame::Context solvedPose{};
float solvedActorRoot[3]{};bool solvedActorRootValid=false;
HandsMath::Transform solvedHeld[2]{};
std::uint32_t solvedHeldRef[2]{};
SceneAmmoBridge::Frame sceneAmmoFrame;
PouchControls::Button pouchButton;unsigned pouchHoldMs=400;
PouchControls::InspectionAnchor pouchInspection;bool pocketInspectionLock=true;float pocketAnchorHeight=0;
PouchControls::TorsoHeading pouchHeading;
struct PocketFeedback {std::uintptr_t player=0;std::uint64_t scene=0;DWORD tick=0;bool accepted=false;} pocketFeedback[2];
ShoulderZone::ReachCue shoulderFeedback[2]{};
DWORD solvedTick=0;
bool configured=true;
bool roomConfigured=true;
bool bodyGrabConfigured=true,bodyGrabInstalled=false;
float bodyGrabRadius=.45f;
ModFeatures::State features{};
RoomScale::Engine roomEngine;
RoomScale::Output roomOutput{};
SeatedEye::Anchor seatedEyeAnchor;
float seatedEyeHeight=0;
struct RoomHeadingChange {
    std::uintptr_t player=0;std::uint64_t scene=0;
    std::uint32_t from=0,to=0,reference=0;
} roomHeadingChange;
CrouchPolicy::Camera crouchCamera;
CrouchPolicy::ButtonCamera buttonCrouchCamera;
float cameraEyeDrop=0;
BodyHeading::Engine bodyEngine;
BodyHeading::Output bodyOutput{};
SnapTurn::Gesture snapGesture;
float snapTurnDegrees=45;
std::uint32_t snapTurns=0;float snapTurnLastDegrees=0;
ActionHeading::Reference actionHeading;
std::atomic<unsigned> actionHeadingRebases{0},clothesRequests{0},clothesSelected{0},clothesDispatched{0};
HostageView::Heading hostageHeading;HostageView::ExitHold hostageExit;
HostageView::EyeBlend hostageEye;
HostageView::RootEye hostageRootEye;
std::uint32_t bodyReferenceTick=0;
std::uint32_t bodyCalibration=0;
std::uintptr_t roomPlayer=0;
std::uint32_t roomReferenceTick=0;
std::uintptr_t headingPlayer=0;float normalHeading[9]{};
bool haveNormalHeading=false;
float scale=100,gripPress=.70f,gripRelease=.45f,supportForward=.30f,smoothing=18;
L::Config config{};
L::Engine engine;
PickupOutlineBridge::Frame pickupOutline{};
VRContextUI::Frame contextUI{};
bool outlineConfigured=false;
float outlineWidth=1.25f;
std::uint32_t outlineColor=0x509FC4CC;
struct Sample {
    Hands::TrackingFrame frame{};
    bool enabled=false,focused=false,calibrated=false;
    std::uint32_t calibration=1;
    Hands::Pose neutralHead{};
    bool controlsArmed=false,roomMoveApplied=false,turnArmed=false,positionalTracking=true,pairTurnRearm=false;
    bool physicalCrouch=false;
    ShoulderZone::StowContact shoulder[2]{};
    ShoulderZone::BladeStow bladeStow[2]{};
    ShoulderZone::ReachHeading shoulderHeading{};
    ShoulderZone::EarContact ears[2]{};
    bool inventorySelecting=false;
    bool throwDown=false,throwArmed=false;
    bool reloadArmed=false,pouchConsumeA=false;PouchControls::ButtonOutput pouchButton{};
    std::uint32_t reloadRef=0;
    std::uintptr_t reloadPlayer=0;
    bool fireArmed[2]{},fireDown[2]{};
    std::uint32_t fireReference[2]{};
} sample;
struct ContactPose {float point[3]{},axes[9]{};bool valid=false;};
ContactPose CaptureContact(const WeaponGrip::Frame& weapon,const HandsMath::Transform& wrist){
    ContactPose pose{};if(!HandsMath::Detail::ValidTransform(wrist,false)||!HandsMath::Detail::Orthonormal(weapon.basis,false)||
        !HandsMath::Detail::Finite(weapon.origin,3)||!std::isfinite(scale)||scale<=0)return pose;
    float delta[3]{};for(int a=0;a<3;++a)delta[a]=(wrist.position[a]-weapon.origin[a])/scale;
    WeaponGrip::Local(weapon,delta,pose.point);
    for(int row=0;row<3;++row)WeaponGrip::Local(weapon,wrist.rotation+row*3,pose.axes+row*3);
    pose.valid=true;return pose;
}
bool PlaceContact(const ContactPose& contact,const WeaponGrip::Frame& weapon,HandsMath::Transform& wrist){
    if(!contact.valid)return false;HandsMath::Transform next{};
    WeaponGrip::Point(weapon,contact.point,scale,next.position);
    for(int row=0;row<3;++row)WeaponGrip::Vector(weapon,contact.axes+row*3,next.rotation+row*3);
    if(!HandsMath::Detail::ValidTransform(next,false))return false;wrist=next;return true;
}
bool NearSupportWrist(const float target[3],const float physical[3]){
    const float limit=.12f*scale;float distanceSquared=0;
    for(int axis=0;axis<3;++axis){const float delta=target[axis]-physical[axis];distanceSquared+=delta*delta;}
    return distanceSquared<=limit*limit;
}
InteractionMath::SupportPose RightForegripFallback(float forward){
    // The right wrist sits to the right of the fore-end, palm underneath.
    // Fingers curl inward and the thumb points towards the muzzle.
    constexpr float inward=.8660254f,along=.5f;
    return {{.035f,-.038f,forward},{0,1,0,along,0,inward,-inward,0,along}};
}
float ForegripLength(float muzzleDistance){
    const float muzzle=muzzleDistance/scale;
    return std::isfinite(muzzle)&&muzzle>.13f?std::min(supportForward,muzzle*.72f):supportForward;
}
bool ForegripOnWeapon(const WeaponGrip::Profile& profile,int hand,float muzzleDistance){
    float wrist[3]{};WeaponGrip::WristPoint(profile,1,hand,wrist);
    const float muzzle=muzzleDistance/scale;
    const float end=std::isfinite(muzzle)&&muzzle>.13f?std::min(.75f,muzzle-.04f):.75f;
    return wrist[2]>=.08f&&wrist[2]<=end&&std::fabs(wrist[0])<=.25f&&std::fabs(wrist[1])<=.22f;
}
WeaponGrip::Frame RebaseWeapon(const WeaponGrip::Frame& weapon,const HandsMath::Transform& from,const HandsMath::Transform& to){
    WeaponGrip::Frame before{},after{},result{};float delta[3]{},local[3]{};
    std::memcpy(before.basis,from.rotation,sizeof(before.basis));std::memcpy(after.basis,to.rotation,sizeof(after.basis));
    std::memcpy(after.origin,to.position,sizeof(after.origin));
    for(int a=0;a<3;++a)delta[a]=weapon.origin[a]-from.position[a];
    WeaponGrip::Local(before,delta,local);WeaponGrip::Point(after,local,1,result.origin);
    for(int row=0;row<3;++row){WeaponGrip::Local(before,weapon.basis+row*3,local);WeaponGrip::Vector(after,local,result.basis+row*3);}
    return result;
}
ContactPose RemoveVisualCorrection(const ContactPose& actual,const ContactPose& base,const ContactPose& visual){
    if(!actual.valid||!base.valid||!visual.valid)return {};ContactPose result{};
    for(int a=0;a<3;++a)result.point[a]=actual.point[a]-(visual.point[a]-base.point[a]);
    // The INI rotates wrist axes in weapon space. Undo the exact correction
    // that was applied to this frame before saving the final physical contact.
    for(int row=0;row<3;++row)for(int axis=0;axis<3;++axis){float weight=0;
        for(int a=0;a<3;++a)weight+=actual.axes[row*3+a]*visual.axes[axis*3+a];
        for(int a=0;a<3;++a)result.axes[row*3+a]+=weight*base.axes[axis*3+a];}
    result.valid=true;return result;
}
struct Session {
    std::uintptr_t player=0;
    std::uint64_t generation=0,sceneGeneration=0;
    L::Output output{};
    bool supplyPriority=false;
    std::uint32_t held[2]{},stored[2]{};
    unsigned firearmMask=0,reloadOwners=0,pdaMask=0,pdaGestureMask=0,pdaLocation=0;
    unsigned pdaQueries=0,pdaHits=0,pdaFloorHits=0,pdaQueryFailures=0,pdaRecoveries=0;float pdaPosition[3]{};
    bool twoHanded[2]{};bool wireReady=false;
    BodyGrab::Stats bodies{};
    PropGrab::Stats props{};
    NativeHostage::Stats hostage{};
    struct Attachment {
        std::uint32_t ref=0;InteractionMath::Vec3 muzzleOffsetMeters{};
        double relativeAim[4]{0,0,0,1};bool retainedAim=false;
        int contactSocket=-1;
        float contactCurl=.65f;
        ContactPose contact{};
        bool wristRelativeAim=false;
        ContactPose renderGrip{};
        ContactPose triggerContact{};
        float triggerTrackingPoint[3]{};
        bool triggerTrackingValid=false;
        ContactPose releasedForegripTracking{};
        int triggerHand=-1;
    } attachment[2];
    DWORD tick=0;
    unsigned long ticks=0,accepted=0,rejected=0,supportTicks=0;
    std::uint64_t supportSequence=0;
    Stats diagnostics{};
} session;
HandsAim::Ray lastRays[2]{};
HandsMath::Transform physicalTargets[2]{};bool physicalActive[2]{};
ElevatorTransport::Carrier physicalCarrier{};
float physicalGripAxes[2][9]{};
float physicalPickupDirection[2][3]{};
std::uintptr_t physicalPlayer=0;DWORD physicalTick=0;std::uint32_t physicalCalibration=0;
float lastUp[2][3]{};
std::uintptr_t rayPlayer=0;
DWORD rayTick=0,lastPoseTick=0,aimTick=0;
PDA::DrawGesture pdaGesture;PDA::State pdaState;PDA::Body pdaBody;int pendingPdaHand=-1;std::uintptr_t pendingPdaPlayer=0;DWORD pendingPdaTick=0;
std::uint64_t serial=0;
std::uint64_t nativeSerial=0;
std::uint64_t toolCommandId=0;
int usedDoseType=0,usedDoseHand=-1;
bool gripDown[2]{};
bool reloadBlocked[2]{};
bool nativeReloadPulseActive=false;
std::uintptr_t nativeReloadPulsePlayer=0;std::uint32_t nativeReloadPulseRef=0;
struct ReloadSupportLease {
    std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t calibration=0,ref=0;
    int primary=-1;bool mechanismSeen=false,released=false,buttonMode=false;DWORD releaseTick=0;
} reloadSupport[2];
#ifdef INTERACTION_RUNTIME_TEST
InteractionBridge::ReadState reloadReaderForTests=nullptr;
InteractionRuntime::MechanismReaderForTests mechanismReaderForTests=nullptr;
InteractionRuntime::ManualReloadAuthorizeForTests manualReloadAuthorizeForTests=nullptr;
InteractionRuntime::DualReloadRequestForTests dualReloadRequestForTests=nullptr;
#endif
bool bodyReleaseBlocked[2]{};
bool mineTriggerDown[2]{};
bool mineReleaseBlocked[2]{};
std::uintptr_t arbitrationPlayer=0;
L::Command executing{};
InteractionGame::Item executingItem{};
Session::Attachment executingAttachment{};
InteractionMath::TwoHandState supportFilter;
InteractionMath::Vec3 supportOffset{};
InteractionMath::Vec3 aimSupportOffset{};
std::uint64_t aimSupportSequence=0;
std::uint32_t supportRef=0;
int supportPrimary=-1;
InteractionMath::SupportPose supportPose{};
std::uintptr_t supportPlayer=0;
std::uint64_t supportGeneration=0;
std::uint32_t supportCalibration=0;
DWORD supportAppliedTick=0;
struct HeldSupportContact {
    ContactPose pose{};
    std::uint32_t ref=0,variant=0;
    std::uint64_t sequence=0;
    int owner=-1;
    bool calibrated=false;
    float curl=.65f;
    bool modelSpace=false;
} heldSupportContact;
struct AuthoredSupport {
    std::uintptr_t player=0;
    std::uint64_t generation=0;
    std::uint32_t ref=0;
    int type=-1;
    InteractionMath::SupportPose pose{};
    std::uint32_t variant=0;
    bool relativeToAttacher=false;
} authoredSupport;

struct CalibratedHand {
    std::uintptr_t player=0;std::uint32_t ref=0;DWORD tick=0;
    HandsMath::Transform native{},visual{};
    float curl=.65f,elbow=0;
    bool valid=false,owner=false;
    WeaponGrip::Frame weapon{};int socket=0;bool triggerFinger=false,liveTuned=false;
} calibratedHands[2];
struct SolvedContacts {
    std::uintptr_t player=0;std::uint64_t generation=0;std::uint32_t ref=0,calibration=0;
    DWORD tick=0;int owner=-1;WeaponGrip::Frame weapon{};HandsMath::Transform visualOwner{};
    ContactPose hands[2]{};
    HandsMath::Transform visual[2]{};bool finalized=false;
    ContactPose renderGrip{};
    ContactPose renderedModelGrip{};
    HandsMath::Transform nativeOwner{};
    float muzzleDistance=0;
    bool weaponGeometry=false;
    std::uint32_t variant=0;
    HandsAim::ForegripModel foregrip{};
    float supportErrorCm=-1;
} solvedContacts;
WeaponGrip::Frame RenderedGripFrame(const SolvedContacts& contacts){
    auto frame=contacts.weapon;
    HandsMath::Transform renderedGrip{};
    if(PlaceContact(contacts.renderedModelGrip,contacts.weapon,renderedGrip)){
        std::memcpy(frame.origin,renderedGrip.position,sizeof(frame.origin));
        std::memcpy(frame.basis,renderedGrip.rotation,sizeof(frame.basis));
    }else WeaponGrip::Point(contacts.weapon,contacts.renderGrip.point,scale,frame.origin);
    return frame;
}
bool ModelForegrip(const SolvedContacts& contacts,int hand,const AuthoredSupport* native,HandsMath::Transform& wrist){
    using Kind=HandsAim::ForegripModel::Kind;
    const auto& model=contacts.foregrip;
    if(model.kind==Kind::None||(!contacts.renderGrip.valid&&!contacts.renderedModelGrip.valid))return false;
    const bool right=hand==Hands::Right;
    auto pose=RightForegripFallback(ForegripLength(contacts.muzzleDistance));
    if(model.kind==Kind::Vertical){
        // Both palms face the same physical accessory, with thumbs up on
        // either side. The wrist rows include the glove's anatomical parity.
        const float axes[]{-1,0,0,0,1,0,0,0,1};
        std::memcpy(pose.axes,axes,sizeof(axes));
    }else if(model.kind==Kind::Handguard){
        // Roll the palm towards the lower side of the handguard. Fingers
        // run mostly forwards, with just enough inward angle to wrap the wood.
        const float axes[]{-.30f,.9539392f,0,.741365f,.233144f,.62932f,-.600334f,-.188796f,.77714596f};
        std::memcpy(pose.axes,axes,sizeof(axes));
    }
    // Compare in the authored left wrist's anatomy. A native pose from a
    // horizontal forend may still be playing when an accessory is fitted.
    bool useNative=false;
    if(native&&native->relativeToAttacher){
        InteractionMath::SupportPose leftFallback{};
        if(!InteractionMath::MirrorSupportPose(pose,leftFallback))return false;
        const auto& axes=native->pose.axes;
        using InteractionMath::Detail::Dot;
        using InteractionMath::Detail::Vof;
        const auto alignment=[&](int row){return Dot(Vof(InteractionMath::Read3(axes+row)),Vof(InteractionMath::Read3(leftFallback.axes+row)));};
        const bool compatible=alignment(0)>=.85&&alignment(6)>=.85&&
            (model.kind!=Kind::Handguard||(axes[0]>=.22f&&axes[6]>=.42f));
        useNative=model.kind==Kind::Frame||compatible;
        if(useNative)pose=native->pose;
    }
    if((useNative?Hands::Left:Hands::Right)!=hand&&!InteractionMath::MirrorSupportPose(pose,pose))return false;
    const auto modelFrame=RenderedGripFrame(contacts);
    const auto approached=HandPalm::Center<InteractionMath::Vec3>(wrist.rotation,wrist.position,scale);
    const float delta[]{approached.x*scale-modelFrame.origin[0],approached.y*scale-modelFrame.origin[1],approached.z*scale-modelFrame.origin[2]};
    float approach[3]{};WeaponGrip::Local(modelFrame,delta,approach);
    const float zero[3]{};
    const auto palmOffset=HandPalm::Center<InteractionMath::Vec3>(pose.axes,zero);
    const float offset[]{palmOffset.x,palmOffset.y,palmOffset.z};
    float palm[]{pose.offsetMeters.x+offset[0],pose.offsetMeters.y+offset[1],pose.offsetMeters.z+offset[2]};
    if(model.kind==Kind::Frame){
        // Whole-frame bounds constrain the hand to real material but do not
        // treat the receiver/stock's overall box center as a foregrip socket.
        for(int a=0;a<3;++a){
            const float center=model.center[a]/scale,extent=model.halfSize[a]/scale;
            if(!std::isfinite(center)||!std::isfinite(extent)||extent<=0)return false;
            palm[a]=std::clamp(palm[a],center-extent,center+extent);
        }
    }else{
        for(int a=0;a<3;++a)palm[a]=model.center[a]/scale;
        // Make the palm touch the outside face instead of centering its wrist inside the mesh.
        const float side=right?1.f:-1.f;
        if(model.kind==Kind::Vertical){
            palm[0]+=side*model.halfSize[0]/scale;
            const float adjustment=std::min(.016f,model.halfSize[1]*.30f/scale);
            palm[1]+=std::clamp(approach[1]/scale-palm[1],-adjustment,adjustment);
        }
        else{
            palm[0]+=side*.36f*model.halfSize[0]/scale;
            palm[1]-=model.halfSize[1]/scale+.007f;
            const float adjustment=std::min(.018f,model.halfSize[2]*.30f/scale);
            palm[2]+=std::clamp(approach[2]/scale-palm[2],-adjustment,adjustment);
        }
    }
    float local[3]{},point[3]{};
    for(int a=0;a<3;++a)local[a]=palm[a]-offset[a];
    WeaponGrip::Point(modelFrame,local,scale,point);
    return InteractionMath::PlaceSupportPose(pose,InteractionMath::Read3(modelFrame.basis),
        InteractionMath::Read3(modelFrame.basis+3),InteractionMath::Read3(point),wrist);
}
bool CalibratedAttachment(std::uintptr_t player,int hand,std::uint32_t ref,float offset[3],float basis[9],void*) {
    if(hand<0||hand>1)return false;
    AcquireSRWLockShared(&stateLock);const auto pose=calibratedHands[hand];ReleaseSRWLockShared(&stateLock);
    return pose.valid&&pose.owner&&pose.player==player&&pose.ref==ref&&GetTickCount()-pose.tick<=100&&
        WeaponGrip::AttachmentDelta(pose.visual,pose.native,offset,basis);
}
bool CalibratedPose(std::uintptr_t player,int hand,float* curl,float* elbow,bool* triggerFinger,void*) {
    if(hand<0||hand>1||!curl||!elbow||!triggerFinger)return false;
    AcquireSRWLockShared(&stateLock);const auto pose=calibratedHands[hand];ReleaseSRWLockShared(&stateLock);
    AcquireSRWLockShared(&stateLock);const bool pda=session.player==player&&(session.pdaMask&(1u<<hand))&&GetTickCount()-session.tick<=100;ReleaseSRWLockShared(&stateLock);
    AcquireSRWLockShared(&stateLock);const bool wire=session.player==player&&session.wireReady&&GetTickCount()-session.tick<=100;ReleaseSRWLockShared(&stateLock);
    if(pda||wire){*curl=.65f;*elbow=0;*triggerFinger=false;return true;}
    if(!pose.valid||pose.player!=player||GetTickCount()-pose.tick>100)return false;
    *curl=pose.curl;*elbow=pose.elbow;*triggerFinger=pose.triggerFinger;return true;
}
bool HandFresh(const Hands::Hand& hand,DWORD now) {
    return hand.inputValid&&hand.pose.positionValid&&hand.pose.orientationValid&&now-hand.pose.tick<=100&&
        std::isfinite(hand.grip)&&hand.grip>=0&&hand.grip<=1.05f&&
        std::isfinite(hand.trigger)&&hand.trigger>=0&&hand.trigger<=1.05f;
}
bool Fresh(const Sample& value,DWORD now) {
    return value.enabled&&value.focused&&value.calibrated&&value.frame.present&&value.frame.mounted&&
        value.frame.head.positionValid&&value.frame.head.orientationValid&&
        now-value.frame.tick<=100&&now-value.frame.head.tick<=100;
}
struct GripLevels {unsigned known=0,pressed=0;};
GripLevels ReadGripLevels(const Sample& value,DWORD now){
    GripLevels out{};
    if(!value.focused||!value.calibrated||!value.frame.present||!value.frame.mounted||now-value.frame.tick>100)return out;
    for(unsigned h=0;h<2;++h){
        const auto& hand=value.frame.hands[h];
        if(!hand.inputValid||!std::isfinite(hand.grip)||hand.grip<0||hand.grip>1.05f)continue;
        out.known|=1u<<h;
        if(hand.grip>=gripRelease)out.pressed|=1u<<h;
    }
    return out;
}
// The player update can stop throughout a map or briefing. Keep the first
// valid Grip level on return, even if another input sample arrives first.
struct UtilityReturn {std::uint32_t sequence=0;bool open=false;GripLevels grips{};} utilityReturn;
bool HostageStickValid(const Hands::TrackingFrame& frame,unsigned hand,DWORD now){
    // The stick is still usable while its controller's position is occluded.
    return frame.hands[hand].inputValid&&now-frame.tick<=100;
}
HostageLogic::V HostagePairWalk(const Sample& input,DWORD now){
    const auto& stick=input.frame.hands[Hands::Left].stick;
    if(!input.controlsArmed||!HostageStickValid(input.frame,Hands::Left,now)||
       !std::isfinite(stick[0])||!std::isfinite(stick[1])||
       std::hypot(stick[0],stick[1])<=HostageWalk::MoveDeadzone)return {};
    return {std::clamp(stick[0],-1.f,1.f),0,std::clamp(stick[1],-1.f,1.f)};
}
float HostagePairTurn(const Sample& input,DWORD now) {
    const auto& hand=input.frame.hands[Hands::Right];
    const float axis=hand.stick[0];
    return !input.pairTurnRearm&&input.turnArmed&&HostageStickValid(input.frame,Hands::Right,now)&&
        !(hand.buttons&4u)&&std::isfinite(axis)&&std::fabs(axis)>HostageWalk::TurnDeadzone?std::clamp(axis,-1.f,1.f):0.f;
}
void DualReload(const InteractionGame::Context& context,const Sample& input,bool allowed,bool busy,DWORD now){
    static ReloadButton::Gesture button[2];
    static std::uint32_t pendingRef[2]{};
    static DWORD pressedAt[2]{};
    static std::uintptr_t player=0;
    static std::uint64_t scene=0;
    static std::uint32_t calibration=0;
    if(player!=context.player||scene!=context.sceneGeneration||calibration!=input.calibration){
        for(unsigned h=0;h<2;++h){button[h]={};pendingRef[h]=0;}
        player=context.player;scene=context.sceneGeneration;calibration=input.calibration;
    }
    const bool reloadButtons=features.buttonReload||OptionsBridge::Current().immersiveReload;
    // Separate held refs are authoritative. A firearm configured for a
    // foregrip can still occupy just one slot while the other hand has a gun.
    const bool dual=allowed&&reloadButtons&&context.hand[0].ref&&context.hand[1].ref&&
        context.hand[0].ref!=context.hand[1].ref&&ItemPolicy::Firearm(context.hand[0].type)&&ItemPolicy::Firearm(context.hand[1].type);
    for(unsigned h=0;h<2;++h){
        const auto ref=context.hand[h].ref;
        const auto& hand=input.frame.hands[h];
        const bool fresh=dual&&hand.inputValid&&now-input.frame.tick<=100;
        if(!fresh||ref!=pendingRef[h]||now-pressedAt[h]>350)pendingRef[h]=0;
        if(button[h].Tick(ref,context.sceneGeneration,false,fresh,(hand.buttons&ReloadButton::Mask(h))!=0,false,now).eject){
            pendingRef[h]=ref;pressedAt[h]=now;
        }
    }
    if(!dual||busy||(!pendingRef[0]&&!pendingRef[1]))return;
    using Request=BOOL(__cdecl*)(std::uint32_t,std::uint32_t,unsigned);
#ifdef INTERACTION_RUNTIME_TEST
    const Request request=dualReloadRequestForTests;
#else
    const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
    const auto request=module?reinterpret_cast<Request>(GetProcAddress(module,"BloodMoneyReload_RequestDualReload")):nullptr;
#endif
    if(request)for(unsigned h=0;h<2;++h)if(pendingRef[h]&&request(static_cast<std::uint32_t>(context.player),pendingRef[h],h)){
        pendingRef[h]=0;break;
    }
}
L::Vec3 Metres(const float* position) {return {position[0]/scale,position[1]/scale,position[2]/scale};}
L::Vec3 Axis(const float* value) {return {value[0],value[1],value[2]};}
L::Pose PoseOf(const InteractionGame::Transform& value) {
    return {Metres(value.position),Axis(value.basis),Axis(value.basis+3)};
}
L::Vec3 ChestCenter(const L::Pose& chest) {
    const auto& f=chest.forward;const auto& u=chest.up;
    const L::Vec3 r{u.y*f.z-u.z*f.y,u.z*f.x-u.x*f.z,u.x*f.y-u.y*f.x};
    const auto& o=config.chestOffset;
    return {chest.position.x+r.x*o.x+u.x*o.y+f.x*o.z,
            chest.position.y+r.y*o.x+u.y*o.y+f.y*o.z,
            chest.position.z+r.z*o.x+u.z*o.y+f.z*o.z};
}
L::Item ItemOf(const InteractionGame::Item& item) {
    L::Item value{};value.ref=item.valid?item.ref:0;
    value.position=Metres(item.world.position);value.pickable=item.pickable;
    value.embedded=item.embedded;value.weapon=item.weapon;
    value.stowable=item.stowable;value.twoHanded=item.twoHanded;value.pickableHandsMask=item.pickupHands;
    value.shoulderItem=ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size);
    if(item.type==ItemPolicy::FiberWire){value.twoHanded=true;value.preferredPrimary=Hands::Right;value.extended=false;value.gripSockets=false;}
    value.consumable=item.ammo||item.inventoryOnly||(item.carryToInventory&&!item.inInventory);value.ammunition=item.ammo;
    value.pickupRadius=item.pickupReach;
    value.weaponPickup=item.pickupReach>0&&item.weapon&&ItemPolicy::Firearm(item.type);
    if(value.weaponPickup)std::copy_n(item.weaponPickupScore,2,value.weaponPickupScore);
    value.extended=item.extended;value.grabEnd=Metres(item.grabEnd);value.gripSockets=item.gripSockets;
    return value;
}
bool ReloadOwnership(InteractionBridge::State& out) {
#ifdef INTERACTION_RUNTIME_TEST
    if(reloadReaderForTests)return reloadReaderForTests(&out)&&out.bytes==sizeof(out)&&out.version==InteractionBridge::Version&&out.enabled;
#endif
    const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
    if(!module)return false;
    const auto read=reinterpret_cast<InteractionBridge::ReadState>(GetProcAddress(module,"BloodMoneyReload_GetInteractionState"));
    return read&&read(&out)&&out.bytes==sizeof(out)&&out.version==InteractionBridge::Version&&out.enabled;
}
unsigned ReloadMechanismHands(std::uint32_t player){
#ifdef INTERACTION_RUNTIME_TEST
    if(mechanismReaderForTests)return mechanismReaderForTests(player);
#endif
    const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
    using Reader=std::uint32_t(__cdecl*)(std::uint32_t);
    const auto read=module?reinterpret_cast<Reader>(GetProcAddress(module,"BloodMoneyReload_MechanismHands")):nullptr;
    return read?read(player)&3u:0u;
}
bool ReloadBlocksForegrip(std::uint32_t player,std::uint32_t ref){
    if(!ref)return false;
    const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
    using Reader=BOOL(__cdecl*)(std::uint32_t,std::uint32_t);
    const auto read=module?reinterpret_cast<Reader>(GetProcAddress(module,"BloodMoneyReload_BlockForegrip")):nullptr;
    return read&&read(player,ref);
}
bool AttachmentLocal(InteractionMath::Vec3 offset,const float axes[9],float local[3]) {
    // Glacier identity rows are forward/up/right; result is wrist x/y/z.
    const float identity[9]{0,0,1,0,1,0,1,0,0};float forward[3]{},up[3]{};
    if(!HandsWeaponGrip::WorldAxes(axes,identity,forward,up))return false;
    using namespace InteractionMath::Detail;
    V f{},u{},r{};InteractionMath::Vec3 converted{};
    if(!Frame(InteractionMath::Read3(forward),InteractionMath::Read3(up),f,u,r)||
       !Float(Scale(Local(Vof(offset),r,u,f),scale),converted))return false;
    InteractionMath::Write3(converted,local);return true;
}
void AttachmentWorld(const float local[3],const float basis[9],float world[3]) {
    for(int a=0;a<3;++a)world[a]=local[0]*basis[6+a]+local[1]*basis[3+a]+local[2]*basis[a];
}
void Produce(const InteractionGame::Context& context,InteractionGame::Command& command,void*) {
    RuntimeCost::Scope totalCost(costs[ProduceCost]);
    if(arbitrationPlayer!=context.player){arbitrationPlayer=context.player;reloadBlocked[0]=reloadBlocked[1]=false;reloadSupport[0]=reloadSupport[1]={};
        bodyReleaseBlocked[0]=bodyReleaseBlocked[1]=false;mineTriggerDown[0]=mineTriggerDown[1]=false;
        mineReleaseBlocked[0]=mineReleaseBlocked[1]=false;}
    const auto pdaScene=context.sceneGeneration?context.sceneGeneration:context.generation;
    const DWORD now=GetTickCount();if(pdaState.player!=context.player||pdaState.scene!=pdaScene){pdaGesture={};pdaBody={};}Sample current{};
    AcquireSRWLockShared(&stateLock);current=sample;ReleaseSRWLockShared(&stateLock);
    const bool wheelOpen=NativeContextMenu::QuickInventoryActive();
    const bool nativeMenuActive=NativeContextMenu::Active()||wheelOpen;
    const auto contextGrip=NativeContextMenu::ClaimedGrips();
    static std::uint32_t quickRetainedRef[2]{};
    static std::uintptr_t quickGripPlayer=0;
    static std::uint64_t quickGripScene=0;
    if(quickGripPlayer!=context.player||quickGripScene!=pdaScene){
        quickGripPlayer=context.player;quickGripScene=pdaScene;
        quickRetainedRef[0]=quickRetainedRef[1]=0;
    }
    bool reloadButtonFresh[2]{},reloadButtonDown[2]{};
    for(unsigned h=0;h<2;++h){
        const auto& hand=current.frame.hands[h];
        reloadButtonFresh[h]=hand.inputValid&&now-current.frame.tick<=100;
        reloadButtonDown[h]=reloadButtonFresh[h]&&!(contextGrip.mask&(1u<<h))&&(h&&features.buttonReload&&!OptionsBridge::Current().immersiveReload?
            current.pouchButton.reload:(hand.buttons&ReloadButton::Mask(h))!=0);
    }
    if(nativeMenuActive){
        for(unsigned h=0;h<2;++h)if(!wheelOpen||!ItemPolicy::SelfUse(context.hand[h].type))current.fireDown[h]=false;
        current.throwDown=false;current.reloadArmed=false;
        for(auto& hand:current.frame.hands){hand.trigger=0;hand.buttons&=~0x303u;}
    }
    HandsMath::Transform requested[2]{};bool requestedActive[2]{};float gripAxes[2][9]{};Session previous{};CalibratedHand profilePoses[2]{};
    AcquireSRWLockShared(&stateLock);
    const bool physicalFresh=physicalPlayer==context.player&&physicalCalibration==current.calibration&&now-physicalTick<=100;
    if(physicalFresh)for(int h=0;h<2;++h){requested[h]=physicalTargets[h];requestedActive[h]=physicalActive[h];}
    std::memcpy(gripAxes,physicalGripAxes,sizeof(gripAxes));previous=session;
    profilePoses[0]=calibratedHands[0];profilePoses[1]=calibratedHands[1];
    ReleaseSRWLockShared(&stateLock);
    L::Snapshot snapshot{};snapshot.generation=context.generation;snapshot.playerId=context.player;
    snapshot.sceneGeneration=context.sceneGeneration;
    snapshot.valid=context.supported;snapshot.gameplay=context.gameplay;snapshot.busy=context.busy;
    L::Input input{};input.sampleTimeMs=now;input.frameId=++serial;input.calibrationGeneration=current.calibration;
    input.enabled=Enabled()&&current.enabled;
    if(GripEditor::Open())input.enabled=false;input.focused=current.focused;input.trackingValid=Fresh(current,now);
    input.poseAgeMs=now-current.frame.tick;
    {RuntimeCost::Scope cost(costs[LootCost]);NpcLoot::Tick(context,input.enabled&&input.focused);}
    input.chest=PoseOf(context.headWorld);
    input.chest.forward=Axis(context.bodyWorld.basis);input.chest.up=Axis(context.bodyWorld.basis+3);
    // The actor root supplies translation/floor, not a head-follow yaw. Native
    // body yaw follows even head-only turns for culling and cannot identify hips.
    float pocketFloor[3]{},nativeRoot[9]{};
    std::memcpy(pocketFloor,context.bodyWorld.position,sizeof(pocketFloor));
    const auto rootReader=[](auto at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    float actorFloor[3]{};
    if(ReadActorWorldRoot(context.player,rootReader,nativeRoot,actorFloor))std::memcpy(pocketFloor,actorFloor,sizeof(pocketFloor));
    input.pocketFrameValid=context.bodyWorld.valid&&PouchControls::BodyFrame(context.bodyWorld.basis,pocketFloor,scale,input.pocketFrame);
    VROptions::PlayerView anchor{};
    const bool havePocketMapping=current.neutralHead.positionValid&&current.neutralHead.orientationValid&&ReadPlayerView(&anchor)&&
       anchor.referenceTick==current.neutralHead.tick;
    if(havePocketMapping){
        float eye[3]{},origin[3]{},delta[3]{},yaw=0,forward[3]{},up[3]{};
        std::memcpy(eye,anchor.position,sizeof(eye));
        for(unsigned a=0;a<3;++a)origin[a]=current.neutralHead.position[a]+anchor.trackingOrigin[a];
        if(HorizontalHeadDisplacement(anchor.basis,current.neutralHead.rotation,origin,current.frame.head.position,scale,delta)){
            for(unsigned a=0;a<3;++a)eye[a]+=delta[a];
            input.chest.position=Metres(eye);}
        HandsMath::Transform heading{};
        if(TrackingReference::Heading(current.frame.head.rotation,yaw)){
            TrackingReference::Yaw(yaw,heading.rotation);
            if(HandsMath::ControllerAim(anchor.basis,current.neutralHead.rotation,heading,forward,up)){
                input.chest.forward=Axis(forward);input.chest.up=Axis(up);}}
    }
    bool pocketHeadingMapped=false;
    if(pocketInspectionLock){
        const float pitch=std::atan2(current.frame.head.rotation[5],std::hypot(current.frame.head.rotation[2],current.frame.head.rotation[8]));
        PouchControls::HeadingSample tracked{};tracked.tick=current.frame.tick;tracked.calibration=current.calibration;
        tracked.valid=input.trackingValid&&TrackingReference::Heading(current.frame.head.rotation,tracked.headYaw);
        tracked.pitch=pitch;std::memcpy(tracked.head,current.frame.head.position,sizeof(tracked.head));
        tracked.support=previous.player==context.player&&
            (previous.output.hand[0].state==L::State::Support||previous.output.hand[1].state==L::State::Support);
        for(unsigned h=0;h<2;++h){
            tracked.handValid[h]=HandFresh(current.frame.hands[h],now);
            std::memcpy(tracked.hand[h],current.frame.hands[h].pose.position,sizeof(tracked.hand[h]));
        }
        const bool headingValid=pouchHeading.Tick(tracked);
        if(input.pocketFrameValid&&headingValid&&havePocketMapping){
            HandsMath::Transform heading{};float forward[3]{},up[3]{};
            TrackingReference::Yaw(pouchHeading.Yaw(),heading.rotation);
            // This mapping compensates native HMD-follow and applies stick yaw
            // exactly once, just like the controller poses themselves.
            if(HandsMath::ControllerAim(anchor.basis,current.neutralHead.rotation,heading,forward,up)){
                const float n=std::hypot(forward[0],forward[2]);
                if(std::isfinite(n)&&n>.01f){
                    input.pocketFrame.forward={forward[0]/n,0,forward[2]/n};input.pocketFrame.up={0,1,0};
                    pocketHeadingMapped=true;
                    pouchInspection.Apply(input.pocketFrame,context.player,pdaScene,current.calibration,pitch,
                        pocketAnchorHeight>0?pocketAnchorHeight:current.frame.head.position[1],
                        anchor.trackingOrigin,anchor.basis,current.neutralHead.rotation,true);
                }
            }
        }
    }
    if(config.pockets.confirmation&&!config.pockets.sidePouches)input.pocketFrame.position=input.chest.position;
    const auto chest=ChestCenter(input.chest);
    if(config.pockets.confirmation){
        for(unsigned h=0;h<2;++h)if(current.frame.hands[h].inputValid&&now-current.frame.tick<=100&&
            (current.frame.hands[h].buttons&(h?1u:0x100u)))input.storageConfirmMask|=1u<<h;
        if(current.pouchConsumeA){
            input.storageConfirmMask&=~2u;
            if(context.hand[Hands::Right].ref&&current.pouchButton.stow)input.storageConfirmMask|=2u;
        }
    }
    input.storageConfirm=input.storageConfirmMask!=0;
    InteractionBridge::State reload{};const bool reloadActive=ReloadOwnership(reload)&&reload.player==context.player;
    const unsigned mechanismHands=reloadActive?ReloadMechanismHands(static_cast<std::uint32_t>(context.player)):0u;
    bool reservedHands[2]{};
    input.legacyStorageFull=!config.pockets.enabled&&context.stored[0].valid&&context.stored[1].valid;
    const unsigned priorGripOwners=previous.bodies.ownedMask|previous.props.grip.ownedMask|
        previous.hostage.grip.ownedMask|previous.pdaMask;
    for(int h=0;h<2;++h) {
        snapshot.hand[h]=ItemOf(context.hand[h]);snapshot.holstered[h]=ItemOf(context.holstered[h]);
        input.hand[h]=PoseOf(context.wristWorld[h]);
        input.foregripAllowed[h]=!reloadActive||!ReloadBlocksForegrip(static_cast<std::uint32_t>(context.player),context.hand[1-h].ref);
        input.pocketHandValid[h]=context.wristWorld[h].valid;
        if(input.pocketHandValid[h])input.pocketHand[h]=HandPalm::Center<L::Vec3>(context.wristWorld[h].basis,context.wristWorld[h].position,scale);
        input.handValid[h]=HandFresh(current.frame.hands[h],now)&&context.wristWorld[h].valid;
        const auto& shoulder=current.shoulder[h];
        input.behindHead[h]=shoulder.ref&&shoulder.ref==context.hand[h].ref&&shoulder.inside&&now-shoulder.tick<=240;
        // Proximity follows the controller target BEFORE anatomical IK clamping.
        // Native ownership/drop still uses the verified post-IK game geometry.
        if(physicalFresh&&requestedActive[h]){input.hand[h].position=Metres(requested[h].position);
            // Storage and reload both use HandPalm::Center of the final
            // wrist. Mixing raw wrist and solved palm shifts contact by 4.4cm.
            input.aim[h]=Axis(requested[h].rotation);input.aimValid[h]=true;
            if(rayPlayer==context.player&&now-rayTick<=100&&lastRays[h].active)input.aim[h]=Axis(lastRays[h].direction);
            if(!context.hand[h].ref){
                const auto pointing=Axis(context.pickupDirection[h]);
                if(std::hypot(pointing.x,pointing.y,pointing.z)>.5f)input.aim[h]=pointing;
            }
        }
        if(context.hand[h].type==ItemPolicy::FiberWire)snapshot.hand[h].position=input.hand[h].position;
        const auto& buttons=current.frame.hands[h];
        // A fresh grip-up is authoritative even if its optical pose is lost.
        // Missing input itself cannot manufacture a release from zeroed data.
        input.freshGrip[h]=buttons.inputValid&&now-current.frame.tick<=100&&std::isfinite(buttons.grip)&&buttons.grip>=0&&buttons.grip<=1.05f;
        if(input.freshGrip[h])gripDown[h]=buttons.grip>=(gripDown[h]?gripRelease:gripPress);
        const auto& oldGrip=previous.output.hand[h];
        const auto& held=context.hand[h];
        const bool wheelItem=(context.quickGripHands&(1u<<h))!=0;
        const bool longWeapon=ItemPolicy::LongWeapon(held.type,held.weapon,held.twoHanded,held.size);
        const bool physicalOwner=held.ref&&(wheelItem||gripDown[h]||
            (oldGrip.controlled&&oldGrip.ref==held.ref)||quickRetainedRef[h]==held.ref);
        const bool keepExistingGrip=(priorGripOwners&(1u<<h))||oldGrip.state==L::State::Support||physicalOwner;
        const bool quickBlocks=(contextGrip.mask&(1u<<h))&&!keepExistingGrip;
        // Let the open wheel consume Grip-up for short items and cases.
        // Once it closes, the actual Grip level owns the hand again.
        quickRetainedRef[h]=contextGrip.selected&&physicalOwner&&
            (!longWeapon||ItemPolicy::Briefcase(held.type)||ItemPolicy::LargeMelee(held.type))?held.ref:0;
        if(wheelItem&&!input.freshGrip[h])input.handValid[h]=false;
        const bool protectedResume=(context.resumeProtectedHands&(1u<<h))!=0;
        input.gripDown[h]=gripDown[h]||protectedResume;
        if(quickRetainedRef[h])input.gripDown[h]=true;
        else if(quickBlocks&&!protectedResume)input.gripDown[h]=false;
        input.claimEquipped[h]=wheelItem&&input.freshGrip[h];
        if(contextGrip.selected)input.behindHead[h]=false;
        if(!contextGrip.selected&&input.freshGrip[h]&&current.ears[h].inside&&
           (input.behindHead[h]||(!context.hand[h].ref&&input.handValid[h])))input.earSlot[h]=current.ears[h].slot;
        // Native Silverballer/loadout selection and binocular selection equip
        // physical items. Open grip releases them even on their first frame.
        if(!wheelItem&&context.hand[h].valid&&(ItemPolicy::Binocular(context.hand[h].type)||
           (context.hand[h].type==2&&!(previous.player==context.player&&previous.generation==context.generation&&
             previous.output.hand[h].ref==context.hand[h].ref&&previous.output.hand[h].controlled)))&&
           input.handValid[h]&&buttons.inputValid&&!input.gripDown[h])input.forceDrop[h]=true;
        const auto reloadPoint=config.pockets.sharedPouch?L::StoragePoint(input,h):input.hand[h].position;
        const float point[]{reloadPoint.x,reloadPoint.y,reloadPoint.z};
        bool reserved=reloadActive&&InteractionBridge::Reserved(reload,h,point,now);
        if(!reserved&&reloadActive&&(reload.candidateMask&(1u<<h))&&physicalFresh&&requestedActive[h]){
            const auto wrist=input.hand[h].position;const float tracked[]{wrist.x,wrist.y,wrist.z};
            reserved=InteractionBridge::Reserved(reload,h,tracked,now);
        }
        if(!reserved&&reloadActive&&config.pockets.enabled&&input.pocketHandValid[h]&&
           PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets)>=0){
            const auto palm=L::StoragePoint(input,h);const float pocketPoint[]{palm.x,palm.y,palm.z};
            reserved=InteractionBridge::Reserved(reload,h,pocketPoint,now);
        }
        reservedHands[h]=reserved;
        auto& resume=reloadSupport[h];
        const bool ownerButtonDown=reloadButtonDown[1-h];
        const bool leaseFresh=input.enabled&&input.focused&&input.trackingValid&&input.handValid[h]&&reloadButtonFresh[1-h]&&
            context.supported&&context.gameplay&&!context.busy&&!nativeMenuActive&&!current.inventorySelecting;
        if(!leaseFresh||!input.gripDown[h]||snapshot.hand[h].ref||
           (resume.ref&&(resume.player!=context.player||resume.generation!=context.generation||resume.calibration!=current.calibration||
            resume.primary!=1-h||context.hand[1-h].ref!=resume.ref)))resume={};
        if(!resume.ref&&leaseFresh&&reserved&&previous.player==context.player&&previous.generation==context.generation&&
           previous.output.hand[h].state==L::State::Support&&previous.output.hand[h].ref==context.hand[1-h].ref&&context.hand[1-h].twoHanded){
            resume.player=context.player;resume.generation=context.generation;resume.calibration=current.calibration;
            resume.ref=context.hand[1-h].ref;resume.primary=1-h;resume.buttonMode=ownerButtonDown;
        }
        if(resume.ref){
            if(mechanismHands&(1u<<h))resume.mechanismSeen=true;
            const bool finished=resume.buttonMode?!ownerButtonDown:resume.mechanismSeen&&!(mechanismHands&(1u<<h));
            if(finished&&!resume.released){resume.released=true;resume.releaseTick=now;}
            if((resume.released&&resume.buttonMode&&ownerButtonDown)||(resume.released&&now-resume.releaseTick>250))resume={};
        }
        if(reserved)reloadBlocked[h]=true;
        else if(input.handValid[h]&&!input.gripDown[h])reloadBlocked[h]=false;
        if(input.handValid[h]&&!input.gripDown[h])bodyReleaseBlocked[h]=false;
        if(input.handValid[h]&&!input.gripDown[h])mineReleaseBlocked[h]=false;
        input.grabAllowed[h]=!quickBlocks&&!reserved&&!reloadBlocked[h]&&!bodyReleaseBlocked[h]&&!mineReleaseBlocked[h];
        if(snapshot.hand[h].twoHanded&&rayPlayer==context.player&&now-rayTick<=100&&lastRays[h].active) {
            const auto f=Axis(lastRays[h].direction);const auto p=Metres(context.wristWorld[h].position);
            snapshot.hand[h].position=p;
            snapshot.hand[h].grabEnd={p.x+f.x*supportForward,p.y+f.y*supportForward,p.z+f.z*supportForward};
            snapshot.hand[h].extended=true;snapshot.hand[h].gripSockets=true;
            if(authoredSupport.player==context.player&&authoredSupport.generation==context.generation&&
               authoredSupport.ref==snapshot.hand[h].ref&&authoredSupport.type==context.hand[h].type&&physicalFresh){
                float local[3]{},world[3]{};
                auto native=authoredSupport.pose;
                if(h==Hands::Left)InteractionMath::MirrorSupportPose(authoredSupport.pose,native);
                if(AttachmentLocal(native.offsetMeters,gripAxes[h],local)){
                    AttachmentWorld(local,context.wristWorld[h].basis,world);
                    snapshot.hand[h].grabEnd={p.x+world[0]/scale,p.y+world[1]/scale,p.z+world[2]/scale};
                }
            }
        }
        if(snapshot.hand[h].ref&&previous.player==context.player&&previous.generation==context.generation&&
           previous.attachment[h].ref==snapshot.hand[h].ref&&physicalFresh){
            float local[3]{},offset[3]{};
            if(AttachmentLocal(previous.attachment[h].muzzleOffsetMeters,gripAxes[h],local)){
                const auto& tuned=profilePoses[h];
                const bool compensated=tuned.valid&&tuned.owner&&tuned.ref==snapshot.hand[h].ref&&tuned.player==context.player&&now-tuned.tick<=100;
                AttachmentWorld(local,compensated?tuned.native.rotation:context.wristWorld[h].basis,offset);
                auto wrist=Metres(context.wristWorld[h].position);const auto delta=Metres(offset);
                if(compensated){const auto handle=Metres(tuned.weapon.origin);wrist={handle.x-delta.x,handle.y-delta.y,handle.z-delta.z};}
                snapshot.hand[h].position=wrist;
                // A handle pickup stores an attachment with zero displacement.
                // It must not collapse the fore-end pickup span to one point.
                if(delta.x*delta.x+delta.y*delta.y+delta.z*delta.z>.000001f){
                    snapshot.hand[h].grabEnd={wrist.x+delta.x,wrist.y+delta.y,wrist.z+delta.z};snapshot.hand[h].extended=true;
                    snapshot.hand[h].gripSockets=snapshot.hand[h].twoHanded;
                }
            }
        }
        WeaponGrip::Profile profile{};
        if(GripEditor::LegacyUI()&&snapshot.hand[h].ref&&context.hand[h].twoHanded&&ItemPolicy::Firearm(context.hand[h].type)&&
           GripEditor::Profile(context.hand[h].type,profile,solvedPose.weaponVariant[h])&&rayPlayer==context.player&&now-rayTick<=100&&lastRays[h].active){
            WeaponGrip::Frame weapon{};
            if(WeaponGrip::Basis(lastRays[h].direction,lastUp[h],weapon)){
                const auto old=previous.attachment[h];
                const int contact=old.ref==snapshot.hand[h].ref&&old.contactSocket>=0?old.contactSocket:
                    old.ref==snapshot.hand[h].ref&&(old.muzzleOffsetMeters.x*old.muzzleOffsetMeters.x+old.muzzleOffsetMeters.y*old.muzzleOffsetMeters.y+old.muzzleOffsetMeters.z*old.muzzleOffsetMeters.z>.01f)?1:0;
                const auto& pose=profile.sockets[contact].hands[h];float local[3]{},delta[3]{};
                for(int a=0;a<3;++a)local[a]=profile.sockets[contact].position[a]+pose.offset[a];
                WeaponGrip::Vector(weapon,local,delta);
                for(int a=0;a<3;++a)weapon.origin[a]=context.wristWorld[h].position[a]-delta[a]*scale;
                const auto& calibrated=profilePoses[h];
                if(calibrated.valid&&calibrated.player==context.player&&calibrated.ref==snapshot.hand[h].ref&&now-calibrated.tick<=100){
                    weapon=calibrated.weapon;for(int a=0;a<3;++a)weapon.origin[a]+=context.wristWorld[h].position[a]-calibrated.visual.position[a];
                }
                float p[3]{},q[3]{};WeaponGrip::Point(weapon,profile.sockets[contact].position,scale,p);
                WeaponGrip::Point(weapon,profile.sockets[1-contact].position,scale,q);
                snapshot.hand[h].position=Metres(p);snapshot.hand[h].grabEnd=Metres(q);
                snapshot.hand[h].extended=snapshot.hand[h].gripSockets=true;
                snapshot.hand[h].gripRadius=profile.sockets[contact].radius;
                snapshot.hand[h].otherGripRadius=profile.sockets[1-contact].radius;
            }
        }
    }
    // Socket identity follows the part of the gun, never the controller-to-gun
    // displacement retained by a handoff. The latter can be nonzero at BOTH
    // contacts, including after ownership returns to the trigger.
    for(int h=0;h<2;++h)if(snapshot.hand[h].ref&&snapshot.hand[h].twoHanded&&ItemPolicy::Firearm(context.hand[h].type)){
        const auto ref=snapshot.hand[h].ref;WeaponGrip::Frame frame{};bool valid=false;
        const bool freshContact=solvedContacts.player==context.player&&solvedContacts.generation==context.generation&&
            solvedContacts.ref==ref&&solvedContacts.owner==h&&now-solvedContacts.tick<=100;
        if(freshContact){frame=solvedContacts.weapon;valid=true;}
        else if(profilePoses[h].valid&&profilePoses[h].owner&&profilePoses[h].ref==ref&&profilePoses[h].player==context.player&&now-profilePoses[h].tick<=100){frame=profilePoses[h].weapon;valid=true;}
        if(!valid)continue;
        const auto& attachment=previous.attachment[h];const int owned=attachment.ref==ref&&attachment.contactSocket==1?1:0;
        WeaponGrip::Profile profile{};
        float point[2][3]{};
        bool exactVariant=false;
        const bool configured=GripEditor::Profile(context.hand[h].type,profile,freshContact?solvedContacts.variant:0,&exactVariant);
        const int foregripHand=owned?h:1-h;
        const bool nativeForegrip=features.nativeSupportGrip&&authoredSupport.player==context.player&&authoredSupport.generation==context.generation&&
            authoredSupport.ref==ref&&authoredSupport.type==context.hand[h].type&&(!freshContact||authoredSupport.variant==solvedContacts.variant);
        if(configured){
            for(int i=0;i<2;++i){float local[3]{};WeaponGrip::WristPoint(profile,i?1-owned:owned,i?1-h:h,local);WeaponGrip::Point(frame,local,scale,point[i]);}
        }else{
            float foregrip[3]{0,0,supportForward};
            if(nativeForegrip){foregrip[0]=(foregripHand==Hands::Right?-1.f:1.f)*authoredSupport.pose.offsetMeters.x;foregrip[1]=authoredSupport.pose.offsetMeters.y;foregrip[2]=authoredSupport.pose.offsetMeters.z;}
            const float handle[3]{};WeaponGrip::Point(frame,owned?foregrip:handle,scale,point[0]);WeaponGrip::Point(frame,owned?handle:foregrip,scale,point[1]);
        }
        HandsMath::Transform modelWrist{};
        const bool modelGrip=freshContact&&!exactVariant&&ModelForegrip(solvedContacts,foregripHand,nativeForegrip?&authoredSupport:nullptr,modelWrist);
        if(modelGrip){
            GripEditor::TuneForegrip(context.hand[h].type,foregripHand,frame,scale,modelWrist,solvedContacts.variant);
            std::memcpy(point[owned?0:1],modelWrist.position,sizeof(modelWrist.position));
        }else if(freshContact&&!exactVariant&&solvedContacts.weaponGeometry&&(!configured||!ForegripOnWeapon(profile,foregripHand,solvedContacts.muzzleDistance))){
            const auto fallback=RightForegripFallback(ForegripLength(solvedContacts.muzzleDistance));
            const float local[]{foregripHand==Hands::Right?fallback.offsetMeters.x:-fallback.offsetMeters.x,
                fallback.offsetMeters.y,fallback.offsetMeters.z};
            float offset[3]{},attacher[3]{};WeaponGrip::Vector(frame,local,offset);
            const float* anchor=solvedContacts.nativeOwner.position;
            if(solvedContacts.renderGrip.valid){WeaponGrip::Point(frame,solvedContacts.renderGrip.point,scale,attacher);anchor=attacher;}
            for(int a=0;a<3;++a)point[owned?0:1][a]=anchor[a]+offset[a]*scale;
        }
        // The acquisition zone must follow the same authored fore-end as
        // the visual palm, even when an old manual profile is still enabled.
        if(!modelGrip&&!exactVariant&&nativeForegrip&&(!configured||!WeaponGrip::HasWristPose(profile.sockets[1].hands[foregripHand]))){
             auto pose=authoredSupport.pose;
             if(foregripHand!=Hands::Right||InteractionMath::MirrorSupportPose(authoredSupport.pose,pose)){
                const float local[]{pose.offsetMeters.x,pose.offsetMeters.y,pose.offsetMeters.z};float offset[3]{};
                WeaponGrip::Vector(frame,local,offset);const float* anchor=frame.origin;float attacher[3]{};
                 if(freshContact)anchor=solvedContacts.nativeOwner.position;
                if(freshContact&&authoredSupport.relativeToAttacher&&solvedContacts.renderGrip.valid){
                    WeaponGrip::Point(frame,solvedContacts.renderGrip.point,scale,attacher);anchor=attacher;
                }
                float wristPosition[3]{};for(int a=0;a<3;++a)wristPosition[a]=anchor[a]+offset[a]*scale;
                HandsMath::Transform wrist{};
                if(InteractionMath::PlaceSupportPose(pose,InteractionMath::Read3(frame.basis),
                    InteractionMath::Read3(frame.basis+3),InteractionMath::Read3(wristPosition),wrist)){
                    GripEditor::TuneForegrip(context.hand[h].type,foregripHand,frame,scale,wrist,authoredSupport.variant);
                    std::memcpy(point[owned?0:1],wrist.position,sizeof(wrist.position));
                }
            }
        }
         if(owned){
             if(attachment.contact.valid)WeaponGrip::Point(frame,attachment.contact.point,scale,point[0]);
             if(attachment.triggerHand==1-h&&attachment.triggerContact.valid){
                 WeaponGrip::Point(frame,attachment.triggerContact.point,scale,point[1]);
                 // Bounded arms can move the whole rifle away from tracking.
                 // The same trigger hand can reach its recorded controller point;
                 // the displayed hand still snaps to the actual trigger socket.
                 if(physicalFresh&&requestedActive[1-h]&&attachment.triggerTrackingValid){
                     float tracking[3]{};WeaponGrip::Point(frame,attachment.triggerTrackingPoint,scale,tracking);
                     if(NearSupportWrist(tracking,requested[1-h].position)&&!NearSupportWrist(point[1],requested[1-h].position))
                         std::memcpy(point[1],tracking,sizeof(point[1]));
                 }
             }
         }
        if(!owned&&attachment.ref==ref&&attachment.releasedForegripTracking.valid&&physicalFresh&&requestedActive[1-h]){
            float tracking[3]{};WeaponGrip::Point(frame,attachment.releasedForegripTracking.point,scale,tracking);
            if(NearSupportWrist(tracking,requested[1-h].position)&&!NearSupportWrist(point[1],requested[1-h].position))
                std::memcpy(point[1],tracking,sizeof(point[1]));
        }
        // Side bolts sit behind the handguard. Keep the capture zone away
        // from the receiver; the solved grip still uses the native fore-end.
        const bool sideBolt=reloadActive&&!owned&&ReloadProfiles::SideAction(context.hand[h].type);
        if(sideBolt)for(unsigned a=0;a<3;++a)point[1][a]+=frame.basis[a]*.035f*scale;
        snapshot.hand[h].position=Metres(point[0]);snapshot.hand[h].grabEnd=Metres(point[1]);snapshot.hand[h].extended=snapshot.hand[h].gripSockets=true;
        if(!GripEditor::LegacyUI()){snapshot.hand[h].gripRadius=.07f;snapshot.hand[h].otherGripRadius=sideBolt?std::min(config.supportRadius,.14f):config.supportRadius;}
    }
    // R for a rifle must wait until the independent left item is dropped.
    // A real grip release is required before that hand can pick anything up.
    unsigned worldPickupHands=0;
    for(unsigned h=0;h<2;++h)if(input.handValid[h]&&!snapshot.hand[h].ref&&
        !(input.gripDown[1-h]&&L::HeldForegripContact(snapshot.hand[1-h],input.hand[h].position,input.aim[h],input.aimValid[h])))
        for(std::size_t i=0;i<context.candidateCount;++i){const auto& native=context.candidates[i];
            if(!native.valid||!native.pickable||native.inInventory||!(native.pickupHands&(1u<<h)))continue;
            const bool firearm=native.weapon&&ItemPolicy::Firearm(native.type)&&native.pickupReach>0;
            if(firearm?native.weaponPickupScore[h]>=0:
                InteractionFocus::PreferWorld(input.hand[h].position,input.aim[h],ItemOf(native).position,
                    std::min(1.6f,native.pickupReach>0?native.pickupReach:config.pickupRadius))){
                worldPickupHands|=1u<<h;break;
            }
        }
    // Only a free hand in an active empty-receiver belt reach can preempt a
    // pointed world item. Recheck the current pose against the published zone.
    unsigned priorityMagazineHands=0;
    if(reloadActive)for(unsigned h=0;h<2;++h)if(input.handValid[h]&&!snapshot.hand[h].ref){
        const auto p=input.hand[h].position;
        const float wrist[]{p.x,p.y,p.z};
        if(InteractionBridge::PriorityMagazine(reload,h,wrist,now)){
            priorityMagazineHands|=1u<<h;
            worldPickupHands&=~(1u<<h);
            reservedHands[h]=reloadBlocked[h]=true;
            input.grabAllowed[h]=false;
        }
    }
    // Otherwise a pointed pickup beats the supply candidate, while a held
    // item or charging handle still owns its hand.
    if(reloadActive&&(worldPickupHands&~reload.ownedMask)){
        auto mechanism=reload;mechanism.zones[0]={};
        for(unsigned h=0;h<2;++h)if(reservedHands[h]&&(worldPickupHands&~reload.ownedMask&(1u<<h))){
            const auto point=input.hand[h].position,palm=L::StoragePoint(input,h);
            const float wrist[]{point.x,point.y,point.z},storage[]{palm.x,palm.y,palm.z};
            if(!InteractionBridge::Reserved(mechanism,h,wrist,now)&&!InteractionBridge::Reserved(mechanism,h,storage,now)){
                reservedHands[h]=false;reloadBlocked[h]=false;
                input.grabAllowed[h]=!(contextGrip.mask&(1u<<h))&&!bodyReleaseBlocked[h]&&!mineReleaseBlocked[h];
            }
        }
    }
    unsigned pouchContactHands=0;
    if(config.pockets.enabled)for(unsigned h=0;h<2;++h)
        if(!((worldPickupHands|priorityMagazineHands)&(1u<<h))&&input.handValid[h]&&input.pocketHandValid[h]&&PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets)>=0)
            pouchContactHands|=1u<<h;
    // At the ammunition source, an empty hand must not accidentally become
    // the other weapon's support/receiving grip before Reload can draw a clip.
    if(reloadActive)for(unsigned h=0;h<2;++h)if((pouchContactHands&(1u<<h))&&!snapshot.hand[h].ref&&
        snapshot.hand[1-h].ref&&ItemPolicy::Firearm(context.hand[1-h].type))input.grabAllowed[h]=false;
    bool storedAvailable=false;
    for(const auto& stored:context.stored)storedAvailable=storedAvailable||(stored.valid&&stored.stowable);
    if(storedAvailable)for(unsigned h=0;h<2;++h){
        const int slot=PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets);
        if(!(contextGrip.mask&(1u<<h))&&(pouchContactHands&(1u<<h))&&!snapshot.hand[h].ref&&slot>=0&&context.stored[slot].valid&&context.stored[slot].stowable&&
           (!config.pockets.confirmation||(input.storageConfirmMask&(1u<<h)))&&!(reloadActive&&(reload.ownedMask&(1u<<h)))){
            input.grabAllowed[h]=true;reloadBlocked[h]=false;
        }
    }
    for(unsigned h=0;h<2;++h){auto& resume=reloadSupport[h];const auto& gun=snapshot.hand[1-h];
        const unsigned occupied=previous.bodies.ownedMask|previous.props.grip.ownedMask|previous.hostage.grip.ownedMask|previous.pdaMask;
        if((contextGrip.mask&(1u<<h))||!resume.ref||!resume.mechanismSeen||!resume.released||reloadButtonDown[1-h]||reservedHands[h]||
           (reloadActive&&(reload.ownedMask&(1u<<h)))||(occupied&(1u<<h))||bodyReleaseBlocked[h]||mineReleaseBlocked[h]||
           snapshot.hand[h].ref||!input.handValid[h]||!input.handValid[1-h]||!input.gripDown[h]||!input.gripDown[1-h]||
           gun.ref!=resume.ref||!gun.twoHanded||!gun.extended||!gun.gripSockets)continue;
        const auto p=input.hand[h].position,q=gun.grabEnd;const float radius=gun.otherGripRadius>0?gun.otherGripRadius:config.supportRadius;
        const float squared=(p.x-q.x)*(p.x-q.x)+(p.y-q.y)*(p.y-q.y)+(p.z-q.z)*(p.z-q.z);
        if(squared>radius*radius)continue;
        input.supportResumeRef[h]=resume.ref;input.grabAllowed[h]=true;reloadBlocked[h]=false;resume={};
    }
    SceneAmmoBridge::Frame ammoFrame{};ammoFrame.tick=now;ammoFrame.player=static_cast<std::uint32_t>(context.player);
    ammoFrame.gameplay=context.gameplay&&context.supported&&!context.busy&&input.enabled&&input.focused&&input.trackingValid;
    ammoFrame.head.valid=ammoFrame.gameplay;ammoFrame.preferredPickupHands=worldPickupHands;
    const auto chestRight=L::Vec3{input.chest.up.y*input.chest.forward.z-input.chest.up.z*input.chest.forward.y,input.chest.up.z*input.chest.forward.x-input.chest.up.x*input.chest.forward.z,input.chest.up.x*input.chest.forward.y-input.chest.up.y*input.chest.forward.x};
    const L::Vec3 headAxes[]{input.chest.forward,input.chest.up,chestRight};
    for(unsigned a=0;a<3;++a){ammoFrame.head.basis[a*3]=headAxes[a].x;ammoFrame.head.basis[a*3+1]=headAxes[a].y;ammoFrame.head.basis[a*3+2]=headAxes[a].z;}
    ammoFrame.head.position[0]=input.chest.position.x;ammoFrame.head.position[1]=input.chest.position.y;ammoFrame.head.position[2]=input.chest.position.z;
    auto& pocketFrame=ammoFrame.pocketFrame;pocketFrame.valid=input.pocketFrameValid&&ammoFrame.gameplay;
    const auto& pocketPose=input.pocketFrame;const auto pocketRight=L::Vec3{pocketPose.forward.z,0,-pocketPose.forward.x};
    const L::Vec3 pocketAxes[]{pocketPose.forward,pocketPose.up,pocketRight};
    for(unsigned a=0;a<3;++a){pocketFrame.basis[a*3]=pocketAxes[a].x;pocketFrame.basis[a*3+1]=pocketAxes[a].y;pocketFrame.basis[a*3+2]=pocketAxes[a].z;}
    pocketFrame.position[0]=pocketPose.position.x;pocketFrame.position[1]=pocketPose.position.y;pocketFrame.position[2]=pocketPose.position.z;
    const unsigned otherOwners=previous.bodies.ownedMask|previous.props.grip.ownedMask|previous.hostage.grip.ownedMask|previous.pdaMask;
    for(unsigned h=0;h<2;++h){
        const unsigned bit=1u<<h;
        if(!context.hand[h].ref&&input.handValid[h]&&!((otherOwners|contextGrip.mask)&bit))ammoFrame.freeHands|=bit;
        if(input.gripDown[h]&&!(contextGrip.mask&bit))ammoFrame.gripMask|=bit;
    }
    if(storedAvailable)for(unsigned h=0;h<2;++h){
        const int slot=PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets);
        if(!((worldPickupHands|priorityMagazineHands)&(1u<<h))&&slot>=0&&context.stored[slot].valid&&context.stored[slot].stowable)
            ammoFrame.drawHands|=(ammoFrame.freeHands&~(reloadActive?reload.ownedMask:0u))&(1u<<h);
    }
    for(unsigned h=0;h<2;++h)if(snapshot.hand[h].ref&&snapshot.hand[h].stowable&&input.handValid[h])ammoFrame.stowableHands|=1u<<h;
    for(unsigned h=0;h<2;++h){auto& w=ammoFrame.wrist[h];w.valid=context.wristWorld[h].valid&&input.handValid[h];
        std::memcpy(w.basis,context.wristWorld[h].basis,36);for(unsigned a=0;a<3;++a)w.position[a]=context.wristWorld[h].position[a]/scale;}
    for(std::size_t i=0;i<context.candidateCount&&ammoFrame.count<SceneAmmoBridge::Capacity;++i){const auto& a=context.candidates[i];
        if(!a.valid||!a.pickable||!a.ammo||a.inInventory)continue;
        int rounds=0;SIZE_T bytes=0;if(!ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(a.object+0x84),&rounds,4,&bytes)||bytes!=4||rounds<=0||rounds>10000)continue;
        ammoFrame.items[ammoFrame.count++]={a.ref,static_cast<std::uint32_t>(a.object),rounds,a.type};}
    AcquireSRWLockExclusive(&stateLock);
    if(solvedPose.player==context.player&&now-solvedTick<=100)for(unsigned h=0;h<2;++h)if(solvedPose.elbowValid[h]){
        auto& elbow=ammoFrame.elbow[h];elbow.valid=1;elbow.basis[0]=elbow.basis[4]=elbow.basis[8]=1;
        for(unsigned a=0;a<3;++a)elbow.position[a]=solvedPose.elbowPosition[h][a]/scale;}
    sceneAmmoFrame=ammoFrame;ReleaseSRWLockExclusive(&stateLock);
    const bool reloadDrop=!OptionsBridge::Current().immersiveReload&&features.buttonReload&&
        context.hand[Hands::Right].twoHanded&&context.hand[Hands::Left].valid&&
        current.reloadArmed&&Fresh(current,now)&&HandFresh(current.frame.hands[Hands::Right],now)&&
        current.pouchButton.reload;
    if(reloadDrop){input.gripDown[Hands::Left]=false;input.forceDrop[Hands::Left]=true;
        input.grabAllowed[Hands::Left]=false;reloadBlocked[Hands::Left]=true;}
    // A chest draw uses the exact owned instance. Keep world candidates in
    // their real location; only hidden storage slots are located at the chest.
    for(unsigned slot=0;slot<2;++slot)if(features.bodyPouches&&context.stored[slot].valid&&context.stored[slot].stowable&&snapshot.candidateCount<L::MaxCandidates) {
        auto item=ItemOf(context.stored[slot]);item.pickable=true;item.position=config.pockets.enabled?PocketZones::Center(L::StorageFrame(input),config.pockets,slot):chest;item.extended=false;
        item.stored=true;item.pickupRadius=config.pockets.enabled?config.pockets.radius:config.chestEnterRadius;
        snapshot.candidates[snapshot.candidateCount++]=item;
    }
    bool floorPreview=false;float floorNearest=config.pickupRadius*config.pickupRadius;
    WeaponGrip::Frame floorFrame{};int floorType=-1;std::uint32_t floorRef=0;WeaponGrip::Profile floorProfile{};
    for(std::size_t i=0;i<context.candidateCount&&snapshot.candidateCount<L::MaxCandidates;++i){
        const auto& native=context.candidates[i];auto item=ItemOf(native);WeaponGrip::Profile profile{};
        if(GripEditor::LegacyUI()&&native.valid&&native.pickable&&native.twoHanded&&ItemPolicy::Firearm(native.type)&&GripEditor::Profile(native.type,profile)){
            WeaponGrip::Frame model{},weapon{};std::memcpy(model.origin,native.world.position,sizeof(model.origin));std::memcpy(model.basis,native.world.basis,sizeof(model.basis));
            if(WeaponGrip::ModelFrame(profile,model,scale,weapon)){
                float p[3]{},q[3]{};WeaponGrip::Point(weapon,profile.sockets[0].position,scale,p);WeaponGrip::Point(weapon,profile.sockets[1].position,scale,q);
                item.position=Metres(p);item.grabEnd=Metres(q);item.extended=item.gripSockets=true;
                item.gripRadius=profile.sockets[0].radius;item.otherGripRadius=profile.sockets[1].radius;
                if(!context.hand[0].ref&&!context.hand[1].ref)for(int h=0;h<2;++h)if(input.handValid[h]){
                    const auto d=L::ItemDistanceSquared(item,input.hand[h].position);
                    if(d<floorNearest){floorNearest=d;floorPreview=true;floorFrame=weapon;floorProfile=profile;floorType=native.type;floorRef=native.ref;}
                }
            }
        }
        snapshot.candidates[snapshot.candidateCount++]=item;
    }
    if(!context.hand[0].ref&&!context.hand[1].ref){
        if(floorPreview)GripEditor::Observe(floorType,floorRef,-1,floorProfile,floorFrame,scale,now,true);
        else GripEditor::Observe(-1,0,-1,{}, {},scale,now,false);
    }
    const bool poseGap=lastPoseTick&&now-lastPoseTick>100;
    unsigned pdaOccupied=previous.bodies.ownedMask|previous.props.grip.ownedMask|previous.hostage.grip.ownedMask;
    for(unsigned h=0;h<2;++h)if(context.hand[h].ref||previous.output.hand[h].state==L::State::Support||(reloadActive&&(reload.ownedMask&(1u<<h))))pdaOccupied|=1u<<h;
    const bool pdaActive=features.pda&&input.enabled&&input.focused&&input.trackingValid&&context.supported&&context.gameplay&&!context.busy&&!current.inventorySelecting&&!GripEditor::Open();
    int pdaRequest=-1;AcquireSRWLockExclusive(&stateLock);
    if(pendingPdaHand>=0&&(pendingPdaPlayer!=context.player||now-pendingPdaTick>2000)){pendingPdaHand=-1;pendingPdaPlayer=0;}
    if(pdaActive&&pendingPdaPlayer==context.player){pdaRequest=pendingPdaHand;pendingPdaHand=-1;pendingPdaPlayer=0;}
    ReleaseSRWLockExclusive(&stateLock);
    const float pdaTriggers[2]{current.frame.hands[0].trigger,current.frame.hands[1].trigger};
    const bool pdaValid[2]{input.handValid[0]&&physicalFresh&&requestedActive[0],input.handValid[1]&&physicalFresh&&requestedActive[1]};
    const unsigned previousPda=pdaState.hand<0?0u:1u<<pdaState.hand;
    const int directRequest=pdaGesture.Tick(pdaActive,pdaValid,input.gripDown,pdaTriggers,pdaOccupied,previousPda,now);
    if(pdaRequest<0)pdaRequest=directRequest;
    PDA::Vec pdaHands[2]{};for(unsigned h=0;h<2;++h){const auto p=input.hand[h].position;pdaHands[h]={p.x,p.y,p.z};}
    const int worldPickup=pdaBody.Pickup(pdaActive,pdaValid,input.gripDown,pdaHands,pdaOccupied);
    if(pdaBody.location!=PDA::Location::Stored)pdaRequest=-1;
    if(worldPickup>=0)pdaRequest=worldPickup;
    if(!features.pda)pdaState={};
    const auto followPda=[&](unsigned h){VRContextUI::Wrist wrist{};
        wrist.valid=pdaValid[h]&&context.wristWorld[h].valid;
        std::memcpy(wrist.basis,context.wristWorld[h].basis,sizeof(wrist.basis));std::memcpy(wrist.position,context.wristWorld[h].position,sizeof(wrist.position));
        VRContextUILogic::Panel pose{};if(VRContextUILogic::DevicePose(wrist,scale,pose)){
            const auto vec=[](const float* p,float divisor){return PDA::Vec{p[0]/divisor,p[1]/divisor,p[2]/divisor};};
            const auto d=PDA::Add(pdaHands[h],{-chest.x,-chest.y,-chest.z});
            const bool pocket=config.pockets.enabled&&input.pocketHandValid[h]&&PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets)>=0;
            pdaBody.Follow({vec(pose.center,scale),vec(pose.right,1),vec(pose.up,1),vec(pose.normal,1)},now,pocket||PDA::Dot(d,d)<config.chestEnterRadius*config.chestEnterRadius);
        }
    };
    // Include the release frame in the pose and velocity history, and check
    // the actual chest distance on that frame before deciding to store.
    if(previousPda&&pdaActive)followPda(previousPda&1?0:1);
    const unsigned pdaMask=features.pda?pdaState.Tick(context.player,pdaScene,pdaActive,pdaValid,input.gripDown,pdaOccupied,pdaRequest):0;
    if(previousPda&&!pdaMask){if(!pdaActive||!pdaValid[previousPda&1?0:1])pdaBody.chestReady=false;pdaBody.Release(now);}
    if(pdaMask&&pdaMask!=previousPda&&pdaActive)followPda(pdaMask&1?0:1);
    pdaBody.Step(now,pdaActive,[&](PDA::Vec a,PDA::Vec b,PDA::Hit& hit){
        const float from[]{a.x*scale,a.y*scale,a.z*scale},to[]{b.x*scale,b.y*scale,b.z*scale};float normal[3]{};
        const bool okay=InteractionGame::SweepPDA(context,from,to,hit.hit,hit.fraction,normal);hit.normal={normal[0],normal[1],normal[2]};return okay;
    });
    for(unsigned h=0;h<2;++h)if((pdaMask|pdaGesture.mask)&(1u<<h))input.grabAllowed[h]=false;
    BodyGrab::Frame bodyFrame{};bodyFrame.player=context.player;
    bodyFrame.generation=static_cast<std::uint32_t>(context.generation);bodyFrame.calibration=current.calibration;bodyFrame.tick=now;
    bodyFrame.enabled=!GripEditor::Open()&&bodyGrabConfigured&&bodyGrabInstalled&&input.enabled;
    bodyFrame.disableNativeDrag=bodyGrabConfigured&&bodyGrabInstalled;
    bodyFrame.gameplay=context.supported&&context.gameplay&&!context.busy&&!poseGap;
    bodyFrame.focused=input.focused&&input.trackingValid;bodyFrame.unitsPerMeter=scale;bodyFrame.radiusMeters=bodyGrabRadius;
    bodyFrame.hidePressed=false; // Explicit choice in NativeContextMenu.
    bool propAvailable[2]{};
    for(int h=0;h<2;++h){
        auto& hand=bodyFrame.hands[h];hand.valid=input.handValid[h]&&physicalFresh&&requestedActive[h];hand.down=input.gripDown[h];
        const auto p=hand.valid?HandPalm::Center<L::Vec3>(requested[h].rotation,requested[h].position,scale):input.hand[h].position;
        hand.position[0]=p.x*scale;hand.position[1]=p.y*scale;hand.position[2]=p.z*scale;
        if(input.aimValid[h]){hand.aim[0]=input.aim[h].x;hand.aim[1]=input.aim[h].y;hand.aim[2]=input.aim[h].z;}
        const bool bodyOwned=(previous.bodies.ownedMask&(1u<<h))!=0;
        hand.available=input.grabAllowed[h]&&!snapshot.hand[h].ref&&(!previous.output.pending||bodyOwned)&&
            (previous.output.hand[h].state==L::State::Empty||(previous.bodies.ownedMask&(1u<<h)));
        // Deliberately touching an item/foregrip wins over a nearby body.
        if(!(previous.bodies.ownedMask&(1u<<h))){
            if(engine.Preview(h,snapshot,input))hand.available=false;
            for(std::size_t i=0;i<snapshot.candidateCount;++i)if(snapshot.candidates[i].pickable&&
                (snapshot.candidates[i].pickableHandsMask&(1u<<h))&&L::ItemDistanceSquared(snapshot.candidates[i],p)<=.20f*.20f)hand.available=false;
            if(snapshot.hand[1-h].ref&&L::ItemDistanceSquared(snapshot.hand[1-h],p)<=config.supportRadius*config.supportRadius)hand.available=false;
        }
        if(h==Hands::Left&&context.hand[Hands::Right].twoHanded&&features.buttonReload&&
           !OptionsBridge::Current().immersiveReload&&(current.frame.hands[Hands::Right].buttons&1u))hand.available=false;
        // An existing prop grip keeps its hand even near an item/body. A
        // native button pickup still takes precedence through the real slot.
        propAvailable[h]=(previous.props.grip.ownedMask&(1u<<h))?
            input.grabAllowed[h]&&!snapshot.hand[h].ref&&previous.output.hand[h].state==L::State::Empty:hand.available;
        if((previous.props.grip.ownedMask|previous.hostage.grip.ownedMask)&(1u<<h))hand.available=false;
    }
    bool disarmAvailable[2]{};
    for(unsigned h=0;h<2;++h)disarmAvailable[h]=bodyFrame.hands[h].available&&bodyFrame.hands[h].valid&&
        !((previous.bodies.ownedMask|previous.props.grip.ownedMask|previous.hostage.grip.ownedMask|
           pdaMask|pdaGesture.mask|(reloadActive?reload.ownedMask:0u))&(1u<<h));
    const unsigned disarmed=PhysicalMelee::Disarm(context,input.enabled&&input.focused&&input.trackingValid&&
        physicalFresh&&!poseGap&&!current.inventorySelecting&&!GripEditor::Open(),input.gripDown,disarmAvailable);
    for(unsigned h=0;h<2;++h)if(disarmed&(1u<<h)){
        bodyFrame.hands[h].available=propAvailable[h]=input.grabAllowed[h]=false;
    }
    {RuntimeCost::Scope cost(costs[BodyTickCost]);BodyGrab::Tick(bodyFrame);}
    const auto gazeClothes=[&](BodyDisposal::Target& target,bool cached=false){
        RuntimeCost::Scope cost(costs[ActionsCost]);
        if(!input.trackingValid||!current.neutralHead.orientationValid||!current.frame.head.orientationValid)return false;
        HandsMath::Transform look{};std::memcpy(look.rotation,current.frame.head.rotation,sizeof(look.rotation));
        float forward[3]{},up[3]{};const auto* basis=anchor.valid?anchor.basis:context.bodyWorld.basis;
        if(!HandsMath::ControllerAim(basis,current.neutralHead.rotation,look,forward,up))return false;
        const float eye[]{input.chest.position.x*scale,input.chest.position.y*scale,input.chest.position.z*scale};
        struct Cached {std::uintptr_t player=0;std::uint64_t generation=0;DWORD tick=0;float eye[3]{},forward[3]{};BodyDisposal::Target target{};bool found=false;};
        static Cached preview;float moved=0,turned=0;
        for(unsigned a=0;a<3;++a){moved+=(eye[a]-preview.eye[a])*(eye[a]-preview.eye[a]);turned+=(forward[a]-preview.forward[a])*(forward[a]-preview.forward[a]);}
        if(cached&&preview.player==context.player&&preview.generation==context.generation&&now-preview.tick<100&&moved<.0025f*scale*scale&&turned<.0025f){
            target=preview.target;return preview.found;}
        const bool found=BodyDisposal::Nearby(context.player,eye,target,2.f*scale,4,forward)||
            BodyDisposal::Nearby(context.player,context.bodyWorld.position,target,1.35f*scale,4);
        if(cached){preview.player=context.player;preview.generation=context.generation;preview.tick=now;preview.target=target;preview.found=found;
            std::memcpy(preview.eye,eye,sizeof(eye));std::memcpy(preview.forward,forward,sizeof(forward));}
        return found;
    };
    BodyDisposal::Target nativeContextTarget{};NativeContextActions::Entry nativeContext{};
    const float contextEye[]{input.chest.position.x*scale,input.chest.position.y*scale,input.chest.position.z*scale};
    const bool disposing=BodyGrab::Snapshot().disposalAvailable;
    bool nativeContextAvailable=!disposing&&
        BodyDisposal::ContextHint(context.player,contextEye,2.75f*scale,nativeContextTarget,nativeContext);
    if(!nativeContextAvailable&&!disposing&&bodyFrame.gameplay&&input.trackingValid&&context.bodyWorld.valid){
        struct HatchPreview {std::uintptr_t player=0;std::uint64_t scene=0;DWORD tick=0;float point[3]{};
            BodyDisposal::Target target{};NativeContextActions::Entry entry{};};
        static HatchPreview hatch;
        float point[]{context.bodyWorld.position[0],context.bodyWorld.position[1]+2.5f*scale,context.bodyWorld.position[2]};
        if(hatch.player!=context.player||hatch.scene!=context.sceneGeneration||now-hatch.tick>=100||
           std::hypot(point[0]-hatch.point[0],point[1]-hatch.point[1],point[2]-hatch.point[2])>.20f*scale){
            hatch={context.player,context.sceneGeneration,now,{point[0],point[1],point[2]}};
            if(!BodyDisposal::Nearby(context.player,point,hatch.target,std::min(200.f,2.f*scale),32)||
               !BodyDisposal::Caption(context.player,hatch.target,hatch.entry))hatch={context.player,context.sceneGeneration,now,{point[0],point[1],point[2]}};
        }
        if(hatch.entry.command&&BodyDisposal::TargetAvailable(context.player,context.playerRef,hatch.target)){
            nativeContextTarget=hatch.target;nativeContext=hatch.entry;nativeContextAvailable=true;
        }
    }
    static InventoryGrip::Retention inventoryRetention;
    const std::uint32_t equippedRefs[]{context.hand[0].ref,context.hand[1].ref};
    const bool gripValid[]{current.frame.hands[0].inputValid&&now-current.frame.tick<=100,current.frame.hands[1].inputValid&&now-current.frame.tick<=100};
    const unsigned retained=inventoryRetention.Apply(context.player,context.generation,context.inventoryCancelSerial,context.inventoryCancelHeld,
        equippedRefs,input.gripDown,gripValid);
    for(unsigned h=0;h<2;++h)if((retained&~context.quickGripHands)&(1u<<h)){input.gripDown[h]=true;input.forceDrop[h]=false;}
    const auto bodyStats=BodyGrab::Snapshot();
    const auto modifierMask=OptionsBridge::ModifierMask();
    HostageLogic::Frame hostageFrame{};hostageFrame.player=context.player;hostageFrame.generation=context.generation;
    hostageFrame.calibration=current.calibration;hostageFrame.tick=now;
    hostageFrame.preview=VRModifiers::Enabled(modifierMask,VRModifiers::ContextHints,features.contextHints);
    const bool retainingHostage=previous.hostage.grip.ownedMask!=0;
    // List input deliberately sets Sample.enabled=false for ordinary gestures.
    // It must not revoke an existing hostage lease or manufacture grip-up.
    const bool retainingInventory=retainingHostage&&current.inventorySelecting&&current.focused&&current.calibrated&&
        current.frame.present&&current.frame.mounted&&now-current.frame.tick<=100;
    hostageFrame.enabled=(input.enabled||(Enabled()&&retainingInventory))&&!GripEditor::Open()&&(!current.inventorySelecting||retainingHostage);
    // Equipment busy belongs to the free weapon hand, not the captive.
    // Keep physical following active during firing/drawing/reload animations.
    hostageFrame.gameplay=retainingHostage?(context.supported&&context.gameplay&&!poseGap):bodyFrame.gameplay;
    hostageFrame.focused=bodyFrame.focused||retainingInventory;
    const bool hostageMenu=current.inventorySelecting||NativeContextMenu::Active();
    hostageFrame.suspended=retainingHostage&&(hostageMenu||(context.supported&&context.gameplay&&poseGap));
    hostageFrame.playerPosition={context.bodyWorld.position[0]/scale,context.bodyWorld.position[1]/scale,context.bodyWorld.position[2]/scale};
    hostageFrame.eye={context.headWorld.position[0]/scale,context.headWorld.position[1]/scale,context.headWorld.position[2]/scale};
    for(int h=0;h<2;++h){auto& hand=hostageFrame.hands[h];hand.valid=bodyFrame.hands[h].valid;hand.down=gripDown[h];hand.gripFresh=input.freshGrip[h];
        const auto p=input.hand[h].position;hand.position={p.x,p.y,p.z};
        const bool owned=(previous.hostage.grip.ownedMask&(1u<<h))!=0;
        hand.available=owned||(!nativeMenuActive&&propAvailable[h]&&
            !((bodyStats.ownedMask|previous.props.grip.ownedMask|contextGrip.mask)&(1u<<h)));}
    hostageFrame.pairInputValid=retainingHostage&&previous.hostage.nativeMode&&hostageFrame.enabled&&
        hostageFrame.gameplay&&hostageFrame.focused&&!hostageFrame.suspended&&Fresh(current,now);
    hostageFrame.pairPoseGap=retainingHostage&&previous.hostage.nativeMode&&hostageFrame.enabled&&
        context.supported&&context.gameplay&&hostageFrame.focused&&!hostageMenu&&poseGap;
    if(hostageFrame.pairInputValid){
        hostageFrame.movement=HostagePairWalk(current,now);
        hostageFrame.movementValid=hostageFrame.movement.x!=0||hostageFrame.movement.z!=0;
        if(!wheelOpen)hostageFrame.turn=HostagePairTurn(current,now);
    }
    if(retainingHostage){
        if(previous.hostage.nativeMode)for(unsigned h=0;h<2;++h){
            // The owner and the next hand both use tracking before anatomy
            // and contact correction. A solved wrist can still be pinned to
            // the captive when its physical controller has become stale.
            auto& hand=hostageFrame.hands[h];
            hand.valid=physicalFresh&&requestedActive[h];
            if(hand.valid){const auto point=Metres(requested[h].position);hand.position={point.x,point.y,point.z};}
        }
        // Map either hand before choosing a handoff, even on frames where
        // the current hand pose solver did not publish a result.
        if(anchor.valid&&anchor.referenceTick==current.neutralHead.tick&&Fresh(current,now)){
            double mapping[9]{};float origin[3]{},headDelta[3]{};
            for(unsigned a=0;a<3;++a)origin[a]=current.neutralHead.position[a]+anchor.trackingOrigin[a];
            const auto* head=current.frame.head.position;
            if(HandsMath::TrackingToWorld(anchor.basis,current.neutralHead.rotation,mapping)&&
               HorizontalHeadDisplacement(anchor.basis,current.neutralHead.rotation,origin,current.frame.head.position,scale,headDelta)){
                const auto trackedAxis=[&](const Hands::Pose& pose,unsigned axis,float sign){
                    float direction[3]{};
                    for(unsigned a=0;a<3;++a)for(unsigned k=0;k<3;++k)
                        direction[a]+=sign*float(mapping[a*3+k])*pose.rotation[k*3+axis];
                    return HostageLogic::V{direction[0],direction[1],direction[2]};
                };
                hostageFrame.look=trackedAxis(current.frame.head,2,-1);
                hostageFrame.eye={(anchor.position[0]+headDelta[0])/scale,(anchor.position[1]+headDelta[1])/scale,(anchor.position[2]+headDelta[2])/scale};
                for(unsigned h=0;h<2;++h)if(HandFresh(current.frame.hands[h],now)){
                    const auto& pose=current.frame.hands[h].pose;
                    float point[3]{};
                    for(unsigned a=0;a<3;++a){point[a]=(anchor.position[a]+headDelta[a])/scale;
                        for(unsigned k=0;k<3;++k)point[a]+=float(mapping[a*3+k])*(pose.position[k]-head[k]);}
                    if(HandsMath::Detail::Finite(point,3)){
                        auto& hand=hostageFrame.hands[h];hand.position={point[0],point[1],point[2]};
                        hand.direction=trackedAxis(pose,2,-1);hand.up=trackedAxis(pose,1,1);hand.valid=true;
                    }
                }
            }
        }
    }
    NativeHostage::Tick(hostageFrame);const auto hostageStats=NativeHostage::Snapshot();
    PropGrip::Frame propFrame{};propFrame.player=context.player;propFrame.generation=bodyFrame.generation;
    propFrame.calibration=current.calibration;propFrame.tick=now;propFrame.scale=scale;
    propFrame.enabled=input.enabled;propFrame.gameplay=bodyFrame.gameplay;propFrame.focused=bodyFrame.focused;
    for(int h=0;h<2;++h){auto& hand=propFrame.hands[h];hand.valid=bodyFrame.hands[h].valid;
        hand.down=input.gripDown[h];hand.available=propAvailable[h]&&!((bodyStats.ownedMask|hostageStats.grip.ownedMask)&(1u<<h))&&!bodyReleaseBlocked[h];
        std::memcpy(hand.pose.position,bodyFrame.hands[h].position,sizeof(hand.pose.position));
        if(hand.valid)std::memcpy(hand.pose.basis,requested[h].rotation,sizeof(hand.pose.basis));}
    PropGrab::Tick(propFrame);const auto propStats=PropGrab::Snapshot();
    bool meleeValid[2]{input.handValid[0],input.handValid[1]};
    const unsigned meleeReserved=bodyStats.ownedMask|propStats.grip.ownedMask|hostageStats.grip.ownedMask|
        pdaMask|pdaGesture.mask|(reloadActive?reload.ownedMask:0u);
    for(unsigned h=0;h<2;++h){
        const auto state=previous.output.hand[h].state;
        const bool supporting=!context.hand[h].ref&&(state==L::State::Support||state==L::State::Receive);
        if((meleeReserved&(1u<<h))||bodyReleaseBlocked[h]||supporting)meleeValid[h]=false;
    }
    PhysicalMelee::Tick(context,current.frame,current.neutralHead,
        input.enabled&&input.focused&&input.trackingValid&&!poseGap&&physicalFresh&&
        !current.inventorySelecting&&!GripEditor::Open(),input.gripDown,meleeValid);
    for(int h=0;h<2;++h){
        if(((previous.bodies.ownedMask|previous.props.grip.ownedMask|previous.hostage.grip.ownedMask)&(1u<<h))&&
           !((bodyStats.ownedMask|propStats.grip.ownedMask|hostageStats.grip.ownedMask)&(1u<<h))&&input.gripDown[h])
            bodyReleaseBlocked[h]=true;
        if(((bodyStats.ownedMask|propStats.grip.ownedMask|hostageStats.grip.ownedMask)&(1u<<h))||bodyReleaseBlocked[h])input.grabAllowed[h]=false;
    }
    if(poseGap) {
        auto paused=input;paused.trackingValid=false;engine.Tick(snapshot,paused);input.frameId=++serial;
        AcquireSRWLockExclusive(&stateLock);
        for(int h=0;h<2;++h)if(!HandsAim::ScopedReady(context.player,h))sample.fireArmed[h]=sample.fireDown[h]=false;
        ReleaseSRWLockExclusive(&stateLock);
    }
    lastPoseTick=now;
    bool placeMine[2]{};
    bool useLeftDetonator=false;
    int doseHand=-1;
    for(int h=0;h<2;++h){
        const bool down=current.fireDown[h]&&current.fireReference[h]==context.hand[h].ref;
        const bool pressed=down&&!mineTriggerDown[h];mineTriggerDown[h]=down;
        const bool heldUse=pressed&&!poseGap&&input.trackingValid&&input.handValid[h]&&input.gripDown[h]&&
            context.gameplay&&context.supported&&!context.busy&&context.hand[h].valid;
        if(heldUse&&h==Hands::Left&&context.hand[h].type==ItemPolicy::Detonator)useLeftDetonator=true;
        if(heldUse&&gripDown[h]&&doseHand<0&&ItemPolicy::SelfUse(context.hand[h].type))doseHand=h;
        if(pressed&&!poseGap&&input.trackingValid&&input.handValid[h]&&context.gameplay&&context.supported&&!context.busy&&
           context.hand[h].valid&&context.hand[h].type==ItemPolicy::Bomb&&input.grabAllowed[h]&&
           InteractionGame::CanPlaceMine(context,h)){
            // Air presses leave the ownership engine entirely untouched. A
            // real surface uses its normal acknowledged release transaction.
            placeMine[h]=true;input.forceDrop[h]=true;input.gripDown[h]=false;input.grabAllowed[h]=false;
        }
    }
    // Disposal starts an authored native action in this safe phase. Do not
    // commit an item operation from the now-obsolete pre-action pose.
    if(bodyStats.disposals!=previous.bodies.disposals)input.trackingValid=false;
    if(GripEditor::Open())input.trackingValid=false;
    bool supplyPriority=false;
    if(config.pockets.enabled&&reloadActive)for(unsigned h=0;h<2;++h)
        if(!(worldPickupHands&(1u<<h))&&!(ammoFrame.drawHands&(config.pockets.confirmation?input.storageConfirmMask:3u)&(1u<<h))&&!snapshot.hand[h].ref&&input.handValid[h]&&input.gripDown[h]&&
           PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),PocketZones::Supply(config.pockets))>=0)supplyPriority=true;
    if(nativeMenuActive){
        input.storageConfirmMask&=~1u;input.storageConfirm=input.storageConfirmMask!=0;ammoFrame.drawHands&=~1u;
        AcquireSRWLockExclusive(&stateLock);sceneAmmoFrame.drawHands&=~1u;ReleaseSRWLockExclusive(&stateLock);
    }
    InteractionGame::Item menuItem{};int menuHand=-1;
    const bool menuPickup=InteractionGame::ReadMenuPickup(context,menuItem,menuHand);
    if(menuPickup&&snapshot.hand[menuHand].ref){input.forceDrop[menuHand]=true;input.gripDown[menuHand]=false;}
    auto output=engine.Tick(snapshot,input);
    if(previous.player!=context.player||previous.sceneGeneration!=pdaScene)shoulderFeedback[0]=shoulderFeedback[1]={};
    for(unsigned h=0;h<2;++h){
        const auto& ear=current.ears[h];
        const bool observed=current.frame.hands[h].pose.positionValid&&now-ear.trackedAt<=100&&input.trackingValid;
        // The reload module owns the cue for props and ammo packs in its grip.
        if(observed&&ear.inside&&reloadActive&&(reload.ownedMask&(1u<<h)))shoulderFeedback[h].Consume(ear.slot);
        const auto slot=input.earSlot[h];
        const bool available=slot>=0&&slot<2&&!poseGap&&!output.paused&&!output.pending&&
            !nativeMenuActive&&!current.inventorySelecting;
        unsigned ready=0;
        if(available){
            if(input.gripDown[h]&&input.behindHead[h]&&L::ShoulderStowable(snapshot.hand[h],slot)&&!input.forceDrop[h])ready=snapshot.hand[h].ref;
            else if(!snapshot.hand[h].ref&&input.grabAllowed[h]&&!input.gripDown[h]&&
                (snapshot.holstered[slot].pickableHandsMask&(1u<<h)))ready=snapshot.holstered[slot].ref;
        }
        if(shoulderFeedback[h].Update(ear.inside?ear.slot:-1,observed,ready))
            MeleeAudio::PlayInventoryCue(h,MeleeAudio::InventoryCue::AmmoReach);
    }
    if(menuPickup&&!output.paused&&!output.pending&&!output.command.valid&&!snapshot.hand[menuHand].ref){
        output.command=engine.PickupFromMenu(snapshot,input,ItemOf(menuItem),menuHand);output.pending=output.command.valid;
    }
    if(nativeMenuActive)output.hand[Hands::Left].stowReady=false;
    bool wireReady=false;
    for(unsigned h=0;h<2;++h)if(context.hand[h].ref&&context.hand[h].type==ItemPolicy::FiberWire){const auto other=1-h;
        const bool support=(output.hand[other].state==L::State::Support||output.hand[other].state==L::State::Receive)&&output.hand[other].ref==context.hand[h].ref;
        const auto delta=InteractionMath::Vec3{input.hand[h].position.x-input.hand[other].position.x,input.hand[h].position.y-input.hand[other].position.y,input.hand[h].position.z-input.hand[other].position.z};
        wireReady=!output.paused&&!output.pending&&ImmersiveToolLogic::WireReady(input.gripDown[h],input.gripDown[other],support,
            input.handValid[h],input.handValid[other],float(std::sqrt(delta.x*delta.x+delta.y*delta.y+delta.z*delta.z)));
    }
    InteractionGame::UpdateWireVisual(context,wireReady);
    PickupOutlineBridge::Frame outline{};outline.tick=now;
    outline.enabled=VRModifiers::Enabled(modifierMask,VRModifiers::PickupOutline,outlineConfigured)&&!output.paused&&!output.pending;
    outline.color=outlineColor;outline.widthPixels=outlineWidth;
    const InteractionGame::Item* preview[2]{};
    bool previewed[2]{};
    const auto pickupPreview=[&](unsigned h)->const InteractionGame::Item*{
        if(previewed[h])return preview[h];
        previewed[h]=true;
        const auto ref=engine.Preview(h,snapshot,input);
        for(std::size_t i=0;ref&&i<context.candidateCount;++i){
            const auto& item=context.candidates[i];
            if(item.ref==ref&&item.valid&&item.pickable&&item.world.valid){preview[h]=&item;break;}
        }
        return preview[h];
    };
    const auto previewAction=[&](unsigned h,BodyDisposal::Target& target,unsigned type=0){
        RuntimeCost::Scope cost(costs[ActionsCost]);
        struct Cached {std::uintptr_t player=0;std::uint64_t generation=0;DWORD tick=0;float position[3]{},forward[3]{};BodyDisposal::Target target{};bool found=false;};
        static Cached cache[2][2];auto& c=cache[h][type==4];float distance=0;
        for(unsigned a=0;a<3;++a){const float d=requested[h].position[a]-c.position[a];distance+=d*d;}
        const float forward[]{input.aim[h].x,input.aim[h].y,input.aim[h].z};float turn=0;for(unsigned a=0;a<3;++a)turn+=(forward[a]-c.forward[a])*(forward[a]-c.forward[a]);
        if(c.player!=context.player||c.generation!=context.generation||now-c.tick>=100||distance>.05f*.05f*scale*scale||turn>.0025f){
            c.player=context.player;c.generation=context.generation;c.tick=now;
            std::memcpy(c.position,requested[h].position,sizeof(c.position));
            std::memcpy(c.forward,forward,sizeof(forward));c.found=BodyDisposal::Nearby(context.player,c.position,c.target,1.25f*scale,type,input.aimValid[h]?forward:nullptr);
        }
        target=c.target;return c.found;
    };
    if(outline.enabled)for(unsigned h=0;h<2;++h){
        if(!input.handValid[h]||!input.grabAllowed[h])continue;
        const auto* item=pickupPreview(h);
        if(!item||(h&&outline.items[0].ref==item->ref))continue;
        outline.items[h].ref=item->ref;outline.items[h].object=static_cast<std::uint32_t>(item->object);
        std::memcpy(outline.items[h].basis,item->world.basis,sizeof(item->world.basis));
        std::memcpy(outline.items[h].position,item->world.position,sizeof(item->world.position));
    }
    if(outline.enabled)for(unsigned h=0;h<2;++h)if(output.hand[h].stowReady&&output.hand[h].controlled)
        InteractionGame::ReadOutline(output.hand[h].ref,outline.items[h]);
    VRContextUI::Frame ui{};ui.tick=now;ui.units=scale;ui.carrierRef=ElevatorTransport::current.previous.ref;
    std::memcpy(ui.carrierPosition,ElevatorTransport::current.previous.position,sizeof(ui.carrierPosition));float uiFocusScore=1e30f;
    ui.enabled=input.enabled&&input.focused&&input.trackingValid&&!output.paused&&!output.pending&&context.supported&&context.gameplay&&!context.busy;
    // The shipped wire owns its stretched string and handle OwnDraw meshes.
    // A failed native asset lookup must not add a second overlay string.
    ui.wireValid=0;
    static DryFireHint::Tracker dryFire[2];
    DryFireHint::Need reloadHint[2]{};
    const bool immersiveReload=OptionsBridge::Current().immersiveReload;
    for(unsigned h=0;h<2;++h){
        const auto& item=context.hand[h];
        auto need=DryFireHint::Need::None;
        if(ui.enabled&&input.handValid[h]&&item.valid&&item.weapon&&item.object&&ItemPolicy::Firearm(item.type)){
            constexpr unsigned ammoOffset=0x94,chamberOffset=0x98,reloadOffset=0xA1,chamberingOffset=0xA2;
            unsigned char ammo[chamberingOffset-ammoOffset+1]{};
            SIZE_T bytes=0;
            if(ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<const void*>(item.object+ammoOffset),
                                 ammo,sizeof(ammo),&bytes)&&bytes==sizeof(ammo)&&ammo[chamberOffset-ammoOffset]<=1){
                int rounds=0;
                std::memcpy(&rounds,ammo,sizeof(rounds));
                const bool cylinder=ReloadProfiles::ForType(item.type).mechanism==ReloadLogic::Mechanism::Revolver;
                const bool needsChamber=item.type!=26&&ReloadProfiles::EjectsCartridgeCase(item.type,false);
                const bool chambered=cylinder?rounds>0:ammo[chamberOffset-ammoOffset]!=0;
                need=DryFireHint::FromAmmo(rounds,chambered,
                    ammo[reloadOffset-ammoOffset]||ammo[chamberingOffset-ammoOffset],needsChamber);
            }
        }
        reloadHint[h]=dryFire[h].Tick(context.player,item.ref,need,ui.enabled&&input.handValid[h],
            current.frame.hands[h].trigger,now);
    }
    ui.pdaHand=pdaMask?(pdaMask&1u?0:1):-1;
    ui.pdaLocation=static_cast<unsigned>(pdaBody.location);ui.pdaStowReady=pdaBody.chestReady;
    if(features.pda&&pdaBody.location!=PDA::Location::Stored){auto& world=ui.pdaWorld;world.valid=1;
        const auto& p=pdaBody.pose;const PDA::Vec axes[]{p.normal,p.up,p.right};
        for(unsigned a=0;a<3;++a){world.basis[a*3]=axes[a].x;world.basis[a*3+1]=axes[a].y;world.basis[a*3+2]=axes[a].z;}
        world.position[0]=p.position.x*scale;world.position[1]=p.position.y*scale;world.position[2]=p.position.z*scale;
        if(pdaBody.location==PDA::Location::World){
            const float eye[]{input.chest.position.x*scale,input.chest.position.y*scale,input.chest.position.z*scale};
            bool occluded=false;float fraction=1,normal[3]{};
            if(InteractionGame::SweepPDA(context,eye,world.position,occluded,fraction,normal)&&occluded&&fraction<.98f)world.valid=0;
        }
    }
    ui.wristHUD=0;ui.contextHints=VRModifiers::Enabled(modifierMask,VRModifiers::ContextHints,features.contextHints);
    if(ui.enabled){
        const auto read=[](std::uintptr_t at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
        ui.vitalsValid=VRContextUILogic::Vitals(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)),context.player,read,ui.health,ui.alarm);
        for(unsigned h=0;h<2;++h){auto& wrist=ui.wrist[h];
            wrist.valid=physicalFresh&&requestedActive[h]&&context.wristWorld[h].valid;
            if(wrist.valid){std::memcpy(wrist.basis,context.wristWorld[h].basis,sizeof(wrist.basis));std::memcpy(wrist.position,context.wristWorld[h].position,sizeof(wrist.position));}
        }
        for(unsigned h=0;h<2;++h){InteractionGame::DisplayItem info{};
            if(context.hand[h].ref)ui.item[h].type=std::max(0,context.hand[h].type);
            if(InteractionGame::ReadDisplayItem(context,h,info)){
                ui.item[h].type=info.type;ui.item[h].ammo=info.ammo;ui.item[h].reserve=info.reserve;
                std::memcpy(ui.item[h].name,info.name,sizeof(info.name));
            }
        }
        // The action menu consumes Y in this frame. Publish the labels with
        // the regular item cards and let the menu's reveal gate their draw.
        for(unsigned h=0;h<2;++h)if(context.holstered[h].ref&&ui.item[h].type<0&&!(meleeReserved&(1u<<h))&&
            InteractionGame::ReadHolsterName(context,h,ui.item[h].name))ui.holsterMask|=1u<<h;
        if(config.pockets.enabled&&!config.pockets.sharedPouch&&input.pocketFrameValid&&config.pockets.hints){
            for(unsigned slot=0;slot<2;++slot){auto& card=ui.sidePouch[slot];
                const auto center=PocketZones::Center(L::StorageFrame(input),config.pockets,slot);card.valid=1;
                card.position[0]=center.x*scale;card.position[1]=center.y*scale;card.position[2]=center.z*scale;
                for(unsigned h=0;h<2;++h)if(input.handValid[h]&&input.pocketHandValid[h]&&
                    !(worldPickupHands&(1u<<h))&&PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets)==int(slot))card.hovered|=1u<<h;
                if(context.stored[slot].valid)InteractionGame::ReadItemName(context,context.stored[slot].ref,card.itemName);
                card.state=card.hovered?VRContextUI::PouchState::Contact:VRContextUI::PouchState::Idle;
                for(unsigned h=0;h<2;++h)if((card.hovered&(1u<<h))&&output.hand[h].stowReady)card.state=VRContextUI::PouchState::Ready;
                const auto& feedback=pocketFeedback[slot];
                if(feedback.player==context.player&&feedback.scene==pdaScene&&now-feedback.tick<1000)
                    card.state=feedback.accepted?VRContextUI::PouchState::Stored:VRContextUI::PouchState::Refused;
            }
        }
        for(unsigned h=0;features.weaponAmmoCards&&h<2;++h)if(context.hand[h].valid&&ItemPolicy::Firearm(context.hand[h].type)&&
            ui.item[h].ammo>=0&&ui.item[h].reserve>=0&&ui.wrist[h].valid){
            auto& card=ui.weaponAmmo[h];card.valid=1;card.ammo=ui.item[h].ammo;card.reserve=ui.item[h].reserve;
            for(unsigned a=0;a<3;++a)card.position[a]=ui.wrist[h].position[a];
            card.position[0]+=(h?1.f:-1.f)*.10f*scale*input.pocketFrame.forward.z;
            card.position[2]-=(h?1.f:-1.f)*.10f*scale*input.pocketFrame.forward.x;
            card.position[1]+=.065f*scale;
        }
        if(ui.pdaHand>=0){auto& own=ui.item[ui.pdaHand];own={};own.type=0x201;lstrcpyW(own.name,L"ICA PDA");}
        BodyGrab::Hint body{};
        const auto previewBody=[&](){RuntimeCost::Scope cost(costs[BodyPreviewCost]);return BodyGrab::Preview(bodyFrame,body);};
        if(bodyStats.ownedMask&&previewBody()){
            ui.hint.ref=body.ref;std::memcpy(ui.hint.position,body.position,sizeof(body.position));ui.hint.position[1]+=.18f*scale;
            ui.hint.primary=VRContextUI::Action::Release;
            ui.hint.nativeOwner=bodyStats.ownedMask&1u?1:2;ui.hint.key[0]=VRContextUI::Key::ReleaseGrip;
        }else{
            float best=1e30f;
            for(unsigned h=0;h<2;++h)if(const auto* selected=pickupPreview(h)){
                    const auto& item=*selected;
                    const auto pick=ItemOf(item);
                    const auto distance=L::ItemDistanceSquared(pick,input.hand[h].position);
                    if(distance>=best)continue;best=distance;
                    uiFocusScore=InteractionFocus::Score(input.hand[h].position,input.aim[h],pick.position,config.pickupRadius,input.aimValid[h]);
                    if(uiFocusScore<0)uiFocusScore=std::sqrt(distance);
                    ui.hint.ref=item.ref;ui.hint.nativeOwner=h+1;ui.hint.key[0]=VRContextUI::Key::Grip;
                    ui.hint.primary=(item.ammo||item.inventoryOnly)?VRContextUI::Action::Collect:
                        item.weapon?VRContextUI::Action::PickupWeapon:VRContextUI::Action::PickupItem;
                    std::memcpy(ui.hint.position,item.world.position,sizeof(ui.hint.position));ui.hint.position[1]+=.12f*scale;
                    ui.hint.outlined=outline.items[0].ref==item.ref||outline.items[1].ref==item.ref;
            }
            if(!ui.hint.ref&&previewBody()){
                ui.hint.ref=body.ref;ui.hint.primary=VRContextUI::Action::Drag;
                ui.hint.secondary=VRContextUI::Action::None;
                std::memcpy(ui.hint.position,body.position,sizeof(body.position));ui.hint.position[1]+=.18f*scale;
            }
            for(unsigned h=0;h<2;++h){BodyDisposal::Target target{};
                if(!input.handValid[h])continue;
                if(previewAction(h,target)&&target.score<uiFocusScore){
                    uiFocusScore=target.score;
                    ui.hint={};
                    ui.hint.ref=target.ref;ui.hint.primary=(target.action==13||target.action==14||target.action==19)?VRContextUI::Action::Climb:
                        (target.action==26||target.action==36)?VRContextUI::Action::StoreWeapon:target.action==5?VRContextUI::Action::Talk:target.action==41||((target.action==6||target.action==7)&&!target.close)?VRContextUI::Action::Use:target.close?VRContextUI::Action::Close:VRContextUI::Action::Open;
                    std::memcpy(ui.hint.position,target.position,sizeof(ui.hint.position));ui.hint.position[1]+=.08f*scale;
                }
            }
            if(!ui.hint.ref)for(unsigned h=0;h<2;++h){const unsigned other=1-h;
                if(!snapshot.hand[h].ref||!snapshot.hand[h].twoHanded||snapshot.hand[other].ref||!input.handValid[other]||!input.grabAllowed[other]||
                   output.hand[other].state!=L::State::Empty||L::ItemDistanceSquared(snapshot.hand[h],input.hand[other].position)>config.supportRadius*config.supportRadius)continue;
                ui.hint.ref=context.hand[h].ref;ui.hint.primary=VRContextUI::Action::Support;
                ui.hint.nativeOwner=other+1;ui.hint.key[0]=VRContextUI::Key::Grip;
                 const auto point=snapshot.hand[h].grabEnd;
                 ui.hint.position[0]=point.x*scale;ui.hint.position[1]=(point.y+.10f)*scale;ui.hint.position[2]=point.z*scale;break;
            }
        }
    }
    if(ui.enabled&&ui.hint.primary==VRContextUI::Action::Release)for(unsigned h=0;h<2;++h){BodyDisposal::Target target{};
        if(input.handValid[h]&&previewAction(h,target)){
            ui.hint={};ui.hint.ref=target.ref;ui.hint.primary=(target.action==26||target.action==36)?VRContextUI::Action::StoreWeapon:target.action==2?VRContextUI::Action::Open:target.action==3?VRContextUI::Action::Close:VRContextUI::Action::Use;
            std::memcpy(ui.hint.position,target.position,sizeof(ui.hint.position));ui.hint.position[1]+=.08f*scale;break;
        }
    }
    if(ui.enabled)for(unsigned h=0;h<2;++h){BodyDisposal::Target target{};
        if(input.handValid[h]&&previewAction(h,target,4)&&target.score<uiFocusScore){
            uiFocusScore=target.score;ui.hint={};
            ui.hint.ref=target.ref;ui.hint.primary=VRContextUI::Action::Clothes;
            std::memcpy(ui.hint.position,requested[h].position,sizeof(ui.hint.position));ui.hint.position[1]+=.08f*scale;
        }
    }
    BodyDisposal::Target outfitAtGaze{};
    if(ui.enabled&&(ui.hint.primary==VRContextUI::Action::None||ui.hint.primary==VRContextUI::Action::Drag)){
        BodyDisposal::Target target{};if(gazeClothes(target,true)){
            outfitAtGaze=target;
            ui.hint={};ui.hint.ref=target.ref;ui.hint.primary=VRContextUI::Action::Clothes;
            std::memcpy(ui.hint.position,target.position,sizeof(target.position));ui.hint.position[1]+=.12f*scale;
        }
    }
    // Type classifications may guide physical shortcuts, but native verbs
    // and mission-specific labels belong to the game's live command source.
    using UIAction=VRContextUI::Action;
    BodyDisposal::Target handActionTarget{};NativeContextActions::Entry handActionEntry{};
    if(ui.enabled)for(unsigned h=0;h<2;++h){BodyDisposal::Target target{};NativeContextActions::Entry label{};
        const bool found=outfitAtGaze.ref?(target=outfitAtGaze,h==0):
            input.handValid[h]&&previewAction(h,target,ui.hint.primary==UIAction::Clothes?4:0);
        if(found&&target.ref==ui.hint.ref&&BodyDisposal::Caption(context.player,target,label)){
            std::memcpy(ui.hint.caption[0],label.caption,sizeof(ui.hint.caption[0]));ui.hint.nativeCommand=label.command;ui.hint.key[0]=VRContextUI::Key::Y;
            ui.hint.nativeOwner=static_cast<std::uint32_t>(label.owner);ui.hint.nativeEvent=static_cast<std::uint32_t>(label.event);
            handActionTarget=target;handActionEntry=label;break;
        }
    }
    const bool worldHandAction=ui.hint.primary==UIAction::Open||ui.hint.primary==UIAction::Close||ui.hint.primary==UIAction::Use||
        ui.hint.primary==UIAction::Talk||ui.hint.primary==UIAction::Climb||ui.hint.primary==UIAction::Clothes||ui.hint.primary==UIAction::StoreWeapon;
    if(!handActionEntry.command&&nativeContextAvailable&&
       (nativeContextTarget.nativeAction==32||nativeContextTarget.nativeAction==4)){
        handActionTarget=nativeContextTarget;handActionEntry=nativeContext;
    }
    const bool nativeTraversalOrOutfit=handActionTarget.nativeAction==32||handActionTarget.nativeAction==4;
    switch(ui.hint.primary){
    case UIAction::Open:case UIAction::Close:case UIAction::Use:case UIAction::Talk:case UIAction::Climb:case UIAction::Clothes:case UIAction::StoreWeapon:if(!ui.hint.caption[0][0])ui.hint={};break;
    default:break;
    }
    if(ui.hint.secondary==UIAction::Clothes)ui.hint.secondary=UIAction::None;
    if(ui.enabled&&nativeContextAvailable){
        auto& native=ui.nativeHint;native.ref=static_cast<std::uint32_t>(nativeContext.owner);native.primary=UIAction::Use;
        native.nativeCommand=nativeContext.command;native.nativeOwner=static_cast<std::uint32_t>(nativeContext.owner);
        native.nativeEvent=static_cast<std::uint32_t>(nativeContext.event);
        native.key[0]=VRContextUI::Key::Y;
        std::memcpy(native.caption[0],nativeContext.caption,sizeof(native.caption[0]));
        std::memcpy(native.position,nativeContextTarget.position,sizeof(native.position));native.position[1]+=.10f*scale;
        float cardDistance=0;for(unsigned a=0;a<3;++a)cardDistance+=(native.position[a]-contextEye[a])*(native.position[a]-contextEye[a]);
        if(cardDistance<.55f*.55f*scale*scale){
            // Truck/container bounds can enclose the eye. Clamping to their
            // nearest point would put the label on the eye plane, invisible
            // in both views. Move only the card, never the interaction target.
            HandsMath::Transform look{};std::memcpy(look.rotation,current.frame.head.rotation,sizeof(look.rotation));
            float forward[]{input.chest.forward.x,input.chest.forward.y,input.chest.forward.z},up[3]{};
            const auto* basis=anchor.valid?anchor.basis:context.bodyWorld.basis;
            if(current.neutralHead.orientationValid&&current.frame.head.orientationValid)
                HandsMath::ControllerAim(basis,current.neutralHead.rotation,look,forward,up);
            const float length=std::sqrt(forward[0]*forward[0]+forward[1]*forward[1]+forward[2]*forward[2]);
            if(std::isfinite(length)&&length>.1f)for(unsigned a=0;a<3;++a)native.position[a]=contextEye[a]+forward[a]/length*.70f*scale;
        }
        if(ui.hint.nativeCommand==native.nativeCommand&&std::wcscmp(ui.hint.caption[0],native.caption[0])==0)native.primary=UIAction::None;
        for(std::size_t i=0;i<context.candidateCount;++i)if(context.candidates[i].ref==ui.hint.ref&&context.candidates[i].object==nativeContext.owner&&
            (ui.hint.primary==UIAction::PickupWeapon||ui.hint.primary==UIAction::PickupItem||ui.hint.primary==UIAction::Collect)){
            ui.nativeHint={};break; // The item name and the eligible Grip hand already own the pickup.
        }
    }
    // World pickup hints accompany the Grip interaction.
    if(nativeContextAvailable&&nativeContext.key!=NativeContextActions::Key::X&&nativeContextTarget.nativeAction!=4)ui.nativeHint={};
    // A blade in the victim must not advertise outfit/body actions over the
    // same grip target. Native actions remain available on Y.
    if(ui.enabled)for(unsigned h=0;h<2;++h)if(const auto* item=pickupPreview(h);item&&item->embedded){
            ui.hint={};ui.hint.ref=item->ref;ui.hint.primary=VRContextUI::Action::PickupWeapon;
            ui.hint.nativeOwner=h+1;ui.hint.key[0]=VRContextUI::Key::Grip;
            std::memcpy(ui.hint.position,item->world.position,sizeof(ui.hint.position));ui.hint.position[1]+=.10f*scale;
            ui.hint.outlined=outline.items[0].ref==item->ref||outline.items[1].ref==item->ref;
    }
    if(VRContextUILogic::Prompt{&ui.hint}.WorldPickup()){
        wchar_t name[64]{};
        if(InteractionGame::ReadItemName(context,ui.hint.ref,name))lstrcpynW(ui.hint.caption[0],name,160);
    }
    // Body/outfit actions keep their menu hint without outlining the NPC mesh.
    if(ui.enabled&&outline.enabled&&ui.hint.ref&&(ui.hint.primary==VRContextUI::Action::Open||
       ui.hint.primary==VRContextUI::Action::Close||ui.hint.primary==VRContextUI::Action::Use)){
        if(InteractionGame::ReadOutline(ui.hint.ref,outline.items[0]))ui.hint.outlined=1;
    }
    if(ui.enabled&&(!ui.hint.ref||ui.hint.primary==VRContextUI::Action::Support))for(unsigned h=0;h<2;++h){
        using Need=DryFireHint::Need;using A=VRContextUI::Action;using K=VRContextUI::Key;
        const auto& item=context.hand[h];
        const auto need=reloadHint[h];
        if(need==Need::None||!context.wristWorld[h].valid)continue;
        VRContextUI::Hint hint{};
        if(need==Need::Rack){
            if(context.hand[1-h].ref||!context.wristWorld[1-h].valid)continue;
            hint.primary=A::RackSlide;
            hint.key[0]=K::Grip;
            hint.nativeOwner=2-h;
            lstrcpyW(hint.caption[0],L"Cycle action");
        }else if(immersiveReload&&ReloadProfiles::ForType(item.type).supported){
            const auto mechanism=ReloadProfiles::ForType(item.type).mechanism;
            const bool loadByGrip=mechanism==ReloadLogic::Mechanism::Internal&&
                !ReloadProfiles::BreakAction(item.type);
            if(loadByGrip&&(context.hand[1-h].ref||!context.wristWorld[1-h].valid))continue;
            hint.primary=loadByGrip?A::TakeMagazine:A::ReloadRight;
            hint.nativeOwner=loadByGrip?2-h:h+1;
            hint.key[0]=loadByGrip?K::Grip:(h?K::A:K::X);
            const wchar_t* caption=loadByGrip?L"Take cartridge":
                mechanism==ReloadLogic::Mechanism::Revolver?L"Open cylinder":
                ReloadProfiles::BreakAction(item.type)?L"Open breech":L"Eject magazine";
            lstrcpyW(hint.caption[0],caption);
        }else if(features.buttonReload){
            if(!h&&(context.hand[Hands::Right].ref||!context.wristWorld[Hands::Right].valid))continue;
            hint.primary=h?A::ReloadRight:A::MoveRightForReload;
            hint.nativeOwner=h+1;
        }else continue;
        hint.ref=item.ref;
        std::memcpy(hint.position,context.wristWorld[h].position,sizeof(hint.position));
        hint.position[1]+=.10f*scale;
        ui.hint=hint;
        break;
    }
    if(ui.enabled&&config.pockets.enabled)for(unsigned h=0;h<2;++h)if(output.hand[h].stowReady){
        ui.hint={};ui.hint.ref=context.hand[h].ref;ui.hint.primary=VRContextUI::Action::Stow;
        ui.hint.key[0]=config.pockets.confirmation?(h?VRContextUI::Key::A:VRContextUI::Key::X):VRContextUI::Key::ReleaseGrip;ui.hint.nativeOwner=h+1;
        std::memcpy(ui.hint.position,context.wristWorld[h].position,sizeof(ui.hint.position));ui.hint.position[1]+=.08f*scale;
        wchar_t name[64]{};if(InteractionGame::ReadItemName(context,context.hand[h].ref,name))std::swprintf(ui.hint.caption[0],160,L"Store %ls",name);break;
    }
    if(ui.enabled&&config.pockets.enabled)for(unsigned h=0;h<2;++h)if((ammoFrame.drawHands&(1u<<h))&&!ui.hint.ref){
        const int slot=PocketZones::Contact(L::StorageFrame(input),L::StoragePoint(input,h),config.pockets);
        if(slot<0)continue;ui.hint.ref=context.stored[slot].ref;ui.hint.primary=VRContextUI::Action::PickupItem;ui.hint.nativeOwner=h+1;
        ui.hint.key[0]=config.pockets.confirmation?(h?VRContextUI::Key::GripA:VRContextUI::Key::GripX):VRContextUI::Key::Grip;
        std::memcpy(ui.hint.position,context.wristWorld[h].position,sizeof(ui.hint.position));ui.hint.position[1]+=.08f*scale;
        wchar_t name[64]{};if(InteractionGame::ReadItemName(context,context.stored[slot].ref,name))std::swprintf(ui.hint.caption[0],160,L"Draw %ls",name);
    }
    if(ui.enabled&&ui.contextHints&&ui.pdaWorld.valid&&pdaBody.location==PDA::Location::World){
        for(unsigned h=0;h<2;++h)if(pdaValid[h]&&!(pdaOccupied&(1u<<h))){const auto delta=PDA::Add(pdaHands[h],PDA::Mul(pdaBody.pose.position,-1));
            if(PDA::Dot(delta,delta)<.65f*.65f){ui.hint={};ui.hint.ref=0xFFFFFFFEu;ui.hint.primary=VRContextUI::Action::PickupItem;
                std::memcpy(ui.hint.position,ui.pdaWorld.position,sizeof(ui.hint.position));ui.hint.position[1]+=.10f*scale;break;}
        }
    }
    if(pouchContactHands&&ui.hint.primary==VRContextUI::Action::Collect)ui.hint={};
    if(ui.enabled&&bodyStats.disposalAvailable)for(unsigned h=0;h<2;++h)if(bodyStats.ownedMask&(1u<<h)){
        BodyDisposal::Target destination{};NativeContextActions::Entry label{};
        if(!BodyDisposal::DestinationHint(context.player,bodyStats.actorRefs[h],destination,&label))continue;
        auto& hint=ui.nativeHint;hint={};hint.ref=destination.ref;hint.primary=UIAction::Hide;hint.key[0]=VRContextUI::Key::Y;
        hint.nativeCommand=label.command;hint.nativeOwner=static_cast<std::uint32_t>(label.owner);
        hint.nativeEvent=static_cast<std::uint32_t>(label.event);
        std::memcpy(hint.position,destination.position,sizeof(hint.position));
        std::memcpy(hint.caption[0],label.caption,sizeof(hint.caption[0]));break;
    }
    if(ui.enabled){
        const auto* action=VRContextUILogic::NativeActionPrompt(ui);
        if(!action||action->nativeCommand==0x23||action->nativeCommand==0x25||action->nativeCommand==0x2A){
            VRContextUI::Hint caseHint{};
            if(NativeContextMenu::RifleCaseHint(context.player,caseHint,action)){
                ui.nativeHint=caseHint;
                std::memcpy(ui.nativeHint.position,contextEye,sizeof(contextEye));
            }
        }
    }
    // HMControl command 19 is the localized Human Shield label. Only the
    // Grip hint owns this caption; leave native Y action receipts intact.
    constexpr unsigned shieldCommand=19;
    if(ui.enabled&&hostageStats.hintRef&&hostageStats.hintHand>=0&&hostageStats.hintHand<2&&
       (!ui.nativeHint.ref||ui.nativeHint.nativeCommand==shieldCommand)){
        VRContextUI::Hint shield{};
        const auto read=[](std::uintptr_t at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
            reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
        const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
        if(NativeContextActions::SelectedCaption(exe,context.player,0,shieldCommand,read,shield.caption[0])){
            const auto hand=unsigned(hostageStats.hintHand);
            shield.ref=hostageStats.hintRef;shield.primary=UIAction::GrabShield;shield.key[0]=VRContextUI::Key::Grip;
            shield.nativeOwner=hand+1;
            std::memcpy(shield.position,ui.wrist[hand].position,sizeof(shield.position));
            ui.nativeHint=shield;
        }
    }
    const bool offerHandAction=(worldHandAction||nativeTraversalOrOutfit)&&handActionEntry.command;
    NativeContextMenu::Offer(context.player,context.playerRef,pdaScene,
        offerHandAction?&handActionTarget:nullptr,offerHandAction?&handActionEntry:nullptr,now,
        ui.enabled?VRContextUILogic::NativeActionPrompt(ui):nullptr);
    AcquireSRWLockExclusive(&stateLock);pickupOutline=outline;contextUI=ui;ReleaseSRWLockExclusive(&stateLock);
    if(output.paused) {
        AcquireSRWLockExclusive(&stateLock);
        for(int h=0;h<2;++h)if(!HandsAim::ScopedReady(context.player,h))sample.fireArmed[h]=sample.fireDown[h]=false;
        ReleaseSRWLockExclusive(&stateLock);
    }
    executing=output.command;
    executingItem={};
    executingAttachment={};
    toolCommandId=0;
    usedDoseHand=-1;
    if(!executing.valid&&!output.pending&&!output.paused&&(useLeftDetonator||doseHand>=0)){
        command.kind=doseHand>=0?InteractionGame::Kind::UseDose:InteractionGame::Kind::UseDetonator;
        command.id=++nativeSerial;toolCommandId=command.id;
        command.generation=context.generation;command.player=context.player;
        command.hand=doseHand>=0?doseHand:Hands::Left;command.ref=context.hand[command.hand].ref;
        if(doseHand>=0){usedDoseHand=doseHand;usedDoseType=context.hand[doseHand].type;}
        command.expectedHeld[0]=context.hand[0].ref;command.expectedHeld[1]=context.hand[1].ref;
    }
    if(executing.valid) {
        const auto capture=[&](const InteractionGame::Item& item){if(item.valid&&item.ref==executing.ref)executingItem=item;};
        if(menuPickup)capture(menuItem);
        for(const auto& item:context.hand)capture(item);
        for(const auto& item:context.stored)capture(item);
        for(const auto& item:context.holstered)capture(item);
        for(std::size_t i=0;i<context.candidateCount;++i)capture(context.candidates[i]);
        const int receiving=executing.hand,donor=1-receiving;
        const auto& donorAttachment=previous.attachment[donor];
        const bool supportingReceiver=output.hand[receiving].state==L::State::Support&&
            output.hand[receiving].ref==executing.ref;
        const auto donorOffset=InteractionMath::Detail::Vof(donorAttachment.muzzleOffsetMeters);
        const bool foregripDonor=donorAttachment.ref==executing.ref&&
            (donorAttachment.contactSocket==1||(donorAttachment.contactSocket<0&&
                InteractionMath::Detail::Dot(donorOffset,donorOffset)>.01f));
        // A squeeze at the trigger is the same socket on either hand. Any
        // donor correction would offset the receiving hand's native grip.
        const bool sameTrigger=executing.kind==L::CommandKind::Transfer&&ItemPolicy::Firearm(executingItem.type)&&
            !supportingReceiver&&!foregripDonor;
        if(sameTrigger){
            executingAttachment.ref=executing.ref;
            executingAttachment.contactSocket=0;
        }
        if(executing.kind==L::CommandKind::Transfer&&!sameTrigger&&executingItem.weapon&&executingItem.type!=ItemPolicy::FiberWire) {
            const int h=executing.hand,source=1-h;
            AcquireSRWLockShared(&stateLock);const auto previous=session;const auto pose=solvedPose;ReleaseSRWLockShared(&stateLock);
            const auto old=previous.attachment[source];
            const bool support=supportingReceiver;
            if(previous.player==context.player&&previous.generation==context.generation&&old.ref==executing.ref)
                executingAttachment=old; // Coincident wrists must not erase an existing contact offset.
            float forward[3]{},up[3]{};InteractionMath::Vec3 delta{};
            if(support&&supportRef==executing.ref&&supportPrimary==source&&supportAppliedTick&&now-supportAppliedTick<=100){
                // Preserve the rendered socket, including authored height,
                // lateral contact and support adjustment. Raw controllers are
                // only near that socket and are not the attached weapon pose.
                const auto prior=old.ref==executing.ref?old.muzzleOffsetMeters:InteractionMath::Vec3{};
                executingAttachment={executing.ref,{prior.x-supportOffset.x,prior.y-supportOffset.y,prior.z-supportOffset.z}};
                // The receiver is gripping a different part of the weapon.
                // Its controller ray need not point along the barrel. Preserve
                // the weapon's rotation relative to that controller as well.
                using namespace InteractionMath::Detail;
                V f{},u{},r{};Q controller{},relative{};
                const Q weapon{supportFilter.rotation[0],supportFilter.rotation[1],supportFilter.rotation[2],supportFilter.rotation[3]};
                if(lastRays[h].active&&supportFilter.initialized&&
                   Frame(InteractionMath::Read3(lastRays[h].direction),InteractionMath::Read3(lastUp[h]),f,u,r)&&
                   FrameRotation(r,u,f,controller)&&Unit(Multiply(Inverse(controller),weapon),relative)){
                    executingAttachment.relativeAim[0]=relative.x;executingAttachment.relativeAim[1]=relative.y;
                    executingAttachment.relativeAim[2]=relative.z;executingAttachment.relativeAim[3]=relative.w;
                    executingAttachment.retainedAim=true;
                }
            }else if(previous.player==context.player&&previous.generation==context.generation&&
               (support||old.ref==executing.ref)&&pose.player==context.player&&
               HandsWeaponGrip::WorldAxes(pose.gripAxes[source],
                   context.pickupWorld[source].valid?context.pickupWorld[source].basis:context.wristWorld[source].basis,forward,up)&&
               InteractionMath::CaptureSupportOffset(InteractionMath::Read3(
                   context.pickupWorld[source].valid?context.pickupWorld[source].position:context.wristWorld[source].position),
                   InteractionMath::Read3(forward),InteractionMath::Read3(up),
                   InteractionMath::Read3(context.pickupWorld[h].valid?context.pickupWorld[h].position:context.wristWorld[h].position),scale,.005f,delta)) {
                const auto prior=old.ref==executing.ref?old.muzzleOffsetMeters:InteractionMath::Vec3{};
                const InteractionMath::Vec3 offset{prior.x-delta.x,prior.y-delta.y,prior.z-delta.z};
                if(offset.x*offset.x+offset.y*offset.y+offset.z*offset.z<=1.44f)
                    executingAttachment={executing.ref,offset};
            }
        }
        // World pickup always puts the trigger handle in the picking hand.
        // Fore-end contacts arise only from the other hand supporting a held gun.
        if(executing.kind==L::CommandKind::Pickup&&executingItem.twoHanded&&ItemPolicy::Firearm(executingItem.type)){
            executingAttachment={};executingAttachment.ref=executing.ref;executingAttachment.contactSocket=0;
        }
        if(executing.kind==L::CommandKind::Transfer&&!sameTrigger&&executingItem.twoHanded){
            WeaponGrip::Profile profile{};const int source=1-executing.hand;
            const auto& prior=previous.attachment[source];
            const int before=prior.ref==executing.ref&&prior.contactSocket>=0?prior.contactSocket:
                prior.ref==executing.ref&&(prior.muzzleOffsetMeters.x*prior.muzzleOffsetMeters.x+prior.muzzleOffsetMeters.y*prior.muzzleOffsetMeters.y+prior.muzzleOffsetMeters.z*prior.muzzleOffsetMeters.z>.01f)?1:0;
            const bool receiverSupports=supportingReceiver;
            executingAttachment.contactSocket=receiverSupports?1-before:before;
            if(prior.ref==executing.ref){
                executingAttachment.triggerContact=prior.triggerContact;
                std::memcpy(executingAttachment.triggerTrackingPoint,prior.triggerTrackingPoint,sizeof(prior.triggerTrackingPoint));
                executingAttachment.triggerTrackingValid=prior.triggerTrackingValid;
                executingAttachment.triggerHand=prior.triggerHand;
            }
            if(GripEditor::Profile(executingItem.type,profile,solvedPose.weaponVariant[source])&&previous.held[source]==executing.ref){
                const auto& old=previous.attachment[source];
                const int before=old.ref==executing.ref&&old.contactSocket>=0?old.contactSocket:
                    old.ref==executing.ref&&(old.muzzleOffsetMeters.x*old.muzzleOffsetMeters.x+old.muzzleOffsetMeters.y*old.muzzleOffsetMeters.y+old.muzzleOffsetMeters.z*old.muzzleOffsetMeters.z>.01f)?1:0;
                const bool supporting=supportingReceiver;
                const int contact=supporting?1-before:before;
                executingAttachment.contactSocket=contact;executingAttachment.ref=executing.ref;
                const auto& calibrated=profilePoses[source];
                if(calibrated.valid&&calibrated.owner&&calibrated.ref==executing.ref&&calibrated.player==context.player&&now-calibrated.tick<=100&&requestedActive[executing.hand]){
                    auto weapon=calibrated.weapon;float world[3]{},local[3]{};
                    for(int a=0;a<3;++a){weapon.origin[a]+=context.wristWorld[source].position[a]-calibrated.visual.position[a];world[a]=(weapon.origin[a]-requested[executing.hand].position[a])/scale;}
                    WeaponGrip::Local(weapon,world,local);executingAttachment.muzzleOffsetMeters={local[0],local[1],local[2]};
                }else{const auto& a=profile.sockets[contact].position;const auto& b=profile.sockets[1-contact].position;
                    executingAttachment.muzzleOffsetMeters=contact?InteractionMath::Vec3{b[0]-a[0],b[1]-a[1],b[2]-a[2]}:InteractionMath::Vec3{};}
            }
            // A support wrist is a solved contact, not the raw controller or
            // a newly authored native owner pose. Transfer that same contact
            // and weapon frame before applying any live visual correction.
            const int h=executing.hand;
            const auto& contacts=solvedContacts;
            if(supportingReceiver&&contacts.player==context.player&&contacts.generation==context.generation&&
               contacts.ref==executing.ref&&contacts.owner==source&&contacts.calibration==current.calibration&&
               now-contacts.tick<=100&&contacts.hands[h].valid&&requestedActive[h]){
                HandsMath::Transform actual{};std::memcpy(actual.rotation,context.wristWorld[source].basis,sizeof(actual.rotation));std::memcpy(actual.position,context.wristWorld[source].position,sizeof(actual.position));
                const auto weapon=RebaseWeapon(contacts.weapon,contacts.visualOwner,actual);float world[3]{},local[3]{};
                for(int a=0;a<3;++a)world[a]=(weapon.origin[a]-requested[h].position[a])/scale;
                WeaponGrip::Local(weapon,world,local);executingAttachment.muzzleOffsetMeters={local[0],local[1],local[2]};
                executingAttachment.ref=executing.ref;executingAttachment.contact=contacts.hands[h];
                executingAttachment.renderGrip=contacts.renderGrip;
                 executingAttachment.contactSocket=1-before;
                 if(before==0&&heldSupportContact.ref==executing.ref&&heldSupportContact.owner==source)
                     executingAttachment.contactCurl=heldSupportContact.curl;
                 // Only the equipped hand has the gun-specific wrist axes.
                 // Keep that contact when the other hand takes the fore-end.
                 if(before==0&&contacts.hands[source].valid){
                     executingAttachment.triggerContact=contacts.hands[source];
                     executingAttachment.triggerHand=source;
                     executingAttachment.triggerTrackingValid=false;
                     if(requestedActive[source]){
                         const auto tracking=CaptureContact(weapon,requested[source]);float distance=0;
                         for(int a=0;a<3;++a){const float delta=tracking.point[a]-executingAttachment.triggerContact.point[a];distance+=delta*delta;}
                         if(tracking.valid&&distance<=.35f*.35f){
                             std::memcpy(executingAttachment.triggerTrackingPoint,tracking.point,sizeof(tracking.point));
                             executingAttachment.triggerTrackingValid=true;
                         }
                     }
                 }else if(before==1){
                     if(!contacts.weaponGeometry&&executingAttachment.triggerHand==h&&executingAttachment.triggerContact.valid)
                         executingAttachment.contact=executingAttachment.triggerContact;
                     // The remaining hand keeps the actual render contact;
                     // a later squeeze may approach from the same physical
                     // pose used before the coupled arm solve moved it.
                     if(contacts.weaponGeometry&&requestedActive[source]&&contacts.hands[source].valid){
                         const auto tracking=CaptureContact(weapon,requested[source]);float distance=0;
                         for(int a=0;a<3;++a){const float delta=tracking.point[a]-contacts.hands[source].point[a];distance+=delta*delta;}
                         if(tracking.valid&&distance<=.35f*.35f)executingAttachment.releasedForegripTracking=tracking;
                     }
                 }
                using namespace InteractionMath::Detail;V f{},u{},r{};Q controller{},weaponRotation{},relative{};
                 // The controller ray is independent of equipped wrist axes.
                 // Attaching a weapon changes those axes in the next pose.
                 const bool haveRay=rayPlayer==context.player&&now-rayTick<=100&&lastRays[h].active;
                 const auto* forward=haveRay?lastRays[h].direction:requested[h].rotation;
                 const auto* up=haveRay?lastUp[h]:requested[h].rotation+3;
                 if(Frame(InteractionMath::Read3(forward),InteractionMath::Read3(up),f,u,r)&&
                   FrameRotation(r,u,f,controller)&&Frame(InteractionMath::Read3(weapon.basis),InteractionMath::Read3(weapon.basis+3),f,u,r)&&
                   FrameRotation(r,u,f,weaponRotation)&&Unit(Multiply(Inverse(controller),weaponRotation),relative)){
                    executingAttachment.relativeAim[0]=relative.x;executingAttachment.relativeAim[1]=relative.y;
                     executingAttachment.relativeAim[2]=relative.z;executingAttachment.relativeAim[3]=relative.w;
                     executingAttachment.retainedAim=true;executingAttachment.wristRelativeAim=!haveRay;
                }
            }
        }
        if(executing.kind==L::CommandKind::Drop||executing.kind==L::CommandKind::Stow||executing.kind==L::CommandKind::Transfer)
            HandsAim::UpdateTriggers(executing.kind==L::CommandKind::Transfer?0:FireMask(now)&~(1u<<executing.hand));
        command.kind=executing.kind==L::CommandKind::Pickup?InteractionGame::Kind::Pickup:
            executing.kind==L::CommandKind::Stow?InteractionGame::Kind::Stow:
            executing.kind==L::CommandKind::Transfer?InteractionGame::Kind::Transfer:InteractionGame::Kind::Drop;
        command.id=++nativeSerial;command.generation=executing.generation;command.player=context.player;
        command.hand=executing.hand;command.ref=executing.ref;
        command.storagePocket=executing.storagePocket;command.animateStow=executing.animateStow;command.holsterSlot=executing.holsterSlot;
        if(command.kind==InteractionGame::Kind::Drop&&placeMine[command.hand]){
            command.kind=InteractionGame::Kind::PlaceMine;command.throwMotion=false;
            mineReleaseBlocked[command.hand]=true;
        }
        if(command.kind==InteractionGame::Kind::Drop){
            float local[3]{};
            const int h=command.hand;
            // A grip-up received during optical occlusion is a drop from the
            // last solved wrist, without extrapolating a throw from stale poses.
            command.throwMotion=input.handValid[h];
            if(input.handValid[h]&&!output.paused&&physicalFresh&&previous.player==context.player&&previous.generation==context.generation&&
               previous.held[h]==command.ref&&previous.attachment[h].ref==command.ref&&
               AttachmentLocal(previous.attachment[h].muzzleOffsetMeters,gripAxes[h],local))
                AttachmentWorld(local,context.wristWorld[h].basis,command.releaseOffset);
        }
        if(command.kind==InteractionGame::Kind::Drop&&input.handValid[command.hand]){
            const auto& pose=profilePoses[command.hand];
            if(pose.valid&&pose.owner&&pose.player==context.player&&pose.ref==command.ref&&now-pose.tick<=100){
                for(int a=0;a<3;++a)command.releaseOffset[a]=pose.native.position[a]-pose.visual.position[a];
                std::memcpy(command.releaseBasis,pose.native.rotation,sizeof(command.releaseBasis));command.releaseBasisValid=true;
            }
        }
        if(reloadDrop&&executing.hand==Hands::Left)command.throwMotion=false;
        command.expectedHeld[0]=executing.expectedHandRef[0];command.expectedHeld[1]=executing.expectedHandRef[1];
    }
    DualReload(context,current,input.enabled&&input.trackingValid&&context.gameplay&&context.supported&&
        !nativeMenuActive&&!current.inventorySelecting,context.busy||output.pending||command.kind!=InteractionGame::Kind::None,now);
    AcquireSRWLockExclusive(&stateLock);
    for(int h=0;h<2;++h)if(session.player!=context.player||session.generation!=context.generation||
        session.attachment[h].ref!=context.hand[h].ref)session.attachment[h]={};
    for(int h=0;h<2;++h){
        const auto& before=session.output.hand[h];const auto& after=output.hand[h];
        if(after.state==L::State::Support&&(before.state!=L::State::Support||before.primaryHand!=after.primaryHand||before.ref!=after.ref))
            ++session.supportSequence;
    }
    session.player=context.player;session.generation=context.generation;session.sceneGeneration=pdaScene;session.pdaMask=pdaMask;session.pdaGestureMask=pdaGesture.mask;session.pdaLocation=static_cast<unsigned>(pdaBody.location);session.output=output;session.tick=now;++session.ticks;
    session.pdaQueries=pdaBody.queries;session.pdaHits=pdaBody.hits;session.pdaFloorHits=pdaBody.floorHits;session.pdaQueryFailures=pdaBody.queryFailures;session.pdaRecoveries=pdaBody.recoveries;
    session.pdaPosition[0]=pdaBody.pose.position.x;session.pdaPosition[1]=pdaBody.pose.position.y;session.pdaPosition[2]=pdaBody.pose.position.z;
    session.bodies=bodyStats;
    session.supplyPriority=supplyPriority;
    session.props=propStats;
    session.hostage=hostageStats;
    session.wireReady=wireReady;
    session.twoHanded[0]=context.hand[0].twoHanded;session.twoHanded[1]=context.hand[1].twoHanded;
    session.reloadOwners=reloadActive?reload.ownedMask:0u;
    auto& diagnostics=session.diagnostics;
    diagnostics.gameplay=context.gameplay;diagnostics.supported=context.supported;diagnostics.busy=context.busy;
    diagnostics.trackingFresh=input.trackingValid;diagnostics.paused=output.paused;
    diagnostics.pocketHeadingMapped=pocketHeadingMapped;
    diagnostics.pocketHeadingSource=pouchHeading.Source();diagnostics.pocketHeadingTurns=pouchHeading.Turns();
    diagnostics.pocketTrackingYaw=pouchHeading.Yaw();
    diagnostics.candidateCount=static_cast<unsigned>(snapshot.candidateCount);
    for(int h=0;h<2;++h) {
        diagnostics.heldType[h]=context.hand[h].type;diagnostics.nativeFlags[h]=context.hand[h].nativeFlags;
        diagnostics.handFresh[h]=input.handValid[h];diagnostics.armed[h]=output.hand[h].armed;
        diagnostics.gripDown[h]=input.gripDown[h];diagnostics.grabAllowed[h]=input.grabAllowed[h];
        diagnostics.nativeHandValid[h]=!context.hand[h].ref||context.hand[h].valid;
        diagnostics.nearestMeters[h]=-1;
        for(std::size_t i=0;i<snapshot.candidateCount;++i) {
            const auto& candidate=snapshot.candidates[i];
            if(!candidate.pickable||!(candidate.pickableHandsMask&(1u<<h)))continue;
            const auto p=candidate.position,w=input.hand[h].position;
            const float distance=std::sqrt((p.x-w.x)*(p.x-w.x)+(p.y-w.y)*(p.y-w.y)+(p.z-w.z)*(p.z-w.z));
            if(std::isfinite(distance)&&(diagnostics.nearestMeters[h]<0||distance<diagnostics.nearestMeters[h]))
                diagnostics.nearestMeters[h]=distance;
        }
    }
    for(int h=0;h<2;++h){session.held[h]=context.hand[h].ref;session.stored[h]=context.stored[h].ref;}
    ReleaseSRWLockExclusive(&stateLock);
}
void Commit(std::uint64_t id,bool accepted,void*) {
    if(id!=nativeSerial)return;
    if(id==toolCommandId){
        toolCommandId=0;
        if(accepted&&usedDoseHand>=0)MeleeAudio::PlayInventoryCue(usedDoseHand,usedDoseType==ItemPolicy::Adrenaline?
            MeleeAudio::InventoryCue::Adrenaline:MeleeAudio::InventoryCue::Painkillers);
        AcquireSRWLockExclusive(&stateLock);
        if(accepted)++session.accepted;else ++session.rejected;
        ReleaseSRWLockExclusive(&stateLock);return;
    }
    InteractionGame::Item actual[2]{};
    const bool pickup=executing.kind==L::CommandKind::Pickup&&!executingItem.ammo&&!executingItem.inventoryOnly;
    const bool resolved=accepted&&pickup&&InteractionGame::ReadCommittedHands(id,actual)&&
        actual[executing.hand].valid&&actual[executing.hand].ref;
    // A scene callback can invalidate the native result after a split. Never
    // publish ownership of the consumed aggregate; reconcile the next snapshot.
    if(accepted&&pickup&&executingItem.type==3&&!resolved)accepted=false;
    const auto pickedRef=resolved?actual[executing.hand].ref:0;
    if(!engine.Acknowledge(executing.id,accepted,pickedRef))return;
    if(accepted&&executing.kind==L::CommandKind::Stow&&executing.animateStow){
        if(executing.holsterSlot>=0)shoulderFeedback[executing.hand].Consume(executing.holsterSlot);
        MeleeAudio::PlayInventoryCue(executing.hand,MeleeAudio::InventoryCue::Take);
    }
    if(executing.kind==L::CommandKind::Stow&&executing.storagePocket>=0&&executing.storagePocket<2)
        pocketFeedback[executing.storagePocket]={session.player,session.sceneGeneration,GetTickCount(),accepted};
    if(resolved){
        if(executingAttachment.ref==executing.ref)executingAttachment.ref=pickedRef;
        executing.ref=pickedRef;executingItem=actual[executing.hand];
    }
    AcquireSRWLockExclusive(&stateLock);
    if(accepted) {
        ++session.accepted;
        const int h=executing.hand;
        session.attachment[h]=executingAttachment;
        const bool equipped=(executing.kind==L::CommandKind::Pickup&&!executingItem.ammo&&!executingItem.inventoryOnly)||executing.kind==L::CommandKind::Transfer;
        if(equipped) {
            if(executing.kind==L::CommandKind::Transfer){session.held[1-h]=0;session.twoHanded[1-h]=false;session.output.hand[1-h]={};session.attachment[1-h]={};
                session.diagnostics.heldType[1-h]=-1;session.diagnostics.nativeFlags[1-h]=0;}
            session.held[h]=executing.ref;session.twoHanded[h]=executingItem.twoHanded;
            session.diagnostics.heldType[h]=executingItem.type;session.diagnostics.nativeFlags[h]=executingItem.nativeFlags;
            session.output.hand[h]={L::State::Held,executing.ref,true,true,false,h};
        } else {
            session.held[h]=0;session.twoHanded[h]=false;session.output.hand[h]={};
            session.diagnostics.heldType[h]=-1;session.diagnostics.nativeFlags[h]=0;
            for(int other=0;other<2;++other)if(session.output.hand[other].state==L::State::Support&&
                session.output.hand[other].ref==executing.ref)session.output.hand[other]={};
        }
    }else ++session.rejected;
    ReleaseSRWLockExclusive(&stateLock);
}
float Number(const wchar_t* path,const wchar_t* name,float fallback,float low,float high) {
    wchar_t text[64]{};GetPrivateProfileStringW(L"Interaction",name,L"",text,64,path);
    if(!*text)return fallback;
    wchar_t* end=nullptr;const float value=std::wcstof(text,&end);
    return end!=text&&!*end&&std::isfinite(value)&&value>=low&&value<=high?value:fallback;
}
} // namespace

bool Install(std::uintptr_t exeBase,const wchar_t* path,float unitsPerMeter) {
    features=ModFeatures::LoadBeside(path);
    const auto modPath=RuntimePaths::Join(RuntimePaths::Parent(path),L"mod.ini");
    RuntimeCost::traceSpikes=GetPrivateProfileIntW(L"Diagnostics",L"PerformanceLogging",0,modPath.c_str())!=0;
    outlineConfigured=features.pickupOutline;
    outlineWidth=features.pickupOutlineWidthPixels;
    outlineColor=(static_cast<std::uint32_t>(features.pickupOutlineOpacity*255+.5f)<<24)|0x009FC4CC;
    wchar_t snapText[64]{};wchar_t* snapEnd=nullptr;
    GetPrivateProfileStringW(L"Input",L"SnapTurnDegrees",L"45",snapText,64,path);
    const float snapValue=std::wcstof(snapText,&snapEnd);
    while(snapEnd&&(*snapEnd==L' '||*snapEnd==L'\t'))++snapEnd;
    snapTurnDegrees=SnapTurn::Degrees(snapEnd!=snapText&&snapEnd&&!*snapEnd?snapValue:45.f);
    InteractionGame::ConfigureInventoryAnimations(features.inventoryEquipAnimations);
    InteractionGame::ConfigureBladeRecovery(features.recoverThrownBlades);
    InteractionGame::ConfigureNativeImpactThrows(features.nativeImpactThrows);
    features.buttonReload=features.buttonReload&&GetPrivateProfileIntW(L"Input",L"NativeReloadButton",0,path)!=0;
    if(installed.load())return true;
    scale=unitsPerMeter;
    if(!std::isfinite(scale)||scale<.001f||scale>100000)return false;
    configured=GetPrivateProfileIntW(L"Interaction",L"Enabled",1,path)!=0;
    roomConfigured=GetPrivateProfileIntW(L"Hands",L"RoomScale",1,path)!=0;
    bodyGrabConfigured=GetPrivateProfileIntW(L"Interaction",L"BodyGrab",1,path)!=0;
    bodyGrabRadius=Number(path,L"BodyGrabRadiusMeters",.60f,.10f,.85f);
    config.pickupRadius=Number(path,L"PickupRadiusMeters",.85f,.03f,1.2f);
    config.supportRadius=Number(path,L"SupportRadiusMeters",.22f,.03f,.4f);
    config.supportRadius=Number(path,L"ForegripAssistRadiusMeters",std::max(.22f,config.supportRadius),.08f,.35f);
    config.chestOffset={Number(path,L"ChestRightMeters",.22f,-.5f,.5f),
        Number(path,L"ChestUpMeters",-.32f,-.7f,0),Number(path,L"ChestForwardMeters",.08f,-.2f,.5f)};
    config.chestEnterRadius=Number(path,L"ChestRadiusMeters",.12f,.04f,.35f);
    config.chestExitRadius=config.chestEnterRadius+.05f;
    config.pockets=PocketZones::Load(path);
    if(!features.bodyPouches){config.pockets.enabled=false;config.pockets.hints=false;config.chestStorageEnabled=false;}
    pocketInspectionLock=GetPrivateProfileIntW(L"Interaction",L"PocketInspectionLock",1,path)!=0;
    pocketAnchorHeight=Number(path,L"PocketAnchorHeightMeters",0,0,2.3f);
    pouchHoldMs=std::clamp(GetPrivateProfileIntW(L"Input",L"PouchStowHoldMilliseconds",400,path),200u,1500u);
    config.requireEquippedGrip=GetPrivateProfileIntW(L"Interaction",L"DropEquippedWithoutGrip",0,path)!=0;
    supportForward=Number(path,L"SupportForwardMeters",.30f,.08f,.7f);
    smoothing=Number(path,L"TwoHandSmoothing",18,0,100);
    gripPress=Number(path,L"GripPress",.70f,.2f,1);
    gripRelease=Number(path,L"GripRelease",.45f,0,gripPress-.01f);
    const auto throws=ThrowConfig::Load(path);
    InteractionGame::ConfigureThrows(throws.enabled,scale,throws.minimum,throws.maximum,throws.gain,throws.upwardGain);
    InteractionGame::ConfigureThrowDamage(features.thrownItemHits);
    InteractionGame::ConfigureThrowGravity(Number(path,L"ThrowGravityScale",.55f,.2f,1.f));
    InteractionGame::ConfigurePickup(config.pickupRadius);
    engine=L::Engine(config);
    installed=InteractionGame::Install(exeBase);InteractionGame::SetEnabled(Enabled());
    bodyGrabInstalled=installed.load()&&BodyGrab::Initialize(exeBase);
    if(installed.load())NpcLoot::Initialize(exeBase,path,unitsPerMeter);
    if(installed.load())PropGrab::Initialize(exeBase,path);
    if(installed.load())PhysicalMelee::Initialize(exeBase,path,unitsPerMeter);
    if(installed.load())MeleeAudio::LoadInventoryAssets();
    // Verify elevator recovery before the shared native actor hook is installed.
    if(installed.load()&&GetPrivateProfileIntW(L"Interaction",L"ElevatorRecovery",1,path))NativeElevator::Initialize(exeBase,unitsPerMeter);
    if(installed.load())NativeHostage::Initialize(exeBase,path,unitsPerMeter);
    if(installed.load())NativeContextMenu::Initialize(exeBase);
    if(installed.load()){HandsGame::SetAttachmentOffsetCallback(ReadAttachmentOffset,nullptr);
        HandsGame::SetGripCalibrationCallbacks(CalibratedAttachment,CalibratedPose,nullptr);}
    return installed.load();
}
bool Enabled(){return installed.load()&&configured;}
void Observe(const Hands::TrackingFrame& frame,bool active,bool focused,bool calibrated,std::uint32_t calibration,
             const Hands::Pose* neutralHead,bool controlsArmed,bool roomMoveApplied,bool turnArmed,bool physicalCrouch,
             bool inventorySelecting,bool positionalTracking,UtilityScreen utilityScreen) {
    const DWORD now=GetTickCount();
    const bool quickInventory=NativeContextMenu::QuickInventoryActive();
    const bool yDown=(frame.hands[Hands::Left].buttons&0x200u)!=0;
    BodyDisposal::ObserveUse(features.firstPersonTraversal&&Enabled()&&active,false,now);
    AcquireSRWLockExclusive(&stateLock);
    const bool calibrationChanged=sample.calibration!=calibration;
    sample.frame=frame;sample.enabled=active;sample.focused=focused;sample.calibrated=calibrated;sample.calibration=calibration;
    if(utilityScreen==UtilityScreen::Active&&!utilityReturn.open){
        utilityReturn.open=true;++utilityReturn.sequence;utilityReturn.grips={};
    }else if(utilityScreen==UtilityScreen::Gameplay&&utilityReturn.sequence){
        utilityReturn.open=false;
        if(utilityReturn.grips.known!=3){
            const auto grips=ReadGripLevels(sample,now);
            utilityReturn.grips.pressed|=grips.pressed&~utilityReturn.grips.known;
            utilityReturn.grips.known|=grips.known;
        }
    }
    sample.neutralHead=neutralHead?*neutralHead:Hands::Pose{};
    sample.controlsArmed=controlsArmed;sample.roomMoveApplied=roomMoveApplied;sample.turnArmed=turnArmed;
    sample.physicalCrouch=physicalCrouch;sample.positionalTracking=positionalTracking;
    sample.inventorySelecting=inventorySelecting;
    const unsigned restrained=session.hostage.nativeMode?session.hostage.grip.ownedMask:0u;
    const auto& right=frame.hands[Hands::Right];
    if(!restrained||calibrationChanged)sample.pairTurnRearm=false;
    else if(yDown||quickInventory)sample.pairTurnRearm=true;
    else if(HostageStickValid(frame,Hands::Right,now)&&std::isfinite(right.stick[0])&&
            std::fabs(right.stick[0])<=HostageWalk::TurnDeadzone)
        sample.pairTurnRearm=false;
    float shoulderYaw=0;
    const bool shoulderFrame=!inventorySelecting&&!calibrationChanged&&Fresh(sample,now)&&
        TrackingReference::Heading(frame.head.rotation,shoulderYaw);
    auto& heading=sample.shoulderHeading;
    if(!shoulderFrame){heading={};sample.ears[0]=sample.ears[1]={};}
    else {
        L::Vec3 prior[2]{};bool valid[2]{};
        for(unsigned h=0;h<2;++h){
            const auto& pose=frame.hands[h].pose;
            valid[h]=pose.positionValid&&now-pose.tick<=100&&
                ShoulderZone::Relative(frame.head.position,pose.position,heading.valid?heading.yaw:shoulderYaw,prior[h]);
        }
        heading.Update(shoulderYaw,prior,valid);
    }
    for(unsigned h=0;h<2;++h){
        L::Vec3 point{};
        const auto& pose=frame.hands[h].pose;
        const bool tracked=shoulderFrame&&pose.positionValid&&now-pose.tick<=100&&
            ShoulderZone::Relative(frame.head.position,pose.position,heading.yaw,point);
        auto& zone=sample.shoulder[h];
        auto& ear=sample.ears[h];
        if(tracked){
            const int side=std::fabs(point.x)<.05f?static_cast<int>(h):(point.x<0?Hands::Left:Hands::Right);
            ear.Update(pose.position,now,ShoulderZone::StowReach(point,ear.inside),side);
        }
        const auto ref=shoulderFrame&&now-session.tick<=240?session.held[h]:0;
        const bool blade=ref&&ItemPolicy::Piercing(session.diagnostics.heldType[h]);
        const bool inside=tracked&&ear.inside;
        const bool resting=sample.bladeStow[h].Update(blade?ref:0,inside,pose.position,pose.tick);
        zone.Resolve(ref,now,blade||tracked,inside&&(!blade||resting));
    }
    // Menus and focus/tracking loss can suspend the render pose hook entirely.
    // Invalidate its gesture here too, before a held stick can resume gameplay.
    if(!active||!focused||!calibrated||!turnArmed||inventorySelecting||calibrationChanged||
       now-frame.tick>100||!HandFresh(frame.hands[Hands::Right],now))snapGesture.Suspend();
    if(!Fresh(sample,now)||!HandFresh(frame.hands[Hands::Left],now)||calibrationChanged||
       session.output.hand[Hands::Left].state!=L::State::Empty||session.held[Hands::Left]||!session.held[Hands::Right])
        sample.throwDown=sample.throwArmed=false;
    else {
        if(frame.hands[Hands::Left].trigger<=.45f)sample.throwArmed=true;
        sample.throwDown=sample.throwArmed&&frame.hands[Hands::Left].trigger>=(sample.throwDown?.45f:.65f);
    }
    const bool reloadReady=Fresh(sample,now)&&HandFresh(frame.hands[Hands::Right],now)&&
        now-session.tick<=100&&session.diagnostics.gameplay&&!session.output.paused&&
        session.held[Hands::Right]&&((session.firearmMask&(1u<<Hands::Right))||ItemPolicy::Firearm(session.diagnostics.heldType[Hands::Right]));
    if(calibrationChanged||!reloadReady||sample.reloadRef!=session.held[Hands::Right]||sample.reloadPlayer!=session.player)
        sample.reloadArmed=false;
    sample.reloadRef=session.held[Hands::Right];sample.reloadPlayer=session.player;
    if(reloadReady&&!(frame.hands[Hands::Right].buttons&1u))sample.reloadArmed=true;
    const bool nativeButton=features.buttonReload&&!OptionsBridge::Current().immersiveReload;
    const bool buttonDown=(frame.hands[Hands::Right].buttons&1u)!=0;
    const bool buttonReady=Fresh(sample,now)&&HandFresh(frame.hands[Hands::Right],now)&&
        now-session.tick<=100&&session.diagnostics.gameplay&&!session.output.paused&&session.held[Hands::Right];
    if(!buttonDown||calibrationChanged)sample.pouchConsumeA=false;
    if(nativeButton&&buttonReady&&buttonDown)sample.pouchConsumeA=true;
    sample.pouchButton=pouchButton.Tick(nativeButton&&buttonReady&&!inventorySelecting&&!NativeContextMenu::Active()&&!NativeContextMenu::QuickInventoryActive(),
        ((std::uint64_t(session.player)<<32)|session.held[Hands::Right])^(session.sceneGeneration*0x9E3779B97F4A7C15ull),calibration,
        buttonDown,session.output.hand[Hands::Right].stowReady,now,pouchHoldMs,!config.pockets.confirmation);
    for(int h=0;h<2;++h) {
        const auto triggerRef=session.output.hand[h].state==L::State::Support?
            session.output.hand[h].ref:session.held[h];
        if(calibrationChanged||!Fresh(sample,now)||!HandFresh(frame.hands[h],now)||sample.fireReference[h]!=triggerRef) {
            sample.fireArmed[h]=sample.fireDown[h]=false;sample.fireReference[h]=triggerRef;
        }
        if(Fresh(sample,now)&&HandFresh(frame.hands[h],now)) {
            if(frame.hands[h].trigger<=.45f)sample.fireArmed[h]=true;
            sample.fireDown[h]=sample.fireArmed[h]&&frame.hands[h].trigger>=(sample.fireDown[h]?.45f:.65f);
        }
    }
    const int receivingHand=frame.hands[Hands::Right].grip>=gripPress?Hands::Right:
        frame.hands[Hands::Left].grip>=gripPress?Hands::Left:!session.held[Hands::Left]?Hands::Left:Hands::Right;
    ContextMenuLogic::GripSample quickGrip{};
    quickGrip.scroll=frame.hands[Hands::Right].stick[0];
    quickGrip.restrained=restrained;
    quickGrip.blocked=session.bodies.ownedMask|session.props.grip.ownedMask|session.hostage.grip.ownedMask|session.pdaMask|session.reloadOwners;
    static unsigned quickGripDown=0;
    for(unsigned h=0;h<2;++h){
        const auto& hand=frame.hands[h];
        const unsigned bit=1u<<h;
        if(session.output.hand[h].state==L::State::Support||session.output.hand[h].state==L::State::Receive)
            quickGrip.blocked|=bit;
        if(hand.inputValid&&now-frame.tick<=100&&std::isfinite(hand.grip)&&hand.grip>=0&&hand.grip<=1.05f){
            quickGrip.valid|=bit;
            if(hand.grip>=((quickGripDown&bit)?gripRelease:gripPress))quickGrip.down|=bit;
        }
    }
    quickGripDown=quickGrip.down;
    ReleaseSRWLockExclusive(&stateLock);
    const bool hand=frame.hands[Hands::Left].inputValid&&now-frame.tick<=100;
    NativeContextMenu::Observe(Enabled()&&(active||NativeContextMenu::Active()||NativeContextMenu::QuickInventoryActive())&&
        focused&&calibrated&&!inventorySelecting,
        (frame.hands[Hands::Left].buttons&0x200u)!=0,
        std::hypot(frame.hands[Hands::Left].stick[0],frame.hands[Hands::Left].stick[1])>.35f,
        frame.hands[Hands::Right].stick[1],now,receivingHand,Enabled()&&focused&&calibrated,
        &quickGrip,hand);
}
void AfterPose(const HandsGame::Context& context,void*) {
    if(!Enabled())return;
    HandsMath::Transform held[2]{};std::uint32_t heldRef[2]{};
    for(unsigned h=0;h<2;++h)HandsGame::ReadHeldRenderPose(context,h,heldRef[h],held[h]);
    AcquireSRWLockExclusive(&stateLock);
    solvedPose=context;solvedTick=GetTickCount();
    // StateFit precedes native long-gun IK. Only its final pre-VR snapshot
    // describes an authored hold; context.wrist here is already the VR solve.
    const auto right=Hands::Right,left=Hands::Left;
    if(!context.actionBusy&&context.nativeSupportRef&&session.player==context.player&&!session.output.paused&&solvedTick-session.tick<=100&&
       session.twoHanded[right]&&context.nativeSupportRef==session.held[right]&&!session.held[left]&&
       (!session.attachment[right].contact.valid||features.nativeSupportGrip)&&
       session.output.hand[left].state!=L::State::Support&&context.weaponGrip[right]&&
       (session.attachment[right].ref!=session.held[right]||session.attachment[right].contactSocket==0)&&
       (authoredSupport.player!=session.player||authoredSupport.generation!=session.generation||
         authoredSupport.ref!=session.held[right]||authoredSupport.type!=session.diagnostics.heldType[right]||
         authoredSupport.variant!=context.weaponVariant[right])) {
        float forward[3]{},up[3]{};InteractionMath::SupportPose captured{};
        float anchor[3]{};std::memcpy(anchor,context.nativeSupportOwner.position,sizeof(anchor));
        const bool relativeToAttacher=context.wristAttacherOffsetValid[right];
        if(relativeToAttacher){
            WeaponGrip::Frame wrist{};std::memcpy(wrist.origin,anchor,sizeof(anchor));
            std::memcpy(wrist.basis,context.nativeSupportOwner.rotation,sizeof(wrist.basis));
            WeaponGrip::Point(wrist,context.wristAttacherOffset[right],1,anchor);
        }
        if(HandsWeaponGrip::WorldAxes(context.gripAxes[right],context.nativeSupportOwner.rotation,forward,up)&&
           InteractionMath::CaptureSupportPose(InteractionMath::Read3(anchor),
               InteractionMath::Read3(forward),InteractionMath::Read3(up),context.nativeSupportWrist,scale,captured)&&
           captured.offsetMeters.z>=.08f&&captured.offsetMeters.z<=.75f&&
           std::fabs(captured.offsetMeters.x)<=.12f&&std::fabs(captured.offsetMeters.y)<=.20f)
             authoredSupport={session.player,session.generation,session.held[right],session.diagnostics.heldType[right],captured,context.weaponVariant[right],relativeToAttacher};
    }
    for(unsigned h=0;h<2;++h){solvedHeld[h]=held[h];solvedHeldRef[h]=heldRef[h];}
    auto& contacts=solvedContacts;const int owner=contacts.owner;
    if(!context.actionBusy&&!contacts.finalized&&owner>=0&&owner<2&&contacts.player==context.player&&
       contacts.generation==session.generation&&contacts.calibration==sample.calibration&&
       contacts.ref==session.held[owner]&&solvedTick-contacts.tick<=100){
        const auto actual=RebaseWeapon(contacts.weapon,contacts.visualOwner,context.wrist[owner]);
         PlaceContact(CaptureContact(contacts.weapon,contacts.nativeOwner),actual,contacts.nativeOwner);
        if(heldRef[owner]==contacts.ref&&context.weaponModelGripValid[owner]){
            const auto& local=context.weaponModelGrip[owner];
            WeaponGrip::Frame item{};
            std::memcpy(item.origin,held[owner].position,sizeof(item.origin));
            std::memcpy(item.basis,held[owner].rotation,sizeof(item.basis));
            HandsMath::Transform modelGrip{};
            WeaponGrip::Point(item,local.position,1,modelGrip.position);
            for(unsigned row=0;row<3;++row)WeaponGrip::Vector(item,local.rotation+row*3,modelGrip.rotation+row*3);
            contacts.renderedModelGrip=CaptureContact(actual,modelGrip);
        }
        for(int h=0;h<2;++h)if(contacts.hands[h].valid){
            const auto visual=CaptureContact(contacts.weapon,contacts.visual[h]);
            contacts.hands[h]=RemoveVisualCorrection(CaptureContact(actual,context.wrist[h]),contacts.hands[h],visual);
        }
        contacts.weapon=actual;contacts.visualOwner=context.wrist[owner];contacts.finalized=true;
        if(contacts.renderedModelGrip.valid&&heldSupportContact.modelSpace&&heldSupportContact.owner==owner&&
           heldSupportContact.ref==contacts.ref&&heldSupportContact.sequence==session.supportSequence){
            HandsMath::Transform expected{};
            if(PlaceContact(heldSupportContact.pose,RenderedGripFrame(contacts),expected)){
                float error=0;
                for(unsigned a=0;a<3;++a){const float d=expected.position[a]-context.wrist[1-owner].position[a];error+=d*d;}
                contacts.supportErrorCm=std::sqrt(error)*100/scale;
            }
        }
    }
    if(headingPlayer!=context.player){headingPlayer=context.player;haveNormalHeading=false;}
    const bool headingBusy=context.actionBusy&&!context.reloadView;
    if(!headingBusy&&context.cameraMode!=3){
        float position[3]{};haveNormalHeading=BuildCameraAnchor(context.cameraBasis,context.headPosition,normalHeading,position);
    }else if(haveNormalHeading)std::memcpy(solvedPose.cameraBasis,normalHeading,sizeof(normalHeading));
    const bool hostage=session.hostage.nativeMode&&(session.hostage.grip.ownedMask||session.hostage.nativeActive);
    if(hostage&&hostageRootEye.player==context.player&&hostageRootEye.ready)
        hostageRootEye.reference=sample.neutralHead.tick;
    const bool wasHeld=hostageHeading.active&&hostageHeading.player==context.player&&hostageHeading.reference==sample.neutralHead.tick;
    const bool heldView=hostageExit.Update(context.player,sample.neutralHead.tick,solvedTick,hostage,context.cameraMode,session.hostage.grip.ownedMask);
    hostageEye.Update(context.player,sample.neutralHead.tick,solvedTick,heldView);
    if(wasHeld&&!heldView&&context.cameraMode==2&&haveNormalHeading)
        bodyEngine.Rebase(context.player,sample.calibration,normalHeading,hostageHeading.basis);
    // The render camera retains its pre-action room view. Match that reference
    // when native FPS resumes, without recentering HMD/controllers or room origin.
    // Interaction command generations intentionally change when gameplay is
    // suspended by a menu/action. The room heading must survive that exact
    // interval: binding it to the command generation discarded the saved
    // pre-action heading on the second animation frame, accumulating drift.
    actionHeading.Identity(context.player,session.sceneGeneration,sample.neutralHead.tick);
    float actorRoot[9]{},actorPosition[3]{},resumeHeading[9]{};
    const auto rootReader=[](auto at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    const bool rootValid=ReadActorWorldRoot(context.player,rootReader,actorRoot,actorPosition);
    solvedActorRootValid=rootValid;if(rootValid)std::memcpy(solvedActorRoot,actorPosition,sizeof(solvedActorRoot));
    if(heldView){actionHeading.pending=false;actionHeading.ready=false;}
    if(headingBusy&&!heldView)actionHeading.Suspend();
    const bool ordinary=!headingBusy&&!heldView&&context.cameraMode==2&&haveNormalHeading;
    if(ordinary&&rootValid&&actionHeading.Resume(actorRoot,resumeHeading)&&
       bodyEngine.Rebase(context.player,sample.calibration,normalHeading,resumeHeading))++actionHeadingRebases;
    BodyHeading::Sample heading{};
    heading.player=context.player;heading.calibration=sample.calibration;heading.tick=solvedTick;
    heading.valid=!heldView&&Fresh(sample,solvedTick)&&!headingBusy&&haveNormalHeading;
    heading.armed=sample.turnArmed;heading.enabled=context.cameraMode==2||(features.fullBody&&context.cameraMode==1);
    const auto& turnHand=sample.frame.hands[Hands::Right];
    const bool snapTurn=VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::SnapTurn,features.snapTurn);
    const bool snapAllowed=snapTurn&&ordinary&&heading.valid&&heading.armed&&sample.enabled&&
        sample.focused&&sample.calibrated&&!sample.inventorySelecting&&
        (!session.output.paused||context.reloadView)&&!(turnHand.buttons&4u)&&turnHand.inputValid&&
        turnHand.pose.orientationValid&&turnHand.pose.positionValid&&solvedTick-turnHand.pose.tick<=100;
    const float snap=snapGesture.Tick(context.player,session.sceneGeneration,sample.calibration,
        turnHand.stick[0],turnHand.stick[1],snapAllowed,snapTurnDegrees,solvedTick);
    heading.stick=snapTurn?0:turnHand.stick[0];
    std::memcpy(heading.reference,sample.neutralHead.rotation,sizeof(heading.reference));
    std::memcpy(heading.head,sample.frame.head.rotation,sizeof(heading.head));
    std::memcpy(heading.nativeBasis,normalHeading,sizeof(heading.nativeBasis));
    heading.nativePitch=std::atan2(context.cameraBasis[1],context.cameraBasis[0]*normalHeading[0]+context.cameraBasis[2]*normalHeading[2]);
    bodyOutput=bodyEngine.Tick(heading,snap);bodyReferenceTick=sample.neutralHead.tick;bodyCalibration=sample.calibration;
    if(bodyOutput.snapRadians){++snapTurns;snapTurnLastDegrees=bodyOutput.snapRadians*180.f/SnapTurn::Pi;}
    if(ordinary&&rootValid){
        float clean[9]{};std::memcpy(clean,normalHeading,sizeof(clean));
        BodyHeading::Compensate(clean,bodyOutput.consumed);
        actionHeading.Remember(clean,actorRoot);
        if(hostageEye.weight==0){
            // Remember the exact ordinary eye anchor before its fixed forward
            // offset. The paired animation can move the head bone before the
            // grab action settles into its final stance.
            float eye[3]{};
            TrackingReference::EyeAnchor(context.bodyPosition,context.headPosition,scale,features.seatedMode,eye);
            hostageRootEye.Remember(context.player,sample.neutralHead.tick,clean,actorPosition,eye);
        }
    }
    if(haveNormalHeading){
        float pairBasis[9]{},pairEye[3]{};
        const bool pairBasisValid=heldView&&BuildCameraAnchor(rootValid?actorRoot:context.bodyBasis,
            context.headPosition,pairBasis,pairEye);
        const bool turning=hostage&&session.hostage.grip.ownedMask&&Fresh(sample,solvedTick)&&
            !sample.inventorySelecting&&!NativeContextMenu::Active()&&!NativeContextMenu::QuickInventoryActive()&&HostagePairTurn(sample,solvedTick)!=0;
        hostageHeading.Update(context.player,sample.neutralHead.tick,solvedTick,heldView,
            normalHeading,bodyOutput.consumed,turning,pairBasisValid?pairBasis:nullptr);
    }
    ReleaseSRWLockExclusive(&stateLock);
    if(!context.actionBusy){
        using SyncSceneAmmo=void(__cdecl*)(std::uint32_t,const float*,const float*,const float*,const float*);
        static SyncSceneAmmo syncSceneAmmo=nullptr;
        if(!syncSceneAmmo)if(const auto module=GetModuleHandleW(L"BloodMoneyReload.dll"))
            syncSceneAmmo=reinterpret_cast<SyncSceneAmmo>(GetProcAddress(module,"BloodMoneyReload_SyncSceneAmmoRenderPose"));
        if(syncSceneAmmo)syncSceneAmmo(static_cast<std::uint32_t>(context.player),
            context.wrist[0].rotation,context.wrist[0].position,context.wrist[1].rotation,context.wrist[1].position);
    }
    if(!context.actionBusy&&((heldRef[0]!=0)!=(heldRef[1]!=0))){
        using Sync=void(__cdecl*)(std::uint32_t,std::uint32_t,const float*,const float*,const float*,const float*);
        static Sync sync=nullptr;
        if(!sync)if(const auto module=GetModuleHandleW(L"BloodMoneyReload.dll"))
            sync=reinterpret_cast<Sync>(GetProcAddress(module,"BloodMoneyReload_SyncMagazineRenderPose"));
        const unsigned owner=heldRef[1]?1u:0u;
        const auto& wrist=context.wrist[1-owner];
        if(sync)sync(static_cast<std::uint32_t>(context.player),heldRef[owner],held[owner].rotation,held[owner].position,wrist.rotation,wrist.position);
    }
    PhysicalMelee::Capture(context,heading.calibration,heldRef,held);
}
bool ConnectPlayerTick() {
    if(playerTickConnected.load())return true;
    const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
    if(!module)return false;
    const auto reg=reinterpret_cast<PlayerTick::Register>(GetProcAddress(module,"BloodMoneyReload_RegisterHandsTick"));
    if(reg&&reg(PlayerTick::Version,GameplayTick))playerTickConnected=true;
    return playerTickConnected.load();
}
void __cdecl GameplayTick(std::uintptr_t player) {
    if(!Enabled())return;
    RuntimeCost::Scope totalCost(costs[GameplayCost]);
    const auto frameTime=RuntimeCost::Now();static thread_local std::uint64_t previousFrameTime=0;
    if(previousFrameTime&&frameTime-previousFrameTime<5000000)costs[TickIntervalCost].Record(frameTime-previousFrameTime);
    previousFrameTime=frameTime;
    NativeContextMenu::Pump();
    static std::uint32_t appliedModifiers=0;
    const auto currentModifiers=OptionsBridge::ModifierMask();
    if(appliedModifiers!=currentModifiers){
        appliedModifiers=currentModifiers;
        InteractionGame::ConfigureInventoryAnimations(VRModifiers::Enabled(currentModifiers,VRModifiers::InventoryEquipAnimations,features.inventoryEquipAnimations));
        InteractionGame::ConfigureBladeRecovery(VRModifiers::Enabled(currentModifiers,VRModifiers::RecoverThrownBlades,features.recoverThrownBlades));
        InteractionGame::ConfigureThrowDamage(VRModifiers::Enabled(currentModifiers,VRModifiers::ThrownItemHits,features.thrownItemHits));
    }
    HandsGame::Context context{};DWORD captured{};
    InteractionGame::Geometry geometry{};
    AcquireSRWLockShared(&stateLock);context=solvedPose;captured=solvedTick;
    for(unsigned h=0;h<2;++h){
        std::memcpy(geometry.heldWorld[h].basis,solvedHeld[h].rotation,36);
        std::memcpy(geometry.heldWorld[h].position,solvedHeld[h].position,12);
        geometry.heldWorld[h].valid=solvedHeldRef[h]&&HandsMath::Detail::ValidTransform(solvedHeld[h],false);
        geometry.heldRef[h]=solvedHeldRef[h];
    }
    ReleaseSRWLockShared(&stateLock);
    const bool fresh=captured&&context.player==player&&GetTickCount()-captured<=100;
    if(!fresh)for(unsigned h=0;h<2;++h){geometry.heldWorld[h]={};geometry.heldRef[h]=0;}
    AcquireSRWLockShared(&stateLock);
    geometry.calibration=sample.calibration;
    geometry.resumeGripTracking=true;
    geometry.utilityOpen=utilityReturn.open;
    geometry.utilitySequence=utilityReturn.sequence;
    geometry.utilityKnownGrips=utilityReturn.grips.known;
    geometry.utilityPressedGrips=utilityReturn.grips.pressed;
    // Inventory intentionally suspends interaction gestures. Retention uses
    // the separate fresh UI sample, never that suspended gameplay gate.
    const DWORD now=GetTickCount();
    const bool retainFresh=sample.focused&&sample.calibrated&&sample.frame.present&&sample.frame.mounted&&
        now-sample.frame.tick<=100&&HandFresh(sample.frame.hands[Hands::Left],now);
    const auto grips=ReadGripLevels(sample,now);
    geometry.knownGrips=grips.known;geometry.pressedGrips=grips.pressed;
    geometry.inventorySelecting=retainFresh&&sample.inventorySelecting;
    geometry.retainLeftInventoryItem=retainFresh&&sample.frame.hands[Hands::Left].grip>=gripRelease;
    geometry.retainIndependentLeftWeapon=retainFresh&&HandFresh(sample.frame.hands[Hands::Right],now)&&!sample.inventorySelecting&&
        session.held[Hands::Left]&&session.held[Hands::Right]&&
        (session.twoHanded[Hands::Right]||session.twoHanded[Hands::Left])&&
        sample.frame.hands[Hands::Left].grip>=gripRelease&&
        sample.frame.hands[Hands::Right].grip>=gripRelease&&
        !(sample.reloadArmed&&(sample.frame.hands[Hands::Right].buttons&1u));
    ReleaseSRWLockShared(&stateLock);
    geometry.actionBusy=context.actionBusy;
    std::memcpy(geometry.bodyWorld.basis,context.bodyBasis,sizeof(context.bodyBasis));
    std::memcpy(geometry.bodyWorld.position,context.bodyPosition,sizeof(context.bodyPosition));geometry.bodyWorld.valid=fresh;
    geometry.headWorld=geometry.bodyWorld;
    std::memcpy(geometry.headWorld.position,context.headPosition,sizeof(context.headPosition));
    for(int h=0;h<2;++h) {
        std::memcpy(geometry.wristWorld[h].basis,context.wrist[h].rotation,sizeof(context.wrist[h].rotation));
        std::memcpy(geometry.wristWorld[h].position,context.wrist[h].position,sizeof(context.wrist[h].position));
        geometry.wristWorld[h].valid=fresh&&HandsMath::Detail::ValidTransform(context.wrist[h],false);
    }
    AcquireSRWLockShared(&stateLock);
    if(fresh&&physicalPlayer==player&&physicalCalibration==sample.calibration&&GetTickCount()-physicalTick<=100)
        for(int h=0;h<2;++h)if(physicalActive[h]) {
            std::memcpy(geometry.pickupWorld[h].basis,physicalTargets[h].rotation,sizeof(geometry.pickupWorld[h].basis));
            std::memcpy(geometry.pickupWorld[h].position,physicalTargets[h].position,sizeof(geometry.pickupWorld[h].position));
            std::copy_n(physicalPickupDirection[h],3,geometry.pickupDirection[h]);
            geometry.pickupWorld[h].valid=true;
        }
    ReleaseSRWLockShared(&stateLock);
    {RuntimeCost::Scope cost(costs[NativeAdapterCost]);InteractionGame::Tick(player,Produce,Commit,nullptr,&geometry);}
    AcquireSRWLockExclusive(&stateLock);session.firearmMask=0;
    for(unsigned h=0;h<2;++h)if(fresh&&context.weaponGrip[h]&&session.held[h]&&
        (session.diagnostics.heldType[h]<0||ItemPolicy::Firearm(session.diagnostics.heldType[h])))session.firearmMask|=1u<<h;
    ReleaseSRWLockExclusive(&stateLock);
    Sample observed{};Session state{};float bodyYaw=0;HostageView::Heading viewHeading{};
    RoomHeadingChange headingChange{};
    AcquireSRWLockExclusive(&stateLock);observed=sample;state=session;bodyYaw=bodyOutput.consumed;viewHeading=hostageHeading;
    if(roomHeadingChange.player){
        if(roomHeadingChange.player!=player||roomHeadingChange.scene!=state.sceneGeneration||
           (observed.calibration!=roomHeadingChange.from&&observed.calibration!=roomHeadingChange.to))roomHeadingChange={};
        else if(observed.calibration==roomHeadingChange.to){
            if(observed.neutralHead.tick==roomHeadingChange.reference)headingChange=roomHeadingChange;
            roomHeadingChange={};
        }
    }
    ReleaseSRWLockExclusive(&stateLock);
    RoomScale::Sample room{};room.player=player;room.calibration=observed.calibration;room.tick=GetTickCount();room.unitsPerMeter=scale;
    unsigned releasedTriggers=0,dryTriggers=0;
    if(Fresh(observed,room.tick))for(unsigned h=0;h<2;++h){
        const auto& hand=observed.frame.hands[h];
        if(hand.inputValid&&std::isfinite(hand.trigger)&&hand.trigger<=.45f)releasedTriggers|=1u<<h;
    }
    const auto liveTriggers=FireMask(room.tick,&dryTriggers);
    HandsAim::UpdateTriggers(liveTriggers,dryTriggers,releasedTriggers);
    room.bodyYaw=bodyYaw;
    const bool pairedHostage=state.hostage.nativeMode&&(state.hostage.grip.ownedMask||state.hostage.nativeActive);
    const bool hostageMovement=pairedHostage&&viewHeading.active&&viewHeading.player==player&&
        viewHeading.reference==observed.neutralHead.tick;
    room.valid=fresh&&Fresh(observed,room.tick)&&state.diagnostics.gameplay&&!state.diagnostics.busy&&
        observed.neutralHead.positionValid&&observed.neutralHead.orientationValid;
    room.enabled=true;
    room.controlsArmed=observed.controlsArmed&&observed.positionalTracking&&roomConfigured&&context.cameraMode!=3&&!pairedHostage;
    room.moveApplied=observed.roomMoveApplied&&!pairedHostage;
    std::memcpy(room.referenceRotation,observed.neutralHead.rotation,sizeof(room.referenceRotation));
    std::memcpy(room.referencePosition,observed.neutralHead.position,sizeof(room.referencePosition));
    std::memcpy(room.headPosition,observed.frame.head.position,sizeof(room.headPosition));
    std::memcpy(room.bodyPosition,context.bodyPosition,sizeof(room.bodyPosition));
    std::memcpy(room.eyePosition,context.headPosition,sizeof(room.eyePosition));
    room.stick[0]=observed.frame.hands[Hands::Left].stick[0];room.stick[1]=observed.frame.hands[Hands::Left].stick[1];
    float anchorPosition[3]{};
    if(!BuildCameraAnchor(hostageMovement?context.bodyBasis:context.cameraBasis,context.headPosition,room.cameraBasis,anchorPosition))room.valid=false;
    else if(hostageMovement)room.bodyYaw=viewHeading.MovementYaw(room.cameraBasis);
    if(headingChange.player)roomEngine.RebaseHeading(player,headingChange.from,headingChange.to);
    const bool buttonCrouch=features.crouch&&HandFresh(observed.frame.hands[Hands::Right],room.tick)&&
        (observed.frame.hands[Hands::Right].buttons&2u);
    const auto read=[](auto at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    float rootBasis[9]{},rootPoint[3]{};
    const float floor=ReadActorWorldRoot(player,read,rootBasis,rootPoint)?rootPoint[1]:context.bodyPosition[1];
    const float nativeHeight=context.headPosition[1]-floor;
    const auto updated=roomEngine.Tick(room);
    std::uint32_t stance=0;
    const bool stanceKnown=read(player+0xB64,stance);
    const bool crouch=stanceKnown?NativeSneakIdle::Crouching(stance):updated.eyeDrop>scale*.20f;
    const bool buttonOnly=!VRModifiers::Enabled(currentModifiers,VRModifiers::PhysicalCrouch,features.physicalCrouch)&&!features.seatedMode;
    const float seatedHeight=seatedEyeAnchor.Tick(player,state.sceneGeneration,room.valid&&!context.actionBusy&&context.cameraMode==2&&
        (features.seatedMode||(!crouch&&!buttonCrouch)),features.seatedMode&&crouch,nativeHeight,room.tick,scale);
    const float buttonDrop=buttonCrouchCamera.Tick(player,state.sceneGeneration,room.tick,room.valid&&stanceKnown,
        buttonOnly&&crouch,scale);
    const float physicalDrop=crouchCamera.Tick(player,observed.calibration,updated.eyeDrop,!buttonOnly&&observed.physicalCrouch,
        room.valid,buttonCrouch,scale);
    const float drop=buttonOnly?(seatedHeight>0?buttonDrop:0):physicalDrop;
    AcquireSRWLockExclusive(&stateLock);roomOutput=updated;cameraEyeDrop=drop;seatedEyeHeight=seatedHeight;roomPlayer=player;roomReferenceTick=observed.neutralHead.tick;ReleaseSRWLockExclusive(&stateLock);
}
void AdjustTargets(const HandsGame::Context& context,HandsMath::Transform targets[2],const bool active[2],
                   HandsAim::Ray rays[2],const float aimUp[2][3],unsigned long now,const float* trackingHead,const float* trackingBasis,const float* trackingHeadRotation,
                   StereoPose::Frame stereo,unsigned* bodyContactMask) {
    RuntimeCost::Scope totalCost(costs[TargetsCost]);
    (void)trackingHead;(void)trackingBasis;(void)trackingHeadRotation; // Produce authors the only belt frame.
    const HandsMath::Transform rawTargets[2]{targets[0],targets[1]};
    ElevatorTransport::Carrier carrier{};
    if(active[0]||active[1])InteractionGame::ReadPlayerCarrier(context.player,carrier);
    AcquireSRWLockExclusive(&stateLock);
    physicalPlayer=context.player;physicalTick=now;physicalCalibration=sample.calibration;
    physicalCarrier=carrier;
    std::memcpy(physicalGripAxes,context.gripAxes,sizeof(physicalGripAxes));
    for(int h=0;h<2;++h){
        physicalTargets[h]=targets[h];physicalActive[h]=active[h];
        std::copy_n(rays[h].direction,3,physicalPickupDirection[h]);
    }
    ReleaseSRWLockExclusive(&stateLock);
    rayPlayer=context.player;rayTick=now;
    for(int h=0;h<2;++h){lastRays[h]=rays[h];std::memcpy(lastUp[h],aimUp[h],3*sizeof(float));}
    Session state{};std::uint32_t calibration=0;bool directAllowed=false;
    AcquireSRWLockShared(&stateLock);state=session;calibration=sample.calibration;
    directAllowed=sample.enabled&&sample.focused&&sample.calibrated&&Fresh(sample,now);ReleaseSRWLockShared(&stateLock);
    // Both the saved-profile and automatic solvers share this state. The
    // profile path returns early below, so reset its old angular correction
    // before either path sees a new player, native lifecycle or VR reference.
    if(supportPlayer!=state.player||supportGeneration!=state.generation||supportCalibration!=calibration){
        supportFilter={};supportRef=0;supportPrimary=-1;supportAppliedTick=0;
        heldSupportContact={};
        supportPlayer=state.player;supportGeneration=state.generation;supportCalibration=calibration;
    }
    if(bodyContactMask)*bodyContactMask=0;
    // The ragdoll solver has already placed this contact against the world.
    // Use the same point for the palm and leave the controller target intact.
    if(directAllowed&&state.player==context.player&&now-state.tick<=100&&!state.output.paused)
        for(unsigned h=0;h<2;++h)if(active[h]&&(state.bodies.ownedMask&(1u<<h))){
            float point[3]{};
            if(!BodyGrab::RenderGripPoint(context.player,h,now,stereo,point))continue;
            const auto palm=HandPalm::Center<InteractionMath::Vec3>(targets[h].rotation,targets[h].position,scale);
            const float center[]{palm.x*scale,palm.y*scale,palm.z*scale};
            for(unsigned a=0;a<3;++a)targets[h].position[a]+=point[a]-center[a];
            std::copy_n(targets[h].position,3,rays[h].origin);
            if(bodyContactMask)*bodyContactMask|=1u<<h;
        }
    float correctedUp[2][3]{};std::memcpy(correctedUp,aimUp,sizeof(correctedUp));
    for(int h=0;h<2;++h){
        const auto& attachment=state.attachment[h];
        if(!active[h]||!rays[h].active||!attachment.retainedAim||attachment.ref!=state.held[h]||
           state.player!=context.player||now-state.tick>100||state.output.paused)continue;
        using namespace InteractionMath::Detail;
        V f{},u{},r{};Q controller{},world{};
        const Q relative{attachment.relativeAim[0],attachment.relativeAim[1],attachment.relativeAim[2],attachment.relativeAim[3]};
        const auto* forward=attachment.wristRelativeAim?rawTargets[h].rotation:rays[h].direction;
        const auto* up=attachment.wristRelativeAim?rawTargets[h].rotation+3:aimUp[h];
        if(!Frame(InteractionMath::Read3(forward),InteractionMath::Read3(up),f,u,r)||
           !FrameRotation(r,u,f,controller)||!Unit(Multiply(controller,relative),world))continue;
        InteractionMath::TwoHandState retained{{world.x,world.y,world.z,world.w},true};
        InteractionMath::TwoHandInput input{};input.primaryWrist=targets[h];input.unitsPerMeter=scale;
        input.oneHandForward=InteractionMath::Read3(rays[h].direction);input.oneHandUp=InteractionMath::Read3(aimUp[h]);
        InteractionMath::TwoHandResult result{};
        if(InteractionMath::HoldTwoHandAim(input,retained,result)){
            targets[h]=result.wrist;InteractionMath::Write3(result.forward,rays[h].direction);
            InteractionMath::Write3(result.up,correctedUp[h]);
        }
    }
    // A two-hand correction lives only while that grip is held. Do not
    // latch its final angle onto ordinary trigger-hand aiming on release.
    // Attachment-relative rotations above belong to actual handoffs only.
    auto rememberAim=[&](int h,InteractionMath::Vec3 forward,InteractionMath::Vec3 up){
        lastRays[h]=rays[h];InteractionMath::Write3(forward,lastRays[h].direction);InteractionMath::Write3(up,lastUp[h]);
    };
    auto rememberContacts=[&](int owner,int support,const WeaponGrip::Frame& weapon,const HandsMath::Transform base[2],const HandsMath::Transform& native){
        const auto modelGrip=solvedContacts.player==context.player&&solvedContacts.generation==state.generation&&
            solvedContacts.ref==state.held[owner]&&solvedContacts.owner==owner&&solvedContacts.calibration==calibration&&
            solvedContacts.variant==context.weaponVariant[owner]&&now-solvedContacts.tick<=100?solvedContacts.renderedModelGrip:ContactPose{};
        solvedContacts={context.player,state.generation,state.held[owner],calibration,now,owner,weapon,targets[owner]};
        solvedContacts.visual[0]=targets[0];solvedContacts.visual[1]=targets[1];
        solvedContacts.nativeOwner=native;
        solvedContacts.weaponGeometry=context.weaponModelGripValid[owner];
        solvedContacts.muzzleDistance=context.weaponReach[owner];
        solvedContacts.variant=context.weaponVariant[owner];
        solvedContacts.foregrip=context.weaponForegrip[owner];
        solvedContacts.renderedModelGrip=modelGrip;
        solvedContacts.hands[owner]=CaptureContact(weapon,base[owner]);
        if(support>=0&&active[support])solvedContacts.hands[support]=CaptureContact(weapon,base[support]);
        if(context.wristAttacherOffsetValid[owner]){
            // Preserve the render pivot separately from the logical wrist.
            // Native GetIKBone applies bind conversion to rotation only; the
            // complete rest-chain translation still offsets the visible gun.
            auto grip=native;WeaponGrip::Frame wrist{};std::memcpy(wrist.basis,native.rotation,sizeof(wrist.basis));std::memcpy(wrist.origin,native.position,sizeof(wrist.origin));
            WeaponGrip::Point(wrist,context.wristAttacherOffset[owner],1,grip.position);
            solvedContacts.renderGrip=CaptureContact(weapon,grip);
        }
    };
    auto compensateRest=[&](int owner,const WeaponGrip::Frame& weapon,HandsMath::Transform& native){
        const auto& attachment=state.attachment[owner];
        if(attachment.ref!=state.held[owner]||!attachment.renderGrip.valid||!context.wristAttacherOffsetValid[owner])return;
        float desired[3]{},rest[3]{};WeaponGrip::Point(weapon,attachment.renderGrip.point,scale,desired);
        WeaponGrip::Frame wrist{};std::memcpy(wrist.basis,native.rotation,sizeof(wrist.basis));WeaponGrip::Vector(wrist,context.wristAttacherOffset[owner],rest);
        for(int a=0;a<3;++a)native.position[a]=desired[a]-rest[a];
    };
    AcquireSRWLockExclusive(&stateLock);calibratedHands[0].valid=calibratedHands[1].valid=false;ReleaseSRWLockExclusive(&stateLock);
    const bool liveSupport=Enabled()&&state.player==context.player&&now-state.tick<=100&&!state.output.paused;
    if(liveSupport&&heldSupportContact.pose.valid){
        const int owner=heldSupportContact.owner;
        const auto& support=state.output.hand[1-owner];
        if(state.supportSequence!=heldSupportContact.sequence||support.state!=L::State::Support||support.primaryHand!=owner||support.ref!=heldSupportContact.ref||
           state.held[owner]!=heldSupportContact.ref||context.weaponVariant[owner]!=heldSupportContact.variant)
            heldSupportContact={};
    }
    // Native long-gun animation is authored with the trigger in the right
    // hand. Save its actual weapon-local foregrip while that reference is
    // there; the right wrist after a left-hand transfer is not a new socket.
    if(authoredSupport.player!=state.player||authoredSupport.generation!=state.generation)authoredSupport={};
    for(int h=0;h<2;++h)if(authoredSupport.ref&&authoredSupport.ref==state.held[h]&&
        authoredSupport.variant!=context.weaponVariant[h])authoredSupport={};
    bool explicitSupport[2]{},profiledSupportPoint[2]{},profiledSupportRotation[2]{},previewingSupport=false,exactProfileVariant=false;
    // Resolve the visual foregrip after either aim branch has settled the gun.
    auto finishSupport=[&](){
        if(GripEditor::Open()||previewingSupport){heldSupportContact={};return;}
        if(!liveSupport||context.actionBusy)return;
        for(int support=0;support<2;++support){
            const auto& held=state.output.hand[support];const int owner=held.primaryHand;
            if(held.state!=L::State::Support||owner<0||owner>1||!active[support]||!active[owner]||
               held.ref!=state.held[owner]||!ItemPolicy::Firearm(state.diagnostics.heldType[owner])||solvedContacts.player!=context.player||
               solvedContacts.tick!=now||solvedContacts.owner!=owner||solvedContacts.ref!=held.ref)continue;
            // A fore-end owner has the opposite socket in the other hand;
            // it must not be replaced by a second fore-end wrist.
            if(state.attachment[owner].ref==held.ref&&state.attachment[owner].contactSocket==1)continue;
            const auto& weapon=solvedContacts.weapon;
            if(!heldSupportContact.pose.valid){
                const auto type=state.diagnostics.heldType[owner];
                const auto variant=context.weaponVariant[owner];
                const bool nativeAvailable=features.nativeSupportGrip&&authoredSupport.ref==held.ref&&
                    authoredSupport.type==type&&authoredSupport.variant==variant;
                const bool useNative=nativeAvailable&&!exactProfileVariant&&!explicitSupport[support];
                const bool useFallback=!useNative&&!exactProfileVariant&&context.weaponModelGripValid[owner]&&
                    (!profiledSupportPoint[support]||!profiledSupportRotation[support]);
                HandsMath::Transform base{};
                if(!PlaceContact(solvedContacts.hands[support],weapon,base))continue;
                const bool useModel=!exactProfileVariant&&ModelForegrip(solvedContacts,support,nativeAvailable?&authoredSupport:nullptr,base);
                if(!useModel&&(useNative||useFallback)){
                    auto pose=useNative?authoredSupport.pose:RightForegripFallback(ForegripLength(context.weaponReach[owner]));
                    if((useNative?Hands::Left:Hands::Right)!=support&&!InteractionMath::MirrorSupportPose(pose,pose))continue;
                    float point[3]{};const float local[]{pose.offsetMeters.x,pose.offsetMeters.y,pose.offsetMeters.z};
                    WeaponGrip::Vector(weapon,local,point);
                    const float* anchor=solvedContacts.nativeOwner.position;
                    float attacher[3]{};
                    if((useFallback||(useNative&&authoredSupport.relativeToAttacher))&&solvedContacts.renderGrip.valid){
                        WeaponGrip::Point(weapon,solvedContacts.renderGrip.point,scale,attacher);anchor=attacher;
                    }
                    for(int a=0;a<3;++a)point[a]=anchor[a]+point[a]*scale;
                    if(useNative||!profiledSupportPoint[support])std::memcpy(base.position,point,sizeof(point));
                    if(useNative||!profiledSupportRotation[support]){
                        if(!InteractionMath::PlaceSupportPose(pose,InteractionMath::Read3(weapon.basis),
                            InteractionMath::Read3(weapon.basis+3),InteractionMath::Read3(base.position),base))continue;
                    }
                }
                float curl=.65f;
                if(useModel){
                    using Kind=HandsAim::ForegripModel::Kind;
                    if(solvedContacts.foregrip.kind==Kind::Vertical)curl=.95f;
                    if(solvedContacts.foregrip.kind==Kind::Handguard)curl=.82f;
                }
                const auto frame=useModel?RenderedGripFrame(solvedContacts):weapon;
                heldSupportContact={CaptureContact(frame,base),held.ref,variant,state.supportSequence,owner,useModel||useNative||useFallback,curl,useModel};
            }
            HandsMath::Transform visual{};
            const auto frame=heldSupportContact.modelSpace?RenderedGripFrame(solvedContacts):weapon;
            if(!PlaceContact(heldSupportContact.pose,frame,visual))continue;
            solvedContacts.hands[support]=CaptureContact(weapon,visual);
            const bool tuned=GripEditor::TuneForegrip(state.diagnostics.heldType[owner],support,weapon,scale,visual,context.weaponVariant[owner]);
            targets[support]=visual;
            solvedContacts.visual[support]=visual;
            AcquireSRWLockExclusive(&stateLock);
            auto& calibrated=calibratedHands[support];
            if(!calibrated.valid&&heldSupportContact.calibrated){
                calibrated={context.player,held.ref,now,{},visual,.65f,0,true,false};
                calibrated.weapon=weapon;calibrated.socket=1;
            }
            if(calibrated.valid){
                calibrated.visual=visual;calibrated.liveTuned=tuned;
                if(heldSupportContact.curl!=.65f)calibrated.curl=heldSupportContact.curl;
            }
            ReleaseSRWLockExclusive(&stateLock);
        }
    };
    struct SupportFinalizer {decltype(finishSupport)& apply;~SupportFinalizer(){apply();}} supportFinalizer{finishSupport};
    int profileOwner=-1;
    if(state.player==context.player&&now-state.tick<=100&&!context.actionBusy)
        for(int h=0;h<2;++h)if(active[h]&&rays[h].active&&state.held[h]&&state.twoHanded[h]&&ItemPolicy::Firearm(state.diagnostics.heldType[h])){profileOwner=h;break;}
    if(profileOwner>=0){
        const int h=profileOwner,other=1-h,type=state.diagnostics.heldType[h];const auto ref=state.held[h];
        WeaponGrip::Frame weapon{};WeaponGrip::Profile profile{},seed{};
        if(context.weaponModelGripValid[h]){seed.modelValid=1;std::memcpy(seed.model.basis,context.weaponModelGrip[h].rotation,sizeof(seed.model.basis));for(int a=0;a<3;++a)seed.model.origin[a]=context.weaponModelGrip[h].position[a]/scale;}
        if(authoredSupport.ref==ref&&authoredSupport.type==type){
            const auto& native=authoredSupport.pose;seed.sockets[1].position[0]=native.offsetMeters.x;
            seed.sockets[1].position[1]=native.offsetMeters.y;seed.sockets[1].position[2]=native.offsetMeters.z;
            WeaponGrip::Frame reference{};
            for(int hand=0;hand<2;++hand){
                InteractionMath::SupportPose pose=native;
                if(hand==Hands::Right&&!InteractionMath::MirrorSupportPose(native,pose))continue;
                float anchor[3]{pose.offsetMeters.x*scale,pose.offsetMeters.y*scale,pose.offsetMeters.z*scale};
                HandsMath::Transform wrist{};
                if(InteractionMath::PlaceSupportPose(pose,{0,0,1},{0,1,0},InteractionMath::Read3(anchor),wrist))
                    WeaponGrip::Capture(seed,1,hand,reference,wrist,scale);
            }
            seed.enabled=0;
        }
        // Enabling a support-only calibration must preserve the native owner wrist.
        {WeaponGrip::Frame reference{};HandsMath::Transform native{};
            if(WeaponGrip::NativeWrist(context.gripAxes[h],reference,native))
                WeaponGrip::Capture(seed,0,h,reference,native,scale);
            seed.enabled=0;
        }
        const auto old=state.attachment[h];
        const int contact=old.ref==ref&&old.contactSocket>=0?old.contactSocket:
            old.ref==ref&&(old.muzzleOffsetMeters.x*old.muzzleOffsetMeters.x+old.muzzleOffsetMeters.y*old.muzzleOffsetMeters.y+old.muzzleOffsetMeters.z*old.muzzleOffsetMeters.z>.01f)?1:0;
        bool configured=GripEditor::Profile(type,profile,context.weaponVariant[h],&exactProfileVariant);if(!configured)profile=seed;
        if(WeaponGrip::Basis(rays[h].direction,correctedUp[h],weapon)){
            const bool support=state.output.hand[other].state==L::State::Support&&state.output.hand[other].ref==ref&&active[other];
            if(configured&&support&&!GripEditor::Open()){
                InteractionMath::TwoHandInput input{};input.supporting=true;input.primaryWrist=targets[h];
                input.oneHandForward=InteractionMath::Read3(rays[h].direction);input.oneHandUp=InteractionMath::Read3(correctedUp[h]);
                input.supportPosition=InteractionMath::Read3(targets[other].position);
                if(supportRef!=ref||supportPrimary!=h||aimSupportSequence!=state.supportSequence){
                    supportFilter={};supportRef=ref;supportPrimary=h;
                    aimSupportSequence=state.supportSequence;
                    supportPose={};
                    InteractionMath::CaptureSupportPose(InteractionMath::Read3(targets[h].position),
                        input.oneHandForward,input.oneHandUp,targets[other],scale,supportPose);
                    aimSupportOffset=supportPose.offsetMeters;
                }
                input.supportOffsetMeters=aimSupportOffset;input.unitsPerMeter=scale;
                input.seconds=aimTick?std::min(.05f,(now-aimTick)/1000.f):.011f;input.smoothingRate=smoothing;
                InteractionMath::TwoHandResult result{};
                if((InteractionMath::TwoHandAim(input,supportFilter,result)||
                    (heldSupportContact.pose.valid&&InteractionMath::HoldTwoHandAim(input,supportFilter,result)))&&result.applied)
                    WeaponGrip::Basis(&result.forward.x,&result.up.x,weapon);
            }
            float point[3]{},delta[3]{};WeaponGrip::WristPoint(profile,contact,h,point);WeaponGrip::Vector(weapon,point,delta);
            if(old.ref==ref&&(old.contact.valid||contact==1||old.muzzleOffsetMeters.x*old.muzzleOffsetMeters.x+old.muzzleOffsetMeters.y*old.muzzleOffsetMeters.y+old.muzzleOffsetMeters.z*old.muzzleOffsetMeters.z>.000001f)){const float offset[3]{old.muzzleOffsetMeters.x,old.muzzleOffsetMeters.y,old.muzzleOffsetMeters.z};WeaponGrip::Vector(weapon,offset,delta);for(int a=0;a<3;++a)weapon.origin[a]=targets[h].position[a]+delta[a]*scale;}
            else for(int a=0;a<3;++a)weapon.origin[a]=targets[h].position[a]-delta[a]*scale;
            GripEditor::Observe(type,ref,h,seed,weapon,scale,now,true,context.weaponVariant[h]);
            GripEditor::DirectSample direct{};direct.player=context.player;direct.calibration=calibration;direct.tick=now;
            direct.type=type;direct.ref=ref;direct.owner=h;direct.contact=contact;direct.supporting=support;direct.weapon=weapon;direct.units=scale;
            direct.allowed=directAllowed&&!context.actionBusy;
            for(int i=0;i<2;++i){direct.hands[i]=rawTargets[i];direct.active[i]=active[i];std::memcpy(direct.axes[i],context.gripAxes[i],sizeof(direct.axes[i]));}
            int directHand=-1,directSocket=-1;
            const bool directPose=GripEditor::DirectPose(direct,profile,weapon,directHand,directSocket);
            if(directPose){configured=true;previewingSupport=true;}
            if(configured){
                GripBridge::State editor;GripEditor::Read(&editor);
                const bool editing=editor.open&&editor.valid&&editor.type==type&&editor.ref==ref;
                // Preview the selected physical hand at the selected point,
                // without changing native ownership or the weapon anchor.
                const int poseContact=directPose?contact:editing?(editor.hand==static_cast<unsigned>(h)?int(editor.socket):1-int(editor.socket)):contact;
                HandsMath::Transform native{},visual{};
                if(WeaponGrip::NativeWrist(context.gripAxes[h],weapon,native)&&WeaponGrip::Wrist(profile,poseContact,h,weapon,scale,visual)){
                    if(!editing&&!directPose&&poseContact==0&&!WeaponGrip::HasWristRotation(profile.sockets[0].hands[WeaponGrip::WristRotationSource(profile.sockets[0],h)]))
                        std::memcpy(visual.rotation,native.rotation,sizeof(visual.rotation));
                    compensateRest(h,weapon,native);
                    if(directPose&&directHand==h)visual=rawTargets[h];
                    if(!directPose&&!editing&&old.ref==ref)PlaceContact(old.contact,weapon,visual);
                    targets[h]=visual;std::memcpy(rays[h].origin,weapon.origin,sizeof(rays[h].origin));std::memcpy(rays[h].direction,weapon.basis,3*sizeof(float));
                    CalibratedHand poses[2]{};poses[h]={context.player,ref,now,native,visual,profile.sockets[poseContact].hands[h].curl,profile.sockets[poseContact].hands[h].elbow,true,true};
                    poses[h].weapon=weapon;poses[h].socket=contact;poses[h].triggerFinger=poseContact==0;
                    const int secondarySocket=1-poseContact;
                    const auto& secondaryGrip=profile.sockets[secondarySocket].hands[other];
                    if(active[other]&&(support||(GripEditor::Open()&&!state.held[other]))&&
                       WeaponGrip::Wrist(profile,secondarySocket,other,weapon,scale,targets[other])){
                        // A profile can describe just the socket or the opposite wrist.
                        // Default angles otherwise give the support hand a trigger grip.
                        const auto& socket=profile.sockets[secondarySocket];
                        const auto& wristSource=socket.hands[WeaponGrip::WristRotationSource(socket,other)];
                         if(support&&!editing&&!directPose&&secondarySocket==0&&old.ref==ref&&old.triggerHand==other)
                             PlaceContact(old.triggerContact,weapon,targets[other]);
                        if(support&&!editing&&!directPose&&secondarySocket==1&&supportRef==ref&&supportPrimary==h){
                            explicitSupport[other]=WeaponGrip::HasWristPose(secondaryGrip);
                            profiledSupportRotation[other]=WeaponGrip::HasWristRotation(wristSource);
                             const bool geometry=context.weaponModelGripValid[h];
                             profiledSupportPoint[other]=geometry?ForegripOnWeapon(profile,other,context.weaponReach[h]):
                                 NearSupportWrist(targets[other].position,rawTargets[other].position);
                             if(!geometry&&!heldSupportContact.pose.valid&&!profiledSupportPoint[other]){
                                WeaponGrip::Frame grip=weapon;
                                std::memcpy(grip.origin,rawTargets[h].position,sizeof(grip.origin));
                                const float offset[]{supportPose.offsetMeters.x,supportPose.offsetMeters.y,supportPose.offsetMeters.z};
                                WeaponGrip::Point(grip,offset,scale,targets[other].position);
                            }
                            if(!profiledSupportRotation[other]){
                                HandsMath::Transform physical{};
                                if(!InteractionMath::PlaceSupportPose(supportPose,InteractionMath::Read3(weapon.basis),
                                    InteractionMath::Read3(weapon.basis+3),InteractionMath::Read3(targets[other].position),physical))physical=rawTargets[other];
                                std::memcpy(targets[other].rotation,physical.rotation,sizeof(physical.rotation));
                            }
                        }
                        poses[other]={context.player,ref,now,{},targets[other],secondaryGrip.curl,secondaryGrip.elbow,true,false};
                    }
                    if(directPose&&directHand==other){targets[other]=rawTargets[other];poses[other].visual=targets[other];poses[other].valid=true;}
                    const HandsMath::Transform base[2]{targets[0],targets[1]};
                    if(poseContact==1){GripEditor::TuneForegrip(type,h,weapon,scale,targets[h],context.weaponVariant[h]);poses[h].visual=targets[h];}
                     else if(poses[other].valid&&(!support||editing||directPose)){
                         GripEditor::TuneForegrip(type,other,weapon,scale,targets[other],context.weaponVariant[h]);poses[other].visual=targets[other];}
                    poses[other].triggerFinger=poseContact==1;
                    AcquireSRWLockExclusive(&stateLock);calibratedHands[0]=poses[0];calibratedHands[1]=poses[1];ReleaseSRWLockExclusive(&stateLock);
                    rememberContacts(h,support?other:-1,weapon,base,native);
                    rememberAim(h,InteractionMath::Read3(weapon.basis),InteractionMath::Read3(weapon.basis+3));
                    aimTick=now;if(support)supportAppliedTick=now;else{supportFilter={};supportRef=0;supportPrimary=-1;supportAppliedTick=0;}return;
                }
            }
        }
    }
    auto tune=[&](int primary,int support,InteractionMath::Vec3 forward,InteractionMath::Vec3 up){
        if(!ItemPolicy::Firearm(state.diagnostics.heldType[primary]))return;
        const auto ref=state.held[primary];
        WeaponGrip::Frame frame{};if(!WeaponGrip::Basis(&forward.x,&up.x,frame))return;
        const auto& attachment=state.attachment[primary];const auto& offset=attachment.muzzleOffsetMeters;
        const bool foregripOwner=attachment.ref==ref&&(attachment.contactSocket==1||
            (attachment.contactSocket<0&&offset.x*offset.x+offset.y*offset.y+offset.z*offset.z>.01f));
        // The native owner may hold the fore-end after a handoff. Compensate
        // its attacher so the live visual correction cannot move the weapon.
        auto native=targets[primary];
        if(attachment.ref==ref){float local[3]{offset.x,offset.y,offset.z},world[3]{};WeaponGrip::Vector(frame,local,world);
            for(int a=0;a<3;++a)native.position[a]+=world[a]*scale;}
        std::memcpy(frame.origin,native.position,sizeof(frame.origin));
        compensateRest(primary,frame,native);
        const bool retained=attachment.ref==ref&&PlaceContact(attachment.contact,frame,targets[primary]);
        const auto* handleOffset=context.weaponTriggerGripOffset[primary];
        const bool authoredHandle=!retained&&!foregripOwner&&
            (handleOffset[0]!=0||handleOffset[1]!=0||handleOffset[2]!=0);
        if(authoredHandle){
            float world[3]{};
            WeaponGrip::Vector(frame,handleOffset,world);
            for(unsigned a=0;a<3;++a)targets[primary].position[a]+=world[a];
        }
        if(foregripOwner&&support>=0&&active[support]&&attachment.triggerHand==support&&
           PlaceContact(attachment.triggerContact,frame,targets[support])){
            CalibratedHand grip{context.player,ref,now,{},targets[support],.65f,0,true,false};
            grip.weapon=frame;grip.triggerFinger=true;
            AcquireSRWLockExclusive(&stateLock);calibratedHands[support]=grip;ReleaseSRWLockExclusive(&stateLock);
        }
        const HandsMath::Transform base[2]{targets[0],targets[1]};bool tuned=false;
        if(foregripOwner)tuned=GripEditor::TuneForegrip(state.diagnostics.heldType[primary],primary,frame,scale,targets[primary],context.weaponVariant[primary]);
        if(retained||tuned||authoredHandle){
            CalibratedHand pose{context.player,ref,now,native,targets[primary],foregripOwner?attachment.contactCurl:.65f,0,true,true};pose.socket=foregripOwner?1:0;pose.weapon=frame;pose.liveTuned=true;pose.triggerFinger=!foregripOwner;
            AcquireSRWLockExclusive(&stateLock);calibratedHands[primary]=pose;ReleaseSRWLockExclusive(&stateLock);
        }
        rememberContacts(primary,support,frame,base,native);
    };
    int support=-1;
    if(liveSupport)
        for(int h=0;h<2;++h)if(state.output.hand[h].state==L::State::Support)support=h;
    const int primary=support>=0?state.output.hand[support].primaryHand:-1;
    if(primary<0||primary>1||state.held[primary]!=state.output.hand[support].ref||
       !active[primary]||!rays[primary].active) {
        if(liveSupport)for(int h=0;h<2;++h)if(active[h]&&rays[h].active&&state.held[h]&&state.twoHanded[h])
            {tune(h,-1,InteractionMath::Read3(rays[h].direction),InteractionMath::Read3(correctedUp[h]));rememberAim(h,InteractionMath::Read3(rays[h].direction),InteractionMath::Read3(correctedUp[h]));}
        supportFilter={};supportRef=0;supportPrimary=-1;supportAppliedTick=0;aimTick=now;return;
    }
    const auto ref=state.output.hand[support].ref;
    auto contactAnchor=[&](InteractionMath::Vec3 forward,InteractionMath::Vec3 up,InteractionMath::Vec3 fallback){
        WeaponGrip::Frame frame{};if(!WeaponGrip::Basis(&forward.x,&up.x,frame))return fallback;
        std::memcpy(frame.origin,targets[primary].position,12);const float offset[3]{supportOffset.x,supportOffset.y,supportOffset.z};float point[3]{};
        WeaponGrip::Point(frame,offset,scale,point);return InteractionMath::Read3(point);
    };
    auto hold=[&]{
        if(supportRef!=ref||supportPrimary!=primary||!supportAppliedTick||
           (now-supportAppliedTick>100&&!(active[support]&&heldSupportContact.pose.valid)))return false;
        InteractionMath::TwoHandInput input{};input.primaryWrist=targets[primary];
        input.oneHandForward=InteractionMath::Read3(rays[primary].direction);input.oneHandUp=InteractionMath::Read3(correctedUp[primary]);
        input.supportOffsetMeters=aimSupportOffset;input.unitsPerMeter=scale;
        InteractionMath::TwoHandResult result{};
        if(!InteractionMath::HoldTwoHandAim(input,supportFilter,result))return false;
        targets[primary]=result.wrist;InteractionMath::Write3(result.forward,rays[primary].direction);
        // Preserve the fore-end pose only if its controller is still active.
        if(active[support])InteractionMath::PlaceSupportPose(supportPose,result.forward,result.up,contactAnchor(result.forward,result.up,result.supportAnchor),targets[support]);
        tune(primary,support,result.forward,result.up);
        rememberAim(primary,result.forward,result.up);
        return true;
    };
    if(!active[support]){
        if(!hold())supportFilter={};
        // Keep the socket for this held grip, rather than recapturing an
        // animated wrist when tracking returns. A real release resets above.
        aimTick=now;return;
    }
    if(ref!=supportRef||primary!=supportPrimary||aimSupportSequence!=state.supportSequence) {
        supportFilter={};supportRef=ref;supportPrimary=primary;supportAppliedTick=0;
        aimSupportSequence=state.supportSequence;
        // Freeze the actual physical contact, in the current weapon frame.
        // Do this identically for both hands: native animation wrists are
        // references for the editor, not substitutes for the acquired palm.
        if(!InteractionMath::CaptureSupportPose(InteractionMath::Read3(targets[primary].position),
            InteractionMath::Read3(rays[primary].direction),InteractionMath::Read3(correctedUp[primary]),
            targets[support],scale,supportPose)){supportRef=0;return;}
        const auto& retainedOffset=state.attachment[primary].muzzleOffsetMeters;
        const bool retained=state.attachment[primary].ref==ref&&(retainedOffset.x*retainedOffset.x+retainedOffset.y*retainedOffset.y+retainedOffset.z*retainedOffset.z>.000001f);
        aimSupportOffset=supportPose.offsetMeters;
        supportOffset=retained?state.attachment[primary].muzzleOffsetMeters:supportPose.offsetMeters;
    }
    InteractionMath::TwoHandInput input{};input.supporting=true;input.primaryWrist=targets[primary];
    input.oneHandForward=InteractionMath::Read3(rays[primary].direction);input.oneHandUp=InteractionMath::Read3(correctedUp[primary]);
    input.supportPosition=InteractionMath::Read3(targets[support].position);input.supportOffsetMeters=aimSupportOffset;
    input.unitsPerMeter=scale;input.seconds=aimTick?std::min(.05f,(now-aimTick)/1000.0f):.011f;
    input.smoothingRate=smoothing;aimTick=now;
    InteractionMath::TwoHandResult result{};
    if(InteractionMath::TwoHandAim(input,supportFilter,result)&&result.applied) {
        HandsMath::Transform supportTarget{};
        if(!InteractionMath::PlaceSupportPose(supportPose,result.forward,result.up,contactAnchor(result.forward,result.up,result.supportAnchor),supportTarget))return;
        targets[primary]=result.wrist;InteractionMath::Write3(result.forward,rays[primary].direction);
        targets[support]=supportTarget;
        tune(primary,support,result.forward,result.up);
        rememberAim(primary,result.forward,result.up);
        supportAppliedTick=now;
        AcquireSRWLockExclusive(&stateLock);++session.supportTicks;ReleaseSRWLockExclusive(&stateLock);
    }else hold();
}
bool ReadAttachmentOffset(std::uintptr_t player,int hand,std::uint32_t ref,float localOffset[3],void*) {
    if(!Enabled()||hand<0||hand>1||!ref||!localOffset)return false;
    const DWORD now=GetTickCount();float axes[9]{};Session::Attachment attachment{};
    AcquireSRWLockShared(&stateLock);
    const bool valid=session.player==player&&session.held[hand]==ref&&session.attachment[hand].ref==ref&&
        !session.output.paused&&now-session.tick<=100&&physicalPlayer==player&&now-physicalTick<=100;
    attachment=session.attachment[hand];std::memcpy(axes,physicalGripAxes[hand],sizeof(axes));
    ReleaseSRWLockShared(&stateLock);
    if(!valid)return false;
    return AttachmentLocal(attachment.muzzleOffsetMeters,axes,localOffset);
}
bool ApplyReloadDock(const HandsGame::Context& context,HandsMath::Transform targets[2],const bool active[2],unsigned long now){
    if(!active[0]||!active[1]||context.actionBusy)return false;
    unsigned owner=0;std::uint32_t ref=0;
    AcquireSRWLockShared(&stateLock);
    const bool ready=session.player==context.player&&now-session.tick<=100&&!session.output.paused&&
        ((session.held[0]!=0)!=(session.held[1]!=0));
    if(ready){owner=session.held[1]?1u:0u;ref=session.held[owner];}
    ReleaseSRWLockShared(&stateLock);
    if(!ref)return false;
    const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll");
    const auto read=reload?reinterpret_cast<SceneAmmoBridge::DockedWrist>(GetProcAddress(reload,"BloodMoneyReload_GetDockedWrist")):nullptr;
    if(!read)return false;
    const unsigned hand=1-owner;
    SceneAmmoBridge::Wrist source{},wrist{};source.valid=1;
    std::memcpy(source.basis,targets[owner].rotation,36);std::memcpy(source.position,targets[owner].position,12);
    if(!read(static_cast<std::uint32_t>(context.player),ref,hand,&source,&wrist))return false;
    HandsMath::Transform contact{};std::memcpy(contact.position,wrist.position,12);std::memcpy(contact.rotation,wrist.basis,36);
    if(!HandsMath::Detail::ValidTransform(contact,false))return false;
    targets[hand]=contact;
    AcquireSRWLockExclusive(&stateLock);
    calibratedHands[hand]={context.player,ref,now,{},contact,.72f,0,true,false};
    calibratedHands[hand].triggerFinger=false;
    ReleaseSRWLockExclusive(&stateLock);
    return true;
}
unsigned FirearmMask(unsigned long now) {
    if(!Enabled())return 3;
    AcquireSRWLockShared(&stateLock);const auto state=session;ReleaseSRWLockShared(&stateLock);
    return now-state.tick<=100&&state.diagnostics.gameplay&&state.diagnostics.supported?state.firearmMask:0;
}
unsigned FireMask(unsigned long now,unsigned* dryMask) {
    if(dryMask)*dryMask=0;
    if(NativeContextMenu::Active()||NativeContextMenu::QuickInventoryActive())return 0;
    if(GripEditor::Open())return 0;
    if(!Enabled())return 3;
    AcquireSRWLockShared(&stateLock);const Sample current=sample;const Session state=session;
    const auto pose=solvedPose;const auto poseTick=solvedTick;
    float axes[2][9]{};std::memcpy(axes,physicalGripAxes,sizeof(axes));
    HandsMath::Transform targets[2]{physicalTargets[0],physicalTargets[1]};
    const bool targetFresh=physicalPlayer==state.player&&physicalCalibration==current.calibration&&now-physicalTick<=100;
    const bool targetActive[2]{physicalActive[0],physicalActive[1]};
    const CalibratedHand profiles[2]{calibratedHands[0],calibratedHands[1]};
    ReleaseSRWLockShared(&stateLock);
    if(!Fresh(current,now)||current.inventorySelecting||NativeThrowActive(now))return 0;
    unsigned result=0;
    // A native sniper scope suspends skeletal evaluation. Preserve only its
    // actual owner's live, neutral-armed trigger; stale IK must not disarm
    // the optic or require a new grip. ScopedReady rechecks native ownership,
    // camera mode, focus/menu and the live ray age independently of IK.
    for(unsigned h=0;h<2;++h)if(state.held[h]&&HandsAim::ScopedReady(state.player,h)&&
        state.attachment[h].contactSocket!=1&&HandFresh(current.frame.hands[h],now)&&
        current.frame.hands[h].grip>=gripRelease&&current.fireReference[h]==state.held[h]&&current.fireDown[h])
        result|=1u<<h;
    if(now-state.tick>100||state.output.paused)return result;
    for(int h=0;h<2;++h)if((state.firearmMask&(1u<<h))&&state.held[h]&&
        HandFresh(current.frame.hands[h],now)&&current.frame.hands[h].grip>=gripRelease&&
        state.output.hand[h].state==L::State::Held&&state.output.hand[h].ref==state.held[h]) {
        // A transferred fore-end grip retains the weapon's contact offset.
        // Holding that point owns the item, but does not reach its trigger.
        const auto& attachment=state.attachment[h];
        const auto& offset=attachment.muzzleOffsetMeters;
        int triggerHand=h;
        const auto& calibrated=profiles[h];WeaponGrip::Profile profile{};
        if(calibrated.valid&&calibrated.owner&&calibrated.ref==state.held[h]&&calibrated.player==state.player&&
           now-calibrated.tick<=100&&GripEditor::Profile(state.diagnostics.heldType[h],profile,pose.weaponVariant[h])){
            triggerHand=calibrated.socket==0?h:1-h;
            if(triggerHand!=h){const auto& support=state.output.hand[triggerHand];
                if(support.state!=L::State::Support||support.primaryHand!=h||support.ref!=state.held[h])continue;}
            if(!targetFresh||!targetActive[triggerHand])continue;
            float local[3]{},handle[3]{};WeaponGrip::WristPoint(profile,0,triggerHand,local);WeaponGrip::Point(calibrated.weapon,local,scale,handle);
            float d2=0;for(int a=0;a<3;++a){const float d=(targets[triggerHand].position[a]-handle[a])/scale;d2+=d*d;}
            if(d2>profile.sockets[0].radius*profile.sockets[0].radius)continue;
            if(HandFresh(current.frame.hands[triggerHand],now)&&current.frame.hands[triggerHand].grip>=gripRelease&&
               current.fireReference[triggerHand]==state.held[h]&&current.fireDown[triggerHand])result|=1u<<h;
            continue;
        }
        if(attachment.ref==state.held[h]&&(attachment.contactSocket==1||
           (attachment.contactSocket<0&&offset.x*offset.x+offset.y*offset.y+offset.z*offset.z>.01f))) {
            // Regripping the actual handle with the other hand restores its
            // trigger, while native ownership can remain at the fore-end.
            triggerHand=1-h;const auto& support=state.output.hand[triggerHand];
            if(support.state!=L::State::Support||support.primaryHand!=h||support.ref!=state.held[h]||
               pose.player!=state.player||now-poseTick>100||!targetFresh||!targetActive[triggerHand])continue;
            float local[3]{},world[3]{};
            const bool tuned=calibrated.valid&&calibrated.owner&&calibrated.ref==state.held[h]&&calibrated.player==state.player&&now-calibrated.tick<=100;
            if(!tuned){if(!AttachmentLocal(offset,axes[h],local))continue;AttachmentWorld(local,pose.wrist[h].rotation,world);}
            float distance2=0;
            for(int a=0;a<3;++a){const float handle=tuned?calibrated.weapon.origin[a]:pose.wrist[h].position[a]+world[a];const float d=(targets[triggerHand].position[a]-handle)/scale;distance2+=d*d;}
            if(!std::isfinite(distance2)||distance2>.12f*.12f)continue;
        }
        if(HandFresh(current.frame.hands[triggerHand],now)&&current.frame.hands[triggerHand].grip>=gripRelease&&
           current.fireReference[triggerHand]==state.held[h]&&current.fireDown[triggerHand])result|=1u<<h;
    }
    if(!state.hostage.nativeMode||!state.hostage.grip.ownedMask)return result;
    const auto live=HandsAim::SuppressEmptyShieldTrigger(state.player,result);
    if(dryMask)*dryMask=result&~live;
    return live;
}
bool NativeThrowActive(unsigned long now) {
    if(GripEditor::Open()||!Enabled()||!features.buttonThrow||NativeContextMenu::QuickInventoryActive())return false;
    AcquireSRWLockShared(&stateLock);const Sample current=sample;const Session state=session;ReleaseSRWLockShared(&stateLock);
    InteractionBridge::State reload{};
    if(ReloadOwnership(reload)&&reload.player==state.player&&now-reload.tick<=100&&reload.ownedMask)return false;
    return Fresh(current,now)&&now-state.tick<=100&&state.diagnostics.gameplay&&!state.output.paused&&
        state.diagnostics.heldType[Hands::Right]!=ItemPolicy::Bomb&&state.diagnostics.heldType[Hands::Right]!=ItemPolicy::FiberWire&&state.diagnostics.heldType[Hands::Right]!=ItemPolicy::StunGun&&
        !state.held[Hands::Left]&&state.output.hand[Hands::Left].state==L::State::Empty&&state.held[Hands::Right]&&HandFresh(current.frame.hands[Hands::Left],now)&&
        HandFresh(current.frame.hands[Hands::Right],now)&&current.throwDown;
}
void FilterInput(Hands::TrackingFrame& frame,bool menu,unsigned long now,bool nativeContext) {
    const bool previousReloadPulse=nativeReloadPulseActive;
    nativeReloadPulseActive=false;
    if(Enabled()&&!menu&&NativeContextMenu::QuickInventoryActive()){
        // The wheel takes browsing and grip input. The live scene, poses
        // and left-stick locomotion are still driven by the native path.
        for(auto& hand:frame.hands)hand.trigger=hand.grip=0;
        frame.hands[Hands::Left].buttons&=0x100400u;
        frame.hands[Hands::Right].buttons=0;
        frame.hands[Hands::Right].stick[0]=frame.hands[Hands::Right].stick[1]=0;
        HandsAim::PublishTriggerMask(0);return;
    }
    if(Enabled()&&(menu||NativeContextMenu::Active())){
        AcquireSRWLockExclusive(&stateLock);pouchButton={};sample.pouchButton={};ReleaseSRWLockExclusive(&stateLock);
    }
    if(Enabled()&&NativeContextMenu::Active()){
        // Observe already kept the raw axes and X/Y. Suppress gameplay and
        // desktop UI injection while our list owns selection; keep pause.
        for(unsigned h=0;h<2;++h){auto& hand=frame.hands[h];hand.trigger=hand.grip=0;hand.stick[0]=hand.stick[1]=0;
            hand.buttons&=h?0x4u:0x100400u;}
        HandsAim::PublishTriggerMask(0);return;
    }
    if(Enabled()&&(!menu||nativeContext||NativeContextMenu::Active()))frame.hands[Hands::Left].buttons&=~0x300u;
    if(menu){if(Enabled())HandsAim::PublishTriggerMask(0);return;}
    if(!Enabled()){frame.hands[Hands::Left].trigger=0;return;}
    const auto contextGrip=NativeContextMenu::ClaimedGrips();
    for(unsigned h=0;h<2;++h)if(contextGrip.mask&(1u<<h))frame.hands[h].grip=0;
    const float rawTrigger[2]{frame.hands[0].trigger,frame.hands[1].trigger};
    const float pdaInputGrip[2]{frame.hands[0].grip,frame.hands[1].grip};
    // The raw grip sample remains available to Reload and gesture logic.
    // Suppress the helper's old RMB holster only in physical interaction mode.
    frame.hands[Hands::Right].grip=0;
    // Direct per-hand starts align the rays; the native right-hand update
    // also needs held LMB to sustain automatic fire. Both use FireMask.
    Session state{};Sample current{};bool reloadArmed=false;PouchControls::ButtonOutput button{};
    AcquireSRWLockShared(&stateLock);state=session;current=sample;
    reloadArmed=sample.reloadArmed&&sample.reloadRef==state.held[Hands::Right]&&sample.reloadPlayer==state.player;
    button=sample.pouchButton;
    ReleaseSRWLockShared(&stateLock);
    // Consume the empty-hand chord immediately, before the game-thread
    // dwell begins. Its raw trigger remains available in sample.frame.
    if(features.pda&&now-state.tick<=100)for(unsigned h=0;h<2;++h)
        if(!state.held[h]&&state.output.hand[h].state==L::State::Empty&&pdaInputGrip[h]>=gripPress&&frame.hands[h].trigger>=.75f)frame.hands[h].trigger=0;
    const bool throwing=NativeThrowActive(now);
    const bool triggerMelee=VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::NativeMeleeFinishers,features.nativeMeleeFinishers);
    for(int h=0;h<2;++h)if(state.held[h]&&PhysicalMelee::Handles(state.diagnostics.heldType[h])&&
        !(triggerMelee&&state.diagnostics.heldType[h]!=ItemPolicy::StunGun))
        frame.hands[h].trigger=0;
    const unsigned fire=FireMask(now);
    // Publish the same authorization before the helper can inject LMB. The
    // native update runs before our safe-phase callback and may see it first.
    HandsAim::PublishTriggerMask(fire);
    if(state.output.hand[Hands::Right].state==L::State::Support)frame.hands[Hands::Right].trigger=0;
    for(int h=0;h<2;++h)if((state.bodies.ownedMask|state.props.grip.ownedMask|state.hostage.grip.ownedMask|state.pdaMask|state.pdaGestureMask)&(1u<<h))frame.hands[h].trigger=0;
    // Raw X/Y samples belong to the VR-native menu, never E/Space too.
    frame.hands[Hands::Left].buttons&=~0x300u;
    // Left stick click drives the helper's Sprint binding. Clearing it also
    // releases an already injected Shift; retain stick axes for ordinary walk.
    // Both-stick options gesture uses the raw sample and must remain intact.
    if((state.bodies.ownedMask||state.hostage.grip.ownedMask)&&!(frame.hands[Hands::Right].buttons&0x4u))
        frame.hands[Hands::Left].buttons&=~0x400u;
    for(int h=0;h<2;++h)if(state.held[h]&&state.diagnostics.heldType[h]==ItemPolicy::Bomb)frame.hands[h].trigger=0;
    if(!throwing)frame.hands[Hands::Left].trigger=0;
    InteractionBridge::State reload{};
    const bool physicalReload=ReloadOwnership(reload);
    if(!OptionsBridge::Current().immersiveReload&&!physicalReload){frame.hands[Hands::Right].buttons&=~1u;if(button.reload)frame.hands[Hands::Right].buttons|=1u;}
    if(config.pockets.confirmation&&state.output.hand[Hands::Right].stowReady&&
       !(features.buttonReload&&!OptionsBridge::Current().immersiveReload&&ItemPolicy::Firearm(state.diagnostics.heldType[Hands::Right])))
        frame.hands[Hands::Right].buttons&=~1u;
    if(config.pockets.confirmation&&state.output.hand[Hands::Left].stowReady)
        frame.hands[Hands::Left].buttons&=~0x100u;
    if(physicalReload&&reload.player==state.player&&now-reload.tick<=100)
        for(unsigned h=0;h<2;++h)if(!state.held[h]&&(reload.ownedMask&(1u<<h)))
            frame.hands[h].buttons&=~(h?1u:0x100u); // Raw input was captured above; prevent native Use/reload while carrying a magazine.
    if(state.hostage.grip.ownedMask){
        auto& right=frame.hands[Hands::Right];
        auto& left=frame.hands[Hands::Left];
        right.buttons&=~1u;left.buttons&=~0x100u;
        if(state.hostage.nativeMode){
            // The native pair hook consumes the observed right axis directly.
            // Keep WASD in the same pair frame for the native step animation.
            right.stick[0]=0;
            const auto movement=Fresh(current,now)?HostagePairWalk(current,now):HostageLogic::V{};
            left.stick[0]=movement.x;left.stick[1]=movement.z;
        }
    }
    if(!OptionsBridge::Current().immersiveReload&&!physicalReload){
        // A reaches the normal R binding. Glacier owns animation, chambering,
        // ammo consumption and its native dual-Silverballer exception.
        const bool rightReady=features.buttonReload&&reloadArmed&&now-state.tick<=100&&state.diagnostics.gameplay&&
            state.held[Hands::Right]&&((state.firearmMask&(1u<<Hands::Right))||ItemPolicy::Firearm(state.diagnostics.heldType[Hands::Right]));
        if(!rightReady||(state.twoHanded[Hands::Right]&&state.held[Hands::Left]&&state.held[Hands::Left]!=state.held[Hands::Right]))frame.hands[Hands::Right].buttons&=~1u;
        // X always owns native Use (body/clothes/context actions). A gun in
        // the left hand must not make the native action list inaccessible.
    }
    const bool rightFirearm=state.held[Hands::Right]&&
        ((state.firearmMask&(1u<<Hands::Right))||ItemPolicy::Firearm(state.diagnostics.heldType[Hands::Right]));
    if(rightFirearm&&state.held[Hands::Left]&&!state.twoHanded[Hands::Right]&&!state.twoHanded[Hands::Left]&&
       ItemPolicy::Firearm(state.diagnostics.heldType[Hands::Left]))
        frame.hands[Hands::Right].buttons&=~1u;
    if(features.buttonReload&&!OptionsBridge::Current().immersiveReload&&!physicalReload&&
       rightFirearm&&now-state.tick<=100&&state.diagnostics.gameplay&&(frame.hands[Hands::Right].buttons&1u)){
        nativeReloadPulseActive=true;
        if(!previousReloadPulse||nativeReloadPulsePlayer!=state.player||nativeReloadPulseRef!=state.held[Hands::Right]){
            // This is the accepted release-to-reload pulse, after inventory,
            // pouch, hostage and hand ownership gates. Notify before R reaches
            // the helper: native weapon control also issues automatic reloads
            // through that same call site. Raw A never grants an exception.
            using Authorize=BOOL(__cdecl*)(std::uint32_t,std::uintptr_t,std::uint32_t);
            Authorize authorize=nullptr;
#ifdef INTERACTION_RUNTIME_TEST
            authorize=manualReloadAuthorizeForTests;
#else
            if(const auto module=GetModuleHandleW(L"BloodMoneyReload.dll"))
                authorize=reinterpret_cast<Authorize>(GetProcAddress(module,"BloodMoneyReload_AuthorizeManualReload"));
#endif
            if(authorize)authorize(1,state.player,state.held[Hands::Right]);
        }
        nativeReloadPulsePlayer=state.player;nativeReloadPulseRef=state.held[Hands::Right];
    }
    for(unsigned h=0;h<2;++h)if(state.held[h]&&state.diagnostics.heldType[h]==ItemPolicy::FiberWire){
        frame.hands[h].trigger=0;
        // One held handle may use the ordinary native attack. Glacier still
        // selects and validates a behind-target victim, range and animation;
        // this only removes the extra VR two-grip prerequisite. Its authored
        // action uses the actual right-hand item, never a left-hand LMB alias.
        if(h!=Hands::Right||!Fresh(current,now)||current.inventorySelecting||GripEditor::Open()||now-state.tick>100||
           !state.diagnostics.gameplay||!state.diagnostics.supported||state.output.paused||state.output.pending||
           state.output.hand[h].state!=L::State::Held||!state.output.hand[h].controlled||state.output.hand[h].ref!=state.held[h]||
           !HandFresh(frame.hands[h],now)||pdaInputGrip[h]<gripRelease||
           ((state.bodies.ownedMask|state.props.grip.ownedMask|state.hostage.grip.ownedMask|state.pdaMask|state.pdaGestureMask)&(1u<<h)))continue;
        if(current.fireReference[h]==state.held[h]&&current.fireArmed[h])frame.hands[h].trigger=rawTrigger[h];
        // Two handles remain available for the native prepared-wire visual and
        // either owned handle's trigger. A free/other item hand cannot attack.
        const unsigned support=1-h;
        if(state.wireReady&&state.output.hand[support].state==L::State::Support&&
           state.output.hand[support].ref==state.held[h]&&pdaInputGrip[support]>=gripRelease&&
           HandFresh(frame.hands[support],now)&&current.fireReference[support]==state.held[h]&&current.fireArmed[support])
            frame.hands[h].trigger=std::max(frame.hands[h].trigger,rawTrigger[support]);
    }
    if(rightFirearm&&!throwing)
        frame.hands[Hands::Right].trigger=(fire&(1u<<Hands::Right))?1.f:0.f;
}
bool RightGunSupported(){
    AcquireSRWLockShared(&stateLock);
    const auto& left=session.output.hand[Hands::Left];
    const bool supported=left.state==L::State::Support&&left.primaryHand==Hands::Right&&left.ref==session.held[Hands::Right];
    ReleaseSRWLockShared(&stateLock);return supported;
}
int ReadSupportOwner(std::uintptr_t player,unsigned long now){
    if(!Enabled()||!player)return -1;
    AcquireSRWLockShared(&stateLock);int owner=-1;
    if(session.player==player&&session.generation&&session.sceneGeneration&&Fresh(sample,now)&&!sample.inventorySelecting&&
       !session.output.paused&&!session.output.pending&&now-session.tick<=100&&
       physicalPlayer==player&&physicalCalibration==sample.calibration&&now-physicalTick<=100&&
       physicalActive[0]&&physicalActive[1]){
        for(int support=0;support<2;++support){const auto& held=session.output.hand[support];const int primary=held.primaryHand;
            if(held.state==L::State::Support&&primary==1-support&&held.ref&&
               session.held[primary]==held.ref&&!session.held[support]&&session.twoHanded[primary]&&
               solvedContacts.player==player&&solvedContacts.generation==session.generation&&
               solvedContacts.calibration==sample.calibration&&solvedContacts.owner==primary&&
               solvedContacts.ref==held.ref&&now-solvedContacts.tick<=100){owner=primary;break;}
        }
    }
    ReleaseSRWLockShared(&stateLock);return owner;
}
bool SuspendCameraReference(std::uintptr_t player){
    if(!player)return false;
    AcquireSRWLockExclusive(&stateLock);
    const bool current=solvedPose.player==player&&session.player==player&&
        actionHeading.player==player&&actionHeading.ready;
    if(current&&!session.hostage.grip.ownedMask&&!session.hostage.nativeActive)actionHeading.Suspend();
    ReleaseSRWLockExclusive(&stateLock);return current;
}
bool PreserveRoomScaleHeading(std::uintptr_t player,std::uint32_t previousCalibration,
                             std::uint32_t calibration,std::uint32_t reference){
    if(!player||!previousCalibration||!calibration||previousCalibration==calibration||!reference)return false;
    AcquireSRWLockExclusive(&stateLock);
    const bool current=player==session.player&&session.sceneGeneration&&sample.calibration==previousCalibration;
    if(current)roomHeadingChange={player,session.sceneGeneration,previousCalibration,calibration,reference};
    ReleaseSRWLockExclusive(&stateLock);return current;
}
bool ReadMovementYaw(std::uintptr_t player,std::uint32_t reference,float* yaw){
    if(!player||!reference||!yaw)return false;
    const DWORD now=GetTickCount();AcquireSRWLockShared(&stateLock);
    const bool current=player==session.player&&player==solvedPose.player&&player==headingPlayer&&
        haveNormalHeading&&bodyReferenceTick==reference&&sample.neutralHead.tick==reference&&
        bodyCalibration==sample.calibration&&sample.enabled&&sample.focused&&sample.calibrated&&
        solvedTick&&now-solvedTick<=100&&Fresh(sample,now)&&std::isfinite(bodyOutput.consumed);
    const float value=bodyOutput.consumed;
    ReleaseSRWLockShared(&stateLock);
    if(current)*yaw=value;
    return current;
}
bool ReadPlayerView(VROptions::PlayerView* destination) {
    if(!destination||destination->bytes!=sizeof(*destination)||destination->version!=VROptions::PlayerView::Version)return false;
    AcquireSRWLockShared(&stateLock);auto pose=solvedPose;const auto tick=solvedTick;
    float capturedRoot[3]{};std::memcpy(capturedRoot,solvedActorRoot,sizeof(capturedRoot));const bool capturedRootValid=solvedActorRootValid;
    const auto room=roomOutput;const bool roomCurrent=roomPlayer==pose.player;const auto referenceTick=roomReferenceTick;
    const auto body=bodyOutput;const auto bodyTick=bodyReferenceTick;
    const auto drop=cameraEyeDrop;
    const auto seatedHeight=seatedEyeHeight;
    const bool hostage=session.hostage.nativeMode&&(session.hostage.grip.ownedMask||session.hostage.nativeActive||hostageExit.active);
    const unsigned hostageHand=hostageExit.hand;
    const float hostageWeight=hostage?1.f:hostageEye.weight;
    const auto captiveHeading=hostageHeading;
    const auto rootEye=hostageRootEye;
    const bool actionPending=actionHeading.pending;
    const bool referenceCurrent=bodyTick&&sample.neutralHead.tick==bodyTick;
    ReleaseSRWLockShared(&stateLock);
    float worldRoot[3]{};
    std::memcpy(worldRoot,capturedRootValid?capturedRoot:pose.bodyPosition,sizeof(worldRoot));
    if(capturedRootValid&&pose.player&&tick&&GetTickCount()-tick<=100){
        float basis[9]{},liveRoot[3]{};const auto read=[](auto at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
        if(ReadActorWorldRoot(pose.player,read,basis,liveRoot)){
            float distance=0;for(unsigned a=0;a<3;++a)distance+=(liveRoot[a]-capturedRoot[a])*(liveRoot[a]-capturedRoot[a]);
            if(std::isfinite(distance)&&distance<=4*scale*scale){
                std::memcpy(worldRoot,liveRoot,sizeof(worldRoot));
                for(unsigned a=0;a<3;++a){
                    const float delta=liveRoot[a]-capturedRoot[a];
                    pose.bodyPosition[a]+=delta;pose.headPosition[a]+=delta;
                }
            }
        }
    }
    VROptions::PlayerView view{};view.tick=tick;
    const bool ordinaryView=(!pose.actionBusy||pose.reloadView||hostage)&&(!actionPending||hostage)&&(pose.cameraMode==2||pose.cameraMode==3||hostage||(features.fullBody&&pose.cameraMode==1));
    if(ordinaryView&&tick&&GetTickCount()-tick<=100&&BuildCameraAnchor(hostage?pose.bodyBasis:pose.cameraBasis,pose.headPosition,view.basis,view.position))view.valid=1;
    if(view.valid){
        TrackingReference::EyeAnchor(pose.bodyPosition,pose.headPosition,scale,features.seatedMode,view.position);
        const bool seatedAnchor=roomCurrent&&seatedHeight>0;
        if(seatedAnchor)view.position[1]=worldRoot[1]+seatedHeight;
        if(referenceCurrent){
            const bool heldHeading=hostage&&captiveHeading.active&&captiveHeading.ready&&captiveHeading.player==pose.player&&captiveHeading.reference==bodyTick;
            view.bodyYaw=heldHeading?captiveHeading.MovementYaw(view.basis):body.consumed;
            if(heldHeading)std::memcpy(view.basis,captiveHeading.basis,sizeof(view.basis));
            else BodyHeading::Compensate(view.basis,body.consumed);
            view.referenceTick=bodyTick;
            view.bodyTurn=heldHeading?0:body.turn;view.bodyYawError=body.error;view.bodyPitch=heldHeading?0:body.pitchTurn;
        }
        if(hostageWeight>0){float heldPosition[]{pose.bodyPosition[0],view.position[1],pose.bodyPosition[2]};
            if(capturedRootValid)
                rootEye.Apply(pose.player,bodyTick,view.basis,worldRoot,heldPosition,!seatedAnchor);
            HostageView::Setback(heldPosition,view.basis,features.hostageBackMeters*scale);
            HostageView::SideSpace(heldPosition,view.basis,features.hostageSideMeters*scale,hostageHand);
            for(unsigned a=0;a<3;++a)view.position[a]+=(heldPosition[a]-view.position[a])*hostageWeight;
        }
        // The eye sits just ahead of the head pivot. Keep this in the common
        // anchor so looking around cannot move the view away from the wrists.
        if(OptionsBridge::Current().firstPerson)
            CameraEyeOffset::Apply(view.position,view.basis,features.cameraForwardMeters*scale);
    }
    if(roomCurrent&&referenceTick==view.referenceTick){view.roomActive=room.active;
        // Seated eye already follows the native head, including button stance.
        view.eyeDrop=features.seatedMode?0:drop;view.position[1]-=view.eyeDrop;
        std::memcpy(view.trackingOrigin,room.origin,sizeof(view.trackingOrigin));std::memcpy(view.roomStick,room.stick,sizeof(view.roomStick));}
    *destination=view;return view.valid;
}
bool ReadDraggedBodies(std::uintptr_t player,std::uint32_t* refs,std::uintptr_t* objects){
    if(refs)refs[0]=refs[1]=0;
    if(objects)objects[0]=objects[1]=0;
    if(!player||!Enabled())return false;
    const DWORD now=GetTickCount();AcquireSRWLockShared(&stateLock);
    const bool active=session.player==player&&session.bodies.ownedMask&&now-session.tick<=120&&
        sample.enabled&&sample.focused&&sample.calibrated&&
        (refs||objects||(!session.output.paused&&Fresh(sample,now)));
    if(active)for(unsigned h=0;h<2;++h)if(session.bodies.ownedMask&(1u<<h)){
        if(refs)refs[h]=session.bodies.actorRefs[h];
        if(objects)objects[h]=session.bodies.actorObjects[h];
    }
    ReleaseSRWLockShared(&stateLock);return active;
}
bool BodyGrabActive(std::uintptr_t player){return ReadDraggedBodies(player,nullptr);}
ReferenceDiagnostics CameraReferenceDiagnostics(){
    ReferenceDiagnostics out{};out.actionRebases=actionHeadingRebases.load();
    out.clothesRequests=clothesRequests.load();out.clothesSelected=clothesSelected.load();out.clothesDispatched=clothesDispatched.load();
    AcquireSRWLockShared(&stateLock);out.actionPending=actionHeading.pending;ReleaseSRWLockShared(&stateLock);return out;
}
bool ReadPickupOutline(PickupOutlineBridge::Frame* output){
    if(!output||output->bytes!=sizeof(*output)||output->version!=PickupOutlineBridge::Version)return false;
    AcquireSRWLockShared(&stateLock);auto copy=pickupOutline;
    const bool active=sample.enabled&&sample.focused&&sample.calibrated;
    ReleaseSRWLockShared(&stateLock);
    if(!active||!copy.enabled||GetTickCount()-copy.tick>100){*output={};return false;}
    *output=copy;return true;
}
bool QueuePDA(std::uintptr_t player,int hand){
    if(!features.pda||hand<0||hand>1||!player)return false;
    InteractionBridge::State reload{};if(ReloadOwnership(reload)&&reload.player==player&&(reload.ownedMask&(1u<<hand)))return false;
    AcquireSRWLockExclusive(&stateLock);
    const bool free=session.player==player&&session.pdaLocation==0&&!session.held[hand]&&!session.output.pending&&
        session.output.hand[hand].state==L::State::Empty&&
        !((session.bodies.ownedMask|session.props.grip.ownedMask|session.hostage.grip.ownedMask)&(1u<<hand));
    if(free){pendingPdaPlayer=player;pendingPdaHand=hand;pendingPdaTick=GetTickCount();}
    ReleaseSRWLockExclusive(&stateLock);return free;
}
bool ReadContextUI(VRContextUI::Frame* output){
    if(!output||output->bytes!=sizeof(*output)||output->version!=VRContextUI::Version)return false;
    const auto read=[](std::uintptr_t at,auto& value){SIZE_T n=0;return at&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(at),&value,sizeof(value),&n)&&n==sizeof(value);};
    const auto exe=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));const auto native=GameUI::Read(exe,read);
    if(native.inventoryWindow){*output={};return false;}
    const DWORD now=GetTickCount();AcquireSRWLockShared(&stateLock);
    VRContextUI::Menu actions{};VRContextUI::Hint pendingPrimary{};
    const bool actionMenu=NativeContextMenu::Read(actions,&pendingPrimary);
    const bool active=(sample.enabled||actionMenu)&&sample.focused&&sample.calibrated&&now-sample.frame.tick<=150;
    auto copy=contextUI;
    copy.reveal=actionMenu&&active?VRContextUILogic::Info|VRContextUILogic::Actions:0;
    if(pendingPrimary.ref)copy.nativeHint=pendingPrimary;
    const bool physical=physicalPlayer==session.player&&physicalCalibration==sample.calibration&&now-physicalTick<=100;
    for(unsigned h=0;h<2;++h){
        if(physical&&physicalActive[h]){
            VRContextUI::Wrist wrist{};wrist.valid=1;
            std::memcpy(wrist.position,physicalTargets[h].position,sizeof(wrist.position));
            std::memcpy(wrist.basis,physicalTargets[h].rotation,sizeof(wrist.basis));
            // The hands publish more often than the cards. Give both the
            // same cabin-relative coordinates before the camera advances them.
            if(VRContextUILogic::MatchWristCarrier(wrist,physicalCarrier.ref,physicalCarrier.position,copy)){
                copy.wrist[h]=wrist;continue;
            }
        }
        if(now-copy.tick>120)copy.wrist[h]={};
    }
    if(copy.reveal&&active){copy.enabled=1;copy.tick=now;copy.units=scale;}
    ReleaseSRWLockShared(&stateLock);
    if(native.closet&&active&&!actionMenu&&NativeContextMenu::ClosetExitHint(native.player,copy.nativeHint)){
        copy.enabled=1;copy.tick=now;copy.units=scale;
        copy.contextHints=1;
    }
    if((copy.reveal&VRContextUILogic::Info)&&active)copy.vitalsValid=VRContextUILogic::Vitals(exe,native.player,read,copy.health,copy.alarm);
    if(actionMenu){copy.enabled=1;copy.tick=now;copy.units=scale;copy.menu=actions;copy.hint={};copy.nativeHint={};copy.wireValid=0;copy.inventoryOpen=0;}
    if(!active||!VRContextUILogic::Fresh(copy,now)){*output={};return false;}*output=copy;return true;
}
bool ReadPhysicalHands(PhysicalHandBridge::State* output){
    if(!output||output->bytes!=sizeof(*output)||output->version!=PhysicalHandBridge::Version)return false;
    PhysicalHandBridge::State out{};
    AcquireSRWLockShared(&stateLock);out.tick=physicalTick;out.player=static_cast<std::uint32_t>(physicalPlayer);
    const bool current=sample.enabled&&sample.focused&&sample.calibrated&&physicalCalibration==sample.calibration&&GetTickCount()-physicalTick<=100;
    if(current)for(unsigned h=0;h<2;++h)if(physicalActive[h]){out.activeMask|=1u<<h;
        for(unsigned a=0;a<3;++a)out.position[h][a]=physicalTargets[h].position[a]/scale;}
    ReleaseSRWLockShared(&stateLock);*output=out;return out.activeMask!=0;
}
bool ReadTrackingForHand(std::uintptr_t player,unsigned hand,Hands::TrackingFrame* output){
    if(!output||!player||hand>1||GripEditor::Open()||NativeContextMenu::Active()||NativeContextMenu::QuickInventoryActive())return false;
    AcquireSRWLockShared(&stateLock);
    const DWORD now=GetTickCount();
    const bool ready=session.player==player&&now-session.tick<=100&&session.diagnostics.gameplay&&
        !sample.inventorySelecting&&Fresh(sample,now)&&HandFresh(sample.frame.hands[hand],now);
    if(ready)*output=sample.frame;
    ReleaseSRWLockShared(&stateLock);
    return ready;
}
bool ReadOwnership(InteractionBridge::State* destination) {
    if(!destination||destination->bytes!=sizeof(*destination)||destination->version!=InteractionBridge::Version)return false;
    InteractionBridge::State out{};out.enabled=Enabled();const bool editing=GripEditor::Open();
    const auto contextGrip=NativeContextMenu::ClaimedGrips();
    AcquireSRWLockShared(&stateLock);out.tick=session.tick;
    out.player=static_cast<std::uint32_t>(session.player);
    out.ownedMask|=session.bodies.ownedMask|session.props.grip.ownedMask|session.hostage.grip.ownedMask|session.pdaMask;
    if(editing)out.ownedMask|=3u;
    for(unsigned h=0;h<2;++h)if(session.output.hand[h].controlled||session.output.hand[h].state==L::State::Support)out.ownedMask|=1u<<h;
    const bool rawFresh=!editing&&Fresh(sample,GetTickCount());
    for(unsigned h=0;h<2;++h){
        out.rawTick=sample.frame.tick;
        const auto& hand=sample.frame.hands[h];
        if(rawFresh&&hand.inputValid&&std::isfinite(hand.grip)&&hand.grip>=0&&hand.grip<=1.05f)out.rawValidMask|=1u<<h;
        out.grip[h]=editing?0:sample.frame.hands[h].grip;out.buttons[h]=editing?0:sample.frame.hands[h].buttons;
        if(session.output.hand[h].state==L::State::Support||session.output.hand[h].state==L::State::Receive)out.supportMask|=1u<<h;
        if(session.held[h]&&solvedPose.player==session.player&&GetTickCount()-solvedTick<=100&&solvedPose.weaponGrip[h]&&
            HandsWeaponGrip::WorldAxes(solvedPose.gripAxes[h],solvedPose.wrist[h].rotation,out.weapon[h].forward,out.weapon[h].up)){
            out.weapon[h].ref=session.held[h];out.weapon[h].tick=solvedTick;
            for(unsigned a=0;a<3;++a)out.weapon[h].position[a]=solvedPose.wrist[h].position[a]/scale;
            const auto& calibrated=calibratedHands[h];
            if(calibrated.valid&&calibrated.owner&&calibrated.player==session.player&&calibrated.ref==session.held[h]&&GetTickCount()-calibrated.tick<=100){
                std::memcpy(out.weapon[h].forward,calibrated.weapon.basis,3*sizeof(float));
                std::memcpy(out.weapon[h].up,calibrated.weapon.basis+3,3*sizeof(float));
                for(unsigned a=0;a<3;++a)out.weapon[h].position[a]=(calibrated.weapon.origin[a]+solvedPose.wrist[h].position[a]-calibrated.visual.position[a])/scale;
            }
        }
    }
    // A menu owns these grip edges even if Reload reads its raw input
    // directly from the helper mapping. Keep any old ownership authoritative.
    out.ownedMask|=contextGrip.mask;out.supportMask&=~contextGrip.mask;
    // A held Grip stays consumed after Y confirms. X and A return to the
    // receiver immediately, even while that same Grip keeps the gun in hand.
    if(contextGrip.selected){
        out.rawValidMask=0;
        out.buttons[0]=out.buttons[1]=0;
    }
    if(config.pockets.confirmation&&(!session.supplyPriority||config.pockets.sharedPouch)&&session.output.hand[1].stowReady)out.buttons[1]&=~1u;
    if(!config.pockets.enabled&&(session.stored[0]||session.stored[1]||session.output.hand[0].stowReady||session.output.hand[1].stowReady)){
        const auto p=session.output.chestCenter;out.zones[0]={{p.x,p.y,p.z},config.chestEnterRadius,3};
    }
    for(unsigned h=0;h<2;++h)if(session.output.hand[h].stowReady)out.candidateMask|=1u<<h;
    ReleaseSRWLockShared(&stateLock);*destination=out;return true;
}
RuntimeCost::Counter& HandContactCost(){return costs[ContactCost];}
void ReadCostSpikes(CostSection section,RuntimeCost::Spikes& output){
    if(section<CostSections)costs[section].ReadSpikes(output);
}
Stats Snapshot() {
    Stats out{};
    AcquireSRWLockShared(&stateLock);out=session.diagnostics;out.ticks=session.ticks;out.accepted=session.accepted;out.rejected=session.rejected;
    out.snapTurnEnabled=VRModifiers::Enabled(OptionsBridge::ModifierMask(),VRModifiers::SnapTurn,features.snapTurn);
    out.snapTurnDegrees=snapTurnDegrees;out.snapTurns=snapTurns;out.snapTurnLastDegrees=snapTurnLastDegrees;
    out.pdaOwnedMask=session.pdaMask;out.pdaLocation=session.pdaLocation;out.pdaQueries=session.pdaQueries;out.pdaHits=session.pdaHits;out.pdaFloorHits=session.pdaFloorHits;out.pdaQueryFailures=session.pdaQueryFailures;out.pdaRecoveries=session.pdaRecoveries;
    std::memcpy(out.pdaPosition,session.pdaPosition,sizeof(out.pdaPosition));out.bodyOwnedMask=session.bodies.ownedMask;out.bodyGrabs=session.bodies.grabs;out.bodyReleases=session.bodies.releases;out.bodyRejected=session.bodies.rejected;
    out.bodyWakeAttempts=session.bodies.wakeAttempts;out.bodyWakeFailures=session.bodies.wakeFailures;out.bodyNoCandidate=session.bodies.noCandidate;
    out.bodyReleaseReason=session.bodies.lastReleaseReason;out.bodyPoseHolds=session.bodies.poseHolds;out.bodyLeadLimited=session.bodies.leadLimited;
    std::memcpy(out.bodyReleaseReasons,session.bodies.releaseReasons,sizeof(out.bodyReleaseReasons));
    std::memcpy(out.bodyPinFailures,session.bodies.pinFailures,sizeof(out.bodyPinFailures));
    out.bodySolverRefreshes=session.bodies.solverRefreshes;out.bodyDisposals=session.bodies.disposals;
    out.bodyDisposalRejected=session.bodies.disposalRejected;out.bodyDisposalAvailable=session.bodies.disposalAvailable;
    out.bodyPhysicsRecoveries=session.bodies.physicsRecoveries;out.bodyLeaseCleanups=session.bodies.leaseCleanups;
    out.supportTicks=session.supportTicks;for(int h=0;h<2;++h){out.held[h]=session.held[h];out.owner[h]=static_cast<std::uint32_t>(session.output.hand[h].state);}
    if(solvedContacts.finalized&&solvedContacts.player==session.player&&GetTickCount()-solvedContacts.tick<=100)
        out.foregripErrorCm=solvedContacts.supportErrorCm;
    ReleaseSRWLockShared(&stateLock);out.installed=installed;out.enabled=Enabled();out.playerTickConnected=playerTickConnected;
    // Session diagnostics are replaced each gameplay frame. Read cumulative
    // atomic timers after that copy, otherwise its zero-initialized cost array
    // hides every measured sample from hands-status.json.
    for(unsigned i=0;i<CostSections;++i)out.cost[i]=costs[i].Snapshot();
    out.bodyGrabInstalled=bodyGrabInstalled;out.bodyGrabEnabled=bodyGrabConfigured;
    const auto native=InteractionGame::Snapshot();out.guardedReferences=native.guardedReferences;out.lastGuardedReference=native.lastGuardedReference;
    out.discardActionHookReady=native.discardActionHookReady;
    out.performDropHookReady=native.performDropHookReady;out.performDropCalls=native.performDropCalls;out.dropTraceEvents=native.dropTraceEvents;
    for(int h=0;h<2;++h)out.blockedPerformDrops[h]=native.blockedPerformDrops[h];
    for(int h=0;h<2;++h){out.nativeDropHookReady[h]=native.nativeDropHookReady[h];out.blockedNativeDrops[h]=native.blockedNativeDrops[h];out.lastNativeDropCaller[h]=native.lastNativeDropCaller[h];}
    for(int h=0;h<2;++h){out.blockedDiscardActions[h]=native.blockedDiscardActions[h];out.lastBlockedDiscard[h]=native.lastBlockedDiscard[h];}
    out.dropAttempts=native.dropAttempts;out.dropAccepted=native.dropAccepted;out.throwApplied=native.throwApplied;
    out.renderReleases=native.renderReleases;out.releaseBodiesSynced=native.releaseBodiesSynced;out.releaseBodiesExpired=native.releaseBodiesExpired;
    out.dartPickupNotifications=native.dartPickupNotifications;
    out.knifeStarted=native.knifeStarted;out.knifeRejected=native.knifeRejected;out.knifeUpdates=native.knifeUpdates;out.knifeCaught=native.knifeCaught;
    out.throwExpired=native.throwExpired;out.lastDropFailure=native.lastDropFailure;out.lastThrowSpeed=native.lastThrowSpeed;
    out.pairSplitAttempts=native.pairSplitAttempts;out.pairSplitAccepted=native.pairSplitAccepted;
    out.pairSplitFailed=native.pairSplitFailed;out.lastPairSplitFailure=native.lastPairSplitFailure;return out;
}
} // namespace InteractionRuntime


namespace InteractionRuntime {
#ifdef INTERACTION_RUNTIME_TEST
void SetReloadReadersForTests(InteractionBridge::ReadState read,MechanismReaderForTests mechanism){reloadReaderForTests=read;mechanismReaderForTests=mechanism;}
void SetManualReloadAuthorizeForTests(ManualReloadAuthorizeForTests authorize){manualReloadAuthorizeForTests=authorize;nativeReloadPulseActive=false;}
void SetDualReloadRequestForTests(DualReloadRequestForTests request){dualReloadRequestForTests=request;}
#endif
int SceneItemStowSlot(std::uintptr_t player,unsigned hand){
    if(hand>1||!player)return -1;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&stateLock);
    const auto& ear=sample.ears[hand];
    // The controller can lose optical pose when it reaches the back of the
    // headset. A recent confirmed contact still accepts the fresh Grip-up.
    const int slot=session.player==player&&!sample.inventorySelecting&&Fresh(sample,now)&&
        ear.inside&&now-ear.trackedAt<=240?ear.slot:-1;
    ReleaseSRWLockShared(&stateLock);
    return slot;
}
bool SceneItemStow(std::uintptr_t player,unsigned hand){return SceneItemStowSlot(player,hand)>=0;}
bool ReadSceneAmmo(SceneAmmoBridge::Frame* output){
    if(!output||output->bytes!=sizeof(*output)||output->version!=SceneAmmoBridge::Version)return false;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&stateLock);*output=sceneAmmoFrame;
    if(solvedPose.player==output->player&&now-solvedTick<=65&&!solvedPose.actionBusy)
        for(unsigned h=0;h<2;++h){
            const auto& wrist=solvedPose.wrist[h];
            if(!output->wrist[h].valid||!HandsMath::Detail::ValidTransform(wrist,false))continue;
            std::memcpy(output->wrist[h].basis,wrist.rotation,36);
            for(unsigned axis=0;axis<3;++axis)output->wrist[h].position[axis]=wrist.position[axis]/scale;
            auto& elbow=output->elbow[h];
            elbow.valid=solvedPose.elbowValid[h];
            if(elbow.valid)for(unsigned axis=0;axis<3;++axis)elbow.position[axis]=solvedPose.elbowPosition[h][axis]/scale;
        }
    ReleaseSRWLockShared(&stateLock);
    const unsigned claimed=NativeContextMenu::ClaimedGrips().mask;
    output->freeHands&=~claimed;output->drawHands&=~claimed;output->gripMask&=~claimed;
    return output->player&&now-output->tick<=100;
}
}
