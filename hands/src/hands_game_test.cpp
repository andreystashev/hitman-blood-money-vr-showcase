#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include "MinHook.h"
#include "hands_game.hpp"
#include "hands_captive_pose.hpp"
#include "../../src/gameplay_camera_fixture.hpp"
#include "hands_aim.hpp"

static_assert(sizeof(void*) == 4, "Hands hook ABI tests require x86");

namespace {

void Require(bool condition, const char* message) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", message); std::exit(1); }
}

struct Angel { float q[4]; float p[3]; };
struct Bone { float basis[9]; float p[3]; };
struct Prefix { float p[3]; float weight; };
constexpr float glacierIdentity[9] = {0,0,1, 0,1,0, 1,0,0};
constexpr uintptr_t targetOffsets[2] = {0x15C, 0x184};

void QuaternionVector(const float quaternion[4], const float input[3], float output[3]) {
    // Independent cross-product reference: v' = v + 2*w*(q x v) +
    // 2*(q x (q x v)). It intentionally does not reuse backend matrix formulas.
    const float cross[3] = {
        quaternion[1]*input[2]-quaternion[2]*input[1],
        quaternion[2]*input[0]-quaternion[0]*input[2],
        quaternion[0]*input[1]-quaternion[1]*input[0]
    };
    const float second[3] = {
        quaternion[1]*cross[2]-quaternion[2]*cross[1],
        quaternion[2]*cross[0]-quaternion[0]*cross[2],
        quaternion[0]*cross[1]-quaternion[1]*cross[0]
    };
    for (int axis = 0; axis < 3; ++axis)
        output[axis] = input[axis]+2*quaternion[3]*cross[axis]+2*second[axis];
}

void ReferenceBasis(const float quaternion[4], float output[9]) {
    for (int row = 0; row < 3; ++row) {
        float axis[3]{};
        axis[2-row] = 1;
        QuaternionVector(quaternion, axis, output+row*3);
    }
}

void ReferenceCompose(const float child[9], const float parent[9], float output[9]) {
    float result[9]{};
    for (int row = 0; row < 3; ++row)
        for (int axis = 0; axis < 3; ++axis)
            for (int component = 0; component < 3; ++component)
                result[row*3+axis] += child[row*3+component]*parent[(2-component)*3+axis];
    std::memcpy(output, result, sizeof(result));
}

bool SameBasis(const float left[9], const float right[9]) {
    for (int component = 0; component < 9; ++component)
        if (std::fabs(left[component]-right[component]) > .002f) return false;
    return true;
}

HandsMath::Transform NativeLocalWorld(const std::array<Bone,60>& bones,const std::array<unsigned char,60>& parents,unsigned index) {
    HandsMath::Transform pose[60]{};std::memcpy(pose[0].rotation,glacierIdentity,sizeof(glacierIdentity));
    for(unsigned i=1;i<=index;++i){float local[9]{};ReferenceBasis(bones[i].basis,local);
        ReferenceCompose(local,pose[parents[i]].rotation,pose[i].rotation);
        for(unsigned a=0;a<3;++a){pose[i].position[a]=pose[parents[i]].position[a];
            for(unsigned c=0;c<3;++c)pose[i].position[a]+=bones[i].p[c]*pose[parents[i]].rotation[(2-c)*3+a];}}
    HandsMath::Transform world{};ReferenceCompose(pose[index].rotation,bones[0].basis,world.rotation);
    for(unsigned a=0;a<3;++a){world.position[a]=bones[0].p[a];
        for(unsigned c=0;c<3;++c)world.position[a]+=pose[index].position[c]*bones[0].basis[(2-c)*3+a];}
    return world;
}

template<class T> void Put(void* base, uintptr_t offset, const T& value) {
    std::memcpy(static_cast<unsigned char*>(base) + offset, &value, sizeof(value));
}
void Pointer(void* base, uintptr_t offset, const void* value) {
    Put(base, offset, reinterpret_cast<uintptr_t>(value));
}
template<class T>T Get(const void* base,uintptr_t offset){T value{};std::memcpy(&value,static_cast<const unsigned char*>(base)+offset,sizeof(value));return value;}

struct Fixture {
    unsigned char* executable = nullptr;
    std::array<unsigned char, 0x6A88> data{};
    std::array<unsigned char, 0x1600> player{};
    std::array<std::array<unsigned char,0x200>,2> weapon{};
    std::array<unsigned char, 0x2A4> model{}, npcModel{};
    std::array<unsigned char, 0x328> modifier{};
    std::array<unsigned char, 0x23C> ragdoll{};
    std::array<unsigned char, 0xBC> sys{};
    std::array<unsigned char, 0xBD> engine{};
    std::array<unsigned char, 8> menu{}, camera{}, cameraGeom{};
    std::array<unsigned char,0x70> actorGeom{};
    std::array<unsigned char,0x98> primitive{};
    std::array<unsigned char,8> primitiveProperties{};
    std::array<unsigned char,0x18> primitiveBoneProperties{};
    std::array<unsigned char,60> primitiveLookup{};
    std::array<std::array<float,9>,60> conversion{};
    std::array<unsigned char, 0x400> gui{};
    std::array<unsigned char, 0x100> topWindow{};
    std::array<unsigned char, 60> lookup{};
    std::array<unsigned char, 60> parents{};
    std::array<Bone, 60> bones{};
    std::array<std::array<float, 4>, 60> animationQuat{};
    std::array<std::array<float, 3>, 60> animationPosition{};
    std::array<Angel,60> immutablePose{};
    std::array<float, 104> state{};
    Angel solved{{0,0,0,1}, {1,2,3}};
    Prefix observed[4][2]{};
    int nativeCalls = 0, producerCalls = 0, modelSpaceCalls = 0, npcModelSpaceCalls=0, finalPoseCalls=0;
    float finalGroundBasis[9]{}, finalGroundPosition[3]{};
    HandsGame::Context finalContext{};
    bool want[2] = {true, true}, callbackAccepts = true, zeroDelta = false;
    bool rotate = false,expectHostageRoots=false,virtualOrigins=false,buttonView=false;float desiredShoulder[2][3]{};int contactHand=-1;
    float buttonEyeY=0,buttonEyeDrop=0;
    float expectedWristBasis[2][9]{}, desiredBasis[2][9]{};
    float cameraBasis[9] = {0,0,1, 0,1,0, 1,0,0};
    float expectedHead[3]{}, expectedShoulder[2][3]{}, desiredPosition[2][3]{};
    bool absoluteTarget = false;
    float customTarget[2][3]{};
    float expectedArmStretch[2]={1,1};
    float desiredRotation[4] = {0.70710677f,0,0,0.70710677f};
    bool heldWeapons = false;
    int propType[2]{-1,-1};
    unsigned shoulderTravelMask=0;
    bool climbingAttachmentExpected=false;
    float gripOffset[3]{},expectedGripOffset[3]{};
    unsigned attachmentQueries=0;
    float attachmentForward[3] = {.6f,0,.8f}, attachmentUp[3] = {0,1,0};
    float expectedAim[3]{}, expectedAimUp[3]{};
    float lateWristQuat[2][4]{};
    float expected[2][3] = {{1021,2042,3033}, {981,2042,3033}};

    GameplayCameraFixture cameraControl;
    Fixture() {
        executable = static_cast<unsigned char*>(VirtualAlloc(nullptr, 0x5C0000,
            MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        Require(executable != nullptr, "allocate synthetic executable");
        IMAGE_DOS_HEADER dos{}; dos.e_magic = IMAGE_DOS_SIGNATURE; dos.e_lfanew = 0x100;
        IMAGE_NT_HEADERS32 nt{}; nt.Signature = IMAGE_NT_SIGNATURE;
        nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
        nt.FileHeader.TimeDateStamp = 0x4492B845;
        nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
        nt.OptionalHeader.ImageBase = 0x400000;
        nt.OptionalHeader.SizeOfImage = 0x5C0000;
        Put(executable, 0, dos); Put(executable, 0x100, nt);
        Pointer(executable, 0x42083C, data.data()); Pointer(executable, 0x420820, sys.data());
        Pointer(data.data(), 0xA40, player.data()); Pointer(data.data(), 0xA1C, menu.data());
        Pointer(data.data(), 0x6978, camera.data()); Pointer(menu.data(), 4, gui.data());
        cameraControl.Init(executable,data.data(),player.data(),camera.data());
        player[0x104D]=1; // Ordinary gameplay permits switching to engine FPS.
        Pointer(sys.data(), 0xB8, engine.data()); Pointer(camera.data(), 4, cameraGeom.data());
        Pointer(player.data(), 0x6C, model.data()); Pointer(player.data(), 0x84, modifier.data());
        Pointer(player.data(),4,actorGeom.data());
        auto primitiveHandle = [](const void* address) {
            const uintptr_t value = reinterpret_cast<uintptr_t>(address);
            Require(value < 0x80000000,"fixture primitive direct pointer can be tagged");
            return static_cast<unsigned>(value)|0x80000000u;
        };
        Put(actorGeom.data(),0x68,primitiveHandle(primitive.data()));
        Put(primitive.data(),2,static_cast<unsigned short>(7)); primitive[0xC] = 1;
        Put(primitive.data(),0x10,primitiveHandle(primitiveProperties.data()));
        Put(primitiveProperties.data(),4,primitiveHandle(primitiveBoneProperties.data()));
        Put(primitiveBoneProperties.data(),0x10,primitiveHandle(conversion.data()));
        Put(primitiveBoneProperties.data(),0x14,primitiveHandle(primitiveLookup.data()));
        Pointer(model.data(), 0xC, lookup.data()); Pointer(model.data(), 0x294, bones.data());
        Pointer(model.data(), 4, immutablePose.data());
        Pointer(model.data(), 0x10, parents.data());
        Pointer(model.data(), 0x298, state.data()); Put(model.data(), 0x1FC, int{60});
        for (unsigned char i = 0; i < lookup.size(); ++i) lookup[i] = i;
        lookup[56] = 0; lookup[0] = 1;
        primitiveLookup.fill(255); primitiveLookup[32] = 58; primitiveLookup[31] = 59;
        for (auto& matrix : conversion) std::memcpy(matrix.data(),glacierIdentity,sizeof(glacierIdentity));
        parents.fill(1); parents[0] = 0; parents[1] = 0;
        parents[2] = 1; parents[3] = 2; parents[4] = 3;
        parents[14] = 4; parents[15] = 14; parents[16] = 15; parents[17] = 16;
        parents[20] = 4; parents[21] = 20; parents[22] = 21; parents[23] = 22;
        parents[18] = 15; parents[19] = 18; parents[24] = 21; parents[25] = 24;
        parents[58] = 17; parents[59] = 23;
        for (auto& quat : animationQuat) quat = {0,0,0,1};
        animationQuat[15] = {0,0,-.5f,.86602540f};
        animationQuat[16] = {0,0,.70710677f,.70710677f};
        // Both real arm rigs extend along local +X. The right clavicle's
        // immutable rest rotation mirrors the side; negative bone offsets
        // would hide handedness and elbow twist mistakes.
        animationQuat[20] = {0,1,0,0};
        animationQuat[21] = {0,0,-.5f,.86602540f};
        animationQuat[22] = {0,0,.70710677f,.70710677f};
        animationPosition[1] = {0,95,0};
        animationPosition[2] = {0,10,0};
        animationPosition[3] = {0,10,0};
        animationPosition[4] = {0,15,0};
        animationPosition[5] = {0,30,0};
        animationPosition[14] = {4,20,0};
        animationPosition[20] = {-4,20,0};
        animationPosition[15] = {14,0,0};
        animationPosition[21] = {14,0,0};
        animationPosition[16] = {26,0,0};
        animationPosition[22] = {26,0,0};
        animationPosition[17] = {23,0,0};
        animationPosition[23] = {23,0,0};
        // Real costumes skin the sleeve to auxiliary forearm bones. Their
        // roots share the elbow and then advance half a forearm length.
        animationPosition[18]=animationPosition[16];animationPosition[24]=animationPosition[22];
        animationPosition[19]={11.5f,0,0};animationPosition[25]={11.5f,0,0};
        for (size_t i = 1; i < bones.size(); ++i) {
            std::memcpy(bones[i].basis, animationQuat[i].data(), 4*sizeof(float));
            bones[i].basis[4] = 123+i; bones[i].basis[5] = 234+i;
            bones[i].basis[6] = 345+i; bones[i].basis[7] = 456+i; bones[i].basis[8] = 567+i;
            std::memcpy(bones[i].p, animationPosition[i].data(), sizeof(bones[i].p));
            std::memcpy(immutablePose[i].q,animationQuat[i].data(),sizeof(immutablePose[i].q));
            std::memcpy(immutablePose[i].p,animationPosition[i].data(),sizeof(immutablePose[i].p));
        }
        immutablePose[58] = {{1,0,0,0},{-.1383f,.5287f,1.9981f}};
        immutablePose[59] = {{0,0,0,1},{0,0,2}};
        std::memcpy(bones[0].basis, glacierIdentity, sizeof(glacierIdentity));
        bones[0].p[0] = 1000; bones[0].p[1] = 2000; bones[0].p[2] = 3000;
        state[40 + 16] = .2f; state[40 + 17] = .3f; state[40 + 18] = .4f;
        state[40 + 20] = -.2f; state[40 + 21] = .3f; state[40 + 22] = .4f;
        for (int hand = 0; hand < 2; ++hand) {
            Prefix prefix{{11.0f + hand, 22.0f + hand, 33.0f + hand}, .25f + hand * .25f};
            Put(model.data(), targetOffsets[hand], prefix);
            for (int byte = 16; byte < 40; ++byte)
                model[targetOffsets[hand] + byte] = static_cast<unsigned char>(byte + hand * 50);
        }
        npcModel = model;
        UpdateExpectedOrientation();
    }

    ~Fixture() { VirtualFree(executable, 0, MEM_RELEASE); }
    void ResetCounts() { nativeCalls = 0; producerCalls = 0; modelSpaceCalls = 0; npcModelSpaceCalls=0; finalPoseCalls=0; }
    void UpdateExpectedOrientation() {
        float modelBasis[60][9]{};
        float modelPosition[60][3]{};
        std::memcpy(modelBasis[0], glacierIdentity, sizeof(glacierIdentity));
        for (size_t i = 1; i < bones.size(); ++i) {
            float local[9]{}; ReferenceBasis(animationQuat[i].data(), local);
            ReferenceCompose(local, modelBasis[parents[i]], modelBasis[i]);
            for (int axis = 0; axis < 3; ++axis) {
                modelPosition[i][axis] = modelPosition[parents[i]][axis];
                for (int component = 0; component < 3; ++component)
                    modelPosition[i][axis] += animationPosition[i][component]*modelBasis[parents[i]][(2-component)*3+axis];
            }
        }
        ReferenceCompose(modelBasis[17], bones[0].basis, expectedWristBasis[0]);
        ReferenceCompose(modelBasis[23], bones[0].basis, expectedWristBasis[1]);
        auto worldPosition = [&](int index, float output[3]) {
            for (int axis = 0; axis < 3; ++axis) {
                output[axis] = bones[0].p[axis];
                for (int component = 0; component < 3; ++component)
                    output[axis] += modelPosition[index][component]*bones[0].basis[(2-component)*3+axis];
            }
        };
        worldPosition(5, expectedHead);
        worldPosition(15, expectedShoulder[0]); worldPosition(21, expectedShoulder[1]);
        worldPosition(17, expected[0]); worldPosition(23, expected[1]);
    }
};

Fixture* fixture = nullptr;
bool AttachmentOffset(uintptr_t player,int hand,std::uint32_t ref,float output[3],void* user) {
    auto& f=*static_cast<Fixture*>(user);++f.attachmentQueries;
    Require(player==reinterpret_cast<uintptr_t>(f.player.data()),"attachment callback only receives the solved player");
    if(hand!=0||ref!=701)return false;
    std::memcpy(output,f.gripOffset,sizeof(f.gripOffset));return true;
}

void __stdcall NativeStateFit(void* model, Angel* angel) {
    Require(fixture->nativeCalls < 4, "native solver is not called recursively");
    for (int hand = 0; hand < 2; ++hand)
        std::memcpy(&fixture->observed[fixture->nativeCalls][hand],
                    static_cast<unsigned char*>(model) + targetOffsets[hand], sizeof(Prefix));
    ++fixture->nativeCalls;
    // StateFit overwrites the wrists and the solved parent bones every frame.
    // Reusing a previously patched wrist instead must fail repeated-frame tests.
    for (size_t bone = 1; bone < fixture->bones.size(); ++bone) {
        std::memcpy(fixture->bones[bone].basis, fixture->animationQuat[bone].data(), 4*sizeof(float));
        const float metadata[5] = {123.0f+bone,234.0f+bone,345.0f+bone,456.0f+bone,567.0f+bone};
        std::memcpy(fixture->bones[bone].basis+4, metadata, sizeof(metadata));
        std::memcpy(fixture->bones[bone].p, fixture->animationPosition[bone].data(), sizeof(fixture->bones[bone].p));
    }
    // StateFit changes this before solving hands. An input-based implementation
    // must fail this test; the backend has to read the solved torso transform.
    *angel = fixture->solved;
}

bool mirrorTestActive=false;
void __stdcall NativeModelSpace(void* model) {
    if(model==fixture->npcModel.data()){++fixture->npcModelSpaceCalls;return;}
    Require(model == fixture->model.data(), "late hook preserves native model this pointer");
    ++fixture->modelSpaceCalls;
    auto& renderBones=mirrorTestActive?*reinterpret_cast<std::array<Bone,60>*>(Get<std::uintptr_t>(model,0x294)):fixture->bones;
    for (int hand = 0; hand < 2; ++hand)
        std::memcpy(fixture->lateWristQuat[hand], renderBones[hand ? 23 : 17].basis, 4*sizeof(float));
    if(!mirrorTestActive)for (size_t bone = 1; bone < renderBones.size(); ++bone) {
        const float expected[5] = {123.0f+bone,234.0f+bone,345.0f+bone,456.0f+bone,567.0f+bone};
        for (int element = 0; element < 5; ++element)
            Require(renderBones[bone].basis[4+element] == expected[element],
                    "late patch preserves quaternion union tail metadata and blend fields");
        if((!fixture->heldWeapons||(bone!=58&&bone!=59))&&!(fixture->climbingAttachmentExpected&&bone==58)&&
           !(bone>=58&&bone<=59&&fixture->propType[bone-58]>=0)&&
           !(fixture->expectHostageRoots&&(bone==15||bone==21))&&
           !(fixture->buttonEyeDrop>0&&(bone==14||bone==20))&&
           !(bone==14&&(fixture->shoulderTravelMask&1))&&!(bone==20&&(fixture->shoulderTravelMask&2))) {
            const float stretch=(bone==16||bone==17||bone==18||bone==19)?fixture->expectedArmStretch[0]:
                (bone==22||bone==23||bone==24||bone==25)?fixture->expectedArmStretch[1]:1;
            for(unsigned axis=0;axis<3;++axis)
                Require(std::fabs(renderBones[bone].p[axis]-fixture->animationPosition[bone][axis]*stretch)<.0001f,
                    "IK extends only arm segments by the configured bound, preserving clavicle and remaining offsets");
        }
    }
    // Native consumer converts quaternion union storage to cumulative matrices.
    // Hand attachers are descendants, as with a held weapon's render geometry.
    for (size_t index = 1; index < renderBones.size(); ++index) {
        float local[9]{}; ReferenceBasis(renderBones[index].basis, local);
        if (index == 1) std::memcpy(renderBones[index].basis, local, sizeof(local));
        else {
            const auto& parent = renderBones[fixture->parents[index]];
            float position[3]{};
            for (int axis = 0; axis < 3; ++axis) {
                position[axis] = parent.p[axis];
                for (int component = 0; component < 3; ++component)
                    position[axis] += renderBones[index].p[component]*parent.basis[(2-component)*3+axis];
            }
            ReferenceCompose(local, parent.basis, renderBones[index].basis);
            std::memcpy(renderBones[index].p, position, sizeof(position));
        }
    }
}

std::array<unsigned char,0x8000> mirrorDraw{};
std::array<unsigned char,0xB0> mirrorEntry{};
constexpr std::size_t mirrorHeader=3*sizeof(Bone),mirrorPaletteBytes=60*sizeof(Bone);
constexpr std::size_t mirrorModelOffset=mirrorHeader+mirrorPaletteBytes,mirrorPaletteEnd=mirrorModelOffset+mirrorPaletteBytes;
std::array<unsigned char,mirrorHeader+4*mirrorPaletteBytes> mirrorData{},mirrorOriginal{};
std::array<Bone,60> mirrorWorldPose{};
unsigned mirrorAttached=0,mirrorNativeConversions=0;
bool ArmBone(unsigned i);
uintptr_t __cdecl MirrorGetDraw(){return reinterpret_cast<uintptr_t>(mirrorDraw.data());}
bool __fastcall MirrorAttached(void* draw,void*,void* entry,bool fps){
    Require(draw==mirrorDraw.data()&&entry==mirrorEntry.data()&&fps,"render attachment refresh uses the saved native owner entry");++mirrorAttached;return true;
}
void __cdecl MirrorNativeFirstPerson(int enabled){
    const auto before=Get<int>(fixture->executable,0x4EBE50);if(before==enabled)return;
    ++mirrorNativeConversions;
    Put(fixture->executable,0x4EBE50,enabled);
    if(!enabled){
        Require(HandsGame::LocalBonesForTest(reinterpret_cast<uintptr_t>(fixture->model.data())),"synthetic native FPS conversion obtains local bones");
        reinterpret_cast<void(__thiscall*)(void*)>(fixture->executable+0x18BBC0)(fixture->model.data());
        std::memcpy(mirrorData.data()+mirrorHeader,mirrorData.data()+mirrorModelOffset,mirrorPaletteBytes);
        ++mirrorData[mirrorPaletteEnd]; // Unrelated bytes must survive the restore.
    }
}
void __fastcall MirrorNativeDraw(void*,void*,void*){
    const auto before=fixture->finalPoseCalls;
    for(unsigned repeat=0;repeat<2;++repeat){
        HandsGame::MirrorFirstPersonForTest(0);
        const auto* bones=reinterpret_cast<const Bone*>(mirrorData.data()+mirrorModelOffset);
        for(unsigned h=0;h<2;++h){const auto& upper=bones[h?21:15];const auto& wrist=bones[h?23:17];float d2=0;
            for(unsigned a=0;a<3;++a){const float d=wrist.p[a]-upper.p[a];d2+=d*d;}
            Require(std::sqrt(d2)<49.f,"world/mirror mesh is limited to native arm length despite a distant controller");}
        std::memcpy(mirrorWorldPose.data(),bones,sizeof(mirrorWorldPose));
        HandsGame::MirrorFirstPersonForTest(1);
        for(unsigned palette=0;palette<2;++palette)for(unsigned i=2;i<60;++i)if(ArmBone(i)){
            const auto at=mirrorHeader+palette*mirrorPaletteBytes+i*sizeof(Bone);
            Require(std::memcmp(mirrorData.data()+at,mirrorOriginal.data()+at,sizeof(Bone))==0,
                "the main view gets back every bone of the tracked arm subtrees");
        }
        Require(mirrorData[mirrorPaletteEnd]==repeat+1,"mirror restore leaves unrelated allocation bytes intact");
    }
    HandsGame::MirrorFirstPersonForTest(0); // End the draw in a world batch.
    Require(fixture->finalPoseCalls==before,"mirror-only solves never publish gameplay wrist or item release poses");
}
void __cdecl MirrorNativePassOnly(int enabled){Put(fixture->executable,0x4EBE50,enabled);}
void __fastcall BadMirrorPaletteDraw(void*,void*,void*){HandsGame::MirrorFirstPersonForTest(0);}
void TestMirrorDraw(Fixture& f){
    mirrorDraw={};mirrorEntry={};mirrorData={};mirrorAttached=0;mirrorNativeConversions=0;
    for(unsigned palette=0;palette<2;++palette)
        std::memcpy(mirrorData.data()+mirrorHeader+palette*mirrorPaletteBytes,f.bones.data(),mirrorPaletteBytes);
    mirrorOriginal=mirrorData;
    Pointer(f.data.data(),0xA20,f.player.data());Put(f.actorGeom.data(),0x58,static_cast<unsigned short>(1));
    Pointer(mirrorDraw.data(),0x7F74,mirrorEntry.data());Pointer(mirrorEntry.data(),0x9C,mirrorData.data());Put(mirrorEntry.data(),0xA8,60u);
    Pointer(f.model.data(),0x294,mirrorData.data()+mirrorModelOffset);
    auto stub=[&](uintptr_t rva,void* fn){f.executable[rva]=0xE9;const auto delta=std::uint32_t(reinterpret_cast<uintptr_t>(fn)-reinterpret_cast<uintptr_t>(f.executable+rva)-5);std::memcpy(f.executable+rva+1,&delta,4);};
    stub(0x684B0,reinterpret_cast<void*>(&MirrorGetDraw));stub(0x74530,reinterpret_cast<void*>(&MirrorAttached));
    Put(f.executable,0x4EBE50,1);mirrorTestActive=true;
    const auto before=HandsGame::Snapshot();
    HandsGame::MirrorDrawForTest(MirrorNativeFirstPerson,reinterpret_cast<void(__thiscall*)(void*,void*)>(reinterpret_cast<uintptr_t>(&MirrorNativeDraw)));
    Require(Get<int>(f.executable,0x4EBE50)==0&&mirrorAttached==5&&mirrorNativeConversions==5,
        "draw exit restores the live arms without a synthetic native pass transition");
    const auto after=HandsGame::Snapshot();Require(after.mirrorArmPoses==before.mirrorArmPoses+1&&after.mirrorArmRestores==before.mirrorArmRestores+3,
        "three matching mirror passes use one arm solve and each restores the tracked arms");
    Pointer(f.model.data(),0x294,mirrorData.data()+mirrorHeader+3*mirrorPaletteBytes);
    Put(f.executable,0x4EBE50,1);
    const auto mismatched=mirrorData;
    HandsGame::MirrorDrawForTest(MirrorNativePassOnly,reinterpret_cast<void(__thiscall*)(void*,void*)>(reinterpret_cast<uintptr_t>(&BadMirrorPaletteDraw)));
    const auto rejected=HandsGame::Snapshot();
    Require(rejected.mirrorArmPoses==after.mirrorArmPoses&&rejected.mirrorArmRestores==after.mirrorArmRestores&&
        rejected.mirrorArmRejected==after.mirrorArmRejected+1&&mirrorData==mismatched,
        "a mismatched live skeletal pointer leaves the palettes untouched and reports the rejected mirror pass");
    mirrorTestActive=false;Pointer(f.model.data(),0x294,f.bones.data());HandsGame::ConfigureMirrorArmReach(false);
}

bool ArmBone(unsigned i){
    for(unsigned p=i;p>1;p=fixture->parents[p])if(p==14||p==20)return true;
    return false;
}
void __cdecl NativeSpineConversion(int enabled){
    const int state=Get<int>(fixture->executable,0x4EBE50);if(state==enabled)return;
    Put(fixture->executable,0x4EBE50,enabled);
    Require(HandsGame::LocalBonesForTest(reinterpret_cast<uintptr_t>(fixture->model.data())),
        "native render conversion obtains local bones without another StateFit");
    auto* bones=reinterpret_cast<Bone*>(mirrorData.data()+mirrorModelOffset);
    // 46E280 rewrites Spine2 between local conversion and ModelSpaceBones;
    // afterwards it translates its descendants and refreshes attachments.
    const float spine[4]{0,0,enabled?.38268343f:-.5f,enabled?.92387953f:.86602540f};
    std::memcpy(bones[4].basis,spine,sizeof(spine));
    reinterpret_cast<void(__thiscall*)(void*)>(fixture->executable+0x18BBC0)(fixture->model.data());
    for(unsigned i=2;i<60;++i)for(unsigned p=i;p>1;p=fixture->parents[p])if(p==4){
        bones[i].p[1]+=7;break;
    }
    std::memcpy(mirrorData.data()+mirrorHeader,bones,mirrorPaletteBytes);
    MirrorAttached(mirrorDraw.data(),nullptr,mirrorEntry.data(),true);
}
void __fastcall NativeTrackedDraw(void*,void*,void*){
    const int published=fixture->finalPoseCalls;
    const bool trackedView=fixture->buttonView||fixture->contactHand>=0;
    const unsigned conversions=trackedView?12:1;
    for(unsigned turn=0;turn<conversions;++turn){
        HandsGame::MirrorFirstPersonForTest(turn%2);
        for(unsigned palette=0;palette<2;++palette)for(unsigned i=2;i<60;++i)if(trackedView&&ArmBone(i)){
            const auto at=mirrorHeader+palette*mirrorPaletteBytes+i*sizeof(Bone);
            Require(std::memcmp(mirrorData.data()+at,mirrorOriginal.data()+at,sizeof(Bone))==0,
                "late native spine conversions preserve each complete VR arm and sleeve in every render palette");
        }
    }
    Require(fixture->finalPoseCalls==published,"render-only arm preservation cannot republish interaction poses");
    Require(std::memcmp(mirrorData.data()+mirrorModelOffset+4*sizeof(Bone),
        mirrorOriginal.data()+mirrorModelOffset+4*sizeof(Bone),sizeof(Bone))!=0,
        "native torso conversion remains active outside the controlled arm subtrees");
}
void TestTrackedRenderConversions(Fixture& f,bool shield=false){
    mirrorDraw={};mirrorEntry={};mirrorData={};mirrorAttached=0;
    for(unsigned palette=0;palette<2;++palette)
        std::memcpy(mirrorData.data()+mirrorHeader+palette*mirrorPaletteBytes,f.bones.data(),mirrorPaletteBytes);
    mirrorOriginal=mirrorData;
    Pointer(f.data.data(),0xA20,f.player.data());Put(f.actorGeom.data(),0x58,static_cast<unsigned short>(1));
    Pointer(mirrorDraw.data(),0x7F74,mirrorEntry.data());Pointer(mirrorEntry.data(),0x9C,mirrorData.data());Put(mirrorEntry.data(),0xA8,60u);
    Pointer(f.model.data(),0x294,mirrorData.data()+mirrorModelOffset);
    auto stub=[&](uintptr_t rva,void* fn){f.executable[rva]=0xE9;const auto delta=std::uint32_t(reinterpret_cast<uintptr_t>(fn)-reinterpret_cast<uintptr_t>(f.executable+rva)-5);std::memcpy(f.executable+rva+1,&delta,4);};
    stub(0x684B0,reinterpret_cast<void*>(&MirrorGetDraw));stub(0x74530,reinterpret_cast<void*>(&MirrorAttached));
    Put(f.executable,0x4EBE50,1);mirrorTestActive=true;
    const auto before=HandsGame::Snapshot();
    HandsGame::MirrorDrawForTest(NativeSpineConversion,
        reinterpret_cast<void(__thiscall*)(void*,void*)>(reinterpret_cast<uintptr_t>(&NativeTrackedDraw)),false);
    const auto after=HandsGame::Snapshot();
    const unsigned restores=f.buttonView||shield?12:0;
    Require(after.armRenderRestores==before.armRenderRestores+restores&&mirrorAttached==(restores?24:1),
        "render conversion refreshes tracked arms in either stance and preserves the native pass without tracking");
    Require(after.mirrorArmPoses==before.mirrorArmPoses&&after.mirrorArmRestores==before.mirrorArmRestores,
        "tracking the first-person pose does not enable the optional mirror arm solve");
    if(shield)Require(after.shieldArmRenderRestores==before.shieldArmRenderRestores+12&&
        after.shieldArmRenderMisses==before.shieldArmRenderMisses,"locked shield mode preserves both complete tracked sleeves");
    if(f.buttonView){
        mirrorData=mirrorOriginal;Put(f.executable,0x4EBE50,1);
        HandsGame::MirrorDrawForTest(NativeSpineConversion,
            reinterpret_cast<void(__thiscall*)(void*,void*)>(reinterpret_cast<uintptr_t>(&NativeTrackedDraw)),true,false);
        const auto main=HandsGame::Snapshot();
        Require(main.armRenderRestores==after.armRenderRestores+12&&main.mirrorArmPoses==after.mirrorArmPoses,
            "normal draw commands keep both tracked arms when the mirror feature is enabled");
    }
    const auto beforePaused=HandsGame::Snapshot();
    // A suspended gameplay pose cannot pin the native authored arms.
    f.engine[0xBC]=1;Put(f.executable,0x4EBE50,1);HandsGame::MirrorFirstPersonForTest(0);
    Require(HandsGame::Snapshot().armRenderRestores==beforePaused.armRenderRestores,
        "paused/native action ownership rejects restoration from an old gameplay pose");f.engine[0xBC]=0;
    mirrorTestActive=false;Pointer(f.model.data(),0x294,f.bones.data());HandsGame::ConfigureMirrorArmReach(false);
}

void FinalPose(const HandsGame::Context& context,void* user) {
    Require(user==fixture,"final pose preserves callback user data");
    Require(context.player==reinterpret_cast<uintptr_t>(fixture->player.data()),"final pose runs only for the live player");
    Require(fixture->modelSpaceCalls==1,"final pose callback executes after native matrix conversion");
    ++fixture->finalPoseCalls;fixture->finalContext=context;
    for(int hand=0;hand<2;++hand){
        const auto& converted=fixture->bones[hand?23:17];
        float basis[9]{};ReferenceCompose(converted.basis,fixture->finalGroundBasis,basis);
        Require(SameBasis(context.wrist[hand].rotation,basis),"final callback reads current converted wrist basis rather than pre-IK animation");
        for(int axis=0;axis<3;++axis){
            float expected=fixture->finalGroundPosition[axis];
            for(int component=0;component<3;++component)
                expected+=converted.p[component]*fixture->finalGroundBasis[(2-component)*3+axis];
            Require(std::fabs(context.wrist[hand].position[axis]-expected)<.004f,
                "final callback reads actual post-IK world wrist position");
        }
    }
}

void __fastcall NativeCameraRoot(void*, void*, float* matrix) {
    Require(std::memcmp(matrix, glacierIdentity, sizeof(glacierIdentity)) == 0,
            "GetRootMat starts from canonical Glacier identity");
    std::memcpy(matrix, fixture->cameraBasis, sizeof(fixture->cameraBasis));
}

bool Target(const HandsGame::Context& context, HandsMath::Transform output[2], bool active[2], void*) {
    ++fixture->producerCalls;
    Require(context.player == reinterpret_cast<uintptr_t>(fixture->player.data()), "exact current player context");
    Require(std::memcmp(context.cameraBasis, fixture->cameraBasis, sizeof(fixture->cameraBasis)) == 0,
            "original gameplay camera basis");
    float humanBody[9]{}; std::memcpy(humanBody, fixture->bones[0].basis, sizeof(humanBody));
    for (int axis = 0; axis < 3; ++axis) { humanBody[axis] = -humanBody[axis]; humanBody[6+axis] = -humanBody[6+axis]; }
    Require(SameBasis(context.bodyBasis, humanBody), "human forward/right axes corrected for native left+X and facing-Z");
    for (int axis = 0; axis < 3; ++axis)
        Require(std::fabs(context.headPosition[axis]-fixture->expectedHead[axis]) < .002f,
                "head anchor comes from actual rendered skeleton hierarchy");
    for (int hand = 0; hand < 2; ++hand) {
        float grip[9]{}; Require(HandsMath::ControllerGripAxes(hand,grip),"fixture anatomical grip available");
        if (fixture->heldWeapons&&fixture->propType[hand]<0) {
            Require(context.wristAttacherOffsetValid[hand],"held weapon publishes immutable wrist-to-attacher translation");
            for(int a=0;a<3;++a)Require(std::fabs(context.wristAttacherOffset[hand][a]-fixture->immutablePose[hand?59:58].p[a])<.0001f,
                "attacher offset follows each hand's native rest translation instead of an assumed zero pivot");
            float forward[3]{}, up[3]{}, rest[9]{}, primitiveFrame[9]{};
            ReferenceBasis(fixture->immutablePose[hand ? 59 : 58].q,rest);
            const auto& conv = fixture->conversion[hand ? 59 : 58];
            // Independent ordinary matrix reference for checked native I=J*C^T*B.
            for (int row = 0; row < 3; ++row)
                for (int axis = 0; axis < 3; ++axis)
                    for (int component = 0; component < 3; ++component)
                        primitiveFrame[row*3+axis] += conv[component*3+2-row]*rest[component*3+axis];
            for (int axis = 0; axis < 3; ++axis)
                for (int component = 0; component < 3; ++component) {
                    forward[axis] += fixture->attachmentForward[component]*primitiveFrame[(2-component)*3+axis];
                    up[axis] += fixture->attachmentUp[component]*primitiveFrame[(2-component)*3+axis];
                }
            Require(HandsMath::WristAxesForMuzzle(forward,up,grip),"fixture attachment grip derived");
        }
        Require(SameBasis(context.gripAxes[hand],grip),"grip axes use immutable anatomy or weapon attachment");
        for (int axis = 0; axis < 3; ++axis)
            Require(std::fabs(context.wrist[hand].position[axis] - fixture->expected[hand][axis]) < .002f,
                    "baseline recomputed from actual bone translations and parent hierarchy");
        for (int axis = 0; axis < 3; ++axis)
            Require(std::fabs(context.shoulderPosition[hand][axis]-fixture->expectedShoulder[hand][axis]) < .002f,
                    "shoulder anchor is upper-arm joint, preserving clavicle");
        Require(SameBasis(context.wrist[hand].rotation, fixture->expectedWristBasis[hand]),
                "original wrist rotation uses actual local quaternions and complete parent hierarchy");
        output[hand] = context.wrist[hand];
        if (!fixture->zeroDelta) output[hand].position[hand] += hand ? 7.0f : 5.0f;
        if (fixture->absoluteTarget)
            std::memcpy(output[hand].position, fixture->customTarget[hand], sizeof(output[hand].position));
        if (fixture->rotate)
            for (int row = 0; row < 3; ++row)
                QuaternionVector(fixture->desiredRotation, context.wrist[hand].rotation+row*3,
                                 output[hand].rotation+row*3);
        if (fixture->heldWeapons&&fixture->propType[hand]<0) {
            constexpr float identity[9] = {1,0,0,0,1,0,0,0,1};
            const float trackingHead[3] = {0,0,0};
            HandsMath::Transform controller{};
            constexpr float yawThenRoll[9] = {0,0,1,1,0,0,0,1,0};
            std::memcpy(controller.rotation,yawThenRoll,sizeof(yawThenRoll));
            HandsMath::Transform grip{};
            Require(context.weaponGrip[hand],"verified primitive attacher enables weapon grip");
            Require(HandsMath::ApplyTrackedGrip(context.bodyBasis,identity,trackingHead,controller,
                    context.gripAxes[hand],context.headPosition,100,1.25f,grip),"fixture applies absolute physical weapon grip");
            std::memcpy(output[hand].rotation,grip.rotation,sizeof(grip.rotation));
            Require(HandsMath::ControllerAim(context.bodyBasis,identity,controller,
                    fixture->expectedAim,fixture->expectedAimUp),"fixture physical weapon ray available");
        }
        std::memcpy(fixture->desiredBasis[hand], output[hand].rotation, sizeof(fixture->desiredBasis[hand]));
        std::memcpy(fixture->desiredPosition[hand], output[hand].position, sizeof(fixture->desiredPosition[hand]));
        active[hand] = fixture->want[hand];
    }
    if(fixture->virtualOrigins)HandsGame::PublishVisualShoulders(context.player,fixture->desiredShoulder,fixture->contactHand);
    if(fixture->buttonView){
        VROptions::PlayerView view{};view.valid=1;
        std::memcpy(view.position,context.headPosition,sizeof(view.position));
        view.eyeDrop=fixture->buttonEyeDrop;view.position[1]=fixture->buttonEyeY-view.eyeDrop;
        HandsGame::PublishTrackingView(context.player,view,100);
    }
    return fixture->callbackAccepts;
}

void WriteDword(unsigned char* code, size_t& position, uintptr_t value) {
    std::memcpy(code + position, &value, 4); position += 4;
}

void MakeCode(Fixture& f) {
    unsigned char* code = f.executable + 0x18E150;
    // Synthetic __thiscall StateFit, including the checked original prologue.
    // A real MinHook trampoline must preserve stack cleanup and ECX exactly.
    constexpr unsigned char prologue[] = {
        0x81,0xEC,0x50,0x01,0x00,0x00,0x8B,0xC1,0x55,0x8B,0xA8,0x98,0x02,0x00,0x00,
        0xFF,0xB4,0x24,0x58,0x01,0x00,0x00,0x51,0xB8
    };
    std::memcpy(code, prologue, sizeof(prologue)); size_t p = sizeof(prologue);
    WriteDword(code, p, reinterpret_cast<uintptr_t>(&NativeStateFit));
    constexpr unsigned char epilogue[] = {0xFF,0xD0,0x5D,0x81,0xC4,0x50,0x01,0x00,0x00,0xC2,0x04,0x00};
    std::memcpy(code + p, epilogue, sizeof(epilogue));
    // Synthetic GetRootMat has its independently checked unhooked signature.
    // The higher-level GetBaseRoot address deliberately contains no code.
    code = f.executable + 0x325E0;
    constexpr unsigned char rootPrologue[] = {
        0x53,0x56,0x57,0x8B,0x7C,0x24,0x10,0x8B,0xF1,0x8D,0x5F,0x18,0x57,0x8B,0xCE,0xB8
    };
    std::memcpy(code, rootPrologue, sizeof(rootPrologue)); p = sizeof(rootPrologue);
    WriteDword(code, p, reinterpret_cast<uintptr_t>(&NativeCameraRoot));
    constexpr unsigned char rootEpilogue[] = {0xFF,0xD0,0x5F,0x5E,0x5B,0xC2,0x04,0x00};
    std::memcpy(code + p, rootEpilogue, sizeof(rootEpilogue));
    code = f.executable+0x18BBC0;
    constexpr unsigned char modelSpacePrologue[] = {
        0x51,0x53,0x8B,0xD9,0x8B,0x83,0x94,0x02,0x00,0x00,
        0x8D,0x48,0x30,0x55,0x8B,0xD1,0x53,0xB8
    };
    std::memcpy(code, modelSpacePrologue, sizeof(modelSpacePrologue)); p = sizeof(modelSpacePrologue);
    WriteDword(code, p, reinterpret_cast<uintptr_t>(&NativeModelSpace));
    constexpr unsigned char modelSpaceEpilogue[] = {0xFF,0xD0,0x5D,0x5B,0x59,0xC3};
    std::memcpy(code+p, modelSpaceEpilogue, sizeof(modelSpaceEpilogue));
    FlushInstructionCache(GetCurrentProcess(), f.executable, 0x5C0000);
}

void FinishModelSpace(Fixture& f, bool expectOverride = true, bool checkPosition = true) {
    const auto stateBefore = f.state;
    float worldGround[9]{}; std::memcpy(worldGround, f.bones[0].basis, sizeof(worldGround));
    std::memcpy(f.finalGroundBasis,worldGround,sizeof(f.finalGroundBasis));
    std::memcpy(f.finalGroundPosition,f.bones[0].p,sizeof(f.finalGroundPosition));
    // The original native callsite resets ground to identity before conversion.
    std::memcpy(f.bones[0].basis, glacierIdentity, sizeof(glacierIdentity));
    auto native = reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x18BBC0);
    native(f.model.data());
    Require(f.modelSpaceCalls == 1, "late native conversion executes once");
    Require(f.state == stateBefore, "wrist rotation preserves all animation channels and time");
    for (int hand = 0; hand < 2; ++hand) {
        if (!expectOverride || !f.want[hand]) continue;
        float world[9]{};
        ReferenceCompose(f.bones[hand ? 23 : 17].basis, worldGround, world);
        Require(SameBasis(world, f.desiredBasis[hand]), "rendered wrist reaches requested world orientation after parent inverse");
        ReferenceCompose(f.bones[hand ? 59 : 58].basis, worldGround, world);
        float attacherLocal[9]{}, expectedAttacher[9]{};
        ReferenceBasis(f.heldWeapons ? f.immutablePose[hand ? 59 : 58].q :
                       f.animationQuat[hand ? 59 : 58].data(),attacherLocal);
        ReferenceCompose(attacherLocal,f.desiredBasis[hand],expectedAttacher);
        Require(SameBasis(world,expectedAttacher), "descendant weapon uses the same fixed attachment frame as the grip");
        if (f.heldWeapons) {
            const unsigned wrist=hand?23:17,attacher=hand?59:58;
            for(unsigned axis=0;axis<3;++axis) {
                float offset=0;
                for(unsigned c=0;c<3;++c)
                    offset+=(f.immutablePose[attacher].p[c]+(hand?0:f.expectedGripOffset[c])+
                        (c==2?(hand?.48f:.36f):0.f))*
                        f.bones[wrist].basis[(2-c)*3+axis];
                Require(std::fabs(f.bones[attacher].p[axis]-f.bones[wrist].p[axis]-offset)<.002f,
                    "independent weapon keeps its authored palm position despite native rifle support translation");
            }
            float primitiveFrame[9]{}, muzzle[3]{}, muzzleUp[3]{};
            const auto& conv = f.conversion[hand ? 59 : 58];
            for (int row = 0; row < 3; ++row)
                for (int axis = 0; axis < 3; ++axis)
                    for (int component = 0; component < 3; ++component)
                        primitiveFrame[row*3+axis] += conv[component*3+2-row]*world[component*3+axis];
            for (int axis = 0; axis < 3; ++axis) {
                for (int component = 0; component < 3; ++component) {
                    muzzle[axis] += f.attachmentForward[component]*primitiveFrame[(2-component)*3+axis];
                    muzzleUp[axis] += f.attachmentUp[component]*primitiveFrame[(2-component)*3+axis];
                }
                Require(std::fabs(muzzle[axis]-f.expectedAim[axis]) < .002f,
                        "visual muzzle direction equals physical projectile ray through native conversion");
                Require(std::fabs(muzzleUp[axis]-f.expectedAimUp[axis]) < .002f,
                        "visual weapon roll equals physical controller roll through native conversion");
            }
        }
        if (checkPosition) {
            const auto& wrist = f.bones[hand ? 23 : 17];
            for (int axis = 0; axis < 3; ++axis) {
                float worldPosition = f.bones[0].p[axis];
                for (int component = 0; component < 3; ++component)
                    worldPosition += wrist.p[component]*worldGround[(2-component)*3+axis];
                const float clearance=f.heldWeapons?(hand?.48f:.36f):0.f;
                const float expected=f.desiredPosition[hand][axis]-clearance*f.desiredBasis[hand][axis];
                Require(std::fabs(worldPosition-expected) < .004f,
                        "the arm reaches the controller, with the exact opposite shift to a held weapon's attacher");
            }
        }
    }
    std::memcpy(f.bones[0].basis, worldGround, sizeof(worldGround));
}

void Run(Fixture& f, void* model = nullptr) {
    auto native = reinterpret_cast<void (__thiscall*)(void*, Angel*)>(f.executable + 0x18E150);
    // Deliberately different from solved torso, including orientation.
    Angel input{{0,1,0,0}, {900,800,700}};
    native(model ? model : f.model.data(), &input);
    Require(std::memcmp(&input, &f.solved, sizeof(input)) == 0, "native mutable angel ABI preserved");
}

void Unchanged(const Fixture& f, const std::array<unsigned char, 0x2A4>& before) {
    Require(f.model == before, "all model bytes and target extras restored after native solve");
}
void* __cdecl ResolveTestProp(unsigned ref){
    if(ref==900)return fixture->player.data();
    return ref>=901&&ref<=2000?fixture->weapon[(ref-901)%2].data():nullptr;
}
int __cdecl TestPropType(void* object){
    return fixture->propType[object==fixture->weapon[1].data()?1:0];
}

} // namespace

// Native weapon frame query is supplied by this isolated animation fixture;
// the actual executable's weapon methods are tested by hands_aim_test.cpp.
bool HandsAim::ReadReloadAnimation(uintptr_t player,bool& active){
    Require(player==reinterpret_cast<uintptr_t>(fixture->player.data()),"reload flags belong to current actor");
    active=false;if(!fixture->heldWeapons)return false;
    for(const auto& weapon:fixture->weapon)active|=weapon[0xA1]!=0||weapon[0xA2]!=0;
    return true;
}
bool HandsAim::WeaponGrip(uintptr_t player, unsigned hand, float forward[3], float up[3],
                          uintptr_t* weapon, unsigned* attachmentBoneId,float* modelBasis,float* modelGrip,
                          std::uint32_t* variant,float* reach,HandsAim::ForegripModel*,float* triggerGripOffset,int* weaponType) {
    if(variant)*variant=0;if(reach)*reach=25;
    if(weaponType)*weaponType=0;
    if(triggerGripOffset)std::fill_n(triggerGripOffset,3,0.f);
    Require(player == reinterpret_cast<uintptr_t>(fixture->player.data()) && hand < 2,
            "weapon grip reads only the current actor's hand");
    if (!fixture->heldWeapons||fixture->propType[hand]>=0) return false;
    std::memcpy(forward,fixture->attachmentForward,sizeof(fixture->attachmentForward));
    std::memcpy(up,fixture->attachmentUp,sizeof(fixture->attachmentUp));
    if (weapon) *weapon = reinterpret_cast<uintptr_t>(fixture->weapon[hand].data());
    if (attachmentBoneId) *attachmentBoneId = hand ? 31 : 32;
    if (weaponType) *weaponType = 10;
    const float basis[9]{0,0,1,0,1,0,1,0,0};if(modelBasis)std::memcpy(modelBasis,basis,sizeof(basis));
    if(modelGrip)std::memset(modelGrip,0,3*sizeof(float));
    return true;
}

int main() {
    Fixture f; fixture = &f; MakeCode(f);
    for(float angle:{.7853982f,1.5707963f}){
        Fixture victim;
        const auto model=reinterpret_cast<std::uintptr_t>(victim.model.data());
        const auto local=victim.bones;
        for(unsigned bone=1;bone<victim.bones.size();++bone){
            const auto pose=NativeLocalWorld(local,victim.parents,bone);
            std::memcpy(victim.bones[bone].basis,pose.rotation,sizeof(pose.rotation));
            std::memcpy(victim.bones[bone].p,pose.position,sizeof(pose.position));
        }
        for(unsigned hand=0;hand<2;++hand){
            const auto& shoulder=victim.bones[15+6*hand];
            auto& elbow=victim.bones[16+6*hand];
            auto& wrist=victim.bones[17+6*hand];
            elbow.p[0]=shoulder.p[0]+(hand?1.f:-1.f)*28*std::sin(angle);
            elbow.p[1]=shoulder.p[1]-28*std::cos(angle);
            elbow.p[2]=shoulder.p[2];
            wrist.p[0]=elbow.p[0]+(hand?12.f:-12.f);
            wrist.p[1]=elbow.p[1]-22;
            wrist.p[2]=elbow.p[2]+10;
        }
        const auto raised=victim.bones;
        Require(!HandsGame::LowerLiftRenderPaletteForTest(model,0)&&
            !std::memcmp(raised.data(),victim.bones.data(),sizeof(raised)),"leave the native transition untouched during the delay");
        Require(HandsGame::LowerLiftRenderPaletteForTest(model,.5f),"blend partway from the native arm pose");
        const float halfway=victim.bones[15].p[1]-victim.bones[16].p[1];
        Require(halfway>raised[15].p[1]-raised[16].p[1]+1.f&&halfway<27.f,"intermediate pose lowers smoothly without straightening immediately");
        victim.bones=raised;
        Require(HandsGame::LowerLiftRenderPaletteForTest(model),"lower a 45-degree or horizontal arm in the lift palette");
        for(unsigned hand=0;hand<2;++hand){
            const unsigned shoulder=15+6*hand;
            Require(!std::memcmp(raised[shoulder].p,victim.bones[shoulder].p,12),"keep the native shoulder positions");
            for(unsigned parent:{shoulder,shoulder+1}){
                const auto& a=victim.bones[parent];const auto& b=victim.bones[parent+1];
                const float down=a.p[1]-b.p[1],side=std::hypot(b.p[0]-a.p[0],b.p[2]-a.p[2]);
                Require(down>24&&side<.10f*down,"both upper arm and forearm follow gravity");
                const auto& oldA=raised[parent];const auto& oldB=raised[parent+1];
                Require(std::fabs(std::hypot(down,side)-std::hypot(oldB.p[0]-oldA.p[0],
                    oldB.p[1]-oldA.p[1],oldB.p[2]-oldA.p[2]))<.01f,"preserve native arm lengths");
                Require(HandsMath::Detail::Orthonormal(b.basis,false),"preserve the corrected joint bases");
            }
        }
        Require(!std::memcmp(raised.data(),victim.bones.data(),15*sizeof(Bone)),"preserve the rest of the native palette");
    }
    {
        Fixture up;up.lookup[1]=2;up.lookup[2]=3;up.lookup[3]=4;
        up.bones[1].basis[0]=.5f;up.bones[1].basis[3]=.86602540f;
        const auto originalBones=up.bones;
        const auto originalRest=up.immutablePose;
        Require(HandsGame::UprightTorsoForTest(reinterpret_cast<uintptr_t>(up.model.data())),"correct the validated three-joint spine");
        float parent[9]{};ReferenceBasis(up.bones[1].basis,parent);
        for(unsigned bone=2;bone<=4;++bone) {
            float local[9]{},world[9]{};ReferenceBasis(up.bones[bone].basis,local);ReferenceCompose(local,parent,world);
            Require(std::fabs(world[4]-1)<.0001f,"spine stays upright despite animated pelvis tilt");
            std::memcpy(parent,world,sizeof(parent));
        }
        for(unsigned bone=0;bone<up.bones.size();++bone) {
            if(bone>=2&&bone<=4)Require(!std::memcmp(reinterpret_cast<unsigned char*>(&up.bones[bone])+16,
                reinterpret_cast<const unsigned char*>(&originalBones[bone])+16,sizeof(Bone)-16),"spine correction preserves joint positions and union metadata");
            else Require(!std::memcmp(&up.bones[bone],&originalBones[bone],sizeof(Bone)),"spine correction preserves hips, legs, arms and ground");
        }
        Require(!std::memcmp(up.immutablePose.data(),originalRest.data(),sizeof(originalRest)),"bind resources remain immutable");
        up.parents[4]=1;const auto rejected=up.bones;
        Require(!HandsGame::UprightTorsoForTest(reinterpret_cast<uintptr_t>(up.model.data()))&&
            !std::memcmp(up.bones.data(),rejected.data(),sizeof(rejected)),"unknown spine hierarchy rejects atomically");
    }
    const uintptr_t executable = reinterpret_cast<uintptr_t>(f.executable);
    const auto unchanged = f.model;
    Require(MH_Initialize() == MH_OK, "initialize isolated MinHook instance");
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(f.executable+0x100);
    nt->FileHeader.TimeDateStamp = 0;
    Require(!HandsGame::Install(executable, Target, nullptr), "reject mismatching PE profile");
    nt->FileHeader.TimeDateStamp = 0x4492B845;
    for (uintptr_t address : {uintptr_t{0x18E150}, uintptr_t{0x325E0}, uintptr_t{0x18BBC0}}) {
        f.executable[address] = 0x90;
        Require(!HandsGame::Install(executable, Target, nullptr), "reject mismatching native signature");
        MakeCode(f);
    }
    Require(HandsGame::Install(executable, Target, nullptr), "install real x86 ABI hook fixture");
    Require(!HandsGame::Install(executable, Target, nullptr), "duplicate installation is harmless");
    HandsGame::SetFinalPoseCallback(FinalPose,&f);
    static unsigned weaponPoseCalls=0;
    HandsGame::SetWeaponModelPoseCallback(+[](std::uintptr_t model){
        Require((model==reinterpret_cast<std::uintptr_t>(fixture->model.data())&&fixture->modelSpaceCalls>0)||
            (model==reinterpret_cast<std::uintptr_t>(fixture->npcModel.data())&&fixture->npcModelSpaceCalls>0),
            "weapon mesh callback runs after original cumulative bone conversion");++weaponPoseCalls;
    });
    HandsGame::SetAttachmentOffsetCallback(AttachmentOffset,&f);
    Require(HandsGame::InputAllowed(), "fresh input gate permits gameplay");
    Run(f, f.npcModel.data());
    Require(f.nativeCalls == 1 && f.producerCalls == 0, "NPC remains native");
    reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x18BBC0)(f.npcModel.data());
    Require(f.npcModelSpaceCalls==1&&f.finalPoseCalls==0,"NPC model conversion never invokes player interaction callback");
    f.lookup[1]=2;f.lookup[2]=3;f.lookup[3]=4;
    HandsGame::SetCaptiveAnimationCallback(+[](uintptr_t model,std::uint32_t,CaptiveAnimation::Pose& pose){
        if(model!=reinterpret_cast<uintptr_t>(fixture->npcModel.data()))return false;
        pose.count=60;for(unsigned i=1;i<60;++i){std::memcpy(pose.q[i],fixture->animationQuat[i].data(),16);std::memcpy(pose.p[i],fixture->animationPosition[i].data(),12);}
        const float authored[]{0,.38268343f,0,.92387953f};std::memcpy(pose.q[17],authored,16);return true;
    });
    HandsGame::SetCaptivePoseCallback(+[](std::uintptr_t model){return model==reinterpret_cast<std::uintptr_t>(fixture->npcModel.data())?0:-1;});
    f.ResetCounts();Run(f,f.npcModel.data());Put(f.sys.data(),0x48,std::uint32_t{123});
    reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x18BBC0)(f.npcModel.data());

    Require(std::fabs(f.bones[17].basis[1]-.38268343f)<.001f&&std::fabs(f.bones[17].basis[3]-.92387953f)<.001f,
        "captive callback uses the exact sampled native upper pose instead of procedural arm angles");
    float firstNpcWrist[4];std::memcpy(firstNpcWrist,f.bones[17].basis,sizeof(firstNpcWrist));
    f.ResetCounts();Run(f,f.npcModel.data());
    const float alternateNpcWrist[]{0,0,.70710678f,.70710678f};std::memcpy(f.bones[17].basis,alternateNpcWrist,sizeof(alternateNpcWrist));
    reinterpret_cast<void (__thiscall*)(void*)>(f.executable+0x18BBC0)(f.npcModel.data());
    Require(std::memcmp(firstNpcWrist,f.bones[17].basis,sizeof(firstNpcWrist))==0,
        "same native game tick gives both render evaluations the same captive pose");
    Require(f.finalPoseCalls==0,"captive visual filtering never dispatches player interactions");
    HandsGame::SetCaptivePoseCallback(nullptr);HandsGame::SetCaptiveAnimationCallback(nullptr);f.lookup[1]=1;f.lookup[2]=2;f.lookup[3]=3;
    f.ResetCounts();
    Run(f); Unchanged(f, unchanged);
    Require(f.nativeCalls == 1 && f.producerCalls == 1, "complete VR arms use one untouched StateFit pass");
    Require(f.finalPoseCalls==0,"interaction never observes preconversion animation wrist");
    Require(f.observed[0][0].weight == .25f && f.observed[0][1].weight == .5f,
            "native targets stay untouched; left arm does not depend on weapon target branch");
    FinishModelSpace(f);
    Require(f.finalPoseCalls==1,"fresh solved player pose invokes interaction callback exactly once");
    Require(weaponPoseCalls==4,"weapon pose stage shares the existing ModelSpace hook for all models");
    HandsGame::SetWeaponModelPoseCallback(nullptr);
    WeaponModelPose::State rendered{};Require(HandsGame::ReadWeaponModelPose(&rendered)&&rendered.player==reinterpret_cast<std::uintptr_t>(f.player.data()),
        "fresh final pose publishes native item roots without controller/profile coordinates");
    rendered.version=0;Require(!HandsGame::ReadWeaponModelPose(&rendered),"native model pose bridge rejects mismatched ABI");
    Require(std::memcmp(f.lateWristQuat[0], f.animationQuat[17].data(), sizeof(f.lateWristQuat[0])) != 0,
            "left wrist receives parent-compensated controller pose");
    auto before = HandsGame::Snapshot();
    Require(before.armSolved[0] == 1 && before.armSolved[1] == 1, "both complete chains are solved");

    struct StereoAttachment {unsigned ref,bone;float basis[9],position[3];};
    StereoAttachment attachment{901,32,{0,0,1,0,1,0,1,0,0},{2,3,4}};
    Put(f.modifier.data(),0x14,1u);
    Put(f.modifier.data(),0x18,attachment);
    Put(f.player.data(),0x328,attachment.ref);
    Put(f.player.data(),0x32C,std::uint8_t{1});
    Put(f.player.data(),0x330,attachment.bone);
    HandsGame::StereoFrameForTest({21,0,true,true});
    f.ResetCounts();Run(f);FinishModelSpace(f);
    const auto leftEye=f.bones;
    WeaponModelPose::State leftItem{},rightItem{};
    Require(HandsGame::ReadWeaponModelPose(&leftItem)&&leftItem.ref[0]==attachment.ref,
        "left eye publishes the exact registered item root");
    f.rotate=true;
    HandsGame::StereoFrameForTest({21,1,true,true});
    f.ResetCounts();Run(f);FinishModelSpace(f,false);
    for(const unsigned bone:{15u,16u,17u,21u,22u,23u,58u,59u})
        Require(!std::memcmp(&f.bones[bone],&leftEye[bone],sizeof(Bone)),
            "same native simulation shares full arm and held-item render matrices");
    attachment.position[0]=13;
    const float roll[]{0,0,.38268343f,.92387953f};
    ReferenceBasis(roll,attachment.basis);
    Put(f.modifier.data(),0x18,attachment);
    f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(HandsGame::ReadWeaponModelPose(&rightItem)&&rightItem.ref[0]==leftItem.ref[0]&&
        SameBasis(rightItem.basis[0],leftItem.basis[0]),"native attachment roll cannot rotate the second eye's item");
    for(unsigned axis=0;axis<3;++axis)
        Require(std::fabs(leftItem.position[0][axis]-rightItem.position[0][axis])<.001f,
            "both eyes retain the exact item position even if its native attachment moved");
    const auto nativeAttachment=Get<StereoAttachment>(f.modifier.data(),0x18);
    Require(!std::memcmp(&nativeAttachment,&attachment,sizeof(attachment)),
        "eye-local compensation preserves the updated gameplay attachment");
    f.want[0]=f.want[1]=false;
    f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(!std::memcmp(&f.bones[17],&leftEye[17],sizeof(Bone)),
        "tracking expiry during the second eye keeps the already rendered arm for that simulation");
    f.want[0]=f.want[1]=true;
    Put(f.sys.data(),0x48,std::uint32_t{124});
    f.ResetCounts();Run(f);FinishModelSpace(f);
    Require(!SameBasis(f.bones[58].basis,leftEye[58].basis),
        "an advanced native simulation never borrows a prior stereo arm pose");
    f.rotate=false;
    HandsGame::StereoFrameForTest({22,0,true,false});
    f.ResetCounts();Run(f);FinishModelSpace(f);
    f.rotate=true;
    HandsGame::StereoFrameForTest({22,1,true,false});
    f.ResetCounts();Run(f);FinishModelSpace(f);
    Require(!SameBasis(f.bones[58].basis,leftEye[58].basis),
        "sequential eyes keep the arm and item on their current world pose");
    HandsGame::StereoFrameForTest({});
    f.rotate=false;
    Put(f.player.data(),0x328,0u);
    Put(f.player.data(),0x32C,std::uint8_t{});
    Put(f.player.data(),0x330,0u);
    Put(f.modifier.data(),0x14,0u);

    f.absoluteTarget = true;
    for (int hand = 0; hand < 2; ++hand) {
        f.customTarget[hand][0] = f.expectedShoulder[hand][0]+(hand ? -20 : 20);
        f.customTarget[hand][1] = f.expectedShoulder[hand][1]-22;
        f.customTarget[hand][2] = f.expectedShoulder[hand][2]+18;
    }
    f.rotate = true; f.ResetCounts(); Run(f); FinishModelSpace(f);
    float solvedUpper[2][9]{}, solvedElbow[2][3]{};
    for (int hand = 0; hand < 2; ++hand) {
        const int upper = hand ? 21 : 15, lower = hand ? 22 : 16, wrist = hand ? 23 : 17;
        std::memcpy(solvedUpper[hand], f.bones[upper].basis, sizeof(solvedUpper[hand]));
        std::memcpy(solvedElbow[hand], f.bones[lower].p, sizeof(solvedElbow[hand]));
        float a[3]{}, b[3]{};
        for (int axis = 0; axis < 3; ++axis) {
            a[axis] = f.bones[lower].p[axis]-f.bones[upper].p[axis];
            b[axis] = f.bones[wrist].p[axis]-f.bones[lower].p[axis];
        }
        float aa = 0, bb = 0, ab = 0;
        for (int axis = 0; axis < 3; ++axis) { aa += a[axis]*a[axis]; bb += b[axis]*b[axis]; ab += a[axis]*b[axis]; }
        Require(std::fabs(std::sqrt(aa)-26) < .002f && std::fabs(std::sqrt(bb)-23) < .002f,
                "both original anatomical lengths are retained");
        Require(std::fabs(ab/std::sqrt(aa*bb)) < .8f, "reachable controller target gives a bent elbow");
        Require(!SameBasis(f.bones[upper].basis, f.expectedWristBasis[hand]), "upper arm moves rather than only wrist");
    }
    Require(std::fabs(solvedElbow[0][0]+solvedElbow[1][0]) < .002f &&
            std::fabs(solvedElbow[0][1]-solvedElbow[1][1]) < .002f &&
            std::fabs(solvedElbow[0][2]-solvedElbow[1][2]) < .002f,
            "left and right use symmetric complete two-bone solves");
    f.ResetCounts(); Run(f); FinishModelSpace(f);
    for (int hand = 0; hand < 2; ++hand)
        Require(SameBasis(f.bones[hand ? 21 : 15].basis, solvedUpper[hand]), "repeated frames do not accumulate IK");
    const float orbit[9] = {1,0,0, 0,1,0, 0,0,-1};
    std::memcpy(f.cameraBasis, orbit, sizeof(orbit));
    f.ResetCounts(); Run(f); FinishModelSpace(f);
    for (int hand = 0; hand < 2; ++hand)
        Require(SameBasis(f.bones[hand ? 21 : 15].basis, solvedUpper[hand]),
                "third-person orbit changes camera axes but does not move body anchors or arm solve");
    std::memcpy(f.cameraBasis, glacierIdentity, sizeof(glacierIdentity));

    // A late native aim animation can twist the arm about its length. The
    // identical physical controller target must still produce one fixed bend
    // plane, rather than inheriting that unrelated animation twist.
    f.ResetCounts(); Run(f);
    const float unrelatedTwist[4] = {.92387953f,0,0,.38268343f};
    for (int hand = 0; hand < 2; ++hand) {
        std::memcpy(f.bones[hand ? 21 : 15].basis,unrelatedTwist,sizeof(unrelatedTwist));
        std::memcpy(f.bones[hand ? 22 : 16].basis,unrelatedTwist,sizeof(unrelatedTwist));
    }
    FinishModelSpace(f);
    for (int hand = 0; hand < 2; ++hand) {
        const int upper = hand ? 21 : 15, lower = hand ? 22 : 16, wrist = hand ? 23 : 17;
        Require(SameBasis(f.bones[upper].basis,solvedUpper[hand]),
                "controller arm frame ignores animated axial twist");
        float a[3]{}, b[3]{}, hinge[3]{};
        for (int axis = 0; axis < 3; ++axis) {
            a[axis] = f.bones[lower].p[axis]-f.bones[upper].p[axis];
            b[axis] = f.bones[wrist].p[axis]-f.bones[lower].p[axis];
        }
        hinge[0] = a[1]*b[2]-a[2]*b[1]; hinge[1] = a[2]*b[0]-a[0]*b[2]; hinge[2] = a[0]*b[1]-a[1]*b[0];
        float length = 0; for (float value : hinge) length += value*value; length=std::sqrt(length);
        for (int axis = 0; axis < 3; ++axis)
            Require(std::fabs(f.bones[upper].basis[axis]-hinge[axis]/length) < .002f &&
                    std::fabs(f.bones[lower].basis[axis]-hinge[axis]/length) < .002f,
                    "the fixture's immutable +Z elbow hinge follows the bend on both mirrored hands, without assuming local Y");
    }
    f.heldWeapons=true;
    f.ResetCounts();Run(f);
    // Native long-gun IK changes translations during its late arm blend.
    // It must not change the VR rig's reach, elbow, or final weapon anchors.
    for(unsigned bone:{16u,17u,22u,23u}){
        f.bones[bone].p[0]*=.55f;f.bones[bone].p[1]+=7;f.bones[bone].p[2]-=3;
    }
    FinishModelSpace(f);
    f.ResetCounts(); Run(f);
    const float unrelatedAttacher[4] = {0,0,1,0};
    std::memcpy(f.bones[58].basis,unrelatedAttacher,sizeof(unrelatedAttacher));
    std::memcpy(f.bones[59].basis,unrelatedAttacher,sizeof(unrelatedAttacher));
    f.bones[58].p[2]+=27; // The rifle animation moves its free-hand attacher forward.
    f.bones[59].p[0]-=8;
    FinishModelSpace(f);
    Put(f.player.data(),0x348+0x60,std::uint32_t{777});
    Put(f.player.data(),0x348+0x64,std::uint8_t{1});
    Put(f.player.data(),0x348+0x68,std::uint32_t{31});
    Put(f.player.data(),0x2C8+0x60,std::uint32_t{666}); // Inactive slots can retain an old REF.
    const auto supportRest=f.immutablePose[59];const float restGrip[4]{.5f,0,0,.86602540f};
    std::memcpy(f.immutablePose[59].q,restGrip,sizeof(restGrip));
    f.ResetCounts();Run(f);
    // The exact late pose must be captured before the VR arm solve and its
    // rest-attacher restoration erase both native changes.
    f.bones[17].p[1]+=11;f.bones[17].p[2]-=6;
    const float lateGrip[4]{0,.38268343f,0,.92387953f};
    std::memcpy(f.bones[59].basis,lateGrip,sizeof(lateGrip));f.bones[59].p[0]+=9;
    const auto nativeLeft=NativeLocalWorld(f.bones,f.parents,17);
    const auto nativeAttacher=NativeLocalWorld(f.bones,f.parents,59);
    FinishModelSpace(f);
    Require(f.finalContext.nativeSupportRef==777&&SameBasis(f.finalContext.nativeSupportWrist.rotation,nativeLeft.rotation),
        "native support reference carries the final authored wrist separately from the rendered VR wrist");
    float restBasis[9]{},restoredAttacher[9]{};ReferenceBasis(f.immutablePose[59].q,restBasis);
    ReferenceCompose(restBasis,f.finalContext.nativeSupportOwner.rotation,restoredAttacher);
    Require(SameBasis(restoredAttacher,nativeAttacher.rotation),"native holding frame includes the final animated weapon-attacher rotation");
    for(unsigned a=0;a<3;++a){float restored=f.finalContext.nativeSupportOwner.position[a];
        for(unsigned c=0;c<3;++c)restored+=f.immutablePose[59].p[c]*f.finalContext.nativeSupportOwner.rotation[(2-c)*3+a];
        Require(std::fabs(restored-nativeAttacher.position[a])<.003f,"rest-normalized native owner preserves the actual final weapon attachment position");
        Require(std::fabs(f.finalContext.nativeSupportWrist.position[a]-nativeLeft.position[a])<.003f,
            "support reference uses the late native wrist, not StateFit or post-VR feedback");}
    for(unsigned busy=0;busy<2;++busy){
        f.ResetCounts();Run(f);f.weapon[1][busy?0xA2:0xA1]=1;FinishModelSpace(f);
        Require(!f.finalContext.nativeSupportRef,"reload/chamber ownership starting after StateFit cannot seed a transient holding pose");
        f.weapon[1][busy?0xA2:0xA1]=0;
    }
    Put(f.player.data(),0x2C8+0x64,std::uint8_t{1});f.ResetCounts();Run(f);FinishModelSpace(f);
    Require(!f.finalContext.nativeSupportRef,"an independently occupied left slot cannot become the rifle's authored support sample");
    Put(f.player.data(),0x2C8+0x64,std::uint8_t{0});
    f.immutablePose[59]=supportRest;
    Put(f.player.data(),0x348+0x60,std::uint32_t{0});
    Put(f.player.data(),0x2C8+0x60,std::uint32_t{701});
    Put(f.player.data(),0x2C8+0x64,std::uint8_t{1});
    f.gripOffset[0]=f.expectedGripOffset[0]=12;
    f.gripOffset[2]=f.expectedGripOffset[2]=-24;
    f.ResetCounts();Run(f);FinishModelSpace(f);
    Require(f.attachmentQueries>0,"held physical grip offset is queried on the safe pose phase");
    f.expectedGripOffset[0]=f.expectedGripOffset[2]=0;
    f.gripOffset[0]=151;
    f.ResetCounts();Run(f);FinishModelSpace(f); // Reject an unbounded callback displacement.
    f.gripOffset[0]=12;
    Put(f.player.data(),0x2C8+0x60,std::uint32_t{702});
    f.ResetCounts();Run(f);FinishModelSpace(f); // The old grip cannot affect another item.
    Put(f.player.data(),0x2C8+0x64,std::uint8_t{0});
    const unsigned queries=f.attachmentQueries;
    f.ResetCounts();Run(f);FinishModelSpace(f);
    Require(f.attachmentQueries==queries,"inactive native hand never receives an attachment offset");
    const float leftConversion[4] = {0,.38268343f,0,.92387953f};
    const float rightConversion[4] = {.5f,.5f,.5f,.5f};
    ReferenceBasis(leftConversion,f.conversion[58].data());
    ReferenceBasis(rightConversion,f.conversion[59].data());
    f.ResetCounts(); Run(f); FinishModelSpace(f);
    std::memcpy(f.conversion[58].data(),glacierIdentity,sizeof(glacierIdentity));
    std::memcpy(f.conversion[59].data(),glacierIdentity,sizeof(glacierIdentity));
    f.heldWeapons=false;

    {
        const auto emitJump=[](unsigned char* code,std::size_t& p,uintptr_t target){
            code[p++]=0xB8;WriteDword(code,p,target);code[p++]=0xFF;code[p++]=0xE0;
        };
        unsigned char previousResolver[8]{},previousType[24]{};
        const auto modifier=f.modifier;
        std::memcpy(previousResolver,f.executable+0xE5BE0,sizeof(previousResolver));
        std::memcpy(previousType,f.executable+0x2186E0,sizeof(previousType));
        std::size_t p=0;
        emitJump(f.executable+0xE5BE0,p,reinterpret_cast<uintptr_t>(&ResolveTestProp));
        constexpr unsigned char prefix[]{0x56,0x8B,0x74,0x24,0x08,0x85,0xF6,0x0F,0x84,0xB8,0,0,0,0x8B,0x06};
        auto* code=f.executable+0x2186E0;
        std::memcpy(code,prefix,sizeof(prefix));p=sizeof(prefix);code[p++]=0x5E;
        emitJump(code,p,reinterpret_cast<uintptr_t>(&TestPropType));
        FlushInstructionCache(GetCurrentProcess(),f.executable,0x5C0000);
        auto* table=f.executable+0x3D0400;
        Pointer(table,0x25C,f.executable+0x114000);
        unsigned variant=0;
        for(const auto type:{0xCA,0x27,0x7C,0x11C,0x60}){
            const unsigned hand=type==0x27||type==0x60?1:0;
            const auto slot=hand?0x348u:0x2C8u;
            const auto bone=58+hand,wrist=hand?23u:17u,ref=901u+2*variant+hand;
            ++variant;
            const auto handedBone=hand?31u:32u;
            const auto oldRef=Get<unsigned>(f.player.data(),slot+0x60),oldBone=Get<unsigned>(f.player.data(),slot+0x68);
            const auto oldActive=Get<unsigned char>(f.player.data(),slot+0x64);
            Pointer(f.weapon[hand].data(),0,table);Put(f.weapon[hand].data(),0x58,900u);
            Put(f.player.data(),slot+0x60,ref);Put(f.player.data(),slot+0x64,std::uint8_t(1));
            Put(f.player.data(),slot+0x68,handedBone);
            struct Attachment {unsigned ref,bone;float basis[9],position[3];};
            const Attachment grasp{ref,handedBone,{0,0,1,0,1,0,1,0,0},{}};
            Put(f.modifier.data(),0x14,1u);Put(f.modifier.data(),0x18,grasp);
            f.propType[hand]=type;
            for(bool oppositeGun:{false,true}){
                f.heldWeapons=oppositeGun;f.ResetCounts();Run(f);
                const float displaced[]{0,0,.70710678f,.70710678f};
                std::memcpy(f.bones[bone].basis,displaced,sizeof(displaced));f.bones[bone].p[2]+=25;
                FinishModelSpace(f,false);
                float rest[9]{},expected[9]{};
                ReferenceBasis(f.immutablePose[bone].q,rest);ReferenceCompose(rest,f.bones[wrist].basis,expected);
                Require(SameBasis(f.bones[bone].basis,expected),"held tool and cake socket ignores transient authored rotation");
                for(unsigned a=0;a<3;++a){
                    float position=f.bones[wrist].p[a];
                    for(unsigned c=0;c<3;++c)position+=f.immutablePose[bone].p[c]*f.bones[wrist].basis[(2-c)*3+a];
                    if(type==0x60)position-=3.5f*expected[3+a];
                    Require(std::fabs(f.bones[bone].p[a]-position)<.002f,"held prop keeps the same wrist-local grip with an opposite gun");
                }
            }
            f.propType[hand]=-1;f.heldWeapons=false;
            Put(f.player.data(),slot+0x60,oldRef);Put(f.player.data(),slot+0x64,oldActive);Put(f.player.data(),slot+0x68,oldBone);
        }
        const auto leftSlot=Get<std::array<unsigned char,12>>(f.player.data(),0x328);
        const auto rightSlot=Get<std::array<unsigned char,12>>(f.player.data(),0x3A8);
        struct Grasp {unsigned ref,bone;float basis[9],position[3];};
        unsigned pairRef=1001;
        for(const auto blade:{0x28,0x29,0x2A,0x2B,0x30,0x31,0x32,0x37,0x38,0x39,0x3C,0xBB,0xBC,0xC8,0xEA,0xEB,0x11D,0x13D,0x13F}){
            f.propType[0]=blade;
            const Grasp left{pairRef,32,{0,0,1,0,1,0,1,0,0},{}};
            Put(f.modifier.data(),0x14,1u);Put(f.modifier.data(),0x18,left);
            Put(f.player.data(),0x328,pairRef);Put(f.player.data(),0x32C,std::uint8_t(1));Put(f.player.data(),0x330,32u);
            Put(f.player.data(),0x3AC,std::uint8_t(1));Put(f.player.data(),0x3B0,31u);
            for(const auto other:{2,4,5,6,7,10,25,26,29,30,31,32,36,0x25,0x27,0xCA,0xC9,0xBB,0x60,0xD8}){
                f.propType[1]=other;
                Put(f.player.data(),0x3A8,pairRef+1);
                f.ResetCounts();Run(f);
                const float animated[]{0,0,.70710678f,.70710678f};
                std::memcpy(f.bones[58].basis,animated,sizeof(animated));f.bones[58].p[2]+=18;
                FinishModelSpace(f,false);
                float rest[9]{},expected[9]{};
                ReferenceBasis(f.immutablePose[58].q,rest);ReferenceCompose(rest,f.bones[17].basis,expected);
                Require(SameBasis(f.bones[58].basis,expected),"the left blade keeps its attachment while the right hand carries an independent item");
                for(unsigned a=0;a<3;++a){
                    float position=f.bones[17].p[a];
                    for(unsigned c=0;c<3;++c)position+=f.immutablePose[58].p[c]*f.bones[17].basis[(2-c)*3+a];
                    Require(std::fabs(f.bones[58].p[a]-position)<.002f,"the independent right-hand item cannot move the left blade off the grip");
                }
                pairRef+=2;
                Put(f.player.data(),0x328,pairRef);
                auto next=left;next.ref=pairRef;Put(f.modifier.data(),0x18,next);
            }
        }
        f.propType[0]=f.propType[1]=-1;
        Put(f.player.data(),0x328,leftSlot);Put(f.player.data(),0x3A8,rightSlot);
        f.modifier=modifier;
        std::memcpy(f.executable+0xE5BE0,previousResolver,sizeof(previousResolver));
        std::memcpy(f.executable+0x2186E0,previousType,sizeof(previousType));
        FlushInstructionCache(GetCurrentProcess(),f.executable,0x5C0000);
    }

    // Controller roll at a fixed target must keep the complete arm position.
    for (int axis = 0; axis < 3; ++axis) {
        std::memset(f.desiredRotation, 0, sizeof(f.desiredRotation)); f.desiredRotation[axis] = 1;
        f.ResetCounts(); Run(f); FinishModelSpace(f);
        for (int hand = 0; hand < 2; ++hand)
            Require(std::memcmp(f.bones[hand ? 22 : 16].p, solvedElbow[hand], sizeof(solvedElbow[hand])) == 0,
                    "pure wrist rotation preserves elbow position");
    }
    f.desiredRotation[0] = .70710677f; f.desiredRotation[1] = 0;
    f.desiredRotation[2] = 0; f.desiredRotation[3] = .70710677f;

    before = HandsGame::Snapshot();
    for (int hand = 0; hand < 2; ++hand)
        for (int axis = 0; axis < 3; ++axis)
            f.customTarget[hand][axis] = f.expectedShoulder[hand][axis]+(axis == 2 ? 100 : 0);
    f.ResetCounts(); Run(f); FinishModelSpace(f, true, false);
    auto after = HandsGame::Snapshot();
    Require(after.reachClamped[0] == before.reachClamped[0]+1 && after.reachClamped[1] == before.reachClamped[1]+1,
            "far controller targets clamp to native reach for both arms");
    for (int hand = 0; hand < 2; ++hand) {
        const auto& wrist = f.bones[hand ? 23 : 17]; const auto& shoulder = f.bones[hand ? 21 : 15];
        float squared = 0;
        for (int axis = 0; axis < 3; ++axis) { const float d = wrist.p[axis]-shoulder.p[axis]; squared += d*d; }
        Require(std::fabs(std::sqrt(squared)-48.54f) < .002f, "full reach retains a small elbow bend");
        std::memcpy(f.customTarget[hand], f.expectedShoulder[hand], sizeof(f.customTarget[hand]));
    }
    f.ResetCounts(); Run(f); FinishModelSpace(f, true, false);
    Require(HandsGame::Snapshot().reachClamped[0] == after.reachClamped[0]+1,
            "zero-distance folded arm is finite and clamped above singularity");

    HandsGame::ConfigureReach(1.15f);
    for(int hand=0;hand<2;++hand) {
        f.expectedArmStretch[hand]=1.15f;
        for(int axis=0;axis<3;++axis)
            f.customTarget[hand][axis]=f.expectedShoulder[hand][axis]+(axis==2?100:0);
    }
    f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
    for(int hand=0;hand<2;++hand) {
        const auto& wrist=f.bones[hand?23:17];const auto& shoulder=f.bones[hand?21:15];
        const auto& elbow=f.bones[hand?22:16];const auto& sleeve=f.bones[hand?24:18];
        for(unsigned a=0;a<3;++a)Require(std::fabs(sleeve.p[a]-elbow.p[a])<.003f,
            "extended sleeve skinning root stays at its solved elbow on either hand");
        float squared=0;
        for(int axis=0;axis<3;++axis){const float d=wrist.p[axis]-shoulder.p[axis];squared+=d*d;}
        Require(std::fabs(std::sqrt(squared)-55.821f)<.003f,"extended visual wrist remains bounded at 115 percent native reach");
        f.expectedArmStretch[hand]=55.f/48.54f;
        for(int axis=0;axis<3;++axis)
            f.customTarget[hand][axis]=f.expectedShoulder[hand][axis]+(axis==2?55:0);
    }
    for(int repeat=0;repeat<2;++repeat) {
        f.ResetCounts();Run(f);FinishModelSpace(f);
        Require(f.finalPoseCalls==1,"newly reachable controller is also the published final interaction wrist without accumulating stretch");
    }
    for(int hand=0;hand<2;++hand) {
        f.expectedArmStretch[hand]=1;
        for(int axis=0;axis<3;++axis)
            f.customTarget[hand][axis]=f.expectedShoulder[hand][axis]+(axis==2?40:0);
    }
    f.ResetCounts();Run(f);FinishModelSpace(f);
    for(int hand=0;hand<2;++hand)for(unsigned a=0;a<3;++a)
        Require(std::fabs(f.bones[hand?24:18].p[a]-f.bones[hand?22:16].p[a])<.003f,
            "returning to native reach restores auxiliary sleeve bones without accumulated scale");
    HandsGame::ConfigureReach(1);

    // VR targets remain authoritative beyond rig reach and at the shoulder,
    // in both world frames used by FinishModelSpace, without accumulated shifts.
    HandsGame::ConfigureTrackedHands(true);f.expectHostageRoots=true;
    // Existing user packages still carry 115%. Tracked IK must keep the
    // costume's original arm/sleeve lengths while reaching the real controller.
    HandsGame::ConfigureReach(1.15f);
    for(float visualScale:{1.f,.95f,1.f})for(float extension:{90.f,0.f,35.f})for(int repeat=0;repeat<2;++repeat){
        HandsGame::ConfigureReach(1.15f,visualScale);f.expectedArmStretch[0]=f.expectedArmStretch[1]=visualScale;
        for(int hand=0;hand<2;++hand)for(int axis=0;axis<3;++axis)
            f.customTarget[hand][axis]=f.expectedShoulder[hand][axis]+(axis==2?extension:0);
        f.ResetCounts();Run(f);FinishModelSpace(f);
        const auto tracked=HandsGame::Snapshot();
        Require(tracked.wristTargetErrorUnits[0]<.01f&&tracked.wristTargetErrorUnits[1]<.01f,
                "converted wrist and physical controller coincide after complete native IK");
        for(unsigned h=0;h<2;++h){
            const auto& shoulder=f.bones[h?21:15];const auto& elbow=f.bones[h?22:16];
            const auto& wrist=f.bones[h?23:17];float upper=0,lower=0;
            for(unsigned a=0;a<3;++a){upper+=(elbow.p[a]-shoulder.p[a])*(elbow.p[a]-shoulder.p[a]);
                lower+=(wrist.p[a]-elbow.p[a])*(wrist.p[a]-elbow.p[a]);}
            Require(std::fabs(std::sqrt(upper)-26*visualScale)<.003f&&std::fabs(std::sqrt(lower)-23*visualScale)<.003f,
                "tracked arms retain costume-native segment lengths despite legacy 115 percent stretch setting");
        }
    }
    for(int h=0;h<2;++h)for(int a=0;a<3;++a)f.customTarget[h][a]=f.expectedShoulder[h][a]+(a==2?90:0);
    f.ResetCounts();Run(f);FinishModelSpace(f);TestMirrorDraw(f);

    for(unsigned h=0;h<2;++h)for(unsigned a=0;a<3;++a)
        f.customTarget[h][a]=f.expectedShoulder[h][a]+(a==2?35.f:0.f);
    f.ResetCounts();Run(f);FinishModelSpace(f);TestMirrorDraw(f);
    const auto nativeMirrorPose=mirrorWorldPose;
    f.virtualOrigins=true;
    constexpr float shoulderShift[2][3]{{-12,4,20},{18,4,-6}};
    for(unsigned h=0;h<2;++h)for(unsigned a=0;a<3;++a)
        f.desiredShoulder[h][a]=f.expectedShoulder[h][a]+shoulderShift[h][a];
    HandsGame::ConfigureNativeArmReach(true);
    f.ResetCounts();Run(f);FinishModelSpace(f);
    for(unsigned h=0;h<2;++h){
        const auto& shoulder=f.bones[h?21:15];
        for(unsigned a=0;a<3;++a){
            float world=f.finalGroundPosition[a];
            for(unsigned c=0;c<3;++c)world+=shoulder.p[c]*f.finalGroundBasis[(2-c)*3+a];
            Require(std::fabs(world-f.desiredShoulder[h][a])<.004f,
                "bounded first-person arms start at the published virtual shoulders");
        }
    }
    TestMirrorDraw(f);
    for(unsigned i:{5u,15u,16u,17u,21u,22u,23u,58u,59u}){
        Require(SameBasis(mirrorWorldPose[i].basis,nativeMirrorPose[i].basis),
            "mirror keeps the native head and the same arm and attachment orientations with virtual shoulders");
        for(unsigned a=0;a<3;++a)
            Require(std::fabs(mirrorWorldPose[i].p[a]-nativeMirrorPose[i].p[a])<.004f,
                "mirror head, shoulders, elbows and hands stay aligned to the native body");
    }
    f.virtualOrigins=false;
    f.buttonView=f.heldWeapons=true;
    f.buttonEyeY=std::max(f.expectedShoulder[0][1],f.expectedShoulder[1][1])+32;
    const float standingHip=f.animationPosition[1][1];
    bool corrected=false;
    for(float drop:{0.f,20.f,46.f,20.f,0.f}){
        f.buttonEyeDrop=drop;
        f.animationPosition[1][1]=standingHip-drop*.3f;
        f.UpdateExpectedOrientation();
        for(unsigned h=0;h<2;++h)for(unsigned a=0;a<3;++a)
            f.customTarget[h][a]=f.expectedShoulder[h][a]+(a==2?28.f:a==1?-drop*.72f:0);
        f.ResetCounts();Run(f);FinishModelSpace(f);
        const auto solved=HandsGame::Snapshot();
        Require(std::fabs(solved.wristTargetErrorUnits[0]-.36f)<.01f&&std::fabs(solved.wristTargetErrorUnits[1]-.48f)<.01f,
                "button stance preserves the same visual wrist clearance across native torso movement");
        for(unsigned h=0;h<2;++h){
            const auto* shoulder=f.finalContext.shoulderPosition[h];
            const auto* native=f.expectedShoulder[h];
            Require(std::fabs(shoulder[0]-native[0])<.004f&&std::fabs(shoulder[2]-native[2])<.004f,
                "standing and button crouch preserve the native shoulder width and depth");
            if(!drop)Require(std::fabs(shoulder[1]-native[1])<.004f,
                "the button setting alone leaves standing shoulders at their native height");
            else{
                const float lowered=native[1]-shoulder[1];
                Require(lowered>=-.004f&&lowered<=std::min(drop,24.f)+.004f,
                    "the crouch correction lowers the native shoulder only within the camera's descent");
                if(drop==46&&lowered>1)corrected=true;
            }
        }
        if(drop==0||drop==46){
            f.heldWeapons=false;
            f.ResetCounts();Run(f);FinishModelSpace(f);
            TestTrackedRenderConversions(f);
            f.heldWeapons=true;
        }
    }
    Require(corrected,"the crouched sleeve clears the low camera while the native stance catches up");
    f.buttonView=f.heldWeapons=false;
    HandsGame::ConfigureNativeArmReach(true);HandsGame::ConfigureReach(1);
    f.expectedArmStretch[0]=f.expectedArmStretch[1]=1;
    for(int h=0;h<2;++h)for(int a=0;a<3;++a)
        f.customTarget[h][a]=f.expectedShoulder[h][a]+(a==2?90:0);
    f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
    const auto boundedArms=HandsGame::Snapshot();
    Require(boundedArms.wristTargetErrorUnits[0]>20&&boundedArms.wristTargetErrorUnits[1]>20,
        "native reach clamps distant controllers instead of translating shoulders to follow them");
    for(unsigned h=0;h<2;++h){
        const auto& shoulder=f.bones[h?21:15];const auto& elbow=f.bones[h?22:16];
        const auto& wrist=f.bones[h?23:17];float upper=0,lower=0;
        for(unsigned a=0;a<3;++a){upper+=std::pow(elbow.p[a]-shoulder.p[a],2);
            lower+=std::pow(wrist.p[a]-elbow.p[a],2);}
        Require(std::fabs(std::sqrt(upper)-26)<.003f&&std::fabs(std::sqrt(lower)-23)<.003f,
            "native reach preserves both costume segment lengths");
    }
    HandsGame::ConfigureNativeArmReach(false);
    HandsGame::ConfigureTrackedHands(false);HandsGame::ConfigureReach(1);f.expectHostageRoots=false;

    f.absoluteTarget = false; f.zeroDelta = true;
    f.animationQuat[1] = {0,.38268343f,0,.92387953f};
    f.animationQuat[14] = {0,0,.25881905f,.96592583f};
    f.UpdateExpectedOrientation();
    f.ResetCounts(); Run(f);
    const float lateClavicle[4] = {0,0,.5f,.86602540f};
    std::memcpy(f.bones[14].basis, lateClavicle, sizeof(lateClavicle));
    FinishModelSpace(f, true, false);
    Require(f.nativeCalls == 1, "late blend of clavicle is compensated without another animation pass");

    const float yaw[9] = {1,0,0, 0,1,0, 0,0,-1};
    std::memcpy(f.bones[0].basis, yaw, sizeof(yaw)); f.UpdateExpectedOrientation();
    f.ResetCounts(); Run(f); FinishModelSpace(f);
    f.state[40+16] = 999; f.state[40+20] = -999;
    f.ResetCounts(); Run(f); FinishModelSpace(f);
    Require(f.nativeCalls == 1, "rendered anchors ignore unreachable animation reach channels");

    f.want[1] = false; f.ResetCounts(); Run(f); FinishModelSpace(f);
    Require(std::memcmp(f.lateWristQuat[1], f.animationQuat[23].data(), sizeof(f.lateWristQuat[1])) == 0,
            "loss of one controller restores that complete arm's animation");
    f.want[1] = true; f.callbackAccepts = false; before = HandsGame::Snapshot();
    f.ResetCounts(); Run(f); FinishModelSpace(f, false);
    Require(f.finalPoseCalls==1,"disabled tracking retains a fresh native pose callback to stop bursts and pause grabs");
    Require(HandsGame::Snapshot().armSolved[0] == before.armSolved[0], "disabled tracker adds no skeletal overrides");
    f.callbackAccepts = true;

    std::array<unsigned char,12> actionManager{};std::array<unsigned char,32> action{};
    Pointer(f.player.data(),0x17C,actionManager.data());Pointer(actionManager.data(),4,action.data());
    Put(action.data(),4,int{7});before=HandsGame::Snapshot();
    f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(f.producerCalls==0&&f.finalPoseCalls==1&&f.finalContext.actionBusy&&
        HandsGame::Snapshot().armSolved[0]==before.armSolved[0],
        "native NPC interaction preserves authored arms and publishes a fresh pose without querying weapon grip");
    Put(f.player.data(),0x17C,uintptr_t{0});

    f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
    const auto nativeArmBones=f.bones;
    Pointer(f.player.data(),0x17C,actionManager.data());Pointer(actionManager.data(),4,action.data());
    Put(action.data(),0,executable+0x3923E0);Put(action.data(),4,std::uint32_t{0x1000000A});
    Pointer(action.data(),0x10,f.player.data());Pointer(action.data(),8,f.npcModel.data());
    HandsGame::ConfigureHostageArmOffset(35);f.expectHostageRoots=true;
    for(int repeat=0;repeat<3;++repeat){f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        for(const int upper:{15,21})for(int a=0;a<3;++a)
            Require(std::fabs(f.bones[upper].p[a]-nativeArmBones[upper].p[a]-(a==2?35.f:0.f))<.004f,
                "both hostage shoulders follow the VR eye setback without accumulated drift");
    }
    f.virtualOrigins=true;
    for(int h=0;h<2;++h){for(int a=0;a<3;++a){f.desiredShoulder[h][a]=f.bones[0].p[a];
        for(int c=0;c<3;++c)f.desiredShoulder[h][a]+=(nativeArmBones[h?21:15].p[c]+(c==2?60.f:0.f))*f.bones[0].basis[(2-c)*3+a];}}
    for(int repeat=0;repeat<3;++repeat){f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        for(int h=0;h<2;++h)for(int a=0;a<3;++a){float actual=f.bones[0].p[a];
            for(int c=0;c<3;++c)actual+=f.bones[h?21:15].p[c]*f.bones[0].basis[(2-c)*3+a];
            Require(std::fabs(actual-f.desiredShoulder[h][a])<.004f,"rendered arm origin follows the published VR shoulder instead of the captive skeleton");}
    }
    f.absoluteTarget=true;HandsGame::ConfigureReach(1.15f);
    HandsGame::ConfigureFirstPersonReach(false);
    f.expectedArmStretch[0]=f.expectedArmStretch[1]=1.f;
    for(int owner:{0,1})for(int repeat=0;repeat<3;++repeat){
        const int free=1-owner;
        for(unsigned a=0;a<3;++a){
            f.customTarget[owner][a]=f.expectedShoulder[owner][a]+(a==2?40.f:0.f);
            f.customTarget[free][a]=f.expectedShoulder[free][a]+(a==2?35.f:0.f);
        }
        f.contactHand=owner;f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        for(unsigned a=0;a<3;++a){float actual=f.bones[0].p[a];
            for(unsigned c=0;c<3;++c)actual+=f.bones[owner?23:17].p[c]*f.bones[0].basis[(2-c)*3+a];
            Require(std::fabs(actual-f.customTarget[owner][a])<.004f,"the gripping hand reaches within its native sleeve length");
            Require(std::fabs(f.bones[owner?21:15].p[a]-nativeArmBones[owner?21:15].p[a])<.004f,
                "the holding arm starts from its own native shoulder");}
        for(unsigned a=0;a<3;++a){float wrist=f.bones[0].p[a];
            for(unsigned c=0;c<3;++c)wrist+=f.bones[free?23:17].p[c]*f.bones[0].basis[(2-c)*3+a];
            Require(std::fabs(wrist-f.customTarget[free][a])<.004f,"free wrist follows the controller independently of the captive support shoulder");
            Require(std::fabs(f.bones[free?21:15].p[a]-nativeArmBones[free?21:15].p[a])<.004f,
                "both shoulders remain anatomical when the grip is transferred");}
    }
    HandsGame::ConfigureNativeArmReach(true);
    HandsGame::ConfigureFirstPersonReach(true);
    f.cameraControl.Mode(1);f.heldWeapons=true;
    for(int owner:{0,1}){
        const int free=1-owner;
        f.contactHand=owner;f.shoulderTravelMask=3;
        f.expectedArmStretch[owner]=HandsMath::FirstPersonArmStretch;
        f.expectedArmStretch[free]=HandsMath::FirstPersonArmStretch;
        for(int h=0;h<2;++h)for(unsigned a=0;a<3;++a)
            f.customTarget[h][a]=f.expectedShoulder[h][a]+(a==2?76.f:0.f);
        f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        const auto solved=HandsGame::Snapshot();
        Require(solved.wristTargetErrorUnits[free]>10&&solved.wristTargetErrorUnits[free]<17,
            "the free wrist is clamped within anatomical reach");
        Require(solved.wristTargetErrorUnits[owner]>10&&solved.wristTargetErrorUnits[owner]<17,
            "an unreachable back contact cannot pull the holding shoulder out of the rig");
        for(unsigned h=0;h<2;++h){
            const auto* shoulder=f.finalContext.shoulderPosition[h];
            const auto* rest=f.expectedShoulder[h];
            Require(std::hypot(shoulder[0]-rest[0],shoulder[1]-rest[1],shoulder[2]-rest[2])<3.5f,
                "both arms use bounded clavicle travel and keep the standard sleeve stretch cap");
        }
    }
    f.cameraControl.Mode(2);f.heldWeapons=false;f.shoulderTravelMask=0;
    HandsGame::ConfigureFirstPersonReach(false);
    HandsGame::ConfigureNativeArmReach(false);
    HandsGame::ConfigureReach(1);f.expectedArmStretch[0]=f.expectedArmStretch[1]=1;
    f.contactHand=-1;f.absoluteTarget=false;
    f.virtualOrigins=false;
    Put(f.player.data(),0x17C,uintptr_t{0});f.expectHostageRoots=false;f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
    for(const int upper:{15,21})for(int a=0;a<3;++a)
        Require(std::fabs(f.bones[upper].p[a]-nativeArmBones[upper].p[a])<.004f,"release restores native arm origins");
    HandsGame::ConfigureHostageArmOffset(0);

    const bool priorHeld=f.heldWeapons;f.heldWeapons=true;
    Put(f.weapon[1].data(),0xA1,std::uint8_t{1});
    f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(f.producerCalls==0&&f.finalPoseCalls==1&&f.finalContext.actionBusy,
        "native reload animation owns authored arms even without a linked action");
    Require(f.finalContext.reloadView,"unlinked firearm reload permits shared FPS heading without enabling arm IK");
    Pointer(f.player.data(),0x17C,actionManager.data());Pointer(actionManager.data(),4,action.data());
    for(int id:{12,13,14,15}){
        Put(action.data(),4,id);f.ResetCounts();Run(f);FinishModelSpace(f,false);
        Require(f.producerCalls==0&&f.finalContext.actionBusy&&f.finalContext.reloadView,
            "linked reload/chamber preserves authored arms but keeps shared camera turning");
    }
    Put(action.data(),4,int{7});f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(!f.finalContext.reloadView,"item/NPC actions cannot use the reload heading exception");
    Put(action.data(),4,int{13});f.player[0xFF5]=1;f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(!f.finalContext.reloadView,"forced native camera cannot use reload heading");f.player[0xFF5]=0;
    f.player[0x88]=1;f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(!f.finalContext.reloadView,"cinematic reload cannot open the shared camera gate");f.player[0x88]=0;
    const auto heldForReload=f.heldWeapons;f.heldWeapons=false;f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(!f.finalContext.reloadView,"reload heading requires a current firearm");f.heldWeapons=heldForReload;
    Put(f.player.data(),0x17C,uintptr_t{0});
    Put(f.weapon[1].data(),0xA1,std::uint8_t{0});f.heldWeapons=priorHeld;

    f.ResetCounts(); Run(f); before = HandsGame::Snapshot();
    f.parents[16] = 17; FinishModelSpace(f, false); f.parents[16] = 15;
    Require(HandsGame::Snapshot().armRejected[0] == before.armRejected[0]+1 &&
            HandsGame::Snapshot().armSolved[1] == before.armSolved[1]+1,
            "invalid late left chain rejects only that hand and avoids partial commit");
    f.animationQuat[17] = {1,0,0,1}; f.ResetCounts(); Run(f);
    Require(f.producerCalls == 0, "invalid context quaternion fails closed");
    f.animationQuat[17] = {0,0,0,1};
    f.parents[16] = 17; f.ResetCounts(); Run(f);
    Require(f.producerCalls == 0, "cyclic parent hierarchy fails closed");
    f.parents[16] = 15;
    f.lookup[5] = 255; f.ResetCounts(); Run(f);
    Require(f.producerCalls == 0, "missing head anchor fails closed"); f.lookup[5] = 5;
    f.lookup[56] = 255; f.ResetCounts(); Run(f);
    Require(f.producerCalls == 0, "missing native ground fails closed"); f.lookup[56] = 0;

    Put(f.gui.data(), 0x31C, DWORD{1});
    Require(HandsGame::MenuAllowed(), "UI gate opens for active menu");
    Pointer(f.gui.data(),0x324,f.topWindow.data());f.topWindow[0x8E]=0;
    Require(HandsGame::ScreenState().nativeListsAllowed,"non-pausing native action lists can retain controller selection ownership");
    f.topWindow[0x8E]=1;
    Require(!HandsGame::ScreenState().nativeListsAllowed,"pausing windows revoke native context selection ownership");
    f.player[0x88]=1;f.cameraControl.Mode(7);
    Require(HandsGame::MenuAllowed()&&!HandsGame::CutsceneAllowed(),"death/results menu wins over the underlying scripted camera");
    f.player[0x88]=0;f.cameraControl.Mode(2);
    Pointer(f.data.data(),0xA40,nullptr);
    Require(HandsGame::MenuAllowed() && !HandsGame::InputAllowed(),"main menu navigation works without a mission player");
    Pointer(f.data.data(),0xA40,f.player.data());
    Require(!HandsGame::InputAllowed(), "input gate closes in menu"); f.ResetCounts(); Run(f);
    Require(f.producerCalls == 0, "menu disables arm solve");
    FinishModelSpace(f,false);
    Require(f.finalPoseCalls==0,"native menus suppress final player interaction callback");
    Put(f.gui.data(), 0x31C, DWORD{0});
    Require(!HandsGame::MenuAllowed(),"UI gate closes when native menu is absent");
    Pointer(f.data.data(),0xA40,nullptr);
    Require(HandsGame::MenuAllowed()&&HandsGame::ScreenState().flat,"newspaper/front-end without a window stack or gameplay player is a visible navigable UI frame");
    Pointer(f.menu.data(),4,nullptr);
    Require(HandsGame::MenuAllowed()&&HandsGame::ScreenState().flat,"front-end also works while its XML GUI is being recreated");
    Pointer(f.data.data(),0xA40,f.player.data());Pointer(f.menu.data(),4,f.gui.data());
    Pointer(f.menu.data(),4,nullptr); Require(!HandsGame::MenuAllowed(),"unreadable native GUI fails closed");
    Pointer(f.menu.data(),4,f.gui.data());
    f.engine[0xBC] = 1; Require(!HandsGame::InputAllowed()&&HandsGame::MenuAllowed()&&HandsGame::ScreenState().nativeInventoryAllowed,
        "native pause closes gameplay but can retain an already owned inventory; ordinary menu navigation remains available"); f.engine[0xBC] = 0;
    f.player[0x88] = 1; Require(!HandsGame::InputAllowed(), "input gate closes in cutscene"); f.player[0x88] = 0;
    f.cameraControl.Mode(1);f.player[0x104D]=0;f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(HandsGame::InputAllowed()&&HandsGame::ReadNativeControlState().traversal&&f.producerCalls==0&&
        f.finalPoseCalls==1&&f.finalContext.actionBusy,
        "ledge/pipe console strategy retains native movement and authored arms while publishing a traversal-owned camera pose");
    {
        unsigned char captive[0x9DA]{},captiveTable[0x124]{},manager[8]{};
        const auto oldManager=Get<std::uintptr_t>(f.player.data(),0x17C);
        const auto oldScene=Get<std::uintptr_t>(f.engine.data(),0x90);
        Pointer(f.engine.data(),0x90,f.camera.data());
        Pointer(f.player.data(),0x17C,manager);
        Pointer(captive,0,captiveTable);
        Put(captiveTable,0x120,executable+0xE7770);
        captive[0x9D9]=4;
        Pointer(f.player.data(),0x1050,captive);
        f.player[0xFF5]=1;
        f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        Require(f.producerCalls==1&&f.finalPoseCalls==1&&!f.finalContext.actionBusy,
            "native hostage in locked console mode keeps tracked arms and allows an inventory draw after the action queue clears");
        HandsGame::ConfigureTrackedHands(true);
        f.virtualOrigins=true;f.contactHand=0;
        f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        TestTrackedRenderConversions(f,true);
        f.virtualOrigins=false;f.contactHand=-1;
        HandsGame::ConfigureTrackedHands(false);
        Pointer(f.player.data(),0x1050,nullptr);
        f.ResetCounts();Run(f);FinishModelSpace(f,true,false);
        Require(f.producerCalls==1&&f.finalPoseCalls==1&&!f.finalContext.actionBusy,
            "both tracked arms survive the idle console frame after release clears the victim link");
        Pointer(f.engine.data(),0x90,f.cameraGeom.data());
        f.ResetCounts();Run(f);FinishModelSpace(f,false);
        Require(f.producerCalls==0&&f.finalPoseCalls==0,
            "a different scene cannot borrow the released hostage arm view");
        Put(f.player.data(),0x17C,oldManager);
        Put(f.engine.data(),0x90,oldScene);
        f.player[0xFF5]=0;
    }
    // Clothes/card/switch animations share this locked console camera with
    // climbing. The exit movement gate needs actual traversal ownership.
    std::uintptr_t savedPlayerTable=0;std::memcpy(&savedPlayerTable,f.player.data(),sizeof(savedPlayerTable));
    Pointer(f.player.data(),0,f.executable+0x390E8C);
    Pointer(f.player.data(),0x654,f.cameraControl.strategy);
    Pointer(f.player.data(),0x5D0+3*4,f.cameraControl.strategy);
    Require(!HandsGame::ReadNativeControlState().movementTraversal,
        "primary movement with a locked action camera must not arm window exit suppression");
    for(unsigned type:{10u,11u,12u,13u,14u,15u,17u,18u,23u}){
        Pointer(f.player.data(),0x5D0+type*4,f.cameraControl.strategy);
        const auto state=HandsGame::ReadNativeControlState();
        Require(state.movementTraversal&&static_cast<unsigned>(state.movement)==type,
            "owned native climbing/window/jump movement arms traversal exit protection");
        Pointer(f.player.data(),0x5D0+type*4,nullptr);
    }
    {
        struct Attachment {unsigned ref,bone;float basis[9],position[3];};
        constexpr unsigned slot=0x2C8;
        Attachment knife{801,32,{0,0,1,0,1,0,1,0,0},{0,0,0}};
        Put(f.modifier.data(),0x14,1u);
        Put(f.modifier.data(),0x18,knife);
        Put(f.player.data(),slot+0x60,knife.ref);
        Put(f.player.data(),slot+0x64,std::uint8_t{1});
        Put(f.player.data(),slot+0x68,knife.bone);
        const auto check=[&](unsigned type,bool anchored,bool changeItem=false){
            Pointer(f.player.data(),0x5D0+type*4,f.cameraControl.strategy);
            f.climbingAttachmentExpected=anchored;
            f.ResetCounts();Run(f);
            if(changeItem)Put(f.player.data(),slot+0x60,knife.ref+1);
            FinishModelSpace(f,false);
            Require(f.producerCalls==0,"climb keeps the native wrist and bypasses tracked arm IK");
            for(unsigned h=0;h<2;++h)
                Require(!std::memcmp(f.lateWristQuat[h],f.animationQuat[h?23:17].data(),4*sizeof(float)),
                    "both wrist orientations remain authored while climbing");
            for(unsigned h=0;h<2;++h){
                const unsigned index=58+h,wrist=h?23:17;
                const bool restore=anchored&&!h;
                const auto localPosition=restore?f.immutablePose[index].p:f.animationPosition[index].data();
                const auto localRotation=restore?f.immutablePose[index].q:f.animationQuat[index].data();
                float localBasis[9]{},expectedBasis[9]{};
                ReferenceBasis(localRotation,localBasis);
                ReferenceCompose(localBasis,f.bones[wrist].basis,expectedBasis);
                Require(SameBasis(f.bones[index].basis,expectedBasis),"only the exact held left item has a wrist-relative bind orientation");
                for(unsigned axis=0;axis<3;++axis){
                    float expected=f.bones[wrist].p[axis];
                    for(unsigned c=0;c<3;++c)expected+=localPosition[c]*f.bones[wrist].basis[(2-c)*3+axis];
                    Require(std::fabs(f.bones[index].p[axis]-expected)<.002f,
                        "only the exact held left item stays at the authored grip throughout climbing");
                }
            }
            f.climbingAttachmentExpected=false;
            Put(f.player.data(),slot+0x60,knife.ref);
            Pointer(f.player.data(),0x5D0+type*4,nullptr);
        };
        check(17,true);
        check(18,true);
        check(17,false,true);
        check(10,false);
        // Cache an actually rendered held wrist while standing, then let the
        // ladder roll the forearm and left wrist as it reaches a lower rung.
        Pointer(f.player.data(),0x654,nullptr);
        f.cameraControl.Mode(2);
        f.player[0x104D]=1;
        f.ResetCounts();Run(f);FinishModelSpace(f,false);
        const auto heldWrist=f.bones[17];
        const auto wristAnimation=f.animationQuat[17],forearmAnimation=f.animationQuat[16];
        f.animationQuat[17]={0,0,.70710678f,.70710678f};
        f.animationQuat[16]={.38268343f,0,0,.92387953f};
        Pointer(f.player.data(),0x654,f.cameraControl.strategy);
        Pointer(f.player.data(),0x5D0+17*4,f.cameraControl.strategy);
        f.cameraControl.Mode(1);
        f.player[0x104D]=0;
        Put(f.player.data(),slot+0x60,0u);
        Put(f.player.data(),0x3A8,knife.ref);
        Put(f.player.data(),0x3AC,std::uint8_t{1});
        Put(f.player.data(),0x3B0,31u);
        f.ResetCounts();Run(f);FinishModelSpace(f,false);
        Put(f.player.data(),slot+0x60,knife.ref);
        Put(f.player.data(),0x3A8,0u);
        Put(f.player.data(),0x3AC,std::uint8_t{});
        Put(f.player.data(),0x3B0,0u);
        f.climbingAttachmentExpected=true;
        f.ResetCounts();Run(f);FinishModelSpace(f,false);
        Require(SameBasis(f.bones[17].basis,heldWrist.basis),
            "descending a ladder keeps the carried left orientation through native forearm roll");
        Require(!std::memcmp(f.lateWristQuat[1],f.animationQuat[23].data(),4*sizeof(float)),
            "the free right wrist follows the native rung animation");
        f.climbingAttachmentExpected=false;
        f.animationQuat[17]=wristAnimation;f.animationQuat[16]=forearmAnimation;
        Pointer(f.player.data(),0x5D0+17*4,nullptr);
        Put(f.modifier.data(),0x14,0u);
        check(17,false);
        Put(f.player.data(),slot+0x60,0u);
        Put(f.player.data(),slot+0x64,std::uint8_t{});
        Put(f.player.data(),slot+0x68,0u);
    }
    Pointer(f.player.data(),0x654,f.camera.data());
    Require(!HandsGame::ReadNativeControlState().movementTraversal,
        "foreign current movement cannot borrow a different owned traversal movement");
    Pointer(f.player.data(),0x654,nullptr);Pointer(f.player.data(),0x5D0+3*4,nullptr);
    Pointer(f.player.data(),0,reinterpret_cast<void*>(savedPlayerTable));
    f.player[0x104D]=1;Require(!HandsGame::ReadNativeControlState().traversal,
        "ordinary third-person transition does not acquire the native traversal input lease");
    Require(HandsGame::ReadNativeControlState().firstPersonAllowed,"transition alignment requires native view toggle permission");
    f.player[0x104D]=0;Require(!HandsGame::ReadNativeControlState().firstPersonAllowed,
        "locked native traversal cannot authorize alignment even during an intermediate FPS camera");f.player[0x104D]=1;
    unsigned char traversalCamera[0x30]{};
    Put(traversalCamera,0x2C,std::uint32_t(0x04000000));
    Pointer(f.data.data(),0x6978,traversalCamera);Pointer(f.cameraControl.controller,0x24,traversalCamera);
    Pointer(f.cameraControl.controller,0xA8,f.cameraControl.strategy);
    for(int mode:{4,5}){
        f.cameraControl.Mode(mode);
        Require(HandsGame::ReadNativeControlState().traversal,
            "verified observer traversal retains authored stick axes instead of HMD-relative walking");
        f.cameraControl.controller[0x21]=4;
        Require(!HandsGame::ReadNativeControlState().traversal,"unready observer cannot claim traversal input");
        f.cameraControl.controller[0x21]=5;
    }
    Pointer(f.data.data(),0x6978,f.camera.data());Pointer(f.cameraControl.controller,0x24,f.camera.data());
    Pointer(f.cameraControl.controller,0xA8,nullptr);
    f.cameraControl.Mode(2);
    for(int mode:{7,8}) {
        f.cameraControl.Mode(mode);f.ResetCounts();Run(f);FinishModelSpace(f,false);
        Require(!HandsGame::InputAllowed()&&HandsGame::CutsceneAllowed()&&f.producerCalls==0&&f.finalPoseCalls==0,
            "positional/dialog camera without +88 preserves native actor animation and blocks interaction");
    }
    f.cameraControl.Mode(2);f.player[0xFF5]=1;f.ResetCounts();Run(f);FinishModelSpace(f,false);
    Require(f.producerCalls==0&&f.finalPoseCalls==0,"forced authored third-person action keeps native arms");
    Require(HandsGame::InputAllowed()&&!HandsGame::CutsceneAllowed(),"forced ordinary player camera keeps dragging controls without overwriting native arms");f.player[0xFF5]=0;
    f.ResetCounts();Run(f);f.cameraControl.Mode(8);FinishModelSpace(f,false);
    Require(f.finalPoseCalls==0,"dialog transition between StateFit and ModelSpace discards pending VR pose");f.cameraControl.Mode(2);
    Pointer(f.modifier.data(), 0x308, f.ragdoll.data()); f.ragdoll[0x21B] = 1;
    Require(!HandsGame::InputAllowed(), "input gate closes in active ragdoll"); f.ragdoll[0x21B] = 0;
    f.ragdoll[0x21B]=1;
    Require(HandsGame::MenuAllowed()&&HandsGame::ScreenState().flat&&!HandsGame::ScreenState().nativeListsAllowed&&!HandsGame::ScreenState().nativeInventoryAllowed,"death ragdoll preserves UI input and flat capture while revoking inventory/item ownership");
    f.ragdoll[0x21B]=0;
    Require(HandsGame::InputAllowed(), "input gameplay gate recovers after native action");
    Unchanged(f, unchanged);
    const auto stats = HandsGame::Snapshot();
    Require(stats.installed && stats.armSolved[0] > 10 && stats.armSolved[1] > 10 &&
            stats.armRejected[0] >= 1 && stats.reachClamped[0] >= 2 && stats.contextRejected >= 4,
            "diagnostics report complete arms, clamping and fail-closed context");
    f.parents[26]=17;f.parents[27]=26;f.parents[41]=23;
    for(unsigned bone:{26u,27u,41u})f.immutablePose[bone]={{0,0,0,1},{3,0,0}};
    const Bone savedAttacher=f.bones[58];const auto savedPosition=f.bones[26].p[0];
    Require(HandsGame::CurlFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),0,1),"finger pose uses validated native rig");
    float closed[4]{};std::memcpy(closed,f.bones[26].basis,sizeof(closed));
    Require(std::fabs(closed[1])>.4f&&std::fabs(closed[3])<.95f,"grip closes finger phalanges");
    HandsGame::CurlFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),0,1);
    Require(!std::memcmp(closed,f.bones[26].basis,sizeof(closed)),"finger curl never accumulates across frames");
    Require(!std::memcmp(&savedAttacher,&f.bones[58],sizeof(Bone))&&f.bones[26].p[0]==savedPosition,"finger curl preserves weapon attacher and positions");
    HandsGame::CurlFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),0,0);
    Require(f.bones[26].basis[0]==0&&f.bones[26].basis[1]==0&&f.bones[26].basis[2]==0&&f.bones[26].basis[3]==1,"released grip restores open rest pose");
    f.parents[28]=17;f.parents[42]=23;
    f.immutablePose[28]={{0,0,0,1},{0,-2,0}};f.immutablePose[42]={{0,0,0,1},{0,2,0}};
    for(int hand=0;hand<2;++hand){
        HandsGame::CurlFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),hand,1);
        const unsigned thumb=hand?42:28;const float lateral[3]={0,hand?1.f:-1.f,0};float bent[3]{};
        QuaternionVector(f.bones[thumb].basis,lateral,bent);
        Require(bent[2]>.7f,"mirrored thumbs oppose toward the palm instead of twisting around the fingers' axis");
    }
    HandsGame::WeaponFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),0,0);
    float readyIndex[4]{};std::memcpy(readyIndex,f.bones[26].basis,sizeof(readyIndex));
    HandsGame::WeaponFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),0,1);
    Require(std::fabs(f.bones[26].basis[1])>std::fabs(readyIndex[1])+.1f,
        "left weapon index curls when its trigger is squeezed");
    HandsGame::WeaponFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),0,0);
    Require(!std::memcmp(readyIndex,f.bones[26].basis,sizeof(readyIndex)),
        "left trigger returns to its ready pose without accumulated rotations");
    {
        const float knuckle[][3]{{10.11f,-2.99f,-.32f},{10.45f,-.56f,-.08f},{9.85f,2.04f,.11f},{8.99f,3.79f,.42f}};
        for(unsigned hand=0;hand<2;++hand){
            for(unsigned i=0;i<4;++i){
                const unsigned bone=26+15*hand+3*i;
                f.parents[bone]=hand?23:17;
                f.immutablePose[bone]={{0,0,0,1},{knuckle[i][0],hand?-knuckle[i][1]:knuckle[i][1],knuckle[i][2]}};
            }
            const unsigned index=26+15*hand,middle=index+3,thumb=index+12;
            f.parents[index+1]=static_cast<unsigned char>(index);
            f.parents[index+2]=static_cast<unsigned char>(index+1);
            f.parents[thumb]=hand?23:17;
            f.immutablePose[index+1]={{0,0,0,1},{3.98f,0,0}};
            f.immutablePose[index+2]={{0,0,0,1},{3.12f,0,0}};
            f.immutablePose[thumb]={{0,0,0,1},{2,hand?5.f:-5.f,0}};
            for(unsigned j=1;j<=2;++j){
                f.parents[middle+j]=static_cast<unsigned char>(middle+j-1);
                f.immutablePose[middle+j]={{0,0,0,1},{j==1?4.88f:3.09f,0,0}};
            }
            const unsigned little=index+9;
            f.immutablePose[little].q[2]=std::sin(.14f);
            f.immutablePose[little].q[3]=std::cos(.14f);
            const auto curl=[&](float trigger){
                return HandsGame::WeaponFingersForTest(reinterpret_cast<uintptr_t>(f.model.data()),hand,trigger);
            };
            Require(curl(0),"trigger grip resolves knuckles at their native wrist offsets");
            float ready[3][4]{},holding[4]{},opposing[4]{};
            for(unsigned i=0;i<3;++i)std::memcpy(ready[i],f.bones[index+i].basis,16);
            std::memcpy(holding,f.bones[middle].basis,16);
            std::memcpy(opposing,f.bones[thumb].basis,16);
            Require(std::fabs(holding[1])>.2f,"the ordinary fingers close at the knuckle around the grip");
            if(hand==0){
                const float finger[3]{1,0,0};float centered[3]{};
                QuaternionVector(f.bones[little].basis,finger,centered);
                Require(std::fabs(centered[1])<.15f&&std::fabs(f.bones[middle+1].basis[1])>.55f&&
                    std::fabs(f.bones[middle+2].basis[1])>.50f,
                    "left holding fingers converge at their knuckles and wrap the handle at both joints");
            }
            Require(curl(.5f),"analog trigger updates the index");
            float half[3]{};
            for(unsigned i=0;i<3;++i)half[i]=std::fabs(f.bones[index+i].basis[1]);
            Require(curl(1),"full trigger press reaches the same finger chain");
            for(unsigned i=0;i<3;++i)
                Require(half[i]>std::fabs(ready[i][1])+.035f&&std::fabs(f.bones[index+i].basis[1])>half[i]+.035f,
                    "the index knuckle and phalanges bend progressively in both hands");
            Require(!std::memcmp(holding,f.bones[middle].basis,16)&&!std::memcmp(opposing,f.bones[thumb].basis,16),
                "trigger input preserves the other fingers and never selects the thumb");
            Require(curl(0),"trigger release restores the same grip");
            for(unsigned i=0;i<3;++i)Require(!std::memcmp(ready[i],f.bones[index+i].basis,16),"index release is repeatable");
            if(hand==0){
                SYSTEM_INFO info{};GetSystemInfo(&info);
                const auto page=info.dwPageSize;
                auto* region=static_cast<unsigned char*>(VirtualAlloc(nullptr,2*page,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
                Require(region!=nullptr,"allocate a partially readable bind-pose fixture");
                DWORD old=0;
                Require(VirtualProtect(region+page,page,PAGE_NOACCESS,&old)!=0,"protect the unused end of the bind pose");
                constexpr auto prefix=41*sizeof(f.immutablePose[0]);
                auto* partial=region+page-prefix;
                std::memcpy(partial,f.immutablePose.data(),prefix);
                Pointer(f.model.data(),4,partial);
                Require(curl(1)&&std::fabs(f.bones[index].basis[1])>half[0]+.035f,
                    "partial bind data retain the per-joint fallback");
                Require(curl(0),"release through the fallback");
                for(unsigned i=0;i<3;++i)Require(!std::memcmp(ready[i],f.bones[index+i].basis,16),"fallback preserves the left index pose");
                Pointer(f.model.data(),4,f.immutablePose.data());
                VirtualFree(region,0,MEM_RELEASE);
            }
            float point[3]{};
            Require(HandsGame::ReadMagazinePalm(reinterpret_cast<std::uintptr_t>(f.player.data()),hand,point)&&
                point[0]>7.6f&&point[0]<7.8f&&std::fabs(point[1]-(hand?-.57f:.57f))<.02f,
                "magazine palm uses the mirrored native knuckles past the thumb");
        }
    }
    {
        std::array<std::array<char,0x40>,60> suit{},disguise{};
        const char* names[4]{"xtra_lmus_shoulder","xtra_lmus_bicep1","xtra_rmus_shoulder","xtra_rmus_bicep1"};
        const unsigned parents[4]{15,16,21,22};
        const auto solveSleeves=[&] {
            for(int h=0;h<2;++h)HandsGame::UpdateSleeveHelpersForTest(reinterpret_cast<uintptr_t>(f.player.data()),reinterpret_cast<uintptr_t>(f.model.data()),h);
        };
        const auto handle=[](const void* definitions){return static_cast<unsigned>(reinterpret_cast<uintptr_t>(definitions))|0x80000000u;};
        for(unsigned j=0;j<4;++j){
            std::strcpy(suit[44+j].data()+0x1C,names[j]);std::strcpy(disguise[50+j].data()+0x1C,names[j]);
            for(unsigned i:{44+j,50+j}){
                f.parents[i]=parents[j];f.immutablePose[i]={{0,0,0,1},{j%2?5.f:.2f,0,0}};
                f.bones[i].p[0]=-9;
            }
        }
        for(unsigned i:{16u,17u,22u,23u}){
            std::memcpy(f.bones[i].p,f.immutablePose[i].p,sizeof(f.bones[i].p));f.bones[i].p[0]*=1.1f;
        }
        Put(f.primitiveBoneProperties.data(),4,handle(suit.data()));solveSleeves();
        for(unsigned j=0;j<4;++j){
            Require(std::fabs(f.bones[44+j].p[0]-f.immutablePose[44+j].p[0]*1.1f)<.001f,"named sleeve helper follows the solved arm on a non-stock rig");
            Require(f.bones[50+j].p[0]==-9,"unrelated bone is untouched before changing clothing");
            f.bones[44+j].p[0]=-9;
        }
        Put(f.primitive.data(),2,static_cast<unsigned short>(1));Put(f.primitive.data(),0x90,handle(disguise.data()));solveSleeves();
        for(unsigned j=0;j<4;++j){
            Require(std::fabs(f.bones[50+j].p[0]-f.immutablePose[50+j].p[0]*1.1f)<.001f,"new costume definitions update the new sleeve helpers at the same bone count");
            Require(f.bones[44+j].p[0]==-9,"old helper indices are not reused in the new costume");
        }
        Put(f.primitive.data(),2,static_cast<unsigned short>(7));Put(f.primitiveBoneProperties.data(),4,0u);
    }
    // Held items render from registered attachment + converted skeleton,
    // while the item's standalone geometry can remain at its pickup position.
    HandsGame::Context capture{};capture.player=reinterpret_cast<uintptr_t>(f.player.data());
    std::memcpy(capture.bodyBasis,glacierIdentity,sizeof(capture.bodyBasis));
    for(int a=0;a<3;++a){capture.bodyBasis[a]=-capture.bodyBasis[a];capture.bodyBasis[6+a]=-capture.bodyBasis[6+a];}
    capture.bodyPosition[0]=1000;capture.bodyPosition[1]=2000;capture.bodyPosition[2]=3000;
    struct Attachment {unsigned ref,bone;float basis[9],position[3];};
    Put(f.modifier.data(),0x14,2u);
    for(unsigned hand=0;hand<2;++hand){
        const unsigned slot=hand?0x348:0x2C8,index=58+hand,ref=701+hand,id=hand?31:32;
        Put(f.player.data(),slot+0x60,ref);Put(f.player.data(),slot+0x64,static_cast<unsigned char>(1));Put(f.player.data(),slot+0x68,id);
        Attachment attachment{};attachment.ref=ref;attachment.bone=id;
        std::memcpy(attachment.basis,glacierIdentity,sizeof(attachment.basis));
        attachment.position[0]=2;attachment.position[1]=3;attachment.position[2]=4;
        Put(f.modifier.data(),0x18+hand*sizeof(attachment),attachment);
        std::memcpy(f.bones[index].basis,glacierIdentity,sizeof(glacierIdentity));
        f.bones[index].p[0]=10;f.bones[index].p[1]=20;f.bones[index].p[2]=30;
        std::memcpy(f.conversion[index].data(),glacierIdentity,sizeof(glacierIdentity));
        HandsMath::Transform rendered{};std::uint32_t actual=0;
        Require(HandsGame::ReadHeldRenderPose(capture,hand,actual,rendered)&&actual==ref,"render capture selects exact hand REF and registered bone");
        Require(std::fabs(rendered.position[0]-1012)<.001f&&std::fabs(rendered.position[1]-2023)<.001f&&std::fabs(rendered.position[2]-3034)<.001f,"render capture composes attachment, post-IK bone and actor ground once");
        f.bones[index].p[0]+=35;
        Require(HandsGame::ReadHeldRenderPose(capture,hand,actual,rendered)&&std::fabs(rendered.position[0]-1047)<.001f,"moving a converted hand moves the item without reading or changing the stale item root");
        const float q[4]{0,.38268343f,0,.92387953f};ReferenceBasis(q,f.conversion[index].data());
        Require(HandsGame::ReadHeldRenderPose(capture,hand,actual,rendered),"nontrivial primitive bind conversion is supported");
        float expected[9]{};
        for(int row=0;row<3;++row)for(int a=0;a<3;++a)for(int component=0;component<3;++component)
            expected[row*3+a]+=f.conversion[index][component*3+2-row]*f.bones[index].basis[component*3+a];
        Require(SameBasis(rendered.rotation,expected),"captured model uses the renderer's inverse bind correction");
        Put(f.player.data(),slot+0x64,static_cast<unsigned char>(0));
        Require(!HandsGame::ReadHeldRenderPose(capture,hand,actual,rendered),"inactive/native detached hand cannot publish render pose");
    }
    Put(f.player.data(),0x3AC,static_cast<unsigned char>(1));
    Pointer(f.model.data(),0xC,nullptr);HandsMath::Transform invalid{};std::uint32_t invalidRef=0;
    Require(!HandsGame::ReadHeldRenderPose(capture,1,invalidRef,invalid),"missing model lookup during loading is rejected without native primitive conversion");
    HandsGame::SetFinalPoseCallback(nullptr,nullptr);
    Require(MH_Uninitialize() == MH_OK, "remove fixture hooks before freeing code");
    std::puts("Hands full arm IK tests passed (synthetic x86 executable, no game injection).");
    return 0;
}
