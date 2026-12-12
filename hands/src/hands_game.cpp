#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/native_reload_action.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cstddef>
#include <algorithm>
#include <array>
#include "MinHook.h"
#include "hands_game.hpp"
#include "../../src/stereo_pose_bridge.hpp"
#include "../../interaction/src/item_policy.hpp"
#include "../../src/native_traversal_movement.hpp"
#include "../../src/scripted_camera.hpp"
#include "../../src/native_elevator_action.hpp"
#include "../../src/gameplay_camera.hpp"
#include "../../src/finisher_view.hpp"
#include "../../src/camera_anchor.hpp"
#include "hands_aim.hpp"
#include "hands_scope_ui.hpp"
#include "hands_captive_pose.hpp"
#include "../../src/torso_pose.hpp"
#include "../../src/native_sneak_idle.hpp"
#include "../../src/profile.hpp"

static_assert(sizeof(void*) == 4, "Blood Money hands backend requires x86");

namespace HandsGame {
namespace {

// All offsets were checked against the installed PC executable, as well as
// ReHitman's dev/new_reversed_things at 2e86706. See ../RESEARCH-RU.txt.
constexpr uintptr_t kStateFitRva = 0x18E150;
constexpr uintptr_t kModelSpaceRva = 0x18BBC0;
constexpr uintptr_t kRootMatRva = 0x325E0;
constexpr uintptr_t kGameDataRva = 0x42083C;
constexpr uintptr_t kSysInterfaceRva = 0x420820;
constexpr uintptr_t kPrimitiveLookupRva = 0x4C3E08;
constexpr unsigned char kStateFitSignature[] = {
    0x81, 0xEC, 0x50, 0x01, 0x00, 0x00, 0x8B, 0xC1,
    0x55, 0x8B, 0xA8, 0x98, 0x02, 0x00, 0x00
};
constexpr unsigned char kRootMatSignature[] = {
    0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10, 0x8B, 0xF1, 0x8D, 0x5F, 0x18
};
constexpr unsigned char kModelSpaceSignature[] = {
    0x51, 0x53, 0x8B, 0xD9, 0x8B, 0x83, 0x94, 0x02, 0x00, 0x00,
    0x8D, 0x48, 0x30, 0x55, 0x8B, 0xD1
};
constexpr float kGlacierIdentity[9] = {0,0,1, 0,1,0, 1,0,0};

struct Bone {
    float basis[9];
    float position[3];
};
struct AngelBone {
    float quaternion[4];
    float position[3];
};
static_assert(sizeof(Bone) == 0x30 && sizeof(AngelBone) == 0x1C);
constexpr unsigned kRenderPaletteCount=2;
constexpr std::size_t kRenderPaletteHeader=3*sizeof(Bone);

using StateFitFn = void (__thiscall*)(void*, const AngelBone*);
using GetRootMatFn = void (__thiscall*)(void*, float*);
using ModelSpaceFn = void (__thiscall*)(void*);
StateFitFn original = nullptr;
ModelSpaceFn originalModelSpace = nullptr;
uintptr_t executable = 0;
TargetFn produceTarget = nullptr;
void* producerUser = nullptr;
FinalPoseFn finalPose = nullptr;
CaptivePoseFn captivePose=nullptr;CaptiveAnimation::Read captiveAnimation=nullptr;
CaptiveAnimation::ReadOverlay impactAnimation=nullptr;

std::atomic<WeaponModelPose::Callback> weaponModelPose{nullptr};
SRWLOCK weaponPoseLock=SRWLOCK_INIT;
WeaponModelPose::State renderedWeapons{};
void* finalPoseUser = nullptr;
AttachmentOffsetFn attachmentOffset = nullptr;
void* attachmentOffsetUser = nullptr;
AttachmentPoseFn attachmentPose=nullptr;GripPoseFn gripPose=nullptr;void* calibrationUser=nullptr;
std::atomic<bool> installed{false};
std::atomic<unsigned long> calls{0}, playerCalls{0}, skipped{0};
std::atomic<unsigned long> applied[2]{};
std::atomic<unsigned long> orientationApplied[2]{};
std::atomic<unsigned long> contextRejected{0}, lateCalls{0}, orientationRejected{0};
std::atomic<unsigned long> armSolved[2]{}, armRejected[2]{}, reachClamped[2]{};
std::atomic<unsigned long> armRootAdjusted[2]{};
std::atomic<float> wristTargetError[2]{};
std::atomic<uintptr_t> lastPlayer{0};
std::atomic<float> gripAmount[2]{};
std::atomic<float> triggerAmount[2]{};
std::atomic<std::uint32_t> gripTick{0};
std::atomic<float> maximumArmStretch{1},trackedArmScale{1},hostageArmOffset{0};
std::atomic<bool> nativeArmReach{false};
std::atomic<bool> firstPersonReach{false};
std::atomic<bool> trackedHands{false};
std::atomic<bool> uprightCrouchTorso{false};
std::atomic<float> trackedHeadHeight{0},fullCrouchHeight{.70f},crouchHysteresis{.10f};
std::atomic<std::uint32_t> headHeightTick{0};
std::atomic<unsigned long> torsoUprightApplied{0},torsoUprightRejected{0};
std::atomic<unsigned long> captiveFiltered{0},captiveMirrored{0},captiveMirrorRejected{0};
thread_local bool inHook = false;
struct PendingPose {
    Context context{};
    uintptr_t model = 0, player = 0;
    ULONGLONG capturedAt = 0;
    std::uint64_t renderSequence=0;
    float groundBasis[9]{};
    float groundPosition[3]{};
    float worldPosition[2][3]{};
    float worldBasis[2][9]{};
    bool active[2]{};
    bool weaponGrip[2]{};bool visualShoulders=false,coupledGrip=false,crouchReach=false;float shoulder[2][3]{};int contactHand=-1;
    float shoulderDepth=0;
};
thread_local PendingPose pending;
struct ClimbingGrip {
    uintptr_t player=0,model=0;
    unsigned reference=0;
    ULONGLONG capturedAt=0;
};
thread_local ClimbingGrip climbingGrip;
struct CarriedWrist {
    ClimbingGrip item{};
    float basis[9]{};
    HandsMath::Transform attachment{};
    float groundSample[3]{};
    ULONGLONG groundTick=0,stairsUntil=0,armedUntil=0;
    uintptr_t rest=0;
    bool piercing=false,attachmentValid=false;
};
thread_local CarriedWrist carriedWrist;
thread_local uintptr_t coupledGripPlayer=0;
thread_local PendingPose trackedRenderPose;
thread_local std::uint64_t renderSequence=0;
thread_local unsigned drawDepth=0;
thread_local std::uintptr_t boneDrawRenderer=0;
thread_local bool mirrorSolve=false,mirrorRestoring=false,mirrorPoseApplied=false;
using FirstPersonBonesFn=void(__cdecl*)(int);
using DrawCommandsFn=void(__thiscall*)(void*,void*);
FirstPersonBonesFn originalFirstPersonBones=nullptr;
DrawCommandsFn originalDrawCommands=nullptr;
std::atomic<bool> mirrorArmReach{false},mirrorHooksReady{false};
std::atomic<unsigned long> mirrorArmPoses{0},mirrorArmRestores{0},mirrorArmRejected{0};
std::atomic<unsigned long> armRenderRestores{0},armRenderRejected{0};
std::atomic<unsigned long> shieldArmRenderRestores{0},shieldArmRenderMisses{0};
struct MirrorBackup {
    uintptr_t player=0,model=0,entry=0,draw=0,data=0;
    unsigned count=0;bool applied=false;
    unsigned refs[2]{};
    std::uint64_t sequence=0;
    std::array<unsigned char,kRenderPaletteCount*256*sizeof(Bone)> bones;
};
thread_local MirrorBackup mirrorBackup;
thread_local MirrorBackup worldArmPalette;
struct RenderArmRanges {
    struct Run {unsigned begin,end;};
    std::uint64_t sequence=0;
    std::uintptr_t model=0;
    unsigned count=0;
    std::array<Run,128> runs;
};
thread_local RenderArmRanges renderArmRanges;
thread_local uintptr_t shoulderPlayer=0;thread_local int shoulderContact=-1;thread_local float visualShoulder[2][3]{};
thread_local uintptr_t trackingViewPlayer=0;
thread_local VROptions::PlayerView trackingView{};
thread_local float trackingButtonCrouchScale=0;
thread_local float trackingTorsoSight=0;

bool Read(uintptr_t address, void* output, SIZE_T bytes) {
    if (!address || !output || !bytes || address + bytes < address) return false;
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                             output, bytes, &read) && read == bytes;
}

template<class T> bool Read(uintptr_t address, T& output) {
    return Read(address, &output, sizeof(output));
}

bool Writable(uintptr_t address, SIZE_T bytes) {
    MEMORY_BASIC_INFORMATION page{};
    if (!address || address + bytes < address ||
        !VirtualQuery(reinterpret_cast<void*>(address), &page, sizeof(page)) ||
        page.State != MEM_COMMIT || (page.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const DWORD protection = page.Protect & 0xFF;
    if (protection != PAGE_READWRITE && protection != PAGE_WRITECOPY &&
        protection != PAGE_EXECUTE_READWRITE && protection != PAGE_EXECUTE_WRITECOPY) return false;
    const uintptr_t pageEnd = reinterpret_cast<uintptr_t>(page.BaseAddress) + page.RegionSize;
    return address + bytes <= pageEnd;
}

bool HostageArmView(uintptr_t player,uintptr_t engine,bool owned){
    struct Pair {
        uintptr_t player=0,scene=0;
        DWORD tick=0;
    };
    static thread_local Pair pair;
    if(!owned&&!pair.tick)return false;
    uintptr_t scene=0;
    if(!Read(engine+0x90,scene)||!scene){pair={};return owned;}
    if(owned){pair={player,scene,GetTickCount()};return true;}
    // Native release can clear the link before the idle console gives
    // ownership back to the first-person camera.
    uintptr_t controller=0,manager=0,action=0;
    int mode=0;unsigned id=0;
    if(pair.player!=player||pair.scene!=scene||GetTickCount()-pair.tick>440||
       !Read(player+0xB50,controller)||!controller||!Read(controller+0xD0,mode)||mode!=1||
       !Read(player+0x17C,manager)||!manager||!Read(manager+4,action)||(action&&(!Read(action+4,id)||id))){
        pair={};return false;
    }
    return true;
}

bool Gameplay(uintptr_t data, uintptr_t player,bool nativeControls=false,bool* hostageArms=nullptr) {
    const auto read=[](uintptr_t address,auto& value){return Read(address,value);};
#if !defined(HANDS_GAME_TEST)
    DWORD foregroundPid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &foregroundPid);
    if (foregroundPid != GetCurrentProcessId()) return false;
#endif

    uintptr_t menu = 0, gui = 0, sys = 0, engine = 0, modifier = 0, ragdoll = 0;
    unsigned long windows = 0;
    unsigned char paused = 0, cutscene = 0, ragdollActive = 0;
    const bool hostage=NativeHostageAction::Owns(executable,player,read);
    // Fail closed if any required state cannot be read, including load screens.
    if (!Read(GameAddress::At(executable,kSysInterfaceRva), sys) || !sys || !Read(sys + GameLayout::SystemEngineOffset(), engine) ||
        !engine || !Read(engine + 0xBC, paused) || paused ||
        !Read(data + 0xA1C, menu) || !menu || !Read(menu + 4, gui) || !gui ||
        !Read(gui + 0x31C, windows) || (windows != 0 && !HandsScopeUI::OpticalOverlay(player,gui,windows)) ||
        !Read(player + 0x88, cutscene) || (cutscene&&!hostage) ||
        !Read(player + 0x84, modifier) || !modifier || !Read(modifier + 0x308, ragdoll)) return false;
    // Verified in ZBoneModifyBase::IsRagdollActive at 0x46EEE0.
    if(ragdoll&&(!Read(ragdoll + 0x21B,ragdollActive)||ragdollActive))return false;
    if(nativeControls)return GameplayCamera::ControlsAllowed(executable,data,player,read);
    const bool ordinary=GameplayCamera::Allowed(executable,data,player,read);
    const bool pairedArms=HostageArmView(player,engine,hostage&&ordinary);
    if(hostageArms)*hostageArms=pairedArms;
    return ordinary||
        (pairedArms&&!hostage&&GameplayCamera::ControlsAllowed(executable,data,player,read));
}

// Glacier qtran uses the ordinary x/y/z/w quaternion rotation. Its 3x3
// matrices store forward/up/right rows, so vmmul orders the rows as 6/3/0.
void RotateQuaternion(const float q[4], const float v[3], float output[3]) {
    const float xx = 2 * q[0] * q[0], xy = 2 * q[0] * q[1], xz = 2 * q[0] * q[2];
    const float xw = 2 * q[0] * q[3], yy = 2 * q[1] * q[1], yz = 2 * q[1] * q[2];
    const float yw = 2 * q[1] * q[3], zz = 2 * q[2] * q[2], zw = 2 * q[2] * q[3];
    output[0] = (1 - zz - yy) * v[0] + (xy - zw) * v[1] + (xz + yw) * v[2];
    output[1] = (zw + xy) * v[0] + (1 - zz - xx) * v[1] + (yz - xw) * v[2];
    output[2] = (xz - yw) * v[0] + (yz + xw) * v[1] + (1 - yy - xx) * v[2];
}

bool QuaternionValid(const float q[4]) {
    if (!HandsMath::Detail::Finite(q, 4)) return false;
    float lengthSquared = 0;
    for (int axis = 0; axis < 4; ++axis) lengthSquared += q[axis] * q[axis];
    return std::fabs(lengthSquared - 1) <= 0.002f;
}

// Exact PC ZQuat::ToMat at 0x435DE0. The current ReHitman quattomat source
// contains swapped terms; using it here would turn wrist roll into another axis.
void QuaternionBasis(const float q[4], float basis[9]) {
    const float xx = 2*q[0]*q[0], yy = 2*q[1]*q[1], zz = 2*q[2]*q[2];
    const float xy = 2*q[0]*q[1], xz = 2*q[0]*q[2], yz = 2*q[1]*q[2];
    const float xw = 2*q[0]*q[3], yw = 2*q[1]*q[3], zw = 2*q[2]*q[3];
    basis[6] = 1-yy-zz; basis[7] = xy+zw; basis[8] = xz-yw;
    basis[3] = xy-zw; basis[4] = 1-xx-zz; basis[5] = yz+xw;
    basis[0] = xz+yw; basis[1] = yz-xw; basis[2] = 1-xx-yy;
}

void ComposeBasis(const float child[9], const float parent[9], float output[9]) {
    float result[9]{};
    for (int row = 0; row < 3; ++row)
        for (int axis = 0; axis < 3; ++axis)
            result[row*3+axis] = child[row*3]*parent[6+axis] +
                child[row*3+1]*parent[3+axis] + child[row*3+2]*parent[axis];
    std::memcpy(output, result, sizeof(result));
}

void InverseBasis(const float child[9], const float parent[9], float output[9]) {
    float result[9]{};
    for (int row = 0; row < 3; ++row)
        for (int axis = 0; axis < 3; ++axis)
            for (int component = 0; component < 3; ++component)
                result[row*3+axis] += child[row*3+component]*parent[(2-axis)*3+component];
    std::memcpy(output, result, sizeof(result));
}

bool BasisQuaternion(const float basis[9], float q[4]) {
    if (!HandsMath::Detail::Orthonormal(basis, false) ||
        std::fabs(HandsMath::Detail::Determinant(basis)+1) > 0.002f) return false;
    // Convert Glacier's forward/up/right rows to a conventional column-vector
    // rotation first. This inverse matches the checked native ToMat, including
    // all trace branches at 180 degrees.
    const float matrix[3][3] = {
        {basis[6], basis[3], basis[0]},
        {basis[7], basis[4], basis[1]},
        {basis[8], basis[5], basis[2]}
    };
    const float trace = matrix[0][0]+matrix[1][1]+matrix[2][2];
    if (trace > 0) {
        const float s = std::sqrt(trace+1)*2;
        q[3] = .25f*s;
        q[0] = (matrix[2][1]-matrix[1][2])/s;
        q[1] = (matrix[0][2]-matrix[2][0])/s;
        q[2] = (matrix[1][0]-matrix[0][1])/s;
    } else {
        int i = 0;
        if (matrix[1][1] > matrix[0][0]) i = 1;
        if (matrix[2][2] > matrix[i][i]) i = 2;
        const int j = (i+1)%3, k = (i+2)%3;
        const float s = std::sqrt(1+matrix[i][i]-matrix[j][j]-matrix[k][k])*2;
        q[i] = .25f*s;
        q[j] = (matrix[i][j]+matrix[j][i])/s;
        q[k] = (matrix[i][k]+matrix[k][i])/s;
        q[3] = (matrix[k][j]-matrix[j][k])/s;
    }
    return QuaternionValid(q);
}

struct Skeleton {
    uintptr_t bones = 0, parents = 0, lookup = 0;
    int count = 0;
    unsigned char ground = 0xFF, head = 0xFF;
    unsigned char upper[2] = {0xFF, 0xFF}, lower[2] = {0xFF, 0xFF};
    unsigned char wrist[2] = {0xFF, 0xFF};
};

bool ReadSkeleton(uintptr_t model, Skeleton& skeleton,uintptr_t palette=0) {
    skeleton.bones=palette;
    return Read(model+0xC, skeleton.lookup) && skeleton.lookup &&
        Read(model+0x10, skeleton.parents) && skeleton.parents &&
        (skeleton.bones||(Read(model+0x294, skeleton.bones)&&skeleton.bones)) &&
        Read(model+0x1FC, skeleton.count) && skeleton.count > 1 && skeleton.count <= 256 &&
        Read(skeleton.lookup+56, skeleton.ground) && skeleton.ground == 0 &&
        Read(skeleton.lookup+5, skeleton.head) && skeleton.head > 1 && skeleton.head < skeleton.count &&
        Read(skeleton.lookup+15, skeleton.upper[0]) &&
        Read(skeleton.lookup+16, skeleton.lower[0]) &&
        Read(skeleton.lookup+21, skeleton.upper[1]) &&
        Read(skeleton.lookup+22, skeleton.lower[1]) &&
        Read(skeleton.lookup+17, skeleton.wrist[0]) &&
        Read(skeleton.lookup+23, skeleton.wrist[1]) &&
        skeleton.wrist[0] > 1 && skeleton.wrist[0] != 0xFF && skeleton.wrist[0] < skeleton.count &&
        skeleton.wrist[1] > 1 && skeleton.wrist[1] != 0xFF && skeleton.wrist[1] < skeleton.count;
}

void TransformVector(const float input[3], const float basis[9], float output[3]) {
    float result[3]{};
    for (int axis = 0; axis < 3; ++axis)
        result[axis] = input[0]*basis[6+axis]+input[1]*basis[3+axis]+input[2]*basis[axis];
    std::memcpy(output, result, sizeof(result));
}

void InverseVector(const float input[3], const float basis[9], float output[3]) {
    float result[3]{};
    for (int axis = 0; axis < 3; ++axis)
        for (int component = 0; component < 3; ++component)
            result[axis] += input[component]*basis[(2-axis)*3+component];
    std::memcpy(output, result, sizeof(result));
}

bool ModelPose(const Skeleton& skeleton, unsigned char index, HandsMath::Transform& output) {
    unsigned char chain[256]{};
    int depth = 0;
    while (index != 0) {
        if (index >= skeleton.count || depth >= skeleton.count) return false;
        chain[depth++] = index;
        if (index == 1) break;
        unsigned char parent = 0xFF;
        if (!Read(skeleton.parents+index, parent) || parent >= index) return false;
        index = parent;
    }
    output = {};
    std::memcpy(output.rotation, kGlacierIdentity, sizeof(kGlacierIdentity));
    for (int link = depth-1; link >= 0; --link) {
        Bone bone{};
        float basis[9]{}, offset[3]{};
        if (!Read(skeleton.bones+chain[link]*sizeof(Bone), bone) ||
            !QuaternionValid(bone.basis) || !HandsMath::Detail::Finite(bone.position, 3)) return false;
        QuaternionBasis(bone.basis, basis);
        TransformVector(bone.position, output.rotation, offset);
        for (int axis = 0; axis < 3; ++axis) output.position[axis] += offset[axis];
        ComposeBasis(basis, output.rotation, output.rotation);
    }
    return HandsMath::Detail::ValidTransform(output, false);
}

void ToWorld(const HandsMath::Transform& model, const Bone& ground, HandsMath::Transform& output) {
    TransformVector(model.position, ground.basis, output.position);
    for (int axis = 0; axis < 3; ++axis) output.position[axis] += ground.position[axis];
    ComposeBasis(model.rotation, ground.basis, output.rotation);
}

bool ModelBasis(const Skeleton& skeleton, unsigned char index, float output[9]) {
    unsigned char chain[256]{};
    int depth = 0;
    // PC ModelSpaceBones converts root index 1 without multiplying ground.
    // Other bones use parent[i], with parent indices preceding the child.
    while (index != 0) {
        if (index >= skeleton.count || depth >= skeleton.count) return false;
        chain[depth++] = index;
        if (index == 1) break;
        unsigned char parent = 0xFF;
        if (!Read(skeleton.parents+index, parent) || parent >= index) return false;
        index = parent;
    }
    std::memcpy(output, kGlacierIdentity, sizeof(kGlacierIdentity));
    for (int link = depth-1; link >= 0; --link) {
        float quaternion[4]{}, local[9]{};
        if (!Read(skeleton.bones+chain[link]*sizeof(Bone), quaternion, sizeof(quaternion)) ||
            !QuaternionValid(quaternion)) return false;
        QuaternionBasis(quaternion, local);
        ComposeBasis(local, output, output);
    }
    return HandsMath::Detail::Orthonormal(output, false);
}

bool RestAttacherBasis(uintptr_t model, const Skeleton& skeleton, int hand, float output[9],float position[3]) {
    uintptr_t restPose = 0;
    unsigned char attacher = 0xFF;
    if (!Read(model+4, restPose) || !restPose ||
        !Read(skeleton.lookup+58+hand, attacher) || attacher <= 1 || attacher >= skeleton.count)
        return false;
    unsigned char chain[256]{};
    int depth = 0;
    // Native external primitive hand IDs 32/31 are not Model IDs 32/31;
    // the latter are fingers. The checked primitive aliases resolve to these
    // dedicated Model hand attachers 58/59, descendants of wrists 17/23.
    while (attacher != skeleton.wrist[hand]) {
        if (attacher <= 1 || depth >= skeleton.count) return false;
        chain[depth++] = attacher;
        unsigned char parent = 0xFF;
        if (!Read(skeleton.parents+attacher,parent) || parent >= attacher) return false;
        attacher = parent;
    }
    std::memcpy(output,kGlacierIdentity,sizeof(kGlacierIdentity));
    float translation[3]{};
    for (int link = depth-1; link >= 0; --link) {
        AngelBone rest{};float local[9]{},offset[3]{};
        if (!Read(restPose+chain[link]*sizeof(AngelBone),rest) ||
            !QuaternionValid(rest.quaternion)||!HandsMath::Detail::Finite(rest.position,3)) return false;
        TransformVector(rest.position,output,offset);for(int a=0;a<3;++a)translation[a]+=offset[a];
        QuaternionBasis(rest.quaternion,local);
        ComposeBasis(local,output,output);
    }
    std::memcpy(position,translation,sizeof(translation));
    return HandsMath::Detail::Orthonormal(output,false);
}

bool PrimitiveData(unsigned handle, uintptr_t& output) {
    // Checked PC GetPrimData and GetBonesNr (0x46DA00) resolve a tagged direct
    // pointer or an entry in the primitive lookup table. Reading those static
    // resources avoids invoking any renderer or previously solved bone pose.
    if (handle & 0x80000000u) output = handle & 0x7FFFFFFFu;
    else if (!handle || handle > 0x100000 ||
             !Read(GameAddress::At(executable,kPrimitiveLookupRva)+static_cast<uintptr_t>(handle)*4,output)) return false;
    return output >= 0x10000;
}

bool ActorPrimitive(uintptr_t player,uintptr_t& primitive){
    uintptr_t geometry=0;unsigned handle=0;
    return Read(player+4,geometry)&&geometry&&Read(geometry+0x68,handle)&&PrimitiveData(handle,primitive);
}

bool PrimitiveBoneData(uintptr_t primitive,uintptr_t& bones){
    unsigned char flags=0;unsigned propertiesHandle=0,bonesHandle=0;uintptr_t properties=0;
    return Read(primitive+0xC,flags)&&(flags&1)&&Read(primitive+0x10,propertiesHandle)&&
        PrimitiveData(propertiesHandle,properties)&&Read(properties+4,bonesHandle)&&PrimitiveData(bonesHandle,bones);
}

bool AttacherConversion(uintptr_t player, const Skeleton& skeleton, int hand,
                        unsigned primitiveBoneId, float output[9]) {
    uintptr_t primitive = 0, boneData = 0, conv = 0, lookup = 0;
    unsigned convHandle = 0, lookupHandle = 0;
    unsigned short type = 0;
    if (!ActorPrimitive(player,primitive)||!Read(primitive+2,type)) return false;
    if (type == 7) {
        if (!PrimitiveBoneData(primitive,boneData)||
            !Read(boneData+0x10,convHandle) || !Read(boneData+0x14,lookupHandle)) return false;
    } else if (type == 1) {
        if (!Read(primitive+0x8C,convHandle) || !Read(primitive+0x94,lookupHandle)) return false;
    } else return false;
    unsigned char primitiveIndex = 0xFF, modelIndex = 0xFF;
    float matrix[9]{};
    if (!PrimitiveData(convHandle,conv) || !PrimitiveData(lookupHandle,lookup) ||
        !Read(lookup+primitiveBoneId,primitiveIndex) ||
        !Read(skeleton.lookup+58+hand,modelIndex) || primitiveIndex != modelIndex ||
        primitiveIndex <= 1 || primitiveIndex >= skeleton.count ||
        !Read(conv+primitiveIndex*9*sizeof(float),matrix,sizeof(matrix)) ||
        !HandsMath::Detail::Orthonormal(matrix,false) ||
        std::fabs(HandsMath::Detail::Determinant(matrix)+1) > .002f) return false;
    // Exact GetIKBone 0x46EA10: anti-transpose(B), native multiply by C,
    // anti-transpose again. Its primitive frame is J*C^T*B, so this local
    // correction J*C^T*J composes with B using Glacier's intervening J.
    constexpr int antiTranspose[9] = {8,5,2,7,4,1,6,3,0};
    for (int i = 0; i < 9; ++i) output[i] = matrix[antiTranspose[i]];
    return true;
}

bool BuildContext(uintptr_t model, uintptr_t player,
                  uintptr_t data, bool hostageArms, Context& context) {
    uintptr_t camera = 0, cameraGeom = 0;
    Skeleton skeleton{};
    Bone ground{};
    if (!ReadSkeleton(model, skeleton) ||
        !Read(skeleton.bones+skeleton.ground*sizeof(Bone), ground) ||
        !Read(data + 0x6978, camera) || !camera || !Read(camera + 4, cameraGeom) || !cameraGeom)
        return false;

    if (!HandsMath::Detail::Orthonormal(ground.basis, false) ||
        !HandsMath::Detail::Finite(ground.position, 3)) return false;

    // GetBaseRoot (0x433540) is hooked by the camera prototype. Its original
    // matrix path initializes this basis then calls GetRootMat (0x4325E0).
    // Use that lower-level unhooked path: the basis stays original even when
    // StateFit runs during the camera's render scope, with no extra detour.
    std::memcpy(context.cameraBasis, kGlacierIdentity, sizeof(kGlacierIdentity));
    auto getRootMat = reinterpret_cast<GetRootMatFn>(GameAddress::At(executable,kRootMatRva));
    getRootMat(reinterpret_cast<void*>(cameraGeom), context.cameraBasis);
    if (!HandsMath::Detail::Orthonormal(context.cameraBasis, false)) return false;

    context.player = player;
    uintptr_t manager=0,action=0,controller=0;int actionId=0;
    const bool actionKnown=Read(player+0x17C,manager)&&(!manager||(Read(manager+4,action)&&
        (!action||Read(action+4,actionId))));
    context.actionBusy=!actionKnown||(action&&actionId!=0);
    bool reloadAnimation=false;
    if(actionKnown&&action&&NativeReloadAction::Is(actionId)){
        bool active=false;reloadAnimation=HandsAim::ReadReloadAnimation(player,active);
    }
    const auto read=[](uintptr_t at,auto& value){return Read(at,value);};
    if(hostageArms)context.actionBusy=false;
    const bool holdingShield=hostageArms&&NativeHostageAction::HeldActor(executable,player,read);
    // The paired hold also locks the native first-person toggle. Its idle
    // paired pose leaves the free arm eligible for tracked aim and inventory.
    const bool traversal=!hostageArms&&GameplayCamera::NativeTraversalAllowed(executable,data,player,read);
    if(traversal)context.actionBusy=true;
    if(Read(player+0xB50,controller)&&controller)Read(controller+0xD0,context.cameraMode);
    HandsMath::Transform pose{}, world{};
    if (!ModelPose(skeleton, skeleton.head, pose)) return false;
    ToWorld(pose, ground, world);
    std::memcpy(context.headPosition, world.position, sizeof(context.headPosition));
    std::memcpy(context.bodyBasis, ground.basis, sizeof(context.bodyBasis));
    std::memcpy(context.bodyPosition, ground.position, sizeof(context.bodyPosition));
    // Native actor rest-space has left +X and faces -Z. Expose human
    // forward/up/right rather than the actor geometry's rest-space axes.
    for (int axis = 0; axis < 3; ++axis) {
        context.bodyBasis[axis] = -context.bodyBasis[axis];
        context.bodyBasis[6+axis] = -context.bodyBasis[6+axis];
    }
    for (int hand = 0; hand < 2; ++hand) {
        if (!HandsMath::ControllerGripAxes(hand, context.gripAxes[hand])) return false;
        float fireForward[3]{}, fireUp[3]{}, attacher[9]{}, conversion[9]{};
        uintptr_t weapon=0;
        unsigned primitiveHandId = 0;
        const bool gun=!context.actionBusy&&HandsAim::WeaponGrip(player,hand,fireForward,fireUp,&weapon,&primitiveHandId,
            context.weaponModelGrip[hand].rotation,context.weaponModelGrip[hand].position,&context.weaponVariant[hand],
            &context.weaponReach[hand],&context.weaponForegrip[hand],context.weaponTriggerGripOffset[hand],&context.weaponType[hand]);
        context.weaponModelGripValid[hand]=gun;
        if(gun){
            unsigned char reloading=0,chambering=0;
            // The supported weapon ABI exposes native animation ownership at
            // +A1/+A2. Preserve both authored arms even when the action manager
            // has not installed its linked action yet.
            const bool known=Read(weapon+0xA1,reloading)&&Read(weapon+0xA2,chambering);
            // The linked pair still needs both tracked arms through transient
            // weapon flags. Ordinary reloads retain their native ownership.
            if(!holdingShield&&(!known||reloading||chambering))context.actionBusy=true;
            if(known&&(reloading||chambering)&&actionKnown&&(!action||actionId==0))reloadAnimation=true;
        }
        if (gun&&!context.actionBusy &&
            primitiveHandId == static_cast<unsigned>(hand ? 31 : 32) &&
            RestAttacherBasis(model,skeleton,hand,attacher,context.wristAttacherOffset[hand]) &&
            AttacherConversion(player,skeleton,hand,primitiveHandId,conversion)) {
            ComposeBasis(conversion,attacher,attacher);
            float wristForward[3]{}, wristUp[3]{}, weaponGrip[9]{};
            TransformVector(fireForward,attacher,wristForward);
            TransformVector(fireUp,attacher,wristUp);
            if (HandsMath::WristAxesForMuzzle(wristForward,wristUp,weaponGrip)) {
                std::memcpy(context.gripAxes[hand],weaponGrip,sizeof(weaponGrip));
                context.weaponGrip[hand] = true;
                context.wristAttacherOffsetValid[hand]=true;
            }
        }
        if (!ModelPose(skeleton, skeleton.wrist[hand], pose)) return false;
        ToWorld(pose, ground, context.wrist[hand]);
        if (!ModelPose(skeleton, skeleton.upper[hand], pose)) return false;
        ToWorld(pose, ground, world);
        std::memcpy(context.shoulderPosition[hand], world.position, sizeof(world.position));
    }
    unsigned char forced=1,cinematic=1;
    context.reloadView=reloadAnimation&&!traversal&&context.cameraMode==2&&
        Read(player+0xFF5,forced)&&!forced&&Read(player+0x88,cinematic)&&!cinematic&&
        GameplayCamera::Allowed(executable,data,player,[](uintptr_t at,auto& value){return Read(at,value);});
    return true;
}

void CaptureNativeSupport(uintptr_t model,const Skeleton& skeleton,const PendingPose& frame,Context& context) {
    if(context.actionBusy||!context.weaponGrip[1])return;
    unsigned ref=0,boneId=0;unsigned char active=0,leftActive=0,index=0;
    uintptr_t weapon=0;unsigned char reloading=1,chambering=1;
    float forward[3]{},up[3]{},rest[9]{},offset[3]{},inverse[9]{};
    HandsMath::Transform attacher{},support{},owner{};Bone ground{};
    // Read native ownership again at the final local stage: a reload can start
    // after StateFit. Its moving magazine hand is never a holding reference.
    if(!Read(context.player+0x348+0x60,ref)||!ref||!Read(context.player+0x348+0x64,active)||active!=1||
       !Read(context.player+0x348+0x68,boneId)||boneId!=31||
       !Read(context.player+0x2C8+0x64,leftActive)||leftActive||
       !HandsAim::WeaponGrip(context.player,1,forward,up,&weapon)||!weapon||
       !Read(weapon+0xA1,reloading)||!Read(weapon+0xA2,chambering)||reloading||chambering||
       !Read(skeleton.lookup+59,index)||index<=1||index>=skeleton.count||
       !ModelPose(skeleton,index,attacher)||!ModelPose(skeleton,skeleton.wrist[0],support)||
       !RestAttacherBasis(model,skeleton,1,rest,offset))return;
    std::memcpy(ground.basis,frame.groundBasis,sizeof(ground.basis));
    std::memcpy(ground.position,frame.groundPosition,sizeof(ground.position));
    ToWorld(attacher,ground,attacher);ToWorld(support,ground,support);
    // Native long-gun IK can move/rotate its attacher independently of the
    // wrist. Express the same weapon pose using the immutable chain that VR
    // restores, otherwise the support socket inherits that animated offset.
    InverseBasis(kGlacierIdentity,rest,inverse);ComposeBasis(inverse,attacher.rotation,owner.rotation);
    float worldOffset[3]{};TransformVector(offset,owner.rotation,worldOffset);
    for(unsigned a=0;a<3;++a)owner.position[a]=attacher.position[a]-worldOffset[a];
    if(!HandsMath::Detail::ValidTransform(owner,false)||!HandsMath::Detail::ValidTransform(support,false))return;
    context.nativeSupportOwner=owner;context.nativeSupportWrist=support;context.nativeSupportRef=ref;
}

struct TraversalPose {
    std::uintptr_t player=0,model=0;
    unsigned movement=0;
    DWORD tick=0;
    float eyeOffset[3]{},facing[3]{};
};
thread_local TraversalPose traversalPose;

void CaptureTraversalPose(uintptr_t player,uintptr_t model,NativeTraversalMovement::Kind movement){
    traversalPose={};
    Skeleton rig{};
    Bone ground{};
    HandsMath::Transform head{},world{};
    float root[9]{},position[3]{};
    if(!ReadSkeleton(model,rig)||!Read(rig.bones+rig.ground*sizeof(Bone),ground)||
       !HandsMath::Detail::Orthonormal(ground.basis,false)||!ModelPose(rig,rig.head,head)||
       !ReadActorWorldRoot(player,[](auto at,auto& value){return Read(at,value);},root,position,false))return;
    ToWorld(head,ground,world);
    if(!HandsMath::Detail::Finite(world.position,3))return;
    TraversalPose sample{player,model,static_cast<unsigned>(movement),GetTickCount()};
    for(unsigned a=0;a<3;++a)sample.eyeOffset[a]=world.position[a]-position[a];
    // At an authored turn the hips can lead the geometry root. Use the
    // rest-pose forward axis to read that turn without inheriting head roll.
    std::uintptr_t bind=0;
    unsigned char hips=0;
    AngelBone rest{};
    HandsMath::Transform posed{};
    if(Read(model+4,bind)&&bind&&Read(rig.lookup,hips)&&hips==1&&Read(bind+hips*sizeof(rest),rest)&&
       QuaternionValid(rest.quaternion)&&ModelPose(rig,hips,posed)){
        constexpr float forward[]{0,0,-1};
        float restBasis[9]{},local[3]{},modelForward[3]{};
        QuaternionBasis(rest.quaternion,restBasis);
        InverseVector(forward,restBasis,local);
        TransformVector(local,posed.rotation,modelForward);
        TransformVector(modelForward,ground.basis,sample.facing);
    }
    traversalPose=sample;
}

struct RegisteredAttachment {unsigned ref,bone;float basis[9],position[3];};
static_assert(sizeof(RegisteredAttachment)==0x38,"Registered render attachment ABI");

unsigned ActiveHandAttachment(uintptr_t player,unsigned hand){
    const auto slot=player+(hand?0x348u:0x2C8u);
    struct Slot {unsigned ref;unsigned char active,padding[3];unsigned bone;};
    static_assert(sizeof(Slot)==12,"Hand model slot ABI");
    Slot item{};
    return Read(slot+0x60,item)&&item.active==1&&item.bone==(hand?31u:32u)?item.ref:0;
}

struct HandProp {unsigned ref=0;uintptr_t object=0;int type=-1;};
HandProp AttachedProp(uintptr_t player,uintptr_t model,unsigned hand){
    struct Cached {uintptr_t player=0,model=0;HandProp prop;DWORD checked=0;};
    static thread_local Cached known[2];
    const auto ref=ActiveHandAttachment(player,hand);
    auto& entry=known[hand];
    const auto now=GetTickCount();
    if(entry.player==player&&entry.model==model&&entry.prop.ref==ref&&
       (!ref||entry.prop.object||now-entry.checked<50))return entry.prop;
    entry={player,model,{ref},now};
    if(!ref)return entry.prop;
    using Resolve=uintptr_t(__cdecl*)(unsigned);
    using Type=int(__cdecl*)(void*);
    const auto resolve=GameAddress::At(executable,0xE5BE0),type=GameAddress::At(executable,0x2186E0);
    constexpr unsigned char typeCode[]{0x56,0x8b,0x74,0x24,0x08,0x85,0xf6,0x0f,0x84,0xb8,0,0,0,0x8b,0x06};
    unsigned char actual[sizeof(typeCode)]{};
    if(!resolve||!Read(type,actual)||!GameSignature::Match(0x2186E0,actual,typeCode,sizeof(actual)))return entry.prop;
    const auto readRef=reinterpret_cast<Resolve>(resolve);
    const auto object=readRef(ref);
    uintptr_t table=0,method=0;unsigned owner=0;
    const auto mineSetState=GameAddress::At(executable,0x24AAD0);
    if(Read(object,table)&&(table==GameAddress::At(executable,0x39801C)||
       (Read(table+0x2C8,method)&&method==GameAddress::At(executable,0x24B970))||
       (Read(table+0x274,method)&&method==GameAddress::At(executable,0x10F060))||
       (Read(table+0x25C,method)&&(method==GameAddress::At(executable,0x114000)||
        method==GameAddress::At(executable,0x114C70)||(mineSetState&&method==mineSetState))))&&
       Read(object+0x58,owner)&&owner&&readRef(owner)==player){
        entry.prop.object=object;
        entry.prop.type=reinterpret_cast<Type>(type)(reinterpret_cast<void*>(object));
    }
    return entry.prop;
}

bool ReadHandAttachment(uintptr_t player,unsigned hand,unsigned reference,RegisteredAttachment& output){
    uintptr_t modifier=0;
    unsigned count=0;
    if(!reference||!Read(player+0x84,modifier)||!modifier||!Read(modifier+0x14,count)||count>12)return false;
    for(unsigned i=0;i<count;++i){
        RegisteredAttachment attachment{};
        if(!Read(modifier+0x18+i*sizeof(attachment),attachment))return false;
        if(attachment.ref!=reference||attachment.bone!=(hand?31u:32u))continue;
        if(!HandsMath::Detail::Orthonormal(attachment.basis,false)||!HandsMath::Detail::Finite(attachment.position,3))return false;
        output=attachment;
        return true;
    }
    return false;
}

void ComposeAttachment(const Bone& bone,const float correction[9],const RegisteredAttachment& attachment,
                       HandsMath::Transform& item){
    float attacher[9]{};
    ComposeBasis(correction,bone.basis,attacher);
    ComposeBasis(attachment.basis,attacher,item.rotation);
    TransformVector(attachment.position,attacher,item.position);
    for(unsigned axis=0;axis<3;++axis)item.position[axis]+=bone.position[axis];
}

float Length(const float vector[3]);

void CenterPainkillers(const Skeleton& skeleton,uintptr_t player,unsigned hand,const HandProp& prop){
    uintptr_t geometry=0;
    float center[3]{},half[3]{},correction[9]{};
    unsigned char attacher=0,parent=0;
    RegisteredAttachment registered{};
    HandsMath::Transform wrist{},bone{},parentPose{},item{};
    if(!Read(prop.object+4,geometry)||!geometry||!Read(geometry+0x30,center)||!Read(geometry+0x40,half)||
       !HandsMath::Detail::Finite(center,3)||Length(center)>24.f||!HandsMath::Detail::Finite(half,3)||
       *std::min_element(half,half+3)<0||*std::max_element(half,half+3)>12.f||Length(half)<.01f||
       !ReadHandAttachment(player,hand,prop.ref,registered)||Length(registered.position)>40.f||
       !Read(skeleton.lookup+58+hand,attacher)||attacher<=1||attacher>=skeleton.count||
       !Read(skeleton.parents+attacher,parent)||parent<=1||parent>=attacher||
       !AttacherConversion(player,skeleton,hand,registered.bone,correction)||
       !ModelPose(skeleton,skeleton.wrist[hand],wrist)||!ModelPose(skeleton,attacher,bone)||!ModelPose(skeleton,parent,parentPose))return;
    Bone socket{};
    std::copy_n(bone.rotation,9,socket.basis);
    std::copy_n(bone.position,3,socket.position);
    ComposeAttachment(socket,correction,registered,item);
    float shifted[3]{},delta[3]{},offset[3]{};
    TransformVector(center,item.rotation,shifted);
    for(unsigned a=0;a<3;++a)delta[a]=wrist.position[a]+7.5f*wrist.rotation[6+a]+2.5f*wrist.rotation[a]-item.position[a]-shifted[a];
    const auto address=skeleton.bones+attacher*sizeof(Bone)+offsetof(Bone,position);
    // The native medicine socket is authored with a 28 cm item offset.
    // Compensate the full offset on the visual attacher of this exact dose.
    if(Length(delta)>48.f||!Read(address,offset)||!Writable(address,sizeof(offset)))return;
    InverseVector(delta,parentPose.rotation,shifted);
    for(unsigned a=0;a<3;++a)offset[a]+=shifted[a];
    std::memcpy(reinterpret_cast<void*>(address),offset,sizeof(offset));
}

void RaiseRightCaseGrip(const Skeleton& skeleton,uintptr_t player,const HandProp& prop){
    RegisteredAttachment registered{};
    unsigned char attacher=0,parent=0;
    HandsMath::Transform bone{},parentPose{};
    float correction[9]{};
    if(!ReadHandAttachment(player,1,prop.ref,registered)||!Read(skeleton.lookup+59,attacher)||
       attacher<=1||attacher>=skeleton.count||!Read(skeleton.parents+attacher,parent)||parent<=1||parent>=attacher||
       !AttacherConversion(player,skeleton,1,registered.bone,correction)||
       !ModelPose(skeleton,attacher,bone)||!ModelPose(skeleton,parent,parentPose))return;
    Bone socket{};
    std::copy_n(bone.rotation,9,socket.basis);
    std::copy_n(bone.position,3,socket.position);
    HandsMath::Transform item{};
    ComposeAttachment(socket,correction,registered,item);
    // Bring the handle down around the palm along the case's own up axis.
    // Applying this to the resting chain keeps it stable when the wrist rolls.
    float shift[3]{},local[3]{},position[3]{};
    for(unsigned a=0;a<3;++a)shift[a]=-3.5f*item.rotation[3+a];
    const auto address=skeleton.bones+attacher*sizeof(Bone)+offsetof(Bone,position);
    if(!Read(address,position)||!Writable(address,sizeof(position)))return;
    InverseVector(shift,parentPose.rotation,local);
    for(unsigned a=0;a<3;++a)position[a]+=local[a];
    std::memcpy(reinterpret_cast<void*>(address),position,sizeof(position));
}

bool ClimbingMovement(NativeTraversalMovement::Kind movement){
    return movement==NativeTraversalMovement::Kind::Ladder||movement==NativeTraversalMovement::Kind::Pipe||
        movement==NativeTraversalMovement::Kind::Fence;
}

#ifdef HANDS_GAME_TEST
thread_local StereoPose::Frame testStereo;
#endif

void RunPlayer(void* modelPointer, const AngelBone* angelPointer, uintptr_t player, uintptr_t data) {
    const uintptr_t model = reinterpret_cast<uintptr_t>(modelPointer);
    Context context{};
    HandsMath::Transform targets[2]{};
    bool active[2]{};
    pending = {};
    climbingGrip={};
    bool hostageArms=false;
    const bool gameplay=Gameplay(data,player,false,&hostageArms);
    // Keep the original animation pass intact. Native arm targets are blended
    // again later and can pin an unarmed left arm; solve both complete arms at
    // the final local quaternion stage instead of repeating StateFit.
    original(modelPointer, angelPointer);
    const auto read=[](auto at,auto& value){return Read(at,value);};
    if(ScriptedCamera::RifleCase(player,read)){
        CaptureTraversalPose(player,model,NativeTraversalMovement::Kind::RifleCase);
        ++skipped;
        return;
    }
    const auto personal=NativeTraversalMovement::PersonalPose(GameplayCamera::Personal(executable,player,read));
    if(personal!=NativeTraversalMovement::Kind::None){
        CaptureTraversalPose(player,model,personal);
        ++skipped;
        return;
    }
    const auto actionPose=NativeTraversalMovement::ActionPose(NativeTraversalMovement::ReadCameraAction(executable,player,read));
    const auto movement=actionPose!=NativeTraversalMovement::Kind::None?actionPose:NativeTraversalMovement::Read(executable,player,read);
    if(movement!=NativeTraversalMovement::Kind::None){
        if(ClimbingMovement(movement)){
            trackedRenderPose={};
            if(const unsigned ref=ActiveHandAttachment(player,0);ref&&(gameplay||Gameplay(data,player,true)))
                climbingGrip={player,model,ref,GetTickCount64()};
        }
        if(!climbingGrip.reference){
            const auto& saved=carriedWrist.item;
            const bool changingHands=ClimbingMovement(movement)&&saved.reference&&saved.player==player&&saved.model==model&&
                GetTickCount64()-saved.capturedAt<=500&&ActiveHandAttachment(player,1)==saved.reference;
            if(!changingHands)carriedWrist={};
        }
        if(NativeTraversalMovement::AnimatedCameraSample(movement,NativeTraversalMovement::AnimationPhase(player,movement,read)))
            CaptureTraversalPose(player,model,movement);
        else traversalPose={};
        ++skipped;
        return;
    }
    if(!gameplay){++skipped;return;}
    if (!BuildContext(model, player, data, hostageArms, context)) {
        ++contextRejected;
        ++skipped;
        return;
    }
#ifdef HANDS_GAME_TEST
    context.stereo=testStereo;
#else
    context.stereo=StereoPoseBridge::Current(GetTickCount());
#endif
    // Keep the final native-pose callback alive when tracking is unavailable:
    // it pauses grip state and releases native firearm bursts on this thread.
    shoulderPlayer=0;coupledGripPlayer=0;trackingViewPlayer=0;
    if (context.actionBusy||!produceTarget(context, targets, active, producerUser)) {
        ++skipped;active[0]=active[1]=false;
    }

    Skeleton skeleton{};
    Bone ground{};
    if (!ReadSkeleton(model, skeleton) ||
        !Read(skeleton.bones+skeleton.ground*sizeof(Bone), ground)) return;
    pending.model = model;
    pending.context=context;
    if(trackingViewPlayer==player&&(active[0]||active[1])){
        pending.context.trackedView=trackingView;
        pending.context.buttonCrouchScale=trackingButtonCrouchScale;
        pending.context.torsoSight=trackingTorsoSight;
    }
    pending.player = player;
    pending.capturedAt = GetTickCount64();
    pending.visualShoulders=shoulderPlayer==player;
    pending.coupledGrip=coupledGripPlayer==player;
    if(pending.visualShoulders){
        pending.contactHand=shoulderContact;
        std::memcpy(pending.shoulder,visualShoulder,sizeof(pending.shoulder));
    }
    shoulderPlayer=0;
    std::memcpy(pending.groundBasis, ground.basis, sizeof(pending.groundBasis));
    std::memcpy(pending.groundPosition, ground.position, sizeof(pending.groundPosition));

    for (int hand = 0; hand < 2; ++hand) {
        if (!active[hand]) continue;
        if (!HandsMath::Detail::ValidTransform(targets[hand], false) ||
            std::fabs(HandsMath::Detail::Determinant(targets[hand].rotation)+1) > 0.002f) continue;
        bool withinBounds = true;
        for (int axis = 0; axis < 3; ++axis)
        {
            if (std::fabs(targets[hand].position[axis]) > 1000000) withinBounds = false;
        }
        if (!withinBounds) continue;
        pending.active[hand] = true;
        pending.weaponGrip[hand] = context.weaponGrip[hand];
        std::memcpy(pending.worldBasis[hand], targets[hand].rotation, sizeof(pending.worldBasis[hand]));
        std::memcpy(pending.worldPosition[hand], targets[hand].position, sizeof(pending.worldPosition[hand]));
    }
    if (!pending.active[0] && !pending.active[1]) ++skipped;
}

void MultiplyQuaternion(const float left[4], const float right[4], float result[4]) {
    const float product[4] = {
        left[3]*right[0]+left[0]*right[3]+left[1]*right[2]-left[2]*right[1],
        left[3]*right[1]-left[0]*right[2]+left[1]*right[3]+left[2]*right[0],
        left[3]*right[2]+left[0]*right[1]-left[1]*right[0]+left[2]*right[3],
        left[3]*right[3]-left[0]*right[0]-left[1]*right[1]-left[2]*right[2]
    };
    std::memcpy(result, product, sizeof(product));
}

bool Normalize(float vector[3]);

using FingerQuaternions = std::array<std::array<float,4>,256>;

const FingerQuaternions* SilverballerFingers(std::uintptr_t player,std::uintptr_t model,const Skeleton& skeleton) {
    // ZHitman3::GetAimAnim returns player+F0C for the native dual Silverballer
    // hold. Sample the loaded clip into private buffers with the native IK
    // decoder. Use the finger rotations only, at the current weapon's wrist.
    std::uintptr_t table=0,clip=0,bind=0,state=0;
    if(!Read(player,table)||table!=GameAddress::At(executable,0x390E8C)||
       !Read(player+0xF0C,clip)||!clip||!Read(model+4,bind)||!bind||!Read(model+0x298,state)||!state)return nullptr;
    struct Sample {
        std::uintptr_t model=0,bind=0,clip=0;
        int count=0;
        std::uint32_t attempted=0;
        bool valid=false;
        FingerQuaternions fingers{};
    };
    static thread_local Sample cached;
    const auto now=GetTickCount();
    if(cached.model==model&&cached.bind==bind&&cached.clip==clip&&cached.count==skeleton.count){
        if(cached.valid)return &cached.fingers;
        if(now-cached.attempted<1000)return nullptr;
    }
    cached={};cached.model=model;cached.bind=bind;cached.clip=clip;
    cached.count=skeleton.count;cached.attempted=now;
    constexpr std::uintptr_t initRva=0x189C60,decodeRva=0x18CB30;
    const auto initAt=GameAddress::At(executable,initRva),decodeAt=GameAddress::At(executable,decodeRva);
    constexpr unsigned char initCode[]{0xDD,0x05,0x88,0xE3,0x75,0x00,0x8B,0xD1,0xD9,0xFA,0x33,0xC0};
    constexpr unsigned char decodeCode[]{0x51,0x56,0x8B,0xF1,0x8B,0x46,0x08,0xA8,0x04,0x0F,0x84};
    unsigned char initBytes[sizeof(initCode)]{},decodeBytes[sizeof(decodeCode)]{};
    if(!original||!Read(initAt,initBytes)||!GameSignature::Match(initRva,initBytes,initCode,sizeof(initCode))||
       !Read(decodeAt,decodeBytes)||!GameSignature::Match(decodeRva,decodeBytes,decodeCode,sizeof(decodeCode)))return nullptr;
    std::uintptr_t pool=0,first=0,system=0,engine=0,resource=0,raw=0;
    unsigned entries=0,flags=0;short frames=0;
    if(!Read(GameAddress::At(executable,0x5AC998),pool)||!Read(pool,first)||!first||
       !Read(pool+4,entries)||entries>65536||clip<first||(clip-first)%64||(clip-first)/64>=entries||
       !Read(clip+4,frames)||frames<=1||frames>10000||!Read(clip+8,flags)||!(flags&4)||
       !Read(GameAddress::At(executable,kSysInterfaceRva),system)||!system||
       !Read(system+GameLayout::SystemEngineOffset(),engine)||!engine||!Read(engine+0x18,resource)||!resource||
       !Read(resource+0x10,raw)||!raw)return nullptr;
    alignas(16) unsigned char copy[0x2A4]{},channels[0x1A0]{};
    alignas(16) Bone bones[256]{};
    AngelBone rest[256]{};
    if(!Read(model,copy)||!Read(skeleton.bones,bones,skeleton.count*sizeof(Bone))||
       !Read(bind,rest,skeleton.count*sizeof(AngelBone)))return nullptr;
    for(int bone=1;bone<skeleton.count;++bone){
        std::memcpy(bones[bone].basis,rest[bone].quaternion,16);
        std::memcpy(bones[bone].position,rest[bone].position,12);
    }
    const auto privateBones=reinterpret_cast<std::uintptr_t>(bones),privateState=reinterpret_cast<std::uintptr_t>(channels);
    std::memcpy(copy+0x294,&privateBones,4);std::memcpy(copy+0x298,&privateState,4);
    constexpr unsigned disabled=0xC0000000u;
    std::memcpy(copy+0x260,&disabled,4);std::memcpy(copy+0x270,&disabled,4);
    using Init=void(__thiscall*)(void*);
    using Decode=void(__thiscall*)(void*,void*,float,void*,unsigned);
    reinterpret_cast<Init>(initAt)(channels);
    if(!Read(state,channels))return nullptr;
    reinterpret_cast<Decode>(decodeAt)(reinterpret_cast<void*>(clip),channels,float(frames-1)-.001f,
        reinterpret_cast<void*>(resource),skeleton.count>=50?0x4Au:0x22u);
    const AngelBone root{{0,0,0,1},{}};
    original(copy,&root);
    for(int bone=1;bone<skeleton.count;++bone){
        const float* q=bones[bone].basis;
        const float norm=q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3];
        if(!std::isfinite(norm)||norm<.5f||norm>1.5f)continue;
        const float inverse=1/std::sqrt(norm);
        for(unsigned i=0;i<4;++i)cached.fingers[bone][i]=q[i]*inverse;
    }
    cached.valid=true;
    return &cached.fingers;
}

bool FingerKnuckle(const float point[3],float length) {
    return std::isfinite(length)&&length>=.05f&&length<=15.f&&point[0]>.85f*length;
}

// Both hands read the same bind data in one local animation pass. Keep a
// pass-local snapshot so scene changes and costume swaps always get fresh data.
struct FingerBind {
    static constexpr unsigned firstId=26, count=30;
    const std::uintptr_t model;
    const Skeleton& skeleton;
    std::uintptr_t rest=0;
    bool attempted=false, snapshot=false, writable=false;
    unsigned char ids[count], parents[256];
    AngelBone pose[256];

    FingerBind(std::uintptr_t model,const Skeleton& skeleton):model(model),skeleton(skeleton){}

    bool Load() {
        if(attempted)return rest!=0;
        attempted=true;
        if(!Read(model+4,rest)||!rest){rest=0;return false;}
        snapshot=Read(skeleton.lookup+firstId,ids)&&Read(skeleton.parents,parents,skeleton.count)&&
            Read(rest,pose,skeleton.count*sizeof(AngelBone));
        writable=Writable(skeleton.bones,skeleton.count*sizeof(Bone));
        return true;
    }
    bool BoneId(unsigned id,unsigned char& bone)const {
        if(!snapshot)return Read(skeleton.lookup+firstId+id,bone);
        bone=ids[id];return true;
    }
    bool Parent(unsigned bone,unsigned char& parent)const {
        if(!snapshot)return Read(skeleton.parents+bone,parent);
        parent=parents[bone];return true;
    }
    bool Local(unsigned bone,AngelBone& local)const {
        if(!snapshot)return Read(rest+bone*sizeof(AngelBone),local);
        local=pose[bone];return true;
    }
};

bool HeldBlade(uintptr_t player,unsigned reference){
    // Use the exact registered native item. Its authored attachment already
    // places the handle, so mesh bounds are irrelevant to this check.
    const auto resolve=GameAddress::At(executable,0xE5BE0);
    const auto typeAt=GameAddress::At(executable,0x24D190);
    constexpr unsigned char typeCode[]{0x56,0x8B,0x74,0x24,0x08,0x56,0xE8,0xD5,0xE2,0xFF,0xFF,0x83,0xC4,0x04,0x85,0xC0};
    unsigned char actual[sizeof(typeCode)]{};
    uintptr_t table=0,method=0;
    unsigned owner=0;
    using ResolveFn=void*(__cdecl*)(unsigned);
    using TypeFn=int(__cdecl*)(void*);
    if(!resolve||!Read(typeAt,actual)||!GameSignature::Match(0x24D190,actual,typeCode,sizeof(actual)))return false;
    const auto find=reinterpret_cast<ResolveFn>(resolve);
    const auto object=reinterpret_cast<uintptr_t>(find(reference));
    return Read(object,table)&&Read(table+0x274,method)&&method==GameAddress::At(executable,0x10F060)&&
        Read(object+0x58,owner)&&owner&&reinterpret_cast<uintptr_t>(find(owner))==player&&
        ItemPolicy::Piercing(reinterpret_cast<TypeFn>(typeAt)(reinterpret_cast<void*>(object)));
}

void IdentifyCarriedWrist(CarriedWrist& carry,uintptr_t player,uintptr_t model,unsigned reference,uintptr_t rest,ULONGLONG now){
    const auto& item=carry.item;
    if(item.reference==reference&&item.player==player&&item.model==model&&carry.rest==rest)return;
    carry={};
    carry.item={player,model,reference,now};
    carry.rest=rest;
    carry.piercing=ItemPolicy::BladeGrip(AttachedProp(player,model,0).type)||HeldBlade(player,reference);
}

bool CaptureAuthoredBlade(const Skeleton& skeleton,CarriedWrist& carry,bool bindPose){
    unsigned char attacher=0;
    if(!Read(skeleton.lookup+58,attacher)||attacher<=1||attacher>=skeleton.count)return false;
    const auto wristId=skeleton.wrist[0];
    unsigned char chain[256]{};
    unsigned count=0;
    auto ancestor=attacher;
    while(ancestor>wristId){
        chain[count++]=ancestor;
        unsigned char parent=0;
        if(!Read(skeleton.parents+ancestor,parent)||parent>=ancestor)return false;
        ancestor=parent;
    }
    if(ancestor!=wristId||attacher==wristId)return false;
    HandsMath::Transform relative{};
    if(bindPose){
        std::copy_n(kGlacierIdentity,9,relative.rotation);
        while(count){
            AngelBone local{};
            if(!Read(carry.rest+chain[--count]*sizeof(AngelBone),local)||!QuaternionValid(local.quaternion)||
               !HandsMath::Detail::Finite(local.position,3))return false;
            float basis[9]{},offset[3]{};
            QuaternionBasis(local.quaternion,basis);
            TransformVector(local.position,relative.rotation,offset);
            for(unsigned a=0;a<3;++a)relative.position[a]+=offset[a];
            ComposeBasis(basis,relative.rotation,relative.rotation);
        }
    }else{
        HandsMath::Transform wrist{},item{};
        if(!ModelPose(skeleton,wristId,wrist)||!ModelPose(skeleton,attacher,item))return false;
        const float delta[]{item.position[0]-wrist.position[0],item.position[1]-wrist.position[1],item.position[2]-wrist.position[2]};
        InverseVector(delta,wrist.rotation,relative.position);
        InverseBasis(item.rotation,wrist.rotation,relative.rotation);
    }
    if(Length(relative.position)>30.f)return false;
    if(!HandsMath::Detail::ValidTransform(relative,false))return false;
    carry.attachment=relative;
    return true;
}

bool RestoreAuthoredBlade(const Skeleton& skeleton,const CarriedWrist& carry){
    unsigned char attacher=0,parent=0;
    HandsMath::Transform wrist{},parentPose{};
    if(!carry.attachmentValid||!Read(skeleton.lookup+58,attacher)||attacher<=1||attacher>=skeleton.count||
       !Read(skeleton.parents+attacher,parent)||parent<=1||parent>=attacher||
       !ModelPose(skeleton,skeleton.wrist[0],wrist)||!ModelPose(skeleton,parent,parentPose))return false;
    const auto destination=skeleton.bones+attacher*sizeof(Bone);
    float modelBasis[9]{},localBasis[9]{},quaternion[4]{},delta[3]{},position[3]{};
    ComposeBasis(carry.attachment.rotation,wrist.rotation,modelBasis);
    InverseBasis(modelBasis,parentPose.rotation,localBasis);
    if(!BasisQuaternion(localBasis,quaternion)||!Writable(destination,sizeof(Bone)))return false;
    TransformVector(carry.attachment.position,wrist.rotation,delta);
    for(unsigned a=0;a<3;++a)delta[a]+=wrist.position[a]-parentPose.position[a];
    InverseVector(delta,parentPose.rotation,position);
    std::memcpy(reinterpret_cast<void*>(destination),quaternion,sizeof(quaternion));
    std::memcpy(reinterpret_cast<void*>(destination+offsetof(Bone,position)),position,sizeof(position));
    return true;
}

bool ObserveBladeLocomotion(const Skeleton& skeleton,const PendingPose& frame,CarriedWrist& carry){
    const auto ref=ActiveHandAttachment(frame.player,0);
    uintptr_t rest=0;
    if(!ref||!Read(frame.model+4,rest)||!rest){carry={};return false;}
    const auto now=GetTickCount64();
    IdentifyCarriedWrist(carry,frame.player,frame.model,ref,rest,now);
    if(!carry.piercing)carry.piercing=ItemPolicy::BladeGrip(AttachedProp(frame.player,frame.model,0).type);
    if(!carry.piercing)return false;
    // Any right-hand item can choose a different shared animation and move
    // the left socket. Retain the knife's original wrist-local attachment.
    if(frame.context.weaponModelGripValid[1]||ActiveHandAttachment(frame.player,1))carry.armedUntil=now+300;
    bool stationary=false;
    const auto elapsed=now-carry.groundTick;
    if(!carry.groundTick||elapsed>400){
        carry.groundTick=now;
        carry.stairsUntil=0;
        std::memcpy(carry.groundSample,frame.groundPosition,sizeof(carry.groundSample));
    }else if(elapsed>=80){
        const float horizontal=std::hypot(frame.groundPosition[0]-carry.groundSample[0],frame.groundPosition[2]-carry.groundSample[2]);
        const float height=std::fabs(frame.groundPosition[1]-carry.groundSample[1]);
        // Ordinary stairs use the normal walking state. Use player motion
        // rather than headset elevation or the separate ladder action.
        if(horizontal>=3.f&&horizontal<60.f&&height>=std::max(1.8f,.22f*horizontal))
            carry.stairsUntil=now+220;
        stationary=horizontal<1.5f&&height<1.f;
        carry.groundTick=now;
        std::memcpy(carry.groundSample,frame.groundPosition,sizeof(carry.groundSample));
    }
    const bool preserve=now<carry.stairsUntil||now<carry.armedUntil;
    if(!carry.attachmentValid||(!preserve&&stationary)){
        RegisteredAttachment registered{};
        if(ReadHandAttachment(frame.player,0,ref,registered)&&CaptureAuthoredBlade(skeleton,carry,preserve))carry.attachmentValid=true;
    }
    return preserve&&carry.attachmentValid;
}

void CurlFingers(FingerBind& bind,int hand,float amount,bool weapon=false,float trigger=0,
                 bool magazine=false,bool cartridge=false,const FingerQuaternions* authored=nullptr,bool heldBlade=false) {
    if(!std::isfinite(amount)||!bind.Load())return;
    const auto& skeleton=bind.skeleton;
    const unsigned wrist=skeleton.wrist[hand];
    // Model finger IDs are in 26..55, separate from primitive aliases 31/32
    // and weapon attachers 58/59. Validate ancestry and small phalanx lengths
    // before writing; unusual/disguise rigs retain their native animation.
    unsigned char written[256]{};
    const float side=hand?1.f:-1.f;
    unsigned indexRoot=0xFF;
    float indexSide=-10000;
    if(weapon)for(unsigned id=0;id<FingerBind::count;++id){
        unsigned char bone=0xFF,parent=0xFF;AngelBone candidate{};
        if(!bind.BoneId(id,bone)||bone<=1||bone>=skeleton.count||
           !bind.Parent(bone,parent)||parent!=wrist||!bind.Local(bone,candidate))continue;
        const float length=Length(candidate.position),lateral=side*candidate.position[1];
        if(!FingerKnuckle(candidate.position,length))continue;
        if(lateral>indexSide){indexSide=lateral;indexRoot=bone;}
    }
    for(unsigned id=0;id<FingerBind::count;++id) {
        unsigned char bone=0xFF;if(!bind.BoneId(id,bone)||bone<=1||bone>=skeleton.count||written[bone])continue;
        unsigned char chain[4]{};unsigned depth=0,index=bone;
        while(index!=wrist&&depth<4) {
            chain[depth++]=static_cast<unsigned char>(index);unsigned char parent=0xFF;
            if(!bind.Parent(index,parent)||parent>=index){index=0;break;}index=parent;
        }
        if(index!=wrist||!depth||depth>3)continue;
        AngelBone local{};if(!bind.Local(bone,local)||!QuaternionValid(local.quaternion))continue;
        const float length=Length(local.position);
        const bool knuckle=(weapon||magazine||cartridge||heldBlade)&&depth==1&&FingerKnuckle(local.position,length);
        if(!std::isfinite(length)||length<.05f||length>(knuckle?15.f:8.f))continue;
        float basis[9];std::memcpy(basis,kGlacierIdentity,sizeof(basis));bool valid=true;
        for(int link=static_cast<int>(depth)-1;link>=0;--link) {
            AngelBone pose{};float next[9]{};
            if(!bind.Local(chain[link],pose)||!QuaternionValid(pose.quaternion)){valid=false;break;}
            QuaternionBasis(pose.quaternion,next);ComposeBasis(next,basis,basis);
        }
        if(!valid)continue;
        // Classify the root from its rest position in the wrist frame rather
        // than assuming that a disguise uses a particular thumb bone ID.
        // Fingers extend along +X; the thumb base lies along mirrored +/-Y.
        AngelBone root{};
        if(!bind.Local(chain[depth-1],root))continue;
        const bool thumb=side*root.position[1]>.3f*Length(root.position)&&
            std::fabs(root.position[0])<.85f*Length(root.position);
        // Oppose the thumb toward the palm (+Z), with an axis perpendicular
        // to its lateral direction. Applying the fingers' -Y axis twists it.
        const float palmAxis[3]={thumb?side:0,thumb?0.f:-1.f,0};
        const bool indexFinger=weapon&&chain[depth-1]==indexRoot;
        const float* ready=local.quaternion;
        float aligned[4]{};
        float angle=(knuckle?.58f:.95f)*(cartridge?(thumb?.78f:.61f):amount);
        if(weapon){
            constexpr float closing[]{.82f,1.16f,.88f};
            constexpr float indexReady[]{.11f,.39f,.31f},indexPress[]{.41f,.34f,.21f};
            const unsigned joint=depth-1;
            if(indexFinger)angle=indexReady[joint]+indexPress[joint]*trigger;
            else if(!thumb)angle=closing[joint]*amount;
            if(authored&&QuaternionValid((*authored)[bone].data())){
                constexpr float authoredPress[]{.40f,.20f,.10f};
                ready=(*authored)[bone].data();
                angle=indexFinger?authoredPress[joint]*trigger:0.f;
            }else if(hand==0&&!indexFinger){
                if(!thumb){
                    // The native left-hand pistol grip bends its middle and
                    // distal joints more than the ordinary open-hand curl.
                    constexpr float wrap[]{1.10f,1.90f,1.75f};
                    angle=wrap[joint]*amount;
                    if(knuckle){
                        // Center the splayed bind knuckles around the grip.
                        // This rotates the finger, keeping its root position.
                        const float halfSplay=-.5f*std::clamp(std::atan2(basis[7],basis[6]),-.28f,.28f)*amount;
                        const float center[4]{0,0,std::sin(halfSplay),std::cos(halfSplay)};
                        MultiplyQuaternion(center,ready,aligned);
                        ready=aligned;
                        QuaternionBasis(aligned,basis);
                    }
                }else if(joint>0)angle=1.22f*amount;
            }
        }
        float axis[3]{};
        InverseVector(palmAxis,basis,axis);if(!Normalize(axis))continue;
        const float half=angle*.5f;
        const float bend[4]={axis[0]*std::sin(half),axis[1]*std::sin(half),axis[2]*std::sin(half),std::cos(half)};
        float quaternion[4]{};MultiplyQuaternion(ready,bend,quaternion);
        const uintptr_t address=skeleton.bones+bone*sizeof(Bone);
        if(QuaternionValid(quaternion)&&(bind.writable||Writable(address,sizeof(quaternion)))) {
            std::memcpy(reinterpret_cast<void*>(address),quaternion,sizeof(quaternion));written[bone]=1;
        }
    }
}

unsigned MagazineHands(std::uintptr_t player){
    using Read=unsigned(__cdecl*)(std::uintptr_t);
    static Read read=nullptr;
    if(!read)if(const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll"))
        read=reinterpret_cast<Read>(GetProcAddress(reload,"BloodMoneyReload_MagazineHands"));
    return read?read(player):0;
}

unsigned CartridgeHands(std::uintptr_t player){
    using Read=unsigned(__cdecl*)(std::uintptr_t);
    static Read read=nullptr;
    if(!read)if(const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll"))
        read=reinterpret_cast<Read>(GetProcAddress(reload,"BloodMoneyReload_CartridgeHands"));
    return read?read(player):0;
}

void UpdateForearmTwists(uintptr_t model, const Skeleton& skeleton, int hand, const float wrist[4]) {
    unsigned char lower = 0xFF, twist[2] = {0xFF, 0xFF};
    const int firstId = hand ? 24 : 18;
    if (!Read(skeleton.lookup+(hand ? 22 : 16), lower) || lower >= skeleton.count ||
        !Read(skeleton.lookup+firstId, twist[0]) || twist[0] >= skeleton.count ||
        !Read(skeleton.lookup+firstId+1, twist[1])) return;
    unsigned char firstParent=0xFF,secondParent=0xFF;
    if(twist[0]<=1||twist[0]==lower||twist[0]==skeleton.wrist[hand]||
       !Read(skeleton.parents+twist[0],firstParent)||firstParent!=skeleton.upper[hand])return;
    const bool secondValid=twist[1]>1&&twist[1]<skeleton.count&&twist[1]!=lower&&
        twist[1]!=skeleton.wrist[hand]&&twist[1]!=twist[0]&&
        Read(skeleton.parents+twist[1],secondParent)&&secondParent==twist[0];
    float lowerQuat[4]{};
    if (!Read(skeleton.bones+lower*sizeof(Bone), lowerQuat, sizeof(lowerQuat)) ||
        !QuaternionValid(lowerQuat)) return;
    // Same wrist swing/twist split as native StateFit 0x58F009..0x58F23B.
    const float right[3] = {1,0,0}, up[3] = {0,1,0};
    float forward[3]{}, align[4] = {0,0,0,1}, twistQuat[4]{}, twistUp[3]{};
    RotateQuaternion(wrist, right, forward);
    if (forward[0] > -0.999999f) {
        const float s = std::sqrt(forward[0]+1);
        align[1] = forward[2]*(0.70710677f/s);
        align[2] = -forward[1]*(0.70710677f/s);
        align[3] = s*0.70710677f;
    }
    MultiplyQuaternion(align, wrist, twistQuat);
    const float inverseSide[4] = {hand ? 0.70710677f : -0.70710677f,0,0,0.70710677f};
    MultiplyQuaternion(twistQuat, inverseSide, twistQuat);
    RotateQuaternion(twistQuat, up, twistUp);
    const float angle = std::atan2(twistUp[2],std::max(.35f,twistUp[1]))*-.16f;
    const float fore[4] = {-std::sin(angle),0,0,std::cos(angle)};
    float fore0[4]{};
    MultiplyQuaternion(lowerQuat, fore, fore0);
    const uintptr_t first = skeleton.bones+twist[0]*sizeof(Bone);
    if (QuaternionValid(fore0) && Writable(first, sizeof(fore0)))
        std::memcpy(reinterpret_cast<void*>(first), fore0, sizeof(fore0));
    const uintptr_t second = skeleton.bones+twist[1]*sizeof(Bone);
    if (secondValid && Writable(second, sizeof(fore)))
        std::memcpy(reinterpret_cast<void*>(second), fore, sizeof(fore));
    // These are skinning bones, not unrelated decorations. Their first root
    // coincides with the solved elbow, and the next lies halfway down the
    // forearm. Leaving their animated translations at native length while
    // extending the actual arm pulls the same sleeve in two directions.
    // Rebuild from the immutable rig on every solve, including return from
    // a long reach, instead of scaling last frame's already scaled offsets.
    uintptr_t rest=0;AngelBone restWrist{},restTwist[2]{};Bone solvedWrist{},solvedLower{};
    if(Read(model+4,rest)&&rest&&Read(rest+skeleton.wrist[hand]*sizeof(AngelBone),restWrist)&&
       Read(skeleton.bones+skeleton.wrist[hand]*sizeof(Bone),solvedWrist)&&
       Read(skeleton.bones+lower*sizeof(Bone),solvedLower)&&
       Read(rest+twist[0]*sizeof(AngelBone),restTwist[0])&&
       HandsMath::Detail::Finite(restWrist.position,3)&&HandsMath::Detail::Finite(solvedWrist.position,3)){
        float nativeLength=0,solvedLength=0;
        for(unsigned a=0;a<3;++a){nativeLength+=restWrist.position[a]*restWrist.position[a];
            solvedLength+=solvedWrist.position[a]*solvedWrist.position[a];}
        const float scale=nativeLength>1e-6f?std::sqrt(solvedLength/nativeLength):0;
        if(std::isfinite(scale)&&scale>=.5f&&scale<=3.f&&Writable(first+offsetof(Bone,position),12)){
            std::memcpy(reinterpret_cast<void*>(first+offsetof(Bone,position)),solvedLower.position,12);
            if(secondValid&&
               Read(rest+twist[1]*sizeof(AngelBone),restTwist[1])&&HandsMath::Detail::Finite(restTwist[1].position,3)&&
               Writable(second+offsetof(Bone,position),12)){
                float offset[3];for(unsigned a=0;a<3;++a)offset[a]=restTwist[1].position[a]*scale;
                std::memcpy(reinterpret_cast<void*>(second+offsetof(Bone,position)),offset,12);
            }
        }
    }
}

float Dot(const float a[3], const float b[3]) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}

float Length(const float vector[3]) { return std::sqrt(Dot(vector, vector)); }

const unsigned char* SleeveHelpers(uintptr_t player,const Skeleton& skeleton,uintptr_t rest,int hand){
    struct Cache {
        uintptr_t definitions=0,rest=0,parents=0,lookup=0;
        int count=0;
        unsigned char bones[2][2]{{255,255},{255,255}};
    };
    static thread_local Cache cached;
    uintptr_t primitive=0;
    if(!ActorPrimitive(player,primitive))return nullptr;

    // ZLNKOBJ::GetBoneDefinitions / GetBoneName (517D10 / 515E40).
    // The auxiliary sleeve joints have names but no standard model aliases.
    // Disguises can reorder them even when they share the same bone count.
    uintptr_t definitions=0;unsigned handle=0;unsigned short type=0;
    if(!Read(primitive+2,type))return nullptr;
    if(type==7){
        uintptr_t bones=0;if(!PrimitiveBoneData(primitive,bones)||!Read(bones+4,handle))return nullptr;
    }else if(type!=1||!Read(primitive+0x90,handle))return nullptr;
    if(!PrimitiveData(handle,definitions))return nullptr;
    if(cached.definitions==definitions&&cached.rest==rest&&cached.parents==skeleton.parents&&
       cached.lookup==skeleton.lookup&&cached.count==skeleton.count)return cached.bones[hand];
    struct Definition {char fields[0x1C],name[0x24];};
    static_assert(sizeof(Definition)==0x40);
    Definition data[256]{};
    if(!Read(definitions,data,sizeof(Definition)*skeleton.count))return nullptr;
    Cache next{definitions,rest,skeleton.parents,skeleton.lookup,skeleton.count};
    const char* names[2][2]{{"xtra_lmus_shoulder","xtra_lmus_bicep1"},{"xtra_rmus_shoulder","xtra_rmus_bicep1"}};
    for(int i=1;i<skeleton.count&&i<255;++i){
        for(int side=0;side<2;++side)for(int part=0;part<2;++part){
            const auto name=names[side][part];
            if(std::memcmp(data[i].name,name,std::strlen(name)+1)==0)next.bones[side][part]=static_cast<unsigned char>(i);
        }
    }
    cached=next;return cached.bones[hand];
}

void UpdateSleeveHelpers(uintptr_t player,uintptr_t model,const Skeleton& skeleton,int hand){
    // Native aim animates these sleeve skinning joints alongside its own
    // elbows. Rebuild their local bind offsets beside the tracked segments.
    const unsigned joints[2]{skeleton.upper[hand],skeleton.lower[hand]};
    const unsigned endpoints[2]{skeleton.lower[hand],skeleton.wrist[hand]};
    uintptr_t rest=0;
    if(!Read(model+4,rest)||!rest)return;
    const auto helpers=SleeveHelpers(player,skeleton,rest,hand);
    if(!helpers)return;
    for(unsigned i=0;i<2;++i){
        if(helpers[i]==255)continue;
        unsigned char parent=0;
        AngelBone helper{},segment{};
        Bone solved{};
        const auto address=skeleton.bones+helpers[i]*sizeof(Bone);
        if(!Read(skeleton.parents+helpers[i],parent)||parent!=joints[i]||
           !Read(rest+helpers[i]*sizeof(AngelBone),helper)||!QuaternionValid(helper.quaternion)||
           !HandsMath::Detail::Finite(helper.position,3)||Length(helper.position)>(i?10.f:1.f)||
           !Read(rest+endpoints[i]*sizeof(AngelBone),segment)||!Read(skeleton.bones+endpoints[i]*sizeof(Bone),solved))continue;
        const float nativeLength=Length(segment.position);
        const float stretch=nativeLength>1?Length(solved.position)/nativeLength:0;
        if(!(stretch>=.8f&&stretch<=1.26f)||!Writable(address,sizeof(Bone)))continue;
        auto* bone=reinterpret_cast<Bone*>(address);
        std::memcpy(bone->basis,helper.quaternion,sizeof(helper.quaternion));
        for(unsigned axis=0;axis<3;++axis)bone->position[axis]=helper.position[axis]*stretch;
    }
}

bool Normalize(float vector[3]) {
    const float length = Length(vector);
    if (!std::isfinite(length) || length < 1e-6f) return false;
    for (int axis = 0; axis < 3; ++axis) vector[axis] /= length;
    return true;
}

void Cross(const float a[3], const float b[3], float output[3]) {
    const float result[3] = {a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0]};
    std::memcpy(output, result, sizeof(result));
}

// Build the complete segment frame from the actual offset and solved elbow
// hinge. Retaining animated axial twist makes the same controller pose turn
// differently when the mouse changes the native weapon animation.
bool SegmentBasis(const float localOffset[3], const float localHinge[3], const float desiredDirection[3],
                  const float hingeNormal[3], float output[9]) {
    float localX[3]{}, localY[3]{}, localZ[3]{};
    float worldX[3]{}, worldY[3]{}, worldZ[3]{};
    std::memcpy(localX, localOffset, sizeof(localX));
    std::memcpy(localY, localHinge, sizeof(localY));
    std::memcpy(worldX, desiredDirection, sizeof(worldX));
    std::memcpy(worldY, hingeNormal, sizeof(worldY));
    if (!Normalize(localX) || !Normalize(worldX) || !Normalize(worldY)) return false;
    float projection = Dot(localX, localY);
    for (int axis = 0; axis < 3; ++axis) localY[axis] -= localX[axis]*projection;
    if (!Normalize(localY)) return false;
    Cross(localX, localY, localZ);
    Cross(worldX, worldY, worldZ);
    if (!Normalize(localZ) || !Normalize(worldZ)) return false;
    // Conventional rotation D = worldXYZ * localXYZ^T, exposed in Glacier
    // forward/up/right rows. It maps localOffset exactly to desiredDirection.
    for (int row = 0; row < 3; ++row)
        for (int axis = 0; axis < 3; ++axis) {
            const int component = 2-row;
            output[row*3+axis] = worldX[axis]*localX[component]+
                worldY[axis]*localY[component]+worldZ[axis]*localZ[component];
        }
    return HandsMath::Detail::Orthonormal(output, false) &&
        std::fabs(HandsMath::Detail::Determinant(output)+1) <= .002f;
}

bool RestoreRestAttacher(uintptr_t model, const Skeleton& skeleton, int hand,uintptr_t player,float palmClearance=0) {
    uintptr_t restPose = 0;
    unsigned char index = 0xFF, chain[256]{};
    AngelBone rest[256]{};
    int count = 0;
    if (!Read(model+4,restPose) || !restPose ||
        !Read(skeleton.lookup+58+hand,index) || index <= 1 || index >= skeleton.count) return false;
    while (index != skeleton.wrist[hand]) {
        if (index <= 1 || count >= skeleton.count ||
            !Read(restPose+index*sizeof(AngelBone),rest[count]) ||
            !QuaternionValid(rest[count].quaternion) || !HandsMath::Detail::Finite(rest[count].position,3) ||
            !Writable(skeleton.bones+index*sizeof(Bone),sizeof(Bone))) return false;
        chain[count++] = index;
        unsigned char parent = 0xFF;
        if (!Read(skeleton.parents+index,parent) || parent >= index) return false;
        index = parent;
    }
    bool calibrated=false;
    if(count&&attachmentPose){
        std::uint32_t ref=0;unsigned char active=0;float offset[3]{},basis[9]{};
        const auto slot=player+(hand?0x348:0x2C8);
        if(Read(slot+0x60,ref)&&ref&&Read(slot+0x64,active)&&active==1&&
           attachmentPose(player,hand,ref,offset,basis,calibrationUser)&&
           HandsMath::Detail::Finite(offset,3)&&Dot(offset,offset)<=150*150&&HandsMath::Detail::Orthonormal(basis,false)){
            // Apply the correction at the first child of the wrist. The rest
            // chain is rebuilt every frame: no accumulated animated offset.
            auto& first=rest[count-1];float originalBasis[9]{},correctedBasis[9]{},position[3]{},quaternion[4]{};
            QuaternionBasis(first.quaternion,originalBasis);ComposeBasis(originalBasis,basis,correctedBasis);
            TransformVector(first.position,basis,position);
            if(BasisQuaternion(correctedBasis,quaternion)){
                std::memcpy(first.quaternion,quaternion,sizeof(quaternion));
                for(int a=0;a<3;++a)first.position[a]=position[a]+offset[a];calibrated=true;
            }
        }
    }
    if(count&&attachmentOffset&&!calibrated) {
        std::uint32_t ref=0;unsigned char active=0;float offset[3]{};
        const uintptr_t slot=player+(hand?0x348:0x2C8);
        if(Read(slot+0x60,ref)&&ref&&Read(slot+0x64,active)&&active==1&&
           attachmentOffset(player,hand,ref,offset,attachmentOffsetUser)&&
           HandsMath::Detail::Finite(offset,3)&&Dot(offset,offset)<=150*150) {
            float parentBasis[9]{};std::memcpy(parentBasis,kGlacierIdentity,sizeof(parentBasis));
            // The parent chain is expressed relative to the newly solved
            // wrist, never last frame's animated/model-space orientation.
            for(int link=count-1;link>0;--link) {
                float local[9]{};QuaternionBasis(rest[link].quaternion,local);
                ComposeBasis(local,parentBasis,parentBasis);
            }
            for(int c=0;c<3;++c)for(int axis=0;axis<3;++axis)
                rest[0].position[c]+=offset[axis]*parentBasis[(2-c)*3+axis];
        }
    }
    // The wrist moves outward along its -Z palm normal. Counter the
    // same translation at its child so the weapon keeps its native socket.
    if(count)rest[count-1].position[2]+=palmClearance;
    // Native draw/reload pose may animate an attacher after StateFit. The
    // muzzle grip above uses its immutable frame; restore translation too.
    // The native rifle support pose moves the left attacher along the barrel;
    // retaining that position displaces an independently held left pistol.
    // Restore only the wrist-to-attacher chain, leaving fingers/arms intact.
    for (int link = 0; link < count; ++link) {
        auto* bone=reinterpret_cast<Bone*>(skeleton.bones+chain[link]*sizeof(Bone));
        std::memcpy(bone->basis,rest[link].quaternion,sizeof(rest[link].quaternion));
        std::memcpy(bone->position,rest[link].position,sizeof(rest[link].position));
    }
    return true;
}

bool ArmClavicle(const Skeleton& skeleton,int hand,unsigned char& clavicle,unsigned char& parent){
    unsigned char upperParent=0xFF;
    return Read(skeleton.lookup+(hand?20:14),clavicle)&&clavicle>1&&clavicle<skeleton.upper[hand]&&
        Read(skeleton.parents+skeleton.upper[hand],upperParent)&&upperParent==clavicle&&
        Read(skeleton.parents+clavicle,parent)&&parent<clavicle;
}

float CrouchShoulderDrop(const Context& context,float shoulderY){
    const float scale=context.buttonCrouchScale;
    if(scale<=0||context.trackedView.eyeDrop<=0)return 0;
    // Let the native torso carry the shoulder. During the camera's descent
    // keep its sleeve below the eye if the animation is still too high.
    const float lackOfClearance=shoulderY-context.trackedView.position[1]+.24f*scale;
    return std::clamp(lackOfClearance,0.f,std::min(context.trackedView.eyeDrop,.24f*scale));
}
void CenterShoulders(const Skeleton& skeleton,PendingPose& frame){
    frame.shoulderDepth=0;
    if(frame.context.cameraMode!=2||frame.context.actionBusy||!frame.context.trackedView.valid||
       frame.visualShoulders||frame.coupledGrip||!frame.active[0]||!frame.active[1])return;
    std::uintptr_t bind=0;float shoulders[2][3]{};
    if(!Read(frame.model+4,bind)||!bind)return;
    for(unsigned h=0;h<2;++h){
        const auto upper=skeleton.upper[h];
        unsigned char parent=0;AngelBone rest{};HandsMath::Transform pose{};
        if(!Read(skeleton.parents+upper,parent)||!Read(bind+upper*sizeof(rest),rest)||
           !ModelPose(skeleton,parent,pose))return;
        TransformVector(rest.position,pose.rotation,shoulders[h]);
        for(unsigned a=0;a<3;++a)shoulders[h][a]+=pose.position[a];
    }
    frame.shoulderDepth=TorsoPose::ShoulderDepthShift(shoulders[0],shoulders[1]);
}

bool SolveArm(const Skeleton& skeleton, int hand, const PendingPose& frame, float wristQuaternion[4],bool worldPose=false) {
    const bool paired=frame.visualShoulders&&frame.contactHand>=0;
    const bool boundedReach=worldPose||nativeArmReach.load()||paired;
    const bool visualShoulders=frame.visualShoulders&&!worldPose&&!paired;
    const bool comfortReach=boundedReach&&!worldPose&&!visualShoulders&&
        (frame.context.cameraMode==2||paired)&&firstPersonReach.load();
    const bool crouched=comfortReach&&frame.crouchReach;
    const float bendCosine=crouched?HandsMath::CrouchedBendCosine:1.f;
    const unsigned char upper = skeleton.upper[hand], lower = skeleton.lower[hand], wrist = skeleton.wrist[hand];
    unsigned char upperParent = 0xFF, lowerParent = 0xFF, wristParent = 0xFF;
    if (upper <= 1 || lower <= 1 || upper >= skeleton.count || lower >= skeleton.count ||
        !Read(skeleton.parents+upper, upperParent) || upperParent >= upper ||
        !Read(skeleton.parents+lower, lowerParent) || lowerParent != upper ||
        !Read(skeleton.parents+wrist, wristParent) || wristParent != lower) return false;
    Bone lowerBone{}, wristBone{};
    HandsMath::Transform shoulder{};
    float parentBasis[9]{};
    if (!Read(skeleton.bones+lower*sizeof(Bone), lowerBone) ||
        !Read(skeleton.bones+wrist*sizeof(Bone), wristBone) ||
        !ModelPose(skeleton, upper, shoulder) || !ModelBasis(skeleton, upperParent, parentBasis)) return false;
    // Native long-gun IK can animate these translations between StateFit and
    // ModelSpace. VR segment lengths/axes come from this rig's immutable pose,
    // so that animation cannot periodically change reach or move the weapon.
    uintptr_t rest=0;AngelBone restLower{},restWrist{};
    if(!Read(frame.model+4,rest)||!rest||!Read(rest+lower*sizeof(AngelBone),restLower)||
       !Read(rest+wrist*sizeof(AngelBone),restWrist)||!HandsMath::Detail::Finite(restLower.position,3)||
       !HandsMath::Detail::Finite(restWrist.position,3))return false;
    std::memcpy(lowerBone.position,restLower.position,sizeof(lowerBone.position));
    std::memcpy(wristBone.position,restWrist.position,sizeof(wristBone.position));
    if(trackedHands.load()&&!boundedReach){const auto length=trackedArmScale.load();
        for(unsigned a=0;a<3;++a){lowerBone.position[a]*=length;wristBone.position[a]*=length;}}
    const float nativeUpperLength = Length(lowerBone.position), nativeLowerLength = Length(wristBone.position);
    // The rig's bend axis is not necessarily local Y. Derive it from the
    // immutable forearm rotation; choosing Y twists one segment across the
    // other even though the two endpoints still match the controllers.
    float bindLower[9]{},bindDirection[3]{},upperHinge[3]{},lowerHinge[3]{};
    if(!QuaternionValid(restLower.quaternion))return false;
    QuaternionBasis(restLower.quaternion,bindLower);
    TransformVector(restWrist.position,bindLower,bindDirection);
    Cross(restLower.position,bindDirection,upperHinge);
    if(!Normalize(upperHinge)){upperHinge[0]=upperHinge[1]=0;upperHinge[2]=1;}
    InverseVector(upperHinge,bindLower,lowerHinge);
    Bone upperBone{};bool shifted=false;
    uintptr_t advanceBone=0;
    float advancedPosition[3]{},clavicleBasis[9]{};
    const auto advanceClavicle=[&](const float shift[3]){
        if(!advanceBone){
            unsigned char clavicle=0,parent=0;
            if(!ArmClavicle(skeleton,hand,clavicle,parent)||!ModelBasis(skeleton,parent,clavicleBasis))return false;
            const auto address=skeleton.bones+clavicle*sizeof(Bone)+offsetof(Bone,position);
            if(!Writable(address,sizeof(advancedPosition))||!Read(address,advancedPosition)||
               !HandsMath::Detail::Finite(advancedPosition,3))return false;
            advanceBone=address;
        }
        float local[3]{};
        InverseVector(shift,clavicleBasis,local);
        for(unsigned a=0;a<3;++a)advancedPosition[a]+=local[a];
        return true;
    };
    const float setback=hostageArmOffset.load();
    if(visualShoulders){
        HandsMath::Transform parent{};float world[3]{},model[3]{},local[3]{};
        if(!Read(skeleton.bones+upper*sizeof(Bone),upperBone)||!ModelPose(skeleton,upperParent,parent))return false;
        for(int a=0;a<3;++a)world[a]=frame.shoulder[hand][a]-frame.groundPosition[a];
        InverseVector(world,frame.groundBasis,model);
        for(unsigned a=0;a<3;++a)local[a]=model[a]-parent.position[a];
        InverseVector(local,parentBasis,upperBone.position);
        std::memcpy(shoulder.position,model,sizeof(model));shifted=true;
    }else if(boundedReach){
        AngelBone restUpper{};HandsMath::Transform parent{};float offset[3]{};
        if(!Read(skeleton.bones+upper*sizeof(Bone),upperBone)||!Read(rest+upper*sizeof(AngelBone),restUpper)||
           !HandsMath::Detail::Finite(restUpper.position,3)||!ModelPose(skeleton,upperParent,parent))return false;
        std::memcpy(upperBone.position,restUpper.position,12);TransformVector(upperBone.position,parentBasis,offset);
        for(int a=0;a<3;++a)shoulder.position[a]=parent.position[a]+offset[a];shifted=true;
    }else if(!paired&&setback>0&&NativeHostageAction::Owns(executable,frame.player,[](uintptr_t at,auto& value){return Read(at,value);})){
        AngelBone restUpper{};HandsMath::Transform parent{};
        if(!Read(skeleton.bones+upper*sizeof(Bone),upperBone)||!Read(rest+upper*sizeof(AngelBone),restUpper)||
           !HandsMath::Detail::Finite(restUpper.position,3)||!ModelPose(skeleton,upperParent,parent))return false;
        // Rebuild from immutable local translation, so repeated animation passes
        // cannot accumulate the camera setback in the shoulder joint.
        float worldShift[3]{},modelShift[3]{},localShift[3]{},nativeOffset[3]{};
        for(int a=0;a<3;++a)worldShift[a]=frame.groundBasis[a]*setback;
        InverseVector(worldShift,frame.groundBasis,modelShift);
        InverseVector(modelShift,parentBasis,localShift);
        TransformVector(restUpper.position,parentBasis,nativeOffset);
        for(int a=0;a<3;++a){upperBone.position[a]=restUpper.position[a]+localShift[a];
            shoulder.position[a]=parent.position[a]+nativeOffset[a]+modelShift[a];}
        shifted=true;
    }


    if(!shifted){
        AngelBone restUpper{};HandsMath::Transform parent{};float offset[3]{};
        if(!Read(skeleton.bones+upper*sizeof(Bone),upperBone)||!Read(rest+upper*sizeof(AngelBone),restUpper)||
           !HandsMath::Detail::Finite(restUpper.position,3)||!ModelPose(skeleton,upperParent,parent))return false;
        std::memcpy(upperBone.position,restUpper.position,12);TransformVector(upperBone.position,parentBasis,offset);
        for(unsigned a=0;a<3;++a)shoulder.position[a]=parent.position[a]+offset[a];shifted=true;
    }
    if(frame.shoulderDepth!=0){
        const float depth=hand?frame.shoulderDepth:-frame.shoulderDepth;
        float local[3]{},correction[]{0.f,0.f,depth};
        InverseVector(correction,parentBasis,local);
        for(unsigned a=0;a<3;++a)upperBone.position[a]+=local[a];
        shoulder.position[2]+=depth;
    }
    if(!worldPose&&!visualShoulders&&!paired&&frame.context.buttonCrouchScale>0){
        float world[3]{};
        TransformVector(shoulder.position,frame.groundBasis,world);
        const float drop=CrouchShoulderDrop(frame.context,world[1]+frame.groundPosition[1]);
        if(drop>0){
            const float down[]{0,-drop,0};
            float shift[3]{};
            InverseVector(down,frame.groundBasis,shift);
            if(advanceClavicle(shift))
                for(unsigned a=0;a<3;++a)shoulder.position[a]+=shift[a];
        }
    }
    const int type=frame.context.weaponType[hand];
    const bool pistol=type==2||type==3||(type>=0x0A&&type<=0x14);
    const bool compact=type>=0x22&&type<=0x24;
    const float palmClearance=frame.weaponGrip[hand]&&!frame.context.actionBusy?
        (pistol?(hand?.48f:.36f):compact?.32f:0.f):0.f;
    float target[3]{}, worldOffset[3]{}, direction[3]{};
    for (int axis = 0; axis < 3; ++axis)
        worldOffset[axis]=frame.worldPosition[hand][axis]-frame.groundPosition[axis]-frame.worldBasis[hand][axis]*palmClearance;
    InverseVector(worldOffset, frame.groundBasis, target);
    for (int axis = 0; axis < 3; ++axis) direction[axis] = target[axis]-shoulder.position[axis];
    const float requestedDistance = Length(direction);
    if (!Normalize(direction)) {
        // A controller exactly at its shoulder has no direction. Choose a
        // stable folded pose in the same character frame as the elbow pole.
        direction[0] = hand ? -.1f : .1f;
        direction[1] = -.95f;
        direction[2] = -.3f;
        if (!Normalize(direction)) return false;
    }
    HandsMath::ArmReach reach{};
    const bool naturalLength=boundedReach||trackedHands.load();
    float remaining=requestedDistance;
    if(comfortReach&&!paired){
        HandsMath::ArmReach native{};
        if(!HandsMath::ResolveArmReach(nativeUpperLength,nativeLowerLength,requestedDistance,1.f,native,bendCosine))return false;
        const float travel=HandsMath::ShoulderTravel(requestedDistance,native.distance,crouched);
        const float shift[]{direction[0]*travel,direction[1]*travel,direction[2]*travel};
        if(travel>0&&advanceClavicle(shift)){
            for(unsigned a=0;a<3;++a)shoulder.position[a]+=shift[a];
            remaining-=travel;
        }
    }
    const float stretch=comfortReach&&!crouched?HandsMath::FirstPersonArmStretch:naturalLength?1.f:maximumArmStretch.load();
    const bool solved=HandsMath::ResolveArmReach(nativeUpperLength,nativeLowerLength,remaining,stretch,reach,bendCosine);
    if(!solved)return false;
    const float upperLength=reach.upperLength, lowerLength=reach.lowerLength, distance=reach.distance;
    if(trackedHands.load()&&!boundedReach&&reach.clamped){
        // The wrist is a tracked device, not an anatomical reach estimate.
        // Keep the bounded segment lengths but translate the visual upper
        // joint by the residual, including the folded-arm singularity.
        HandsMath::Transform parent{};float desired[3]{},offset[3]{};
        if(!Read(skeleton.bones+upper*sizeof(Bone),upperBone)||!ModelPose(skeleton,upperParent,parent))return false;
        for(int a=0;a<3;++a){shoulder.position[a]+=direction[a]*(requestedDistance-distance);
            offset[a]=shoulder.position[a]-parent.position[a];}
        InverseVector(offset,parentBasis,desired);
        std::memcpy(upperBone.position,desired,sizeof(desired));shifted=true;
    }
    for (int axis = 0; axis < 3; ++axis)
        target[axis] = shoulder.position[axis]+direction[axis]*distance;

    // Stable character-space elbow pole: down, outward and slightly behind.
    // It is independent of gun aim/mouse and the prior solved controller pose.
    float pole[3] = {hand ? -.8f : .8f, -.75f, .3f};
    if(comfortReach)HandsMath::FirstPersonElbowPole(direction,hand,pole);
    if(visualShoulders){
        float right[3]{},worldPole[3]{};
        for(int a=0;a<3;++a)right[a]=frame.shoulder[1][a]-frame.shoulder[0][a];
        right[1]=0;
        if(Normalize(right)){
            const float forward[3]{-right[2],0,right[0]};
            for(int a=0;a<3;++a)worldPole[a]=right[a]*(hand?.35f:-.35f)-forward[a]*.25f-(a==1?1.f:0.f);
            InverseVector(worldPole,frame.groundBasis,pole);
        }
    }
    const float along = Dot(pole, direction);
    for (int axis = 0; axis < 3; ++axis) pole[axis] -= direction[axis]*along;
    if (!Normalize(pole)) {
        pole[0] = 0; pole[1] = 0; pole[2] = 1;
        const float forwardAlong = Dot(pole, direction);
        for (int axis = 0; axis < 3; ++axis) pole[axis] -= direction[axis]*forwardAlong;
        if (!Normalize(pole)) return false;
    }
    float curl=0,swivel=0;bool triggerFinger=false;
    if(gripPose&&gripPose(frame.player,hand,&curl,&swivel,&triggerFinger,calibrationUser)&&std::isfinite(swivel)&&std::fabs(swivel)<=120){
        const float angle=swivel*.017453292519943295f;float cross[3]{};Cross(direction,pole,cross);
        for(int a=0;a<3;++a)pole[a]=pole[a]*std::cos(angle)+cross[a]*std::sin(angle);
    }
    const float alongUpper = (upperLength*upperLength-lowerLength*lowerLength+distance*distance)/(2*distance);
    const float heightSquared = upperLength*upperLength-alongUpper*alongUpper;
    const float height = std::sqrt(heightSquared > 0 ? heightSquared : 0);
    float desiredElbow[3]{}, newUpper[3]{}, newLower[3]{};
    for (int axis = 0; axis < 3; ++axis) {
        desiredElbow[axis] = shoulder.position[axis]+direction[axis]*alongUpper+pole[axis]*height;
        newUpper[axis] = desiredElbow[axis]-shoulder.position[axis];
        newLower[axis] = target[axis]-desiredElbow[axis];
    }
    float hingeNormal[3]{};
    Cross(newUpper, newLower, hingeNormal);
    if (!Normalize(hingeNormal)) return false;
    float upperModel[9]{}, lowerModel[9]{}, wristModel[9]{}, local[9]{};
    float upperQuaternion[4]{}, lowerQuaternion[4]{};
    if (!SegmentBasis(lowerBone.position,upperHinge,newUpper,hingeNormal,upperModel) ||
        !SegmentBasis(wristBone.position,lowerHinge,newLower,hingeNormal,lowerModel)) return false;
    InverseBasis(upperModel, parentBasis, local);
    if (!BasisQuaternion(local, upperQuaternion)) return false;
    InverseBasis(lowerModel, upperModel, local);
    if (!BasisQuaternion(local, lowerQuaternion)) return false;
    InverseBasis(frame.worldBasis[hand], frame.groundBasis, wristModel);
    InverseBasis(wristModel, lowerModel, local);
    if (!BasisQuaternion(local, wristQuaternion)) return false;
    const uintptr_t upperAddress = skeleton.bones+upper*sizeof(Bone);
    const uintptr_t lowerAddress = skeleton.bones+lower*sizeof(Bone);
    const uintptr_t wristAddress = skeleton.bones+wrist*sizeof(Bone);
    if (!Writable(upperAddress, shifted?sizeof(Bone):sizeof(upperQuaternion)) ||
        !Writable(lowerAddress, sizeof(Bone)) || !Writable(wristAddress, sizeof(Bone))) return false;
    if (frame.weaponGrip[hand] && !RestoreRestAttacher(frame.model,skeleton,hand,frame.player,palmClearance)) return false;
    const auto prop=frame.weaponGrip[hand]?HandProp{}:AttachedProp(frame.player,frame.model,unsigned(hand));
    const bool propRest=(!frame.context.actionBusy&&ItemPolicy::RigidCarryGrip(prop.type))||
        prop.type==ItemPolicy::Painkillers||prop.type==ItemPolicy::Bomb;
    const bool restoredProp=propRest&&RestoreRestAttacher(frame.model,skeleton,hand,frame.player);
    // Commit only once the full solve is valid. Keep clavicle, root and union
    // tail untouched. Only the two arm segment offsets may extend; native
    // conversion propagates the exact same positions to hands and weapons.
    if(advanceBone)std::memcpy(reinterpret_cast<void*>(advanceBone),advancedPosition,sizeof(advancedPosition));
    if(shifted)std::memcpy(reinterpret_cast<void*>(upperAddress+offsetof(Bone,position)),upperBone.position,sizeof(upperBone.position));
    std::memcpy(reinterpret_cast<void*>(upperAddress), upperQuaternion, sizeof(upperQuaternion));
    std::memcpy(reinterpret_cast<void*>(lowerAddress), lowerQuaternion, sizeof(lowerQuaternion));
    std::memcpy(reinterpret_cast<void*>(wristAddress), wristQuaternion, 4*sizeof(float));
    for(int axis=0;axis<3;++axis) {
        lowerBone.position[axis]*=reach.stretch;
        wristBone.position[axis]*=reach.stretch;
    }
    std::memcpy(reinterpret_cast<void*>(lowerAddress+offsetof(Bone,position)),lowerBone.position,sizeof(lowerBone.position));
    std::memcpy(reinterpret_cast<void*>(wristAddress+offsetof(Bone,position)),wristBone.position,sizeof(wristBone.position));
    if(prop.type==ItemPolicy::Painkillers)CenterPainkillers(skeleton,frame.player,unsigned(hand),prop);
    if(hand==1&&restoredProp&&ItemPolicy::Briefcase(prop.type))RaiseRightCaseGrip(skeleton,frame.player,prop);
    if(!boundedReach&&reach.clamped){if(trackedHands.load()||(visualShoulders&&frame.contactHand==hand))++armRootAdjusted[hand];else ++reachClamped[hand];}
    return true;
}

void FitCoupledGrip(const Skeleton& skeleton,PendingPose& frame,bool worldPose=false){
    if(!frame.coupledGrip||(!worldPose&&frame.visualShoulders)||(!worldPose&&!nativeArmReach.load())||
       !frame.active[0]||!frame.active[1])return;
    const bool comfortReach=!worldPose&&frame.context.cameraMode==2&&firstPersonReach.load();
    const bool crouched=comfortReach&&frame.crouchReach;
    uintptr_t rest=0;
    if(!Read(frame.model+4,rest)||!rest)return;
    Bone ground{};
    std::memcpy(ground.basis,frame.groundBasis,sizeof(ground.basis));
    std::memcpy(ground.position,frame.groundPosition,sizeof(ground.position));
    float shoulders[2][3]{},radius[2]{};
    for(unsigned hand=0;hand<2;++hand){
        unsigned char parent=0xFF;
        const auto upper=skeleton.upper[hand];
        AngelBone bindShoulder{},bindElbow{},bindWrist{};
        HandsMath::Transform pose{};
        if(!Read(skeleton.parents+upper,parent)||parent>=upper||
           !ModelPose(skeleton,parent,pose)||!Read(rest+upper*sizeof(AngelBone),bindShoulder)||
           !Read(rest+skeleton.lower[hand]*sizeof(AngelBone),bindElbow)||
           !Read(rest+skeleton.wrist[hand]*sizeof(AngelBone),bindWrist))return;
        float offset[3]{};
        TransformVector(bindShoulder.position,pose.rotation,offset);
        for(unsigned axis=0;axis<3;++axis)pose.position[axis]+=offset[axis];
        ToWorld(pose,ground,pose);
        std::memcpy(shoulders[hand],pose.position,sizeof(shoulders[hand]));
        HandsMath::ArmReach reach{};
        if(!HandsMath::ResolveArmReach(Length(bindElbow.position),Length(bindWrist.position),400,1,reach,
            crouched?HandsMath::CrouchedBendCosine:1.f))return;
        unsigned char clavicle=0,clavicleParent=0;
        const bool hasClavicle=!worldPose&&(comfortReach||frame.context.buttonCrouchScale>0)&&
            ArmClavicle(skeleton,hand,clavicle,clavicleParent);
        if(hasClavicle)shoulders[hand][1]-=CrouchShoulderDrop(frame.context,shoulders[hand][1]);
        const float factor=(comfortReach&&!crouched?HandsMath::FirstPersonArmStretch:1.f)+
            (comfortReach&&hasClavicle?(crouched?HandsMath::CrouchedShoulderTravel:HandsMath::FirstPersonShoulderTravel):0.f);
        radius[hand]=reach.distance*factor-.02f;
    }
    HandsMath::FitCoupledReach(shoulders,radius,frame.worldPosition);
}

bool UprightTorso(uintptr_t model,const Skeleton& skeleton,float weight=1) {
    unsigned char hips=0,spine[3]{},parent=0;uintptr_t rest=0;
    if(!Read(model+4,rest)||!rest||!Read(skeleton.lookup,hips)||hips!=1)return false;
    Bone hip{};AngelBone hipRest{};
    if(!Read(skeleton.bones+hips*sizeof(Bone),hip)||!Read(rest+hips*sizeof(AngelBone),hipRest)||
       !TorsoPose::Unit(hip.basis)||!TorsoPose::Unit(hipRest.quaternion))return false;
    float currentParent[4]{},restParent[4]{},local[3][4]{};
    std::memcpy(currentParent,hip.basis,sizeof(currentParent));
    std::memcpy(restParent,hipRest.quaternion,sizeof(restParent));
    for(unsigned i=0;i<3;++i) {
        if(!Read(skeleton.lookup+1+i,spine[i])||spine[i]<=hips||spine[i]>=skeleton.count||
           !Read(skeleton.parents+spine[i],parent)||parent!=(i?spine[i-1]:hips))return false;
        const auto address=skeleton.bones+spine[i]*sizeof(Bone);
        Bone bone{};AngelBone bind{};float current[4]{},bindGlobal[4]{};
        if(!Read(address,bone)||!Read(rest+spine[i]*sizeof(AngelBone),bind)||
           !TorsoPose::Unit(bone.basis)||!TorsoPose::Unit(bind.quaternion)||!Writable(address,sizeof(local[i])))return false;
        TorsoPose::Multiply(currentParent,bone.basis,current);
        TorsoPose::Multiply(restParent,bind.quaternion,bindGlobal);
        if(!TorsoPose::Upright(current,bindGlobal,currentParent,local[i]))return false;
        if(weight<1){
            float dot=0,norm=0;
            for(unsigned a=0;a<4;++a)dot+=local[i][a]*bone.basis[a];
            for(unsigned a=0;a<4;++a){
                const float target=dot<0?-local[i][a]:local[i][a];
                local[i][a]=bone.basis[a]+(target-bone.basis[a])*weight;
                norm+=local[i][a]*local[i][a];
            }
            if(norm<.01f)return false;
            const float inverseNorm=1.f/std::sqrt(norm);
            for(auto& component:local[i])component*=inverseNorm;
        }
        TorsoPose::Multiply(currentParent,local[i],currentParent);
        std::memcpy(restParent,bindGlobal,sizeof(restParent));
    }
    // Check every transform before committing. Arms are solved afterwards.
    // Hip, legs, root, joint positions and shared bind resources stay native.
    for(unsigned i=0;i<3;++i)std::memcpy(reinterpret_cast<void*>(skeleton.bones+spine[i]*sizeof(Bone)),local[i],sizeof(local[i]));
    return true;
}

bool LevelPairedShoulders(uintptr_t model,const Skeleton& skeleton){
    uintptr_t rest=0,address[2]{};
    AngelBone bind[2]{};
    if(!Read(model+4,rest)||!rest)return false;
    for(int hand=0;hand<2;++hand){
        unsigned char clavicle=0,parent=0;
        if(!ArmClavicle(skeleton,hand,clavicle,parent)||
           !Read(rest+clavicle*sizeof(AngelBone),bind[hand])||!TorsoPose::Unit(bind[hand].quaternion)||
           !HandsMath::Detail::Finite(bind[hand].position,3))return false;
        address[hand]=skeleton.bones+clavicle*sizeof(Bone);
        if(!Writable(address[hand],sizeof(Bone)))return false;
    }
    if(!UprightTorso(model,skeleton))return false;
    // The stock two-person clip raises the gun-side shoulder and twists the
    // other toward the NPC. Solve both tracked arms from the same neutral rig.
    for(int hand=0;hand<2;++hand){
        auto* bone=reinterpret_cast<Bone*>(address[hand]);
        std::memcpy(bone->basis,bind[hand].quaternion,sizeof(bind[hand].quaternion));
        std::memcpy(bone->position,bind[hand].position,sizeof(bind[hand].position));
    }
    return true;
}

// Modify only the validated captive's local animation immediately before the
// native cumulative conversion. Never write geometry, AI, health or colliders.
void CaptiveLocalPose(uintptr_t model){
    static thread_local CaptivePose::Filter filter;
    const int state=captivePose?captivePose(model):-1;
    if(state<0){if(filter.model==model)filter={};return;}
    const int owner=state&1;
    Skeleton skeleton{};uintptr_t bind=0,sys=0;std::uint32_t tick=0;
    if(!ReadSkeleton(model,skeleton)||!Read(model+4,bind)||!bind||
       !Read(GameAddress::At(executable,kSysInterfaceRva),sys)||!sys||!Read(sys+0x48,tick)||
       !Writable(skeleton.bones,skeleton.count*sizeof(Bone)))return;
    CaptivePose::Local input[256]{},output[256]{};unsigned char parents[256]{},spine=0;
    const bool haveRest=Read(skeleton.parents,parents,skeleton.count)&&Read(skeleton.lookup+1,spine);
    for(int i=1;i<skeleton.count;++i){Bone bone{};if(!Read(skeleton.bones+i*sizeof(Bone),bone))return;
        std::memcpy(&input[i].q,bone.basis,sizeof(input[i].q));std::memcpy(&input[i].p,bone.position,sizeof(input[i].p));}
    // Blend clip changes while letting steady native strides use their
    // current simulation phase. Wall time only measures the transition.
    if(!filter.Apply(model,tick,owner,input,skeleton.count,output,(state&4)!=0,GetTickCount(),
        static_cast<unsigned>(state)>>3))return;
    CaptiveAnimation::Pose authored{};
    if(haveRest&&captiveAnimation&&captiveAnimation(model,tick,authored)&&authored.count==static_cast<unsigned>(skeleton.count)){
        CaptivePose::Local native[256]{};
        for(unsigned i=1;i<authored.count;++i){std::memcpy(&native[i].q,authored.q[i],16);std::memcpy(&native[i].p,authored.p[i],12);}
        CaptivePose::UpperBody(output,native,parents,skeleton.count,spine);
    }
    unsigned char hips=0;AngelBone rootBind{};
    if(Read(skeleton.lookup,hips)&&hips==1&&Read(bind+hips*sizeof(AngelBone),rootBind)){
        CaptivePose::Local rest{};std::memcpy(&rest.q,rootBind.quaternion,16);std::memcpy(&rest.p,rootBind.position,12);
        CaptivePose::StabilizeRoot(output[hips],rest);
    }
    ++captiveFiltered;
    for(int i=1;i<skeleton.count;++i){const auto at=skeleton.bones+i*sizeof(Bone);
        std::memcpy(reinterpret_cast<void*>(at),&output[i].q,sizeof(output[i].q));
        std::memcpy(reinterpret_cast<void*>(at+0x24),&output[i].p,sizeof(output[i].p));}
}

void ImpactLocalPose(std::uintptr_t model){
    CaptiveAnimation::Overlay overlay;
    if(!impactAnimation||!impactAnimation(model,overlay))return;

    Skeleton rig{};
    unsigned char parents[256]{},spine=0;
    if(!ReadSkeleton(model,rig)||overlay.from->count!=static_cast<unsigned>(rig.count)||
       overlay.to->count!=overlay.from->count||!Read(rig.parents,parents,rig.count)||
       !Read(rig.lookup+1,spine)||spine<=1||spine>=rig.count||
       !Writable(rig.bones,rig.count*sizeof(Bone)))return;

    bool upper[256]{};
    for(int i=1;i<rig.count;++i){
        if(parents[i]>=i)return;
        upper[i]=i==spine||upper[parents[i]];
    }
    for(int i=spine;i<rig.count;++i){
        if(!upper[i])continue;
        auto* bone=reinterpret_cast<Bone*>(rig.bones+i*sizeof(Bone));
        if(!QuaternionValid(bone->basis)||!QuaternionValid(overlay.from->q[i])||!QuaternionValid(overlay.to->q[i]))continue;
        const auto rotation=[](const float* q){return CaptivePose::Q{q[0],q[1],q[2],q[3]};};
        const auto authored=CaptivePose::Blend(rotation(overlay.from->q[i]),rotation(overlay.to->q[i]),overlay.fraction);
        const auto result=CaptivePose::Blend(rotation(bone->basis),authored,overlay.weight);
        std::memcpy(bone->basis,&result,16);
        for(unsigned a=0;a<3;++a){
            const float position=overlay.from->p[i][a]+(overlay.to->p[i][a]-overlay.from->p[i][a])*overlay.fraction;
            bone->position[a]+=(position-bone->position[a])*overlay.weight;
        }
    }
}

std::uint64_t LiftVictimArmPose(){
    using ReadLiftVictimArmPose=std::uint64_t(__cdecl*)();
    static thread_local ReadLiftVictimArmPose read=nullptr;
    static thread_local bool resolved=false;
    if(!resolved)if(const auto camera=GetModuleHandleW(L"BloodMoneyCamera.dll")){
        read=reinterpret_cast<ReadLiftVictimArmPose>(GetProcAddress(camera,"BloodMoneyCamera_GetLiftVictimArmPose"));
        resolved=true;
    }
    return read?read():0;
}

bool TurnLiftLimb(std::array<Bone,256>& bones,const std::array<unsigned char,256>& parents,int count,
    unsigned joint,unsigned child,const float target[3],const float side[3],float weight,std::array<bool,256>& changed){
    const float pivot[]{bones[joint].position[0],bones[joint].position[1],bones[joint].position[2]};
    float current[3]{},rotation[4]{};
    for(unsigned axis=0;axis<3;++axis)current[axis]=bones[child].position[axis]-pivot[axis];
    if(!Normalize(current))return false;
    Cross(current,target,rotation);
    rotation[3]=1.f+Dot(current,target);
    if(rotation[3]<.0001f){
        Cross(current,side,rotation);
        if(!Normalize(rotation))return false;
        rotation[3]=0;
    }else{
        const float scale=1.f/std::sqrt(Dot(rotation,rotation)+rotation[3]*rotation[3]);
        for(float& value:rotation)value*=scale;
    }
    if(weight<1.f){
        for(float& value:rotation)value*=weight;
        rotation[3]+=1.f-weight;
        const float scale=1.f/std::sqrt(Dot(rotation,rotation)+rotation[3]*rotation[3]);
        for(float& value:rotation)value*=scale;
    }

    bool branch[256]{};
    branch[joint]=true;
    for(unsigned i=joint;i<static_cast<unsigned>(count);++i){
        if(i!=joint)branch[i]=parents[i]<i&&branch[parents[i]];
        if(!branch[i])continue;
        auto& bone=bones[i];
        for(unsigned row=0;row<9;row+=3){
            const float axis[]{bone.basis[row],bone.basis[row+1],bone.basis[row+2]};
            RotateQuaternion(rotation,axis,bone.basis+row);
        }
        float offset[3]{};
        for(unsigned axis=0;axis<3;++axis)offset[axis]=bone.position[axis]-pivot[axis];
        RotateQuaternion(rotation,offset,bone.position);
        for(unsigned axis=0;axis<3;++axis)bone.position[axis]+=pivot[axis];
        changed[i]=true;
    }
    return branch[child];
}

bool LowerLiftRenderPalette(const Skeleton& rig,float weight){
    if(!(weight>0&&weight<=1.f))return false;
    std::array<Bone,256> bones{};
    std::array<unsigned char,256> parents{};
    const auto bytes=rig.count*sizeof(Bone);
    if(!Read(rig.bones,bones.data(),bytes)||!Read(rig.parents,parents.data(),rig.count)||!Writable(rig.bones,bytes))return false;
    for(unsigned hand=0;hand<2;++hand)
        if(rig.upper[hand]<=1||rig.upper[hand]>=rig.lower[hand]||rig.lower[hand]>=rig.wrist[hand]||rig.wrist[hand]>=rig.count)return false;

    float down[3]{},side[3]{};
    if(HandsMath::Detail::Orthonormal(bones[0].basis,false)){
        constexpr float gravity[]{0.f,-1.f,0.f};
        InverseVector(gravity,bones[0].basis,down);
    }else{
        for(unsigned axis=0;axis<3;++axis)down[axis]=bones[1].position[axis]-bones[rig.head].position[axis];
    }
    if(!Normalize(down))return false;
    for(unsigned axis=0;axis<3;++axis)
        side[axis]=bones[rig.upper[1]].position[axis]-bones[rig.upper[0]].position[axis];
    const float along=Dot(side,down);
    for(unsigned axis=0;axis<3;++axis)side[axis]-=along*down[axis];
    if(!Normalize(side))return false;

    // Keep the shoulders in place and turn the two segments separately.
    // A small outward angle at the elbow keeps the arms clear of the torso.
    std::array<bool,256> changed{};
    for(unsigned hand=0;hand<2;++hand){
        float upper[3]{},lower[3]{};
        const float outward=hand?.075f:-.075f;
        for(unsigned axis=0;axis<3;++axis){
            upper[axis]=down[axis]+outward*side[axis];
            lower[axis]=down[axis]-.4f*outward*side[axis];
        }
        if(!Normalize(upper)||!Normalize(lower)||
           !TurnLiftLimb(bones,parents,rig.count,rig.upper[hand],rig.lower[hand],upper,side,weight,changed)||
           !TurnLiftLimb(bones,parents,rig.count,rig.lower[hand],rig.wrist[hand],lower,side,weight,changed))return false;
    }
    for(int i=0;i<rig.count;++i)if(changed[i])
        std::memcpy(reinterpret_cast<void*>(rig.bones+i*sizeof(Bone)),&bones[i],sizeof(Bone));
    return true;
}

using ActorPaletteFn=void(__thiscall*)(void*,Bone*,unsigned,void*);
ActorPaletteFn originalActorPalette=nullptr;
void __fastcall ActorPaletteHook(void* modifier,void*,Bone* palette,unsigned primitive,void* actor){
    originalActorPalette(modifier,palette,primitive,actor);
    const auto sample=LiftVictimArmPose();
    const auto victim=std::uint32_t(sample);
    if(!victim)return;
    uintptr_t model=0,owner=0;
    const auto character=reinterpret_cast<uintptr_t>(actor);
    if(!Read(character+0x6C,model)||model!=victim||
       !Read(character+0x84,owner)||owner!=reinterpret_cast<uintptr_t>(modifier))return;
    const auto now=GetTickCount();
    const auto started=std::uint32_t(sample>>32);
    float weight=NativeElevatorAction::VictimPose::ArmWeight(now-started);
    static thread_local StereoPose::Latch<float> easedWeight;
    const auto stereo=StereoPoseBridge::Current(now);
    if(stereo.sameSimulation)easedWeight.Resolve(stereo,model,started,now,weight);
    Skeleton rig{};
    if(weight>0&&palette&&ReadSkeleton(model,rig,reinterpret_cast<uintptr_t>(palette))){
        LowerLiftRenderPalette(rig,weight);
    }
}

void InstallLiftActorPalette(){
    // The animation path (46F548) and the physics path (46F4F5) both write
    // through this modifier before skinning. Either can spread the arms.
    constexpr uintptr_t rva=0x6ED50;
    const auto address=GameAddress::At(executable,rva);
    const auto renderer=static_cast<std::uint32_t>(GameAddress::At(executable,0x4ACA30));
    constexpr unsigned char tail[]{0x56,0x8B,0xF1,0x8B,0x48,0x18,0x8B,0x44,0x24,0x0C,0x8B,0x11,0x57,0x50,
        0xFF,0x92,0xC0,0,0,0,0x8B,0xF8,0x85,0xFF};
    unsigned char entry[5+sizeof(tail)]{};
    std::uint32_t operand=0;
    if(!address||!renderer||!Read(address,entry)||entry[0]!=0xA1||std::memcmp(entry+5,tail,sizeof(tail)))return;
    std::memcpy(&operand,entry+1,sizeof(operand));
    if(operand!=renderer)return;
    auto* hook=reinterpret_cast<void*>(address);
    if(MH_CreateHook(hook,reinterpret_cast<void*>(&ActorPaletteHook),reinterpret_cast<void**>(&originalActorPalette))!=MH_OK)return;
    if(MH_EnableHook(hook)!=MH_OK){MH_RemoveHook(hook);originalActorPalette=nullptr;}
}

// This is the same model-space palette both the skin and the native held
// items read. A controller-only snapshot still lets two arm solves, finger
// blends or native attachment animations pick different matrices.
void PairRenderedArms(PendingPose& frame,PendingPose& renderTargets){
    struct Pair {
        uintptr_t player=0,model=0,rig=0;
        std::uint32_t serial=0,nativeFrame=0,reference=0;
        unsigned mask=0,count=0,items[2]{};
        RegisteredAttachment attachment[2]{};
        float groundBasis[9]{},groundPosition[3]{};
        PendingPose targets{};
        float solvedPosition[2][3]{};
        std::array<Bone,256> bones{};
        std::array<unsigned char,256> selected{};
    };
    static thread_local Pair saved;
    const auto stereo=frame.context.stereo;
    const unsigned mask=(frame.active[0]?1u:0u)|(frame.active[1]?2u:0u);
    if(frame.context.actionBusy||!stereo.enabled||!stereo.sameSimulation||!stereo.pair||
       stereo.eye>1||(!stereo.eye&&!mask)){
        saved.serial=0;
        return;
    }
    Skeleton skeleton{};
    uintptr_t sys=0;
    std::uint32_t nativeFrame=0;
    if(!ReadSkeleton(frame.model,skeleton)||!Read(GameAddress::At(executable,kSysInterfaceRva),sys)||!sys||
       !Read(sys+0x48,nativeFrame)){
        saved.serial=0;
        return;
    }
    const unsigned items[]{ActiveHandAttachment(frame.player,0),ActiveHandAttachment(frame.player,1)};
    const auto reference=frame.context.trackedView.referenceTick;
    const auto bytes=skeleton.count*sizeof(Bone);
    if(stereo.eye==1){
        if(saved.serial!=stereo.pair||saved.player!=frame.player||saved.model!=frame.model||saved.rig!=skeleton.parents||
           saved.nativeFrame!=nativeFrame||(frame.context.trackedView.valid&&saved.reference!=reference)||
           (mask&~saved.mask)||saved.count!=static_cast<unsigned>(skeleton.count)||
           saved.items[0]!=items[0]||saved.items[1]!=items[1]||
           std::memcmp(saved.groundBasis,frame.groundBasis,sizeof(saved.groundBasis))||
           std::memcmp(saved.groundPosition,frame.groundPosition,sizeof(saved.groundPosition))||
           !Writable(skeleton.bones,bytes))return;
        for(unsigned bone=1;bone<saved.count;++bone)if(saved.selected[bone])
            std::memcpy(reinterpret_cast<void*>(skeleton.bones+bone*sizeof(Bone)),&saved.bones[bone],sizeof(Bone));
        for(unsigned hand=0;hand<2;++hand){
            const auto& original=saved.attachment[hand];
            RegisteredAttachment current{};
            unsigned char index=0;
            float correction[9]{};
            if(!original.ref||!ReadHandAttachment(frame.player,hand,original.ref,current)||
               !std::memcmp(&original,&current,sizeof(current))||
               !Read(skeleton.lookup+58+hand,index)||index>=saved.count||!saved.selected[index]||
               !AttacherConversion(frame.player,skeleton,hand,current.bone,correction))continue;
            // The native attachment list can update during a draw. Absorb
            // the difference in this eye's render bone without changing the
            // attachment, item state or its gameplay coordinates.
            HandsMath::Transform item{};
            ComposeAttachment(saved.bones[index],correction,original,item);
            float local[9]{},inverse[9]{},corrected[9]{},offset[3]{};
            ComposeBasis(current.basis,correction,local);
            InverseBasis(kGlacierIdentity,local,inverse);
            Bone bone=saved.bones[index];
            ComposeBasis(inverse,item.rotation,bone.basis);
            ComposeBasis(correction,bone.basis,corrected);
            TransformVector(current.position,corrected,offset);
            for(unsigned axis=0;axis<3;++axis)bone.position[axis]=item.position[axis]-offset[axis];
            std::memcpy(reinterpret_cast<void*>(skeleton.bones+index*sizeof(Bone)),&bone,sizeof(Bone));
        }
        renderTargets=saved.targets;
        std::memcpy(frame.active,saved.targets.active,sizeof(frame.active));
        std::memcpy(frame.worldPosition,saved.solvedPosition,sizeof(frame.worldPosition));
        return;
    }
    saved.serial=0;
    unsigned char parents[256]{},clavicle[2]{};
    if(!Read(skeleton.parents,parents,skeleton.count)||!Read(skeleton.lookup+14,clavicle[0])||
       !Read(skeleton.lookup+20,clavicle[1]))return;
    for(unsigned hand=0;hand<2;++hand)if((mask&(1u<<hand))&&
        (clavicle[hand]<=1||clavicle[hand]>=skeleton.upper[hand]||
         parents[skeleton.upper[hand]]!=clavicle[hand]))return;
    saved.selected[1]=0;
    for(int bone=2;bone<skeleton.count;++bone){
        if(parents[bone]>=bone)return;
        saved.selected[bone]=saved.selected[parents[bone]]||
            ((mask&1)&&bone==clavicle[0])||((mask&2)&&bone==clavicle[1]);
    }
    if(!Read(skeleton.bones,saved.bones.data(),bytes))return;
    saved.player=frame.player;saved.model=frame.model;saved.rig=skeleton.parents;
    saved.nativeFrame=nativeFrame;saved.reference=reference;saved.mask=mask;saved.count=skeleton.count;
    std::copy_n(items,2,saved.items);
    for(unsigned hand=0;hand<2;++hand){
        saved.attachment[hand]={};
        if(mask&(1u<<hand))ReadHandAttachment(frame.player,hand,items[hand],saved.attachment[hand]);
    }
    std::memcpy(saved.groundBasis,frame.groundBasis,sizeof(saved.groundBasis));
    std::memcpy(saved.groundPosition,frame.groundPosition,sizeof(saved.groundPosition));
    saved.targets=renderTargets;
    std::memcpy(saved.solvedPosition,frame.worldPosition,sizeof(saved.solvedPosition));
    saved.serial=stereo.pair;
}

void __fastcall ModelSpaceHook(void* modelPointer, void*) {
    ++lateCalls;
    const uintptr_t model = reinterpret_cast<uintptr_t>(modelPointer);
    uintptr_t finalizedPlayer=0;
    PendingPose finalized{};
    PendingPose renderTargets{};
    if(climbingGrip.model==model&&model&&!mirrorSolve&&!mirrorRestoring){
        const auto pose=climbingGrip;
        climbingGrip={};
        uintptr_t data=0,player=0,playerModel=0;
        const auto read=[](uintptr_t at,auto& value){return Read(at,value);};
        RegisteredAttachment registered{};
        Skeleton skeleton{};
        if(GetTickCount64()-pose.capturedAt<=100&&
           Read(GameAddress::At(executable,kGameDataRva),data)&&data&&Read(data+0xA40,player)&&player==pose.player&&
           Read(player+0x6C,playerModel)&&playerModel==model&&ClimbingMovement(NativeTraversalMovement::Read(executable,player,read))&&
           ActiveHandAttachment(player,0)==pose.reference&&ReadHandAttachment(player,0,pose.reference,registered)&&
           ReadSkeleton(model,skeleton)){
            if(RestoreRestAttacher(model,skeleton,0,player)){
                auto& carry=carriedWrist;
                const auto& prior=carry.item;
                const auto wrist=skeleton.wrist[0];
                unsigned char parent=0;
                float basis[9]{},local[9]{},quaternion[4]{};
                const auto address=skeleton.bones+wrist*sizeof(Bone);
                if(prior.reference==pose.reference&&prior.player==player&&prior.model==model&&
                   pose.capturedAt-prior.capturedAt<=500&&Read(skeleton.parents+wrist,parent)&&
                   parent>1&&parent<wrist&&ModelBasis(skeleton,parent,basis)&&Writable(address,sizeof(Bone))){
                    // Keep the held orientation in actor space as the native
                    // forearm rolls for the next rung. The wrist follows its
                    // animated joint position and the right hand climbs normally.
                    InverseBasis(carry.basis,basis,local);
                    if(BasisQuaternion(local,quaternion)){
                        std::memcpy(reinterpret_cast<void*>(address),quaternion,sizeof(quaternion));
                        carry.item.capturedAt=pose.capturedAt;
                        if(carry.piercing&&RestoreAuthoredBlade(skeleton,carry)){
                            FingerBind fingers(model,skeleton);
                            CurlFingers(fingers,0,.85f,false,0,false,false,nullptr,true);
                        }
                    }
                }
            }
        }
    }
    const auto restoreCarriedBlade=[&](const Skeleton& skeleton,const PendingPose& frame){
        const auto& carry=carriedWrist;
        if(std::max(carry.stairsUntil,carry.armedUntil)<=GetTickCount64()||!carry.attachmentValid||carry.item.player!=frame.player||
           carry.item.model!=frame.model||ActiveHandAttachment(frame.player,0)!=carry.item.reference)return;
        RestoreAuthoredBlade(skeleton,carry);
    };
    if(mirrorSolve&&trackedRenderPose.model==model&&!pending.model){
        Skeleton skeleton{};Bone saved[256]{};
        if(ReadSkeleton(model,skeleton)&&Read(skeleton.bones,saved,skeleton.count*sizeof(Bone))){
            auto world=trackedRenderPose;
            CenterShoulders(skeleton,world);
            FitCoupledGrip(skeleton,world,true);
            bool ok=true;
            for(int h=0;h<2;++h)if(world.active[h]){float q[4]{};
                if(!SolveArm(skeleton,h,world,q,true)){ok=false;break;}
                if(h==0)restoreCarriedBlade(skeleton,world);
                UpdateForearmTwists(model,skeleton,h,q);
                UpdateSleeveHelpers(world.player,model,skeleton,h);
            }
            if(!ok){std::memcpy(reinterpret_cast<void*>(skeleton.bones),saved,skeleton.count*sizeof(Bone));++mirrorArmRejected;}
            else {mirrorPoseApplied=true;++mirrorArmPoses;}
        }
    }
    if (pending.model == model) {
        // Consume once; never reuse last frame's controller pose or a request
        // left by a model that did not finish its native animation pass.
        PendingPose frame = pending;
        pending = {};
        uintptr_t data = 0, player = 0, playerModel = 0;
        Skeleton skeleton{};
        if (GetTickCount64()-frame.capturedAt <= 250 &&
            Read(GameAddress::At(executable,kGameDataRva), data) && data &&
            Read(data+0xA40, player) && player == frame.player &&
            Read(player+0x6C, playerModel) && playerModel == model && Gameplay(data, player) &&
            ReadSkeleton(model, skeleton)) {
            finalizedPlayer=player;
            finalized=frame;
            renderTargets=frame;
            CaptureNativeSupport(model,skeleton,frame,finalized.context);
            std::uint32_t stance=0;
            frame.crouchReach=!frame.context.actionBusy&&frame.context.cameraMode==2&&
                Read(player+0xB64,stance)&&NativeSneakIdle::Crouching(stance);
            if(frame.visualShoulders&&frame.contactHand>=0){
                if(LevelPairedShoulders(model,skeleton))++torsoUprightApplied;else ++torsoUprightRejected;
            }else {
                float upright=frame.context.cameraMode==2&&!frame.context.actionBusy?frame.context.torsoSight:0;
                if(uprightCrouchTorso.load()&&frame.crouchReach){
                    static NativeSneakIdle::HeightZones zones;
                    const bool fresh=headHeightTick.load()&&GetTickCount()-headHeightTick.load()<=150;
                    if(zones.Tick(trackedHeadHeight.load(),fresh,fullCrouchHeight.load(),crouchHysteresis.load())==NativeSneakIdle::Zone::Half)
                        upright=1;
                }
                if(upright>0){
                    if(UprightTorso(model,skeleton,upright))++torsoUprightApplied;else ++torsoUprightRejected;
                }
            }
            CenterShoulders(skeleton,frame);
            FitCoupledGrip(skeleton,frame);
            std::memcpy(finalized.worldPosition,frame.worldPosition,sizeof(frame.worldPosition));
            const auto magazineHands=MagazineHands(player);
            const auto cartridgeHands=CartridgeHands(player);
            const bool freshGrip=GetTickCount()-gripTick.load()<=100;
            FingerBind fingerBind(model,skeleton);
            const bool preserveBlade=frame.active[0]&&!frame.context.actionBusy&&ObserveBladeLocomotion(skeleton,frame,carriedWrist);
            for (int hand = 0; hand < 2; ++hand) {
                if (!frame.active[hand]) continue;
                float quaternion[4]{};
                if (!SolveArm(skeleton, hand, frame, quaternion)) {
                    ++armRejected[hand];
                    ++orientationRejected;
                    continue;
                }
                if(hand==0&&preserveBlade)restoreCarriedBlade(skeleton,frame);
                UpdateForearmTwists(model,skeleton, hand, quaternion);
                UpdateSleeveHelpers(frame.player,model,skeleton,hand);
                float calibratedCurl=0,calibratedElbow=0;bool calibratedTrigger=false;
                const bool customGrip=gripPose&&gripPose(frame.player,hand,&calibratedCurl,&calibratedElbow,&calibratedTrigger,calibrationUser)&&
                    std::isfinite(calibratedCurl)&&calibratedCurl>=0&&calibratedCurl<=1;
                if(cartridgeHands&(1u<<hand))CurlFingers(fingerBind,hand,.61f,false,0,false,true);
                else if(magazineHands&(1u<<hand))CurlFingers(fingerBind,hand,.78f,false,0,true);
                else if(hand==0&&preserveBlade&&freshGrip)CurlFingers(fingerBind,hand,.85f*gripAmount[hand].load(),false,0,false,false,nullptr,true);
                else if(customGrip||(hand==0&&frame.weaponGrip[hand])){
                    constexpr float defaultCurl=.65f;
                    const bool triggerGrip=!customGrip||calibratedTrigger;
                    const float curl=customGrip?calibratedCurl:defaultCurl;
                    const auto type=frame.context.weaponType[hand];
                    const bool baseSilverballer=hand==0&&triggerGrip&&curl==defaultCurl&&(type==2||type==3);
                    const auto* authored=baseSilverballer?SilverballerFingers(player,model,skeleton):nullptr;
                    CurlFingers(fingerBind,hand,curl,triggerGrip,freshGrip?triggerAmount[hand].load():0,false,false,authored);
                }else if(freshGrip&&!frame.weaponGrip[hand]){
                    CurlFingers(fingerBind,hand,gripAmount[hand].load());
                }
                ++armSolved[hand];
                ++applied[hand];
                ++orientationApplied[hand];
            }
        } else {
            for (int hand = 0; hand < 2; ++hand)
                if (frame.active[hand]) { ++orientationRejected; ++armRejected[hand]; }
        }
    }
    CaptiveLocalPose(model);
    ImpactLocalPose(model);
    originalModelSpace(modelPointer);
    if(finalizedPlayer&&!mirrorSolve&&!mirrorRestoring)PairRenderedArms(finalized,renderTargets);
    if(finalizedPlayer&&!finalized.context.actionBusy&&!mirrorSolve&&!mirrorRestoring){
        const auto reference=ActiveHandAttachment(finalizedPlayer,0);
        Skeleton skeleton{};
        uintptr_t rest=0;float basis[9]{};
        if(reference&&Read(model+4,rest)&&rest&&ReadSkeleton(model,skeleton)&&
           Read(skeleton.bones+skeleton.wrist[0]*sizeof(Bone),basis)&&
           HandsMath::Detail::Orthonormal(basis,false)){
            const auto now=GetTickCount64();
            IdentifyCarriedWrist(carriedWrist,finalizedPlayer,model,reference,rest,now);
            carriedWrist.item.capturedAt=now;
            std::memcpy(carriedWrist.basis,basis,sizeof(basis));
        }else carriedWrist={};
    }
    if(!mirrorSolve&&!mirrorRestoring)if(const auto callback=weaponModelPose.load())callback(model);
    if(finalizedPlayer){
        if(!finalized.context.actionBusy){
            renderTargets.renderSequence=++renderSequence;
            trackedRenderPose=renderTargets;
        }else trackedRenderPose={};
    }
    if(finalizedPlayer&&finalPose) {
        uintptr_t data=0,player=0;
        Context context=finalized.context;
        Skeleton skeleton{};
        if(Read(GameAddress::At(executable,kGameDataRva),data)&&data&&Read(data+0xA40,player)&&
           player==finalizedPlayer&&Gameplay(data,player)&&ReadSkeleton(model,skeleton)) {
            // After ModelSpaceBones the union holds cumulative matrices, not
            // local quaternions. Read each final bone exactly once; composing
            // its ancestor chain here would apply the animation twice.
            Bone ground{};
            std::memcpy(ground.basis,finalized.groundBasis,sizeof(ground.basis));
            std::memcpy(ground.position,finalized.groundPosition,sizeof(ground.position));
            auto finalBone=[&](unsigned index,HandsMath::Transform& world) {
                Bone bone{};HandsMath::Transform pose{};
                if(index>=static_cast<unsigned>(skeleton.count)||!Read(skeleton.bones+index*sizeof(Bone),bone))return false;
                std::memcpy(pose.rotation,bone.basis,sizeof(pose.rotation));
                std::memcpy(pose.position,bone.position,sizeof(pose.position));
                if(!HandsMath::Detail::ValidTransform(pose,false))return false;
                ToWorld(pose,ground,world);return HandsMath::Detail::ValidTransform(world,false);
            };
            HandsMath::Transform head{};
            if(finalBone(skeleton.head,head)&&finalBone(skeleton.wrist[0],context.wrist[0])&&
               finalBone(skeleton.wrist[1],context.wrist[1])) {
                for(unsigned h=0;h<2;++h)if(finalized.active[h]){float error=0;
                    for(unsigned a=0;a<3;++a){const float d=context.wrist[h].position[a]-finalized.worldPosition[h][a];error+=d*d;}
                    wristTargetError[h]=std::sqrt(error);}
                std::memcpy(context.headPosition,head.position,sizeof(context.headPosition));
                for(unsigned h=0;h<2;++h){HandsMath::Transform shoulder{};
                    if(finalBone(skeleton.upper[h],shoulder))std::memcpy(context.shoulderPosition[h],shoulder.position,sizeof(shoulder.position));
                    HandsMath::Transform elbow{};context.elbowValid[h]=finalBone(skeleton.lower[h],elbow);if(context.elbowValid[h])std::memcpy(context.elbowPosition[h],elbow.position,12);}
                finalPose(context,finalPoseUser);
                WeaponModelPose::State roots{};roots.player=static_cast<std::uint32_t>(player);roots.tick=GetTickCount();
                for(unsigned h=0;h<2;++h){HandsMath::Transform item{};
                    if(ReadHeldRenderPose(context,h,roots.ref[h],item)){
                        std::memcpy(roots.basis[h],item.rotation,36);std::memcpy(roots.position[h],item.position,12);}}
                AcquireSRWLockExclusive(&weaponPoseLock);renderedWeapons=roots;ReleaseSRWLockExclusive(&weaponPoseLock);
            }
        }
    }
}

void __fastcall StateFitHook(void* model, void*, const AngelBone* angel) {
    ++calls;
    uintptr_t data = 0, player = 0, playerModel = 0;
    if (inHook || !Read(GameAddress::At(executable,kGameDataRva), data) || !data ||
        !Read(data + 0xA40, player) || !player || !Read(player + 0x6C, playerModel) ||
        playerModel != reinterpret_cast<uintptr_t>(model)) {
        original(model, angel);
        return;
    }
    ++playerCalls;
    lastPlayer = player;
    inHook = true;
    struct ResetHook { ~ResetHook() { inHook = false; } } reset;
    RunPlayer(model, angel, player, data);
}

bool MirrorIdentity(const MirrorBackup& saved){
    uintptr_t data=0,player=0,model=0,bones=0,entryData=0;unsigned count=0,allocated=0;
    // The renderer initializes model+294h from its second palette, after
    // three header matrices and the first (draw-space) palette. Native
    // 46E280 updates these two arrays. Allocation beyond them is rig-specific.
    return saved.player&&Read(GameAddress::At(executable,kGameDataRva),data)&&data&&Read(data+0xA40,player)&&player==saved.player&&
        Read(player+0x6C,model)&&model==saved.model&&Read(model+0x294,bones)&&
        bones==saved.data+saved.count*sizeof(Bone)&&Read(model+0x1FC,count)&&count==saved.count&&
        Read(saved.entry+0x9C,entryData)&&entryData+kRenderPaletteHeader==saved.data&&
        Read(saved.entry+0xA8,allocated)&&allocated==count;
}
bool CaptureRenderBones(MirrorBackup& saved,bool forMirror){
    const auto& frame=trackedRenderPose;
    uintptr_t data=0,player=0,nativePlayer=0,base=0,entry=0,boneData=0;unsigned short id=0;unsigned count=0;
    const bool shield=frame.contactHand>=0;
    const bool shieldView=shield&&!forMirror&&frame.context.cameraMode==1;
    if(!frame.model||(!frame.active[0]&&!frame.active[1])||frame.context.actionBusy||(forMirror&&shield)||
       (frame.context.cameraMode!=2&&!shieldView)||
       GetTickCount64()-frame.capturedAt>100||!Read(GameAddress::At(executable,kGameDataRva),data)||!data||
       !Read(data+0xA40,player)||player!=frame.player||!Read(data+0xA20,nativePlayer)||nativePlayer!=player||
       !Gameplay(data,player)||!Read(player+4,base)||!base||
       !Read(base+0x58,id)||!id||id>=0x8000)return false;
    if(shieldView&&!NativeHostageAction::HeldActor(executable,player,[](auto address,auto& value){return Read(address,value);}))return false;
    using GetDraw=uintptr_t(__cdecl*)();const auto draw=reinterpret_cast<GetDraw>(GameAddress::At(executable,0x684B0))();
    if(!draw||!Read(draw+0x7F70+id*4,entry)||!entry||!Read(entry+0x9C,boneData)||!boneData||
       !Read(entry+0xA8,count)||count<2||count>256)return false;
    saved.applied=false;saved.player=player;saved.model=frame.model;saved.entry=entry;saved.draw=draw;
    saved.data=boneData+kRenderPaletteHeader;saved.count=count;saved.sequence=frame.renderSequence;
    if(forMirror)for(unsigned hand=0;hand<2;++hand)saved.refs[hand]=ActiveHandAttachment(player,hand);
    const auto bytes=kRenderPaletteCount*count*sizeof(Bone);
    if(!MirrorIdentity(saved)||!Writable(saved.data,bytes)||!Read(saved.data,saved.bones.data(),bytes)){
        if(forMirror)++mirrorArmRejected;
        return false;
    }
    return true;
}
bool PrepareArmRanges(const MirrorBackup& saved){
    auto& ranges=renderArmRanges;
    if(ranges.sequence==saved.sequence&&ranges.model==saved.model&&ranges.count)return true;
    Skeleton skeleton{};unsigned char parents[256]{},clavicle[2]{0xFF,0xFF},selected[256]{};
    if(!ReadSkeleton(saved.model,skeleton)||static_cast<unsigned>(skeleton.count)!=saved.count||!Read(skeleton.parents,parents,skeleton.count)||
       !Read(skeleton.lookup+14,clavicle[0])||!Read(skeleton.lookup+20,clavicle[1]))return false;
    for(unsigned h=0;h<2;++h)if(trackedRenderPose.active[h]&&
        (clavicle[h]<=1||clavicle[h]>=skeleton.count||skeleton.upper[h]<=1||skeleton.upper[h]>=skeleton.count||
         parents[skeleton.upper[h]]!=clavicle[h]))return false;
    for(unsigned i=1;i<saved.count;++i){
        if(parents[i]>=i)return false;
        selected[i]=selected[parents[i]]||
            (trackedRenderPose.active[0]&&i==clavicle[0])||(trackedRenderPose.active[1]&&i==clavicle[1]);
    }
    ranges.sequence=saved.sequence;ranges.model=saved.model;ranges.count=0;
    for(unsigned i=1;i<saved.count;){
        if(!selected[i]){++i;continue;}
        const unsigned begin=i++;
        while(i<saved.count&&selected[i])++i;
        ranges.runs[ranges.count++]={begin,i};
    }
    return ranges.count!=0;
}
bool ApplyArmPalette(const MirrorBackup& saved){
    const auto bytes=kRenderPaletteCount*saved.count*sizeof(Bone);
    if(saved.sequence!=trackedRenderPose.renderSequence||!MirrorIdentity(saved)||!Writable(saved.data,bytes)||
       !PrepareArmRanges(saved))return false;
    for(unsigned palette=0;palette<kRenderPaletteCount;++palette)for(unsigned run=0;run<renderArmRanges.count;++run){
        const auto range=renderArmRanges.runs[run];
        const auto offset=(palette*saved.count+range.begin)*sizeof(Bone);
        std::memcpy(reinterpret_cast<void*>(saved.data+offset),saved.bones.data()+offset,(range.end-range.begin)*sizeof(Bone));
    }
    using Attached=bool(__thiscall*)(void*,void*,bool);
    reinterpret_cast<Attached>(GameAddress::At(executable,0x74530))(reinterpret_cast<void*>(saved.draw),reinterpret_cast<void*>(saved.entry),true);
    return true;
}
void TrackedFirstPersonBones(int enable){
    // Native 46E280 rewrites the spine and moves its descendants. Preserve
    // the tracked arms already solved from the native shoulders and live eye.
    const bool shield=trackedRenderPose.contactHand>=0;
    if(!(mirrorArmReach.load()||trackedRenderPose.context.trackedView.valid||shield)){
        originalFirstPersonBones(enable);return;
    }
    int nativeState=-1;
    if(!Read(GameAddress::At(executable,0x4EBE50),nativeState)||nativeState==(enable?1:0)){
        originalFirstPersonBones(enable);return;
    }
    MirrorBackup saved;
    const bool keep=trackedHands.load()&&!mirrorRestoring&&CaptureRenderBones(saved,false);
    originalFirstPersonBones(enable);
    if(keep&&ApplyArmPalette(saved)){
        ++armRenderRestores;
        if(shield)++shieldArmRenderRestores;
    }else{
        if(keep)++armRenderRejected;
        if(shield)++shieldArmRenderMisses;
    }
}
void RestoreMirrorBones(){
    if(!mirrorBackup.applied)return;
    mirrorBackup.applied=false;
    if(ApplyArmPalette(mirrorBackup))++mirrorArmRestores;
    else ++mirrorArmRejected;
}
bool ReflectedBoneDraw(){
    return GameLayout::ReflectedDraw(boneDrawRenderer,[](auto at,auto& value){return Read(at,value);});
}
void __cdecl FirstPersonBonesHook(int enable){
    if(enable&&mirrorBackup.applied){
        // Execute native skin state exactly once. It owns the torso/head;
        // only our draw-time arm subtrees have to be put back afterwards.
        mirrorRestoring=true;originalFirstPersonBones(enable);mirrorRestoring=false;
        RestoreMirrorBones();return;
    }
    if(enable||!drawDepth||!trackedHands.load()||!mirrorArmReach.load()||mirrorRestoring){TrackedFirstPersonBones(enable);return;}
    if(!ReflectedBoneDraw()){
        RestoreMirrorBones();
        TrackedFirstPersonBones(enable);return;
    }
    if(mirrorBackup.applied){originalFirstPersonBones(enable);return;}
    int nativeState=-1;
    if(!Read(GameAddress::At(executable,0x4EBE50),nativeState)||(nativeState!=0&&nativeState!=1)){originalFirstPersonBones(enable);return;}
    if(!CaptureRenderBones(mirrorBackup,true)){TrackedFirstPersonBones(enable);return;}
    const bool cached=worldArmPalette.applied&&worldArmPalette.sequence==mirrorBackup.sequence&&
        worldArmPalette.model==mirrorBackup.model&&worldArmPalette.data==mirrorBackup.data&&
        !std::memcmp(worldArmPalette.refs,mirrorBackup.refs,sizeof(mirrorBackup.refs));
    if(cached||!nativeState){
        // A single evaluated arm pose serves all world batches of this
        // tracked frame. The engine still converts its torso and head.
        originalFirstPersonBones(enable);
        mirrorBackup.applied=(cached&&ApplyArmPalette(worldArmPalette))||nativeState!=0;
        return;
    }
    worldArmPalette.applied=false;
    mirrorPoseApplied=false;
    mirrorSolve=true;originalFirstPersonBones(enable);mirrorSolve=false;
    mirrorBackup.applied=mirrorPoseApplied;
    if(mirrorPoseApplied)worldArmPalette.applied=CaptureRenderBones(worldArmPalette,true);
}
void __cdecl MirrorBoneRender(int enable,CameraBones::Convert next){
    originalFirstPersonBones=next;
    FirstPersonBonesHook(enable);
}
void __fastcall DrawCommandsHook(void* draw,void*,void* renderer){
    const auto prior=boneDrawRenderer;
    boneDrawRenderer=reinterpret_cast<std::uintptr_t>(renderer);
    ++drawDepth;originalDrawCommands(draw,renderer);--drawDepth;
    boneDrawRenderer=prior;
    if(!drawDepth)RestoreMirrorBones();
}
bool InstallMirrorHooks(CameraBones::Register registerRender){
    const unsigned char draw[]{0x6A,0xFF,0x68,0x14,0xE5,0x72,0,0x64,0xA1,0,0,0,0};
    const unsigned char get[]{0xA1,0x20,8,0x82,0,0x8B,0x88,0x7C,9,0,0,0x8B,0x11,0xFF,0x62,0x20};
    const unsigned char attach[]{0x81,0xEC,0x7C,1,0,0,0x53,0x55,0x56,0x57};
    unsigned char bytes[32]{};
    for(const auto test:{std::pair<uintptr_t,std::pair<const unsigned char*,SIZE_T>>{0x684B0,{get,sizeof(get)}},
         {0x74530,{attach,sizeof(attach)}}})
        if(!Read(GameAddress::At(executable,test.first),bytes,test.second.second)||!GameSignature::Match(test.first,bytes,test.second.first,test.second.second))return false;
    // AnimDone and native attachment queries also switch the player palette
    // outside the draw hook. Leave world IK opt-in and keep first-person
    // preservation active on the camera-owned conversion path.
    if(!mirrorArmReach.load())return registerRender(CameraBones::Version,MirrorBoneRender);
    auto* drawAt=reinterpret_cast<void*>(GameAddress::At(executable,0xB0AF0));
    if(!Read(reinterpret_cast<std::uintptr_t>(drawAt),bytes,sizeof(draw))||!GameSignature::Match(0xB0AF0,bytes,draw,sizeof(draw)))return false;
    if(MH_CreateHook(drawAt,reinterpret_cast<void*>(&DrawCommandsHook),reinterpret_cast<void**>(&originalDrawCommands))!=MH_OK)return false;
    if(MH_EnableHook(drawAt)==MH_OK&&registerRender(CameraBones::Version,MirrorBoneRender))return true;
    MH_DisableHook(drawAt);MH_RemoveHook(drawAt);originalDrawCommands=nullptr;return false;
}

} // namespace

bool ReadTraversalPose(std::uintptr_t player,unsigned movement,float eyeOffset[3],float facing[3]){
    std::uintptr_t model=0;
    if(!player||!eyeOffset||!facing||traversalPose.player!=player||traversalPose.movement!=movement||
       GetTickCount()-traversalPose.tick>100||!Read(player+0x6C,model)||model!=traversalPose.model)return false;
    std::memcpy(eyeOffset,traversalPose.eyeOffset,12);
    std::memcpy(facing,traversalPose.facing,12);
    return true;
}

void SetCaptivePoseCallback(CaptivePoseFn callback){captivePose=callback;}
void SetCaptiveAnimationCallback(CaptiveAnimation::Read callback){captiveAnimation=callback;}
void SetImpactAnimationCallback(CaptiveAnimation::ReadOverlay callback){impactAnimation=callback;}

void PublishVisualShoulders(uintptr_t who,const float world[2][3],int contactHand) {
    if(!who||!HandsMath::Detail::Finite(world[0],3)||!HandsMath::Detail::Finite(world[1],3))return;
    shoulderPlayer=who;shoulderContact=contactHand;std::memcpy(visualShoulder,world,sizeof(visualShoulder));
}
void PublishTrackingView(std::uintptr_t player,const VROptions::PlayerView& view,float buttonCrouchScale,float torsoSight){
    trackingViewPlayer=player;trackingView=view;
    trackingButtonCrouchScale=view.eyeDrop>.001f?buttonCrouchScale:0;
    trackingTorsoSight=torsoSight;
}
void ConfigureHostageArmOffset(float units) {
    hostageArmOffset=std::isfinite(units)&&units>=0&&units<=750?units:0;
}
void ConfigureNativeArmReach(bool enabled){nativeArmReach=enabled;}
void ConfigureFirstPersonReach(bool enabled){firstPersonReach=enabled;}
void PublishCoupledGrip(uintptr_t player){coupledGripPlayer=player;}
void ConfigureReach(float maximumStretch,float trackedLengthScale) {
    trackedArmScale=std::isfinite(trackedLengthScale)?std::clamp(trackedLengthScale,.85f,1.f):1.f;
    maximumArmStretch=std::isfinite(maximumStretch)&&maximumStretch>=1&&maximumStretch<=1.25f?maximumStretch:1;
}
void ConfigureTrackedHands(bool enabled){trackedHands=enabled;}
void ConfigureMirrorArmReach(bool enabled){mirrorArmReach=enabled;}
void ConfigureCrouchTorso(bool enabled,float fullHeight,float hysteresis) {
    uprightCrouchTorso=enabled;fullCrouchHeight=fullHeight;crouchHysteresis=hysteresis;
}
void PublishHeadHeight(float height,bool valid,std::uint32_t tick) {
    trackedHeadHeight=height;headHeightTick=valid?tick:0;
}

bool Install(uintptr_t exeBase, TargetFn target, void* user) {
    if (installed || !exeBase || !target) return false;
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS32 nt{};
    unsigned char signature[sizeof(kStateFitSignature)]{};
    unsigned char rootMatSignature[sizeof(kRootMatSignature)]{};
    unsigned char modelSpaceSignature[sizeof(kModelSpaceSignature)]{};
    if (!Read(exeBase, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
        !Read(exeBase + dos.e_lfanew, nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        !GameProfile::HeaderMatches(nt) ||
        !Read(GameAddress::At(exeBase,kStateFitRva), signature, sizeof(signature)) ||
        !GameSignature::Match(kStateFitRva,signature,kStateFitSignature,sizeof(signature)) ||
        !Read(GameAddress::At(exeBase,kRootMatRva), rootMatSignature, sizeof(rootMatSignature)) ||
        !GameSignature::Match(kRootMatRva,rootMatSignature,kRootMatSignature,sizeof(rootMatSignature)) ||
        !Read(GameAddress::At(exeBase,kModelSpaceRva), modelSpaceSignature, sizeof(modelSpaceSignature)) ||
        !GameSignature::Match(kModelSpaceRva,modelSpaceSignature,kModelSpaceSignature,sizeof(modelSpaceSignature))) return false;

    executable = exeBase;
    produceTarget = target;
    producerUser = user;
    void* entry = reinterpret_cast<void*>(GameAddress::At(exeBase,kStateFitRva));
    void* lateEntry = reinterpret_cast<void*>(GameAddress::At(exeBase,kModelSpaceRva));
    if (MH_CreateHook(entry, reinterpret_cast<void*>(&StateFitHook), reinterpret_cast<void**>(&original)) != MH_OK) return false;
    if (MH_CreateHook(lateEntry, reinterpret_cast<void*>(&ModelSpaceHook),
                      reinterpret_cast<void**>(&originalModelSpace)) != MH_OK) {
        MH_RemoveHook(entry);
        original = nullptr;
        return false;
    }
    if (MH_EnableHook(lateEntry) != MH_OK || MH_EnableHook(entry) != MH_OK) {
        MH_DisableHook(lateEntry);
        MH_RemoveHook(lateEntry);
        MH_RemoveHook(entry);
        original = nullptr;
        originalModelSpace = nullptr;
        return false;
    }
    InstallLiftActorPalette();
    installed = true;
    return true;
}

bool ConnectMirrorHooks(CameraBones::Register registerRender){
    if(mirrorHooksReady.load())return true;
    if(!installed.load()||(!trackedHands.load()&&!mirrorArmReach.load())||!registerRender)return false;
    mirrorHooksReady=InstallMirrorHooks(registerRender);
    return mirrorHooksReady.load();
}

Stats Snapshot() {
    return {installed.load(), calls.load(), playerCalls.load(), {applied[0].load(), applied[1].load()},
            {orientationApplied[0].load(), orientationApplied[1].load()},
            contextRejected.load(), lateCalls.load(), orientationRejected.load(),
            {armSolved[0].load(), armSolved[1].load()}, {armRejected[0].load(), armRejected[1].load()},
            {reachClamped[0].load(), reachClamped[1].load()},
            skipped.load(), lastPlayer.load(),torsoUprightApplied.load(),torsoUprightRejected.load(),captiveFiltered.load(),captiveMirrored.load(),captiveMirrorRejected.load(),
            {armRootAdjusted[0].load(),armRootAdjusted[1].load()},{wristTargetError[0].load(),wristTargetError[1].load()},
            mirrorHooksReady.load(),mirrorArmPoses.load(),mirrorArmRestores.load(),mirrorArmRejected.load(),
            armRenderRestores.load(),armRenderRejected.load(),shieldArmRenderRestores.load(),shieldArmRenderMisses.load()};
}

void SetFinalPoseCallback(FinalPoseFn callback,void* user) {
    finalPoseUser=user;finalPose=callback;
}
void SetWeaponModelPoseCallback(WeaponModelPose::Callback callback){weaponModelPose=callback;}
bool ReadWeaponModelPose(WeaponModelPose::State* state){
    if(!state||state->bytes!=sizeof(*state)||state->version!=WeaponModelPose::Version)return false;
    AcquireSRWLockShared(&weaponPoseLock);*state=renderedWeapons;ReleaseSRWLockShared(&weaponPoseLock);
    return state->player&&GetTickCount()-state->tick<=100;
}
bool ReadMagazinePalm(std::uintptr_t player,unsigned hand,float point[3]){
    if(hand>1||!point)return false;
    std::uintptr_t model=0,rest=0;
    if(!Read(player+0x6C,model)||!model||!Read(model+4,rest)||!rest)return false;
    struct PalmCache {std::uintptr_t model=0,rest=0;float point[3]{};bool valid=false;};
    static thread_local PalmCache cache[2];
    auto& sample=cache[hand];
    if(sample.model!=model||sample.rest!=rest){
        Skeleton skeleton{};
        if(!ReadSkeleton(model,skeleton))return false;
        sample={};sample.model=model;sample.rest=rest;
        unsigned char seen[256]{};
        float knuckles[3]{};
        unsigned count=0;
        for(unsigned id=26;id<=55;++id){
            unsigned char bone=0,parent=0;
            AngelBone bind{};
            if(!Read(skeleton.lookup+id,bone)||bone<=1||bone>=skeleton.count||seen[bone]||
                !Read(skeleton.parents+bone,parent)||parent!=skeleton.wrist[hand]||
                !Read(rest+bone*sizeof(AngelBone),bind)||!HandsMath::Detail::Finite(bind.position,3))continue;
            seen[bone]=1;
            const float length=Length(bind.position);
            if(length<6||length>15||bind.position[0]<.85f*length)continue;
            for(unsigned a=0;a<3;++a)knuckles[a]+=bind.position[a];
            ++count;
        }
        if(count>=3){
            // Local +X extends to the knuckles, +Z faces the object.
            sample.point[0]=std::clamp(.78f*knuckles[0]/count,6.f,9.5f);
            sample.point[1]=knuckles[1]/count;
            sample.point[2]=std::clamp(knuckles[2]/count+1.35f,1.f,2.4f);
            sample.valid=true;
        }
    }
    if(sample.valid)std::memcpy(point,sample.point,sizeof(sample.point));
    return sample.valid;
}
bool ReadCartridgePinch(std::uintptr_t player,unsigned hand,float point[3]){
    if(hand>1||!point)return false;
    std::uintptr_t model=0,rest=0;
    Skeleton rig{};
    if(!Read(player+0x6C,model)||!model||!Read(model+4,rest)||!rest||!ReadSkeleton(model,rig))return false;
    struct PinchBones {
        std::uintptr_t model=0,rest=0;
        unsigned tips[2]{},parents[2]{};
    };
    static thread_local PinchBones cache[2];
    auto& sample=cache[hand];
    if(sample.model!=model||sample.rest!=rest){
        sample={model,rest,{},{}};
        const unsigned wrist=rig.wrist[hand];
        const float side=hand?1.f:-1.f;
        unsigned thumb=0,index=0,bones[30]{};
        float thumbSide=0,indexSide=-1e3f;
        for(unsigned id=26;id<=55;++id){
            unsigned char bone=0,parent=0;
            AngelBone bind{};
            if(!Read(rig.lookup+id,bone)||bone<=1||bone>=rig.count)continue;
            bones[id-26]=bone;
            if(!Read(rig.parents+bone,parent)||parent!=wrist||
               !Read(rest+bone*sizeof(AngelBone),bind)||!HandsMath::Detail::Finite(bind.position,3))continue;
            const float length=Length(bind.position),lateral=side*bind.position[1];
            if(length<1.f||length>15.f)continue;
            if(lateral>.3f*length&&std::fabs(bind.position[0])<.85f*length){
                if(lateral>thumbSide){thumbSide=lateral;thumb=bone;}
            }else if(bind.position[0]>.85f*length&&lateral>indexSide){
                indexSide=lateral;index=bone;
            }
        }
        if(thumb&&index){
            const unsigned roots[]{thumb,index};
            unsigned longest[2]{};
            for(const auto bone:bones){
                if(!bone)continue;
                unsigned current=bone,depth=0;
                unsigned char tipParent=0;
                if(!Read(rig.parents+bone,tipParent))continue;
                while(current>wrist&&depth<3){
                    for(unsigned f=0;f<2;++f)if(current==roots[f]&&depth>longest[f]){
                        longest[f]=depth;sample.tips[f]=bone;sample.parents[f]=tipParent;
                    }
                    unsigned char parent=0;
                    if(!Read(rig.parents+current,parent)||parent>=current)break;
                    current=parent;++depth;
                }
            }
        }
    }
    if(!sample.tips[0]||!sample.tips[1])return false;
    Bone wrist{},tip{},joint{};
    if(!Read(rig.bones+rig.wrist[hand]*sizeof(Bone),wrist)||
       !HandsMath::Detail::Orthonormal(wrist.basis,false)||!HandsMath::Detail::Finite(wrist.position,3))return false;
    float middle[3]{};
    for(unsigned f=0;f<2;++f){
        if(sample.tips[f]>=unsigned(rig.count)||sample.parents[f]>=unsigned(rig.count)||
           !Read(rig.bones+sample.tips[f]*sizeof(Bone),tip)||!Read(rig.bones+sample.parents[f]*sizeof(Bone),joint))return false;
        float segment[3]{};
        for(unsigned a=0;a<3;++a)segment[a]=tip.position[a]-joint.position[a];
        const float length=Length(segment);
        if(!std::isfinite(length)||length<.05f||length>8.f)return false;
        for(unsigned a=0;a<3;++a)middle[a]+=.5f*(tip.position[a]-wrist.position[a]+.35f*segment[a]);
    }
    for(unsigned axis=0;axis<3;++axis){
        point[axis]=0;
        for(unsigned a=0;a<3;++a)point[axis]+=middle[a]*wrist.basis[(2-axis)*3+a];
    }
    const float length=Length(point);
    return std::isfinite(length)&&length>=3.f&&length<=18.f&&point[0]>1.5f;
}
bool ReadHeldRenderPose(const Context& context,unsigned hand,std::uint32_t& reference,HandsMath::Transform& output) {
    reference=0;output={};
    if(hand>1||!context.player||context.actionBusy)return false;
    const auto ref=ActiveHandAttachment(context.player,hand);
    const auto boneId=hand?31u:32u;
    uintptr_t model=0;unsigned char index=0;
    RegisteredAttachment attachment{};
    Skeleton skeleton{};float correction[9]{};
    if(!ref||!Read(context.player+0x6C,model)||!model||!ReadSkeleton(model,skeleton)||
       !ReadHandAttachment(context.player,hand,ref,attachment)||
       !Read(skeleton.lookup+58+hand,index)||index<=1||index>=skeleton.count||
       !AttacherConversion(context.player,skeleton,hand,boneId,correction))return false;
    Bone bone{},ground{};HandsMath::Transform item{};
    if(!Read(skeleton.bones+index*sizeof(Bone),bone)||
       !HandsMath::Detail::Orthonormal(bone.basis,false)||!HandsMath::Detail::Finite(bone.position,3))return false;
    // GetIKBone 46EA10 applies the primitive's inverse bind correction to
    // rotation only. Position is the final model-space attacher position.
    ComposeAttachment(bone,correction,attachment,item);
    std::memcpy(ground.basis,context.bodyBasis,sizeof(ground.basis));
    for(unsigned a=0;a<3;++a){ground.basis[a]=-ground.basis[a];ground.basis[6+a]=-ground.basis[6+a];}
    std::memcpy(ground.position,context.bodyPosition,sizeof(ground.position));
    if(!HandsMath::Detail::Orthonormal(ground.basis,false)||!HandsMath::Detail::Finite(ground.position,3))return false;
    ToWorld(item,ground,output);
    if(!HandsMath::Detail::ValidTransform(output,false))return false;
    reference=ref;return true;
}
void SetGripCalibrationCallbacks(AttachmentPoseFn attachment,GripPoseFn pose,void* user){
    attachmentPose=attachment;gripPose=pose;calibrationUser=user;
}

void SetAttachmentOffsetCallback(AttachmentOffsetFn callback,void* user) {
    attachmentOffsetUser=user;attachmentOffset=callback;
}

bool InputAllowed() {
    uintptr_t data = 0, player = 0;
    return installed.load() && Read(GameAddress::At(executable,kGameDataRva), data) && data &&
        Read(data+0xA40, player) && player && Gameplay(data, player,true);
}

NativeControlState ReadNativeControlState() {
    NativeControlState out{};
    uintptr_t data=0,player=0,controller=0,manager=0,action=0;unsigned char forced=0;
    if(!installed.load()||!Read(GameAddress::At(executable,kGameDataRva),data)||!data||
       !Read(data+0xA40,player)||!player||!Read(player+0xB50,controller)||!controller||
       !Read(controller+0xD0,out.cameraMode)||!Read(player+0xFF5,forced)||
       !Read(player+0x17C,manager)||(manager&&(!Read(manager+4,action)||(action&&!Read(action+4,out.action)))))return out;
    out.known=true;out.player=player;out.forcedCamera=forced!=0;
    unsigned char toggle=0;out.firstPersonAllowed=Read(player+0x104D,toggle)&&toggle!=0;
    uintptr_t system=0,engine=0;
    if(Read(GameAddress::At(executable,kSysInterfaceRva),system)&&system&&Read(system+GameLayout::SystemEngineOffset(),engine)&&engine)Read(engine+0x90,out.scene);
    // Use the same verified ownership as the observer camera, including the
    // observation strategy and balcony jump. All retain authored stick axes.
    const auto read=[](uintptr_t at,auto& value){return Read(at,value);};
    out.containerDisposal=NativeTraversalMovement::ContainerDisposal(executable,player,action,out.action,read);
    out.traversal=FinisherView::Traversal(executable,data,player,read)!=0;
    out.movement=NativeTraversalMovement::Read(executable,player,read);
    out.movementTraversal=out.movement!=NativeTraversalMovement::Kind::None;return out;
}

bool CutsceneAllowed() {
    const auto state=ScreenState();return state.mode==GameUI::Mode::Movie||state.mode==GameUI::Mode::Scripted;
}
GameUI::State ScreenState() {
    if(!installed.load())return {};
    return GameUI::Inspect(executable,[](uintptr_t address,auto& value){return Read(address,value);});
}
void PublishGrip(float left,float right,std::uint32_t tick) {
    const float values[2]={left,right};
    for(unsigned hand=0;hand<2;++hand)gripAmount[hand]=std::isfinite(values[hand])?
        std::max(0.f,std::min(1.f,values[hand])):0.f;
    gripTick=tick;
}
void PublishTriggers(float left,float right){
    const float values[2]{left,right};
    for(unsigned h=0;h<2;++h)triggerAmount[h]=std::isfinite(values[h])?std::clamp(values[h],0.f,1.f):0.f;
}
#if defined(HANDS_GAME_TEST)
bool LowerLiftRenderPaletteForTest(uintptr_t model,float weight){
    Skeleton rig{};
    return ReadSkeleton(model,rig)&&LowerLiftRenderPalette(rig,weight);
}
void StereoFrameForTest(StereoPose::Frame frame){testStereo=frame;}
void MirrorFirstPersonForTest(int enable){FirstPersonBonesHook(enable);}
void MirrorDrawForTest(void(__cdecl* fp)(int),void(__thiscall* draw)(void*,void*),bool useMirror,bool reflected){
    originalFirstPersonBones=fp;originalDrawCommands=draw;mirrorArmReach=useMirror;
    alignas(unsigned) unsigned char renderer[0x1350]{};
    const unsigned flags=reflected?1u:0u;
    std::memcpy(renderer+0x1330,&flags,sizeof(flags));
    DrawCommandsHook(nullptr,nullptr,renderer);
}
bool LocalBonesForTest(uintptr_t model){
    Skeleton s{};if(!ReadSkeleton(model,s))return false;
    for(int i=s.count-1;i>=1;--i){unsigned char parent=0;Bone b{},p{};float local[9]{},q[4]{},delta[3]{},position[3]{};
        if(!Read(s.bones+i*sizeof(Bone),b)||!Read(s.parents+i,parent)||parent>=i||!Read(s.bones+parent*sizeof(Bone),p))return false;
        if(i==1)std::memcpy(local,b.basis,36);else{
            InverseBasis(b.basis,p.basis,local);
            for(unsigned a=0;a<3;++a)delta[a]=b.position[a]-p.position[a];
            InverseVector(delta,p.basis,position);std::memcpy(b.position,position,12);
        }
        if(!BasisQuaternion(local,q))return false;
        std::memcpy(b.basis,q,16);std::memcpy(reinterpret_cast<void*>(s.bones+i*sizeof(Bone)),&b,sizeof(b));
    }
    return true;
}
bool UprightTorsoForTest(uintptr_t model) {
    Skeleton skeleton{};return ReadSkeleton(model,skeleton)&&UprightTorso(model,skeleton);
}
bool CurlFingersForTest(uintptr_t model,int hand,float amount) {
    Skeleton skeleton{};if(hand<0||hand>1||!ReadSkeleton(model,skeleton))return false;
    FingerBind bind(model,skeleton);CurlFingers(bind,hand,amount);return true;
}
bool WeaponFingersForTest(uintptr_t model,int hand,float trigger){
    Skeleton skeleton{};if(hand<0||hand>1||!ReadSkeleton(model,skeleton))return false;
    FingerBind bind(model,skeleton);CurlFingers(bind,hand,.65f,true,trigger);return true;
}
void UpdateSleeveHelpersForTest(uintptr_t player,uintptr_t model,int hand){
    Skeleton skeleton{};if(hand>=0&&hand<2&&ReadSkeleton(model,skeleton))UpdateSleeveHelpers(player,model,skeleton,hand);
}
#endif
bool MenuAllowed() {
    return ScreenState().mode==GameUI::Mode::Menu;
}

} // namespace HandsGame
