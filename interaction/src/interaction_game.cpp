#define WIN32_LEAN_AND_MEAN
#include "../../src/game_address.hpp"
#include "../../src/runtime_paths.hpp"
#include "../../src/game_layout.hpp"
#include "../../src/game_signature.hpp"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <vector>
#include <cstdio>
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_REF_GUARD_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
#include "../../src/native_hook_batch.hpp"
#endif
#include "interaction_game.hpp"
#include "scene_item_scan.hpp"
#include "clothes_world.hpp"
#include "traversal_world.hpp"
#include "native_action_events.hpp"
#include "../../src/scene_ammo_bridge.hpp"
#include "item_policy.hpp"
#include "physical_melee_logic.hpp"
#include "immersive_tool_logic.hpp"
#include "../../src/item_caption.hpp"
#include "../../src/native_inventory_mesh.hpp"
#include "../../src/native_inventory_template.hpp"
#include "../../src/native_weapon_art.hpp"
#include "independent_weapon.hpp"
#include "independent_weapon_pair.hpp"
#include "throw_motion.hpp"
#include "../../src/elevator_transport.hpp"
#include "native_knife_throw.hpp"
#include "physical_melee.hpp"
#include "../../src/gameplay_camera.hpp"
#include "../../src/native_traversal_movement.hpp"
#include "../../src/camera_anchor.hpp"
#include "../../hands/src/hands_scope_ui.hpp"
#include "../../hands/src/hand_contact.hpp"
#include "../../src/profile.hpp"
#include "../../src/native_reference.hpp"
#include "../../src/native_sight_weapon.hpp"
#include "../../src/interaction_bridge.hpp"
#include "../../src/interaction_focus.hpp"

static_assert(sizeof(void*) == 4, "Blood Money interactions require x86");
namespace InteractionGame { namespace {
struct Prefix { std::uintptr_t rva; const char* hex; };
constexpr Prefix prefixes[]{
    {0x11C130,"81c1c80200008b01ff600c"},
    {0x11B940,"8b442408535657508bf1"},
    {0x174E90,"a12008820083ec30568bf18b880c0b0000"},
    {0xE5BE0,"a1c0a08b0085c07501"}, {0xE5BC0,"a1c0a08b0085c07501cc51"},
    {0x1A0BC0,"8b44240483ec30565750e81150f4ff"},
    {0xE6990,"8b4904e9a8cbf4ff"}, {0xE69A0,"8b4904e998d1f4ff"},
    {0xE5E40,"8b4904e9e8b5f4ff"},
    {0xEA7F0,"e9abc1ffff"},
    {0x317C0,"6683795e007421a1c0a08b00"},
    {0xEA890,"a184299700c3"},
    {0xE6FC0,"83ec08578bf98b4f04e8e2a4f4ff84c0"},
    {0xE77C0,"a1c0a08b0085c0568bf1"}, {0x5EE90,"64a1000000006aff"},
    {0x33FC0,"8b54240483ec1855568bf1"},
    {0x10EF60,"8b0168e0277700ff900001000085c0"},
    {0x111210,"8b01ffa054020000"}, {0x111220,"578bf98b4f04f7413c00002000"},
    {0x1113E0,"83ec08538b5c2410568bf18b46583bc3"},
    {0x114000,"64a1000000006aff683bfe720050"},
    {0x114C70,"568bf18b464c578b7c240c3bf80f841c010000"},
    {0x24AAD0,"56578b7c240c83ff028bf18b4e04751c6a01"},
    {0xFD330,"8b41048b503cc1ea0af6d283ec50f6c2"},
    {0xF5780,"83ec18568bf1578d7e40578d564c8d4c"},
    {0xE6950,"8b4904e9c8b0f4ff"},
    {0x1FFBF0,"568b74240885f6578bf974418b068bce"},
    {0x1FDAF0,"56578b7c240c85ff8bf1744f8b078bcf"},
    {0x1FC5C0,"8b81b812000085c08d91b81200007654"},
    {0x1FC340,"83ec64558be98b4500896c2404ff90940300"},
    {0x2006F0,"538b5c24085657538bf1e8e154eeff"},
    {0x200760,"538b5c24085657538bf1e87154eeff"},
    {0x11C490,"8bc18b90480300008d884803000050ff"},
    {0x11C4B0,"8bc18b90c80200008d88c802000050ff"},
    {0x11E7A0,"b870c90000e8769e200053568bb4247c"},
    {0x1C5400,"51558b6c240c5657558bf9e8d007f2ff"},
    {0x1C5780,"83ec0c538b5c241457538bf9e84f04f2"},
    {0x174340,"83ec28535556578b7c243c8bd98d4754"},
    {0x1743F0,"81ec800000005355578bf98b4f246800007a44"},
    {0x174D30,"568bf1d946788b4e74d9467c8d4668d9c9"},
    {0x16D880,"83ec14558be9d9452056d81d74297500c744"},
    {0x16DB80,"8b4424048b49046bc0348d44080c8b4c2408"},
    {0x16DBB0,"8b4424048b49046bc034d9440810d9440814"},
    {0x10FAE0,"568bf18b06ff90f002000085c07413"},
    {0x1FD990,"a120088200538bd98b88b80000008a81"},
    {0x1FDAA0,"538b5c240c85db578bf97d0233db568b"},
    {0x2D1350,"8b442404898194000000c20400cccccc"},
    {0x10FA20,"568bf18b465085c074248b06ff90e402"},
    {0x2186E0,"568b74240885f60f84b80000008b06"},
    {0x1EC630,"568bf18b4c24088b01ff900003000083f803"},
    {0x1EC270,"8b44240450e866c4020083c40483f82674"},
    {0x114100,"8b15200882008b82b80000008b90900000008954"},
    {0x10EDD0,"568bf1807e78ff"},{0x307DC0,"8b442404898184000000c20400"},
    {0x1FB720,"53568b74240c85f68bd90f841b010000"}
};
constexpr std::uintptr_t kData=0x42083C, kSys=0x420820, kRefBuffer=0x4BA0C0;
using ResolveFn = void* (__cdecl*)(std::uint32_t);
using RefFn = std::uint32_t (__thiscall*)(void*);
using PoseFn = void (__thiscall*)(void*,float*,float*);
using SetPoseFn = void (__thiscall*)(void*,const float*,const float*);
using FlagsFn = void (__thiscall*)(void*,unsigned,unsigned);
using FindFn = void* (__thiscall*)(void*,const char*);
using ActionFn = void* (__thiscall*)(void*,unsigned);
using AddFn = void* (__thiscall*)(void*,std::uint32_t);
using RemoveFn = void (__thiscall*)(void*,std::uint32_t);
using AttachFn = std::uint32_t (__thiscall*)(void*,std::uint32_t);
using SlipFn = void (__thiscall*)(void*);
using StateFn = bool (__thiscall*)(void*,int,void*);
using CanDropFn = bool (__thiscall*)(void*,void*);
using DropFn = void (__thiscall*)(void*,void*,bool,bool);
using PickupNotifyFn = void (__thiscall*)(void*,void*);
// Native SetVelocity (574340) consumes two transforms/positions, not a dt.
// Its last read is +54; SRigidBodyVelocity is 0x60 bytes in the supported EXE.
struct Velocity { float oldMat[9],mat[9],oldPos[3],pos[3]; };
static_assert(sizeof(Velocity)==0x60,"SRigidBodyVelocity ABI");
using VelocityFn = void (__thiscall*)(void*,const Velocity*);
std::atomic<bool> installed{false},enabled{false};
std::atomic<unsigned long> ticks{0},rejected{0},committed{0},gameThread{0},enableEpoch{0};
std::atomic<unsigned long> guardedReferences{0};std::atomic<std::uint32_t> lastGuardedReference{0};
std::atomic<unsigned long> blockedDiscardActions[2]{};
std::atomic<unsigned> lastBlockedDiscard[2]{};
std::atomic<bool> discardActionHookReady{false};
std::atomic<bool> nativeDropHookReady[2]{};
std::atomic<unsigned long> blockedNativeDrops[2]{};
std::atomic<unsigned> lastNativeDropCaller[2]{};
std::atomic<bool> performDropHookReady{false};
std::atomic<unsigned long> performDropCalls{0},blockedPerformDrops[2]{},dropTraceEvents{0};
std::atomic<std::uintptr_t> reportedPlayer{0};
std::atomic<std::uint64_t> reportedGeneration{0};
std::uintptr_t executable{},currentPlayer{},currentData{},currentRoot{};
#if defined(INTERACTION_GAME_TEST)
SceneAmmoBridge::Offer sceneAmmoOfferForTests=nullptr;
#endif
std::uint64_t generation{},sceneGeneration{},lastCommand{};

std::uint64_t committedHandsId{};
Item committedHands[2]{};
struct ReleasedTool {std::uint32_t ref=0;std::uintptr_t object=0;} releasedTools[4]{};
unsigned releasedToolCursor=0;
bool ReleasedToolRef(std::uint32_t ref,std::uintptr_t object){
    for(const auto& tool:releasedTools)if(tool.ref==ref&&tool.object==object)return true;
    return false;
}
std::uint32_t inventoryCancelSerial=0,inventoryCancelHeld[2]{};
struct QuickGripItem {std::uint32_t ref=0;std::uintptr_t object=0;std::uint64_t scene=0;bool fromStorage=false;} quickGripItems[2];
struct CaseTakeReceipt {std::uintptr_t player=0,object=0;std::uint64_t scene=0;std::uint32_t ref=0;DWORD tick=0,timeout=0;std::uintptr_t box=0;std::uint32_t boxRef=0;bool pack=false;} caseTake;
struct InventoryEquipReceipt {std::uintptr_t player=0,scene=0;std::uint32_t ref=0,held[2]{};int hand=-1;DWORD tick=0;bool toggle=false,deferred=false,stow=false;} inventoryEquip;
struct InventoryHandsReceipt {
    std::uintptr_t player=0,scene=0;std::uint32_t desired[2]{},held[2]{};
    unsigned changed=0;DWORD tick=0;bool deferred=false;
    std::uintptr_t exact[2]{};std::uint64_t sceneEpoch=0;bool concealOnly=false;
    int holsterSlot=-1;
    unsigned fromStorage=0,returnToWheel=0;
} inventoryHands;
bool inventoryAnimations=false;
InventoryHandsReceipt animatedInventory;
unsigned animatedInventoryStep=0;
int animatedInventoryPending=-1;
struct MenuPickupReceipt {std::uintptr_t player=0,scene=0,object=0;std::uint32_t ref=0;int hand=-1;DWORD tick=0;std::uint64_t sceneEpoch=0;} menuPickup;
struct HeldPickupReceipt {Item item{};std::uintptr_t player=0;std::uint64_t sceneEpoch=0;} heldPickup;
bool MenuPickupMatches(const Context& context,const Command& command){
    return command.kind==Kind::Pickup&&command.hand==menuPickup.hand&&command.ref==menuPickup.ref&&
        context.player==menuPickup.player&&currentRoot==menuPickup.scene&&sceneGeneration==menuPickup.sceneEpoch&&GetTickCount()-menuPickup.tick<=2000;
}
struct InventoryRetention {
    Item previous{},saved{};
    DWORD observed=0,until=0;
    bool selecting=false;
    void Clear(){*this={};}
} inventoryRetention, rightInventoryRetention;
struct MenuHands {std::uintptr_t player=0,scene=0;Item item[2]{};bool active=false;} menuHands;
bool restoreInventoryRight=false;
struct IndependentLeftGuard {
    std::uintptr_t player=0;
    std::uint32_t refs[2]{};
    DWORD tick=0;
    bool armed=false;
} independentLeftGuard;
std::atomic<unsigned long> pairSplitAttempts{0},pairSplitAccepted{0},pairSplitFailed{0};
std::atomic<unsigned> lastPairSplitFailure{0};
DWORD pairRetryAt=0,storedPairScanAt=0;
IndependentWeaponPair::RecoveryGate pairRecovery{};
std::uint32_t lastFrame{},storedRefs[2]{},currentPlayerRef{};
std::vector<std::uint32_t> holsteredRefs[2];
std::uint32_t shoulderItems[2]{};
unsigned resumeStow=0;
unsigned utilityResume=0;
std::uint32_t lastUtilitySequence=0;
std::uint32_t resumeProtected[2]{};
constexpr unsigned BothHands=3u,StartingLoadout=4u;
std::uint32_t briefingTemplate=0,briefingItem=0;
struct DeviceRegistryScan {std::uintptr_t pool=0;unsigned next=0;bool finished=false;} deviceScan;
void ForgetHolstered(std::uint32_t ref){
    for(auto& holster:holsteredRefs)holster.erase(std::remove(holster.begin(),holster.end(),ref),holster.end());
    for(auto& firearm:shoulderItems)if(firearm==ref)firearm=0;
}
void RememberHolstered(unsigned side,std::uint32_t ref,bool longWeapon=false){
    ForgetHolstered(ref);
    holsteredRefs[side].push_back(ref);
    if(longWeapon)shoulderItems[side]=ref;
}
bool IsHolstered(std::uint32_t ref){
    for(const auto& holster:holsteredRefs)if(std::find(holster.begin(),holster.end(),ref)!=holster.end())return true;
    return false;
}
void ResetStorage(){
    resumeStow=utilityResume=0;lastUtilitySequence=0;resumeProtected[0]=resumeProtected[1]=0;
    for(auto& holster:holsteredRefs)holster.clear();
    shoulderItems[0]=shoulderItems[1]=0;
    storedRefs[0]=storedRefs[1]=0;
}
unsigned long lastEpoch{};
bool haveFrame{},priorGameplay{};
thread_local bool inTick=false;
bool havePrevious{}; LARGE_INTEGER previousTime{};
ThrowMotion::History motion[2],locomotionMotion;
ElevatorTransport::Motion& transport=ElevatorTransport::current;
ThrowMotion::RotationHistory rotationMotion[2];
std::uint32_t motionRefs[2]{},motionCalibration=0;
[[maybe_unused]] bool recoverBladesEnabled=false;
[[maybe_unused]] bool throwDamageEnabled=false;
[[maybe_unused]] bool nativeImpactThrowsEnabled=true;
bool throwsEnabled=true;float throwUnits=100,throwMinimum=.12f,throwMaximum=14,throwGain=2.2f,throwUpwardGain=1.05f;
std::atomic<float> throwGravityScale{.55f};
float pickupDistanceSquared=14400.f;
std::atomic<unsigned long> dropAttempts{0},dropAccepted{0},throwApplied{0},throwExpired{0};
std::atomic<unsigned long> renderReleases{0},releaseBodiesSynced{0},releaseBodiesExpired{0};
std::atomic<unsigned long> dartPickupNotifications{0};
std::atomic<unsigned> lastDropFailure{0};std::atomic<float> lastThrowSpeed{0};
struct PendingThrow {std::uint32_t ref=0;std::uintptr_t object=0;std::uint64_t generation=0;double released=0;ThrowMotion::Vec velocity{},angular{},carrierVelocity{};unsigned carrierRef=0;float basis[9]{};} pendingThrows[2];
struct PendingRelease {std::uint32_t ref=0;std::uintptr_t object=0;std::uint64_t generation=0;double released=0;Transform pose{};float step=.016f;ThrowMotion::Vec carrierVelocity{};unsigned carrierRef=0;ElevatorTransport::Carrier carrierPose{};ThrowMotion::Vec bodyVelocity{};} pendingReleases[4];
unsigned releaseCursor=0;
struct Catchable {std::uint32_t ref=0;std::uintptr_t object=0;std::uint64_t generation=0;double until=0;} catchable[4];
unsigned catchCursor=0;
struct Flight {std::uint32_t ref=0;std::uintptr_t object=0,body=0;std::uint64_t generation=0;double until=0;bool geometry=false;
    double sample=0;Transform pose{};PhysicalMelee::FlightShape shape{};bool impacted=false;} flights[16];
unsigned flightCursor=0;
double NativeTime();
bool RecentlyThrown(std::uint32_t ref,std::uintptr_t object) {
    const double now=NativeTime();
    for(const auto& item:catchable)if(item.ref==ref&&item.object==object&&item.generation==generation&&now<item.until)return true;
    return false;
}
bool MovingRelease(std::uint32_t ref,std::uintptr_t object);
std::uint32_t sceneRefs[4096]{};
std::size_t sceneCount=0;
Item sceneItems[4096]{};
std::size_t sceneCursor=0;
std::uintptr_t scannedRoot=0;
DWORD sceneTick=0,sceneRefreshTick=0;
std::uintptr_t sceneLocators=0;
std::uint64_t scanGeneration=0;
SceneItemScan::Cursor sceneScan;
std::uint32_t scanGroupId=0,scanGroupMask=0,scanItemId=0,scanItemMask=0;
std::uint32_t scanClothesId=0,scanClothesMask=0;
std::atomic<unsigned long> scanSlices{0},scanCompleted{0},scanLastUs{0},scanMaxUs{0},scanLastSteps{0},scanItems{0};
std::atomic<bool> scanActive{false};
ImmersiveToolLogic::WireVisual wireVisual;
struct WireGround {std::uint32_t ref=0;std::uintptr_t object=0,ground=0,geometry=0,scene=0,player=0;
    std::uint64_t generation=0;bool addedHide=false;} wireGround;
std::uint64_t wireVisualScene=0;

bool Read(std::uintptr_t address,void* output,SIZE_T count) {
    SIZE_T copied{};
    return address && count && address+count>=address && output &&
        ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),output,count,&copied) && copied==count;
}
template<class T> bool Read(std::uintptr_t address,T& value) { return Read(address,&value,sizeof(value)); }
bool InImage(std::uintptr_t address) { return address>=GameAddress::At(executable,0x1000) && address<GameAddress::At(executable,0x350000); }
bool Geom(std::uintptr_t object) {
    std::uintptr_t table{},base{}; std::uint32_t control{};
    return Read(object,table) && table>=GameAddress::At(executable,0x350000) && table<GameAddress::At(executable,0x420000) &&
        Read(object+4,base) && base && Read(base+0x3C,control);
}
bool Vtable(std::uintptr_t object,std::uintptr_t offset,std::uintptr_t rva) {
    std::uintptr_t table{},entry{};
    return Read(object,table) && Read(table+offset,entry) && entry==GameAddress::At(executable,rva);
}
bool NativeBriefcase(std::uintptr_t candidate,int type=0){
    const auto getter=GameAddress::At(executable,0x24B970);
    if(!getter||!Vtable(candidate,0x2C8,0x24B970))return false;
    if(!type){
        using Type=int(__cdecl*)(void*);
        const auto readType=reinterpret_cast<Type>(GameAddress::At(executable,0x2186E0));
        if(readType)type=readType(reinterpret_cast<void*>(candidate));
    }
    return ItemPolicy::Briefcase(type);
}
std::uintptr_t Resolve(std::uint32_t ref) {
    std::uintptr_t buffer{};
    if (!ref || !Read(GameAddress::At(executable,kRefBuffer),buffer) || !buffer) return 0;
    return reinterpret_cast<std::uintptr_t>(reinterpret_cast<ResolveFn>(GameAddress::At(executable,0xE5BE0))(ref));
}
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_REF_GUARD_TEST)
ResolveFn originalResolve=nullptr;
bool referenceGuardInstalled=false;
// The 16864 dump asserts in 462C3D: a script passes 4337FF00 (a float)
// as a compressed locator REF to 5A0BC0. Native normal REF lookup already
// returns null for missing objects; apply that behavior to out-of-pool
// compressed refs before the native resolver reaches its debug assertion.
__attribute__((noinline)) void* __cdecl GuardResolve(std::uint32_t ref) {
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    // Keep the guard on the confirmed script SetRootTM call site. Other
    // engine lookups retain their exact native path and cost.
    if((ref&0x40000000u)&&caller==GameAddress::At(executable,0x1A0C06)){
        std::uintptr_t buffer=0,pool=0;std::uint32_t capacity=0;
        if(!Read(GameAddress::At(executable,kRefBuffer),buffer)||!buffer||!Read(buffer+0xC,pool)||!pool||
           !Read(pool+8,capacity)||!CompressedReferenceInPool(ref,capacity)){
            ++guardedReferences;lastGuardedReference=ref;return nullptr;
        }
    }
    return originalResolve(ref);
}
bool QueueReferenceGuard(NativeHookBatch& hooks){
    if(referenceGuardInstalled)return true;
    const auto resolver=reinterpret_cast<void*>(GameAddress::At(executable,0xE5BE0));
    return hooks.Add(resolver,reinterpret_cast<void*>(&GuardResolve),reinterpret_cast<void**>(&originalResolve));
}
#endif
// GetObjectId in this build is a six-byte read of its static RTTI ID. Reading
// it avoids calling an unrecognised virtual function on an arbitrary nearTable REF.
bool ObjectId(std::uintptr_t object,std::uint32_t& id) {
    std::uintptr_t table{},entry{}; unsigned char code[6]{};
    if (!Geom(object) || !Read(object,table) || !Read(table+0x34,entry) || !InImage(entry) ||
        !Read(entry,code,sizeof(code)) || code[5]!=0xC3) return false;
    if (code[0]==0xB8) { std::memcpy(&id,code+1,4); return id!=0; }
    std::uint32_t address{}; std::memcpy(&address,code+1,4);
    return code[0]==0xA1 && address>=0x750000 && address<0x9C0000 &&
        Read(executable+(address-0x400000),id) && id!=0;
}
bool Derived(std::uintptr_t object,std::uintptr_t idRva) {
    std::uint32_t id{},wanted{},mask{};
    return ObjectId(object,id) && Read(GameAddress::At(executable,idRva),wanted) && wanted &&
        Read(GameAddress::At(executable,idRva)+4,mask) && mask && (id&mask)==wanted;
}
bool Finite(const float* values,int count) {
    for (int i=0;i<count;++i) if(!std::isfinite(values[i])) return false;
    return true;
}
bool PoseValid(const Transform& pose) {
    if(!pose.valid || !Finite(pose.basis,9) || !Finite(pose.position,3)) return false;
    for(int i=0;i<3;++i) {
        float length=0; for(int a=0;a<3;++a) length+=pose.basis[i*3+a]*pose.basis[i*3+a];
        if(std::fabs(length-1)>0.025f) return false;
        for(int j=0;j<i;++j) { float dot=0; for(int a=0;a<3;++a) dot+=pose.basis[i*3+a]*pose.basis[j*3+a]; if(std::fabs(dot)>0.025f)return false; }
    }
    return true;
}
Transform Matrix(std::uintptr_t object,std::uintptr_t rva) {
    Transform result{}; if(!Geom(object)) return result;
    reinterpret_cast<PoseFn>(GameAddress::At(executable,rva))(reinterpret_cast<void*>(object),result.basis,result.position);
    result.valid=true; result.valid=PoseValid(result); return result;
}
void Vector(const float* v,const float* mat,float* out) {
    for(int a=0;a<3;++a) out[a]=v[0]*mat[6+a]+v[1]*mat[3+a]+v[2]*mat[a];
}
Transform Compose(const Transform& child,const Transform& parent) {
    Transform result{}; if(!PoseValid(child)||!PoseValid(parent))return result;
    Vector(child.position,parent.basis,result.position);
    for(int a=0;a<3;++a)result.position[a]+=parent.position[a];
    for(int r=0;r<3;++r)Vector(child.basis+r*3,parent.basis,result.basis+r*3);
    result.valid=true;result.valid=PoseValid(result);return result;
}
Transform Bone(std::uintptr_t model,unsigned index) {
    Transform result{};std::uintptr_t bones{};int count{};
    if(!model||!Read(model+0x1FC,count)||count<2||count>256||index>=static_cast<unsigned>(count)||
        !Read(model+0x294,bones)||!bones||!Read(bones+index*0x30,result.basis,36)||
        !Read(bones+index*0x30+0x24,result.position,12))return result;
    result.valid=true;
    result.valid=PoseValid(result);return result;
}
Geometry NativeGeometry(std::uintptr_t player) {
    Geometry result{};
    std::uintptr_t model{},lookup{};unsigned char head{},left{},right{};
    // ZLNKOBJ+6C owns Model. +298 is the actor's aim target. Model's live
    // cumulative bones can be copied without invoking primitive processing.
    if(Read(player+0x6C,model)&&model&&Read(model+0xC,lookup)&&lookup) {
        result.bodyWorld=Bone(model,0);
        if(Read(lookup+5,head))result.headWorld=Compose(Bone(model,head),result.bodyWorld);
        if(Read(lookup+17,left))result.wristWorld[0]=Compose(Bone(model,left),result.bodyWorld);
        if(Read(lookup+23,right))result.wristWorld[1]=Compose(Bone(model,right),result.bodyWorld);
    }
    // Human rest frame used by hands_game; native actor rest points along -Z.
    if(result.bodyWorld.valid)for(int a=0;a<3;++a){result.bodyWorld.basis[a]=-result.bodyWorld.basis[a];result.bodyWorld.basis[6+a]=-result.bodyWorld.basis[6+a];}
    return result;
}
bool Gameplay(std::uintptr_t data,std::uintptr_t player) {
    if(!GameplayCamera::Allowed(executable,data,player,[](std::uintptr_t address,auto& value){return Read(address,value);}))return false;
#if !defined(INTERACTION_GAME_TEST)
    DWORD foreground{};GetWindowThreadProcessId(GetForegroundWindow(),&foreground);if(foreground!=GetCurrentProcessId())return false;
#endif
    std::uintptr_t sys{},engine{},menu{},gui{},modifier{},ragdoll{};unsigned long windows{};unsigned char paused{},cutscene{},active{};
    return Read(GameAddress::At(executable,kSys),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&Read(engine+0xBC,paused)&&!paused&&
        Read(data+0xA1C,menu)&&menu&&Read(menu+4,gui)&&gui&&Read(gui+0x31C,windows)&&
        (!windows||HandsScopeUI::OpticalOverlay(player,gui,windows))&&
        Read(player+0x88,cutscene)&&(!cutscene||NativeHostageAction::Owns(executable,player,[](std::uintptr_t at,auto& value){return Read(at,value);}))&&Read(player+0x84,modifier)&&modifier&&Read(modifier+0x308,ragdoll)&&
        (!ragdoll||(Read(ragdoll+0x21B,active)&&!active));
}
bool Hands(std::uintptr_t player,std::uint32_t refs[2]) {
    for(int hand=0;hand<2;++hand){const auto off=hand?0x348u:0x2C8u;unsigned char active{};
        if(!Read(player+off+0x64,active)||active>1||!Read(player+off+0x60,refs[hand]))return false;
        if(!active)refs[hand]=0;else if(!refs[hand]||!Resolve(refs[hand]))return false;
    }
    return !(refs[0]&&refs[0]==refs[1]);
}
// REFTAB stores word counts, not byte counts. Do not call its virtual iterator
// on malformed scene memory; cap counts, blocks and visits and reject cycles.
bool References(std::uintptr_t table,std::uint32_t* output,std::size_t capacity,std::size_t& count) {
    count=0;std::uintptr_t block{},tail{};int refsPer{},blockWords{},total{},words{};
    if(!Read(table+4,block)||!Read(table+8,tail)||!Read(table+0xC,refsPer)||!Read(table+0x10,blockWords)||
        !Read(table+0x14,total)||!Read(table+0x18,words)||refsPer<1||refsPer>4096||words<1||words>16||
        blockWords!=refsPer*words||total<0||total>4096||static_cast<std::size_t>(total)>capacity)return false;
    if(!total)return !block&&!tail;
    std::uintptr_t visited[128]{};std::size_t visits=0;int remaining=total;
    while(block&&remaining>0){
        if(visits==128)return false;for(std::size_t i=0;i<visits;++i)if(visited[i]==block)return false;visited[visits++]=block;
        std::uintptr_t next{};int used{};if(!Read(block+4,next)||!Read(block+8,used)||used<1||used>blockWords||used%words)return false;
        const int elements=used/words;if(elements>remaining)return false;
        for(int i=0;i<elements;++i){std::uint32_t ref{};if(!Read(block+0x10+static_cast<std::uintptr_t>(i*words)*4,ref))return false;output[count++]=ref;}
        remaining-=elements;if(!remaining)return !next&&block==tail;block=next;
    }
    return false;
}
std::uintptr_t Find(std::uintptr_t object,const char* name) {
    if(!Geom(object)||!Vtable(object,0x100,0xE6FC0))return 0;
    return reinterpret_cast<std::uintptr_t>(reinterpret_cast<FindFn>(GameAddress::At(executable,0xE6FC0))(reinterpret_cast<void*>(object),name));
}
bool PickupAction(std::uintptr_t object,bool duplicateMelee=false) {
    if(!Vtable(object,0x284,0x10EF60))return false;
    const auto action=reinterpret_cast<std::uintptr_t>(reinterpret_cast<ActionFn>(GameAddress::At(executable,0x10EF60))(reinterpret_cast<void*>(object),0));
    std::uint32_t control{};int type{};
    return action&&Read(action+0x30,type)&&type==0&&Read(action+0x48,control)&&!(control&4u)&&
        (!(control&1u)||(duplicateMelee&&(control&~3u)==0));
}
bool MovingRelease(std::uint32_t ref,std::uintptr_t object){
    if(!RecentlyThrown(ref,object))return false;
    if(Find(object,"QRigidBody"))return true;
#if !defined(INTERACTION_GAME_TEST)
    return NativeKnifeThrow::InFlight(ref,object);
#else
    return false;
#endif
}
bool RecoverableMelee(std::uint32_t ref,std::uintptr_t object){
#if !defined(INTERACTION_GAME_TEST)
    return recoverBladesEnabled&&NativeKnifeThrow::Recoverable(ref,object);
#else
    (void)ref;(void)object;return false;
#endif
}
std::uintptr_t Inventory(std::uintptr_t player) {
    const auto inventory=Find(player,"Inventory");std::uintptr_t owner{};
    return inventory&&Read(inventory+0x24,owner)&&owner==player?inventory:0;
}
bool Contains(std::uintptr_t inventory,std::uint32_t ref) {
    std::uint32_t refs[4096]{};std::size_t count{};
    if(!inventory||!References(inventory+0x50,refs,4096,count))return false;
    for(std::size_t i=0;i<count;++i)if(refs[i]==ref)return true;return false;
}
// Stowing a matching firearm contributes its remaining cartridges. The
// native pair adapter still creates exact independent Silverballers to equip.
enum class DuplicateStow {Unique,Converted,Refused};
bool State(std::uintptr_t object,int state);
bool Current(std::uint32_t ref,std::uintptr_t object);
bool SameScene(const Context& context);
struct WeaponStorageKey {std::uint32_t itemTemplate=0,ammoTemplate=0;};
bool ReadWeaponStorageKey(const Item& item,WeaponStorageKey& key){
    return Read(item.object+0x50,key.itemTemplate)&&key.itemTemplate&&
        (!ItemPolicy::Firearm(item.type)||Read(item.object+0x90,key.ammoTemplate));
}
bool MatchesStoredWeapon(const Item& item,std::uintptr_t other,std::uint32_t ownerRef,const WeaponStorageKey& key,bool shoulderOccupant){
    unsigned templ=0,owner=0,otherAmmo=0;
    int type=-1;
    // The same stock firearm can have a different item template in a mission.
    if(!Read(other+0x50,templ)||(!shoulderOccupant&&templ!=key.itemTemplate)||!Read(other+0x58,owner)||owner!=ownerRef||
       !Derived(other,0x59BF58)||!Read(Resolve(templ)+0x160,type)||type!=item.type||
       (ItemPolicy::Firearm(item.type)&&(!Read(other+0x90,otherAmmo)||otherAmmo!=key.ammoTemplate)))return false;
    if(item.type<2||item.type>7)return true;
    // The same custom template can carry different upgrade parts.
    unsigned a=0,b=0;
    std::uint32_t partsA[20]{},partsB[20]{};
    return Read(item.object+0x15C,a)&&Read(other+0x15C,b)&&a==b&&a<=20&&
        (!a||(Read(item.object+0x160,partsA,a*sizeof(partsA[0]))&&Read(other+0x160,partsB,b*sizeof(partsB[0]))&&
              !std::memcmp(partsA,partsB,a*sizeof(partsA[0]))));
}
DuplicateStow ConvertDuplicate(const Context& context,const Item& item,std::uintptr_t inventory,const WeaponStorageKey& key){
    if(!SameScene(context)||!Current(item.ref,item.object))return DuplicateStow::Refused;
    const bool firearm=ItemPolicy::Firearm(item.type);
    int rounds=0;unsigned char reload=1,chambering=1,firing=1;
    if(firearm&&
       (!Read(item.object+0x94,rounds)||rounds<0||rounds>10000||!Read(item.object+0xA1,reload)||reload||
        !Read(item.object+0xA2,chambering)||chambering||!Read(item.object+0xA3,firing)||firing))return DuplicateStow::Refused;
    if(rounds){
        const auto ammoTemplate=Resolve(key.ammoTemplate);
        if(!ammoTemplate||!Vtable(ammoTemplate,0x264,0x10E950))return DuplicateStow::Refused;
        using Factory=void*(__thiscall*)(void*,void*,unsigned,bool,bool);
        const auto ammo=reinterpret_cast<std::uintptr_t>(reinterpret_cast<Factory>(GameAddress::At(executable,0x114100))(
            reinterpret_cast<void*>(ammoTemplate),reinterpret_cast<void*>(currentRoot),0x4954454d,false,false));
        if(!SameScene(context)||!Current(item.ref,item.object)||!Derived(ammo,0x59BF60)||
           !Vtable(ammo,0x2B8,0x307DC0)||!Vtable(ammo,0x298,0x10EDD0))return DuplicateStow::Refused;
        const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(ammo));
        if(!ref||!Current(ref,ammo))return DuplicateStow::Refused;
        using SetCount=void(__thiscall*)(void*,int);
        const auto destroy=[&]{unsigned owner=~0u;if(SameScene(context)&&Current(ref,ammo)&&Read(ammo+0x58,owner)&&!owner)
            reinterpret_cast<void(__thiscall*)(void*)>(GameAddress::At(executable,0x10EDD0))(reinterpret_cast<void*>(ammo));};
        reinterpret_cast<SetCount>(GameAddress::At(executable,0x307DC0))(reinterpret_cast<void*>(ammo),rounds);
        if(!State(ammo,2)||!SameScene(context)||!Current(item.ref,item.object)){destroy();return DuplicateStow::Refused;}
        // Zero the source before AddItem can notify scripts. The native count
        // includes the chamber, so it must not be credited a second time.
        reinterpret_cast<SetCount>(GameAddress::At(executable,0x2D1350))(reinterpret_cast<void*>(item.object),0);
        const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(reinterpret_cast<void*>(inventory),ref));
        if(!SameScene(context))return DuplicateStow::Refused;
        const auto addedRef=added&&Derived(added,0x59BF60)?reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(added)):0;
        unsigned addedOwner=0;
        if(!addedRef||!Current(addedRef,added)||!Read(added+0x58,addedOwner)||addedOwner!=context.playerRef||!Contains(inventory,addedRef)){
            unsigned owner=0;
            if(!Current(ref,ammo)||(Read(ammo+0x58,owner)&&owner==context.playerRef))return DuplicateStow::Refused;
            reinterpret_cast<SetCount>(GameAddress::At(executable,0x2D1350))(reinterpret_cast<void*>(item.object),rounds);destroy();return DuplicateStow::Refused;
        }
    }
    if(!SameScene(context))return DuplicateStow::Refused;
    if(!Current(item.ref,item.object))return DuplicateStow::Converted;
    reinterpret_cast<RemoveFn>(GameAddress::At(executable,0x1C5780))(reinterpret_cast<void*>(inventory),item.ref);
    if(!SameScene(context)||Contains(inventory,item.ref))return DuplicateStow::Refused;
    // RemoveItem removes the inventory REF, not the scene-owned native item.
    // Keep this already-hidden state-2 geometry alive until scene teardown:
    // NPCs retain a raw m_pLastDamageFromWeapon (+914) and later dispatch its
    // virtual methods in ShouldActorBleed. Deleting a fired duplicate here
    // invalidates that pointer. Preserve its owner/damage attribution as well.
    // The extra item cannot be picked or selected: it is hidden, unlisted,
    // detached and has already contributed its cartridges exactly once.
    for(auto& ref:storedRefs)if(ref==item.ref)ref=0;
    ForgetHolstered(item.ref);
    return DuplicateStow::Converted;
}
bool StoredItemTwin(std::uint32_t ref,std::uint32_t templ,int type,std::uint32_t playerRef,std::uintptr_t inventory){
    if(!ItemPolicy::Piercing(type)&&!ItemPolicy::Hammer(type)&&!ItemPolicy::Firearm(type))return false;
    std::uint32_t refs[256]{};std::size_t count=0;
    if(!References(inventory+0x50,refs,256,count))return false;
    for(std::size_t i=0;i<count;++i)if(refs[i]&&refs[i]!=ref){
        const auto object=Resolve(refs[i]);std::uint32_t actual=0,owner=0,state=0;int otherType=-1;
        if(!object||!Read(object+0x50,actual)||!Read(object+0x58,owner)||owner!=playerRef||
           !Read(object+0x4C,state)||(state!=1&&state!=2))continue;
        // Mission variants can use distinct template REFs for the same item
        // type. Bit2 is the native proximity registration, not a prohibition;
        // the hard-disabled bit4 must still reject the world pickup.
        if(actual==templ||(Derived(object,0x59BF58)&&Read(Resolve(actual)+0x160,otherType)&&otherType==type))return true;
    }
    return false;
}
Item Describe(std::uint32_t ref,std::uint32_t playerRef,std::uintptr_t inventory,bool listed=false) {
    Item result{};const auto object=Resolve(ref);std::uint32_t templateRef{},owner{},state{};unsigned char nativeFlags{};
    if(!Derived(object,0x59BF50)||!Read(object+0x50,templateRef)||!templateRef||
        !Read(object+0x58,owner)||!Read(object+0x4C,state)||!Read(object+0x81,nativeFlags)||
        (!Vtable(object,0x25C,0x114000)&&!Vtable(object,0x25C,0x114C70)&&!Vtable(object,0x25C,0x24AAD0))||!Vtable(object,0x250,0x111210)||!Vtable(object,0x254,0x111220)||
        // Native item vtables use SetRootTM's forwarding thunk, not its body.
        !Vtable(object,0x9C,0xEA7F0))return result;
    result.ammo=Derived(object,0x59BF60);
    const auto itemTemplate=Resolve(templateRef);
    if(!Derived(itemTemplate,0x59BF30))return result;
    // General item templates store their type at a different offset from
    // weapon templates. Use the verified native RTTI/type dispatcher.
    using TypeFn=int(__cdecl*)(void*);
    result.type=reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(object));
    result.nativeFlags=nativeFlags;
    // +81 is not a documented construction flag (ReHitman calls +80 unknown).
    // Use the exact owner/state/template and enabled native pickup action,
    // rather than rejecting valid inventory tools because this byte is set.
    const bool throwable=ItemPolicy::PhysicalReleaseException(result.type);
    const bool carriedTool=ItemPolicy::NativeRightHandTool(result.type)||ItemPolicy::Binocular(result.type)||ItemPolicy::SelfUse(result.type);
    if(throwable||carriedTool){result.hands=1;result.size=0;}
    else if(ItemPolicy::Briefcase(result.type)){result.hands=1;result.size=1;}
    else if(!Read(itemTemplate+0x4C,result.hands)||!Read(itemTemplate+0x50,result.size)||
        (!result.ammo&&(result.hands<0||result.hands>2))||result.size<0||result.size>1)return {};
    result.inventoryOnly=!result.ammo&&!throwable&&!carriedTool&&result.hands==0;
    if(result.inventoryOnly)result.hands=1;
    if(result.ammo){int count=0;if(!Read(object+0x84,count)||count<=0||count>10000)return {};result.hands=1;}
    if(throwable||carriedTool)result.hands=1;
    result.ref=ref;result.object=object;result.valid=true;result.weapon=Derived(object,0x59BF58);result.twoHanded=result.hands==2;
    result.carryToInventory=result.inventoryOnly||(!result.ammo&&!result.weapon&&ItemPolicy::MissionCollectible(result.type));
    result.pickupHands=3u;result.inInventory=owner==playerRef&&(listed||Contains(inventory,ref));
    if(result.weapon&&ItemPolicy::CompactSmg(result.type))result.size=0;
    if(ItemPolicy::LargeMelee(result.type))result.size=1;
    result.stowable=!ItemPolicy::Briefcase(result.type)&&ItemPolicy::CanStow(result.ammo,result.inventoryOnly,result.hands,result.size)&&
        !ItemPolicy::LongWeapon(result.type,result.weapon,result.twoHanded,result.size);
    // GetItemRootTM (511210 -> 511220) can force an attached actor's
    // primitive conversion while a level is loading. The 12472 dump crashed
    // there with Model+0C=null. Read the geometry root without that traversal.
    result.world=Matrix(object,0xE6990);
    if(result.weapon&&ItemPolicy::Firearm(result.type)){
        std::uintptr_t mesh=0,locator=0,primitive=0;
        std::uint32_t handle=0;
        std::uint16_t type=0;
        float bounds[6]{};
        if(Read(object+0x124,mesh)&&mesh&&Read(mesh+4,locator)&&locator&&Read(locator+0x68,handle)){
            if(handle&0x80000000u)primitive=handle&0x7fffffffu;
            else if(handle&&handle<=0x100000)Read(GameAddress::At(executable,0x4C3E08)+handle*4,primitive);
        }
        if(primitive>=0x10000&&Read(primitive+2,type)&&(type==1||type==7)&&Read(primitive+0x20,bounds)){
            bool usable=true;
            for(unsigned axis=0;axis<3;++axis){
                result.pickupCenter[axis]=(bounds[axis]+bounds[axis+3])*.5f;
                result.pickupHalf[axis]=(bounds[axis+3]-bounds[axis])*.5f;
                usable=usable&&std::isfinite(result.pickupCenter[axis])&&std::fabs(result.pickupCenter[axis])<120&&
                    std::isfinite(result.pickupHalf[axis])&&result.pickupHalf[axis]>.05f&&result.pickupHalf[axis]<105;
            }
            if(usable){
                Transform pose{};
                pose.valid=ReadActorWorldRoot(mesh,[](auto at,auto& value){return Read(at,value);},pose.basis,pose.position,false);
                float separation=0;
                for(unsigned axis=0;axis<3;++axis){const float d=pose.position[axis]-result.world.position[axis];separation+=d*d;}
                if(pose.valid&&separation<4000)result.pickupMesh=pose;
            }
        }
    }
    if(ItemPolicy::Piercing(result.type)){
        std::uintptr_t geometry=0;unsigned flags=0;
        result.embedded=Read(object+4,geometry)&&geometry&&Read(geometry+0x3C,flags)&&(flags&0x200000);
    }
#if !defined(INTERACTION_GAME_TEST)
    // Embedded items are drawn from the victim's bone attachment; their
    // standalone locator can still be at the original throw/release position.
    if(RecoverableMelee(ref,object)){
        Transform actual{};
        if(NativeKnifeThrow::ReadRecoveryPose(ref,object,actual.basis,actual.position)){
            actual.valid=true;if(PoseValid(actual))result.world=actual;
            std::uintptr_t geometry=0;unsigned flags=0;
            result.embedded=Read(object+4,geometry)&&geometry&&Read(geometry+0x3C,flags)&&(flags&0x200000);
        }
    }
#endif
    // Projectile-align is a template-local geometry. Reading its local pose
    // avoids GetRootMuzzle/GetItemRootTM and their actor primitive traversal.
    std::uintptr_t marker=0;
    if(result.weapon&&result.world.valid&&Read(itemTemplate+0x14C,marker)&&Geom(marker)){
        const auto local=Matrix(marker,0xE5E40);
        if(local.valid){
            Vector(local.position,result.world.basis,result.grabEnd);
            float length2=0;for(int a=0;a<3;++a){length2+=result.grabEnd[a]*result.grabEnd[a];result.grabEnd[a]+=result.world.position[a];}
            result.extended=length2>1&&length2<40000;
            // Floor geometry origin and projectile locator are not authored
            // hand sockets. Preserve its broad pickup segment; strict socket
            // selection is built from solved held wrists in Produce.
        }
    }
    // A real, visible engine pickup action must exist. Native PerformDrop
    // creates its QRigidBody event; FindEvent must never create one while reading.
    // Inventory draws use the exact hidden object captured by a prior Stow.
    result.pickable=((state==1&&owner==0)||RecoverableMelee(ref,object))&&result.world.valid&&
        (PickupAction(object)||(result.weapon&&StoredItemTwin(ref,templateRef,result.type,playerRef,inventory)&&PickupAction(object,true))||
         MovingRelease(ref,object)||RecoverableMelee(ref,object)||
         (carriedTool&&ReleasedToolRef(ref,object))||(ref==briefingItem&&result.type==ItemPolicy::MobilePhone));
    // Native corpse attachments can retain a world-style owner/state and
    // a pickup event. Neither path may bypass the explicit extraction option.
    if(!recoverBladesEnabled&&result.embedded&&!result.inInventory)result.pickable=false;
    return result;
}
bool PlayerApi(std::uintptr_t player) {
    std::uintptr_t table{};
    return Geom(player)&&Read(player,table)&&table==GameAddress::At(executable,0x390E8C)&&
        Vtable(player,0x4E4,0x2006F0)&&Vtable(player,0x4E8,0x200760)&&
        Vtable(player,0x504,0x11C490)&&Vtable(player,0x508,0x11C4B0)&&Vtable(player,0x4B4,0x11E7A0);
}
bool Identity(std::uintptr_t player,std::uintptr_t& root,std::uint32_t& ref) {
    std::uintptr_t sys{},engine{},buffer{};
    if(!PlayerApi(player)||!Read(GameAddress::At(executable,kRefBuffer),buffer)||!buffer||!Read(GameAddress::At(executable,kSys),sys)||!sys||!Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||!Read(engine+0x90,root)||!root)return false;
    ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(player));
    return ref&&Resolve(ref)==player;
}
bool SceneCurrent() {
    std::uintptr_t data=0,player=0,sys=0,engine=0,root=0;
    return enabled.load()&&Read(GameAddress::At(executable,kData),data)&&data==currentData&&data&&
        Read(data+0xA40,player)&&player==currentPlayer&&player&&
        Read(GameAddress::At(executable,kSys),sys)&&sys&&Read(sys+GameLayout::SystemEngineOffset(),engine)&&engine&&
        Read(engine+0x90,root)&&root==currentRoot&&root&&
        currentPlayerRef&&Resolve(currentPlayerRef)==currentPlayer;
}
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
namespace CarriedWeaponSight {
constexpr std::uintptr_t kCheck=0x232830,kCheckCaller=0x23E8F3,kRightWeapon=0x11DBF0;
constexpr std::uintptr_t kAllowed=0x1F6E70,kAllowedCaller=0x1F7E0F;
using Check=void(__thiscall*)(void*,float);
using RightWeapon=void*(__thiscall*)(void*);
using Allowed=bool(__thiscall*)(void*);
Check check=nullptr;
RightWeapon rightWeapon=nullptr;
Allowed allowed=nullptr;
std::uintptr_t checkReturn=0,rightWeaponReturn=0;
std::uintptr_t allowedReturn=0,disguiseWeaponReturn=0;
bool ready=false;

struct CarriedWeapon {std::uint32_t ref;std::uintptr_t object;};
std::vector<CarriedWeapon> carried;
std::uintptr_t checkedInventory=0;
std::uint32_t checkedHands[2]{};
int checkedCount=-1;

void Reset(){carried.clear();checkedInventory=0;}

bool StillCarried(const CarriedWeapon& weapon,std::uint32_t playerRef){
    std::uint32_t state=0,owner=0;
    return Current(weapon.ref,weapon.object)&&Read(weapon.object+0x4C,state)&&state==2&&
        Read(weapon.object+0x58,owner)&&owner==playerRef;
}
void Refresh(std::uintptr_t inventory,std::uint32_t playerRef,const std::uint32_t (&held)[2],bool changed=false){
    if(!ready)return;
    int count=0;
    if(!inventory||!Read(inventory+0x64,count)){Reset();return;}
    if(!changed&&inventory==checkedInventory&&count==checkedCount&&held[0]==checkedHands[0]&&held[1]==checkedHands[1])return;
    Reset();
    std::uint32_t refs[4096]{};std::size_t size=0;
    if(!References(inventory+0x50,refs,4096,size))return;
    checkedInventory=inventory;checkedCount=static_cast<int>(size);
    std::copy_n(held,2,checkedHands);
    for(std::size_t i=0;i<size;++i){
        const auto ref=refs[i];
        if(!ref||ref==held[0]||ref==held[1])continue;
        const auto object=Resolve(ref);
        std::uint32_t templ=0;
        if(!object||!StillCarried({ref,object},playerRef)||!Derived(object,0x59BF58)||!Read(object+0x50,templ))continue;
        const auto metadata=Resolve(templ);
        int hands=0,storageSize=0,type=0;
        if(Derived(metadata,0x59BF30)&&Read(metadata+0x4C,hands)&&Read(metadata+0x50,storageSize)&&
           Read(metadata+0x160,type)&&hands>=1&&hands<=2&&storageSize>=0&&storageSize<=1&&
           ItemPolicy::ShoulderFirearm(type,true,hands==2,storageSize))carried.push_back({ref,object});
    }
}

__attribute__((noinline)) void* __fastcall ReadRightWeapon(void* player,void*){
    const auto weapon=NativeSightWeapon::Take(reinterpret_cast<std::uintptr_t>(player),
        reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)));
    if(weapon)return reinterpret_cast<void*>(weapon);
    return rightWeapon(player);
}
bool Active(){
    return gameThread.load()==GetCurrentThreadId()&&!NativeSightWeapon::query.player&&priorGameplay&&
        !carried.empty()&&SceneCurrent()&&Vtable(currentPlayer,0x4CC,kRightWeapon);
}
template<class Predicate> bool AnyCarried(std::uintptr_t caller,Predicate test){
    auto& query=NativeSightWeapon::query;
    query.player=currentPlayer;query.caller=caller;
    bool found=false;
    for(const auto& weapon:carried){
        if(!StillCarried(weapon,currentPlayerRef))continue;
        query.weapon=weapon.object;
        found=test();query.weapon=0;
        if(found)break;
    }
    query={};
    return found;
}
__attribute__((noinline)) bool __fastcall WeaponsAllowed(void* player,void*){
    if(!allowed(player))return false;
    // BuildFlags publishes the real outfit/weapon restriction. Perceive
    // clears both sight bits when that flag is absent, even after CheckObserver.
    if(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=allowedReturn||
       reinterpret_cast<std::uintptr_t>(player)!=currentPlayer||!Active())return true;
    return !AnyCarried(disguiseWeaponReturn,[&]{return !allowed(player);});
}
__attribute__((noinline)) void __fastcall CheckObserver(void* actor,void*,float distance){
    check(actor,distance);
    if(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))!=checkReturn||
       !Active())return;
    // This caller just tested +9D8 bit 0 (saw player). Bit 1 means the
    // original check reported a weapon from a hand. With empty hands the
    // native check can leave the previous sight bit set without a new report.
    const auto* flags=static_cast<const unsigned char*>(actor)+0x9D8;
    if((*flags&2u)&&(checkedHands[0]||checkedHands[1]))return;
    AnyCarried(rightWeaponReturn,[&]{
        check(actor,distance);
        return (*flags&2u)!=0;
    });
}

bool Install(){
    const auto checkAddress=GameAddress::At(executable,kCheck);
    const auto checkSite=GameAddress::At(executable,kCheckCaller);
    const auto rightAddress=GameAddress::At(executable,kRightWeapon);
    const auto allowedAddress=GameAddress::At(executable,kAllowed);
    const auto allowedSite=GameAddress::At(executable,kAllowedCaller);
    const auto global=GameAddress::At(executable,kData);
    // The native caller checks that the player is visible before passing
    // the observer and sight distance.
    unsigned char checkCode[]{0xA1,0,0,0,0,0x81,0xEC,0xB4,0,0,0,0x55,0x56,0x8B,0xF1,
        0x8B,0x88,0x40,0x0A,0,0,0x8B,0x11,0x57,0xFF,0x92,0xCC,0x04,0,0};
    unsigned char callerCode[]{0xF6,0x86,0xD8,0x09,0,0,1,0x74,0x08,0x57,0x8B,0xCE,0xE8,0,0,0,0};
    constexpr unsigned char rightCode[]{0x8B,0x81,0x48,0x03,0,0,0x81,0xC1,0x48,0x03,0,0};
    constexpr unsigned char allowedCode[]{0x83,0xEC,0x10,0x53,0x56,0x8B,0xF1,0x8B,0x06,0x57,0xFF,0x90,0xCC,4,0,0};
    unsigned char allowedCall[]{0xE8,0,0,0,0,0x84,0xC0,0x75,0x0A,0x81,0x8E,0x7C,0x0B,0,0,0,0,0,2};
    if(!checkAddress||!checkSite||!rightAddress||!allowedAddress||!allowedSite||!global)return false;
    const auto relative=checkAddress-(checkSite+sizeof(callerCode));
    const auto relativeAllowed=allowedAddress-(allowedSite+5);
    std::memcpy(checkCode+1,&global,4);
    std::memcpy(callerCode+13,&relative,4);
    std::memcpy(allowedCall+1,&relativeAllowed,4);
    unsigned char actual[sizeof(checkCode)]{};
    if(!Read(checkAddress,actual,sizeof(checkCode))||std::memcmp(actual,checkCode,sizeof(checkCode))||
       !Read(checkSite,actual,sizeof(callerCode))||std::memcmp(actual,callerCode,sizeof(callerCode))||
       !Read(allowedAddress,actual,sizeof(allowedCode))||std::memcmp(actual,allowedCode,sizeof(allowedCode))||
       !Read(allowedSite,actual,sizeof(allowedCall))||std::memcmp(actual,allowedCall,sizeof(allowedCall)))return false;
    checkReturn=checkSite+sizeof(callerCode);rightWeaponReturn=checkAddress+sizeof(checkCode);
    allowedReturn=allowedSite+5;disguiseWeaponReturn=allowedAddress+sizeof(allowedCode);
    NativeHookBatch hooks;
    if(!NativeSightWeapon::scopeGetterInstalled.load(std::memory_order_acquire)&&
       (!Read(rightAddress,actual,sizeof(rightCode))||std::memcmp(actual,rightCode,sizeof(rightCode))||
        !hooks.Add(reinterpret_cast<void*>(rightAddress),reinterpret_cast<void*>(&ReadRightWeapon),reinterpret_cast<void**>(&rightWeapon))))return false;
    if(!hooks.Add(reinterpret_cast<void*>(allowedAddress),reinterpret_cast<void*>(&WeaponsAllowed),reinterpret_cast<void**>(&allowed))||
       !hooks.Add(reinterpret_cast<void*>(checkAddress),reinterpret_cast<void*>(&CheckObserver),reinterpret_cast<void**>(&check))||
       !hooks.Enable())return false;
    ready=true;
    return true;
}
} // namespace CarriedWeaponSight
#endif
// Native PlaceBomb completion (6120B0) registers the exact ZHM3ItemBomb via
// 5FFBF0 -> 5FDAF0. Detonate (5FC3CB) consumes this three-entry pointer list;
// PerformDrop alone never enters it. Never append duplicates or fake arming flags.
bool MineSlot(std::uintptr_t player,std::uintptr_t mine,bool& present) {
    present=false;unsigned count=0;
    if(!Derived(mine,0x5B1548)||!Read(player+0x12B8,count)||count>3)return false;
    for(unsigned i=0;i<count;++i){std::uintptr_t object=0;
        if(!Read(player+0x12BC+4*i,object)||!Derived(object,0x5B1548))return false;
        present=present||object==mine;
    }
    return present||count<3;
}
bool RegisterMine(const Item& item) {
    bool present=false;
    if(item.type!=ItemPolicy::Bomb)return true;
    if(!SceneCurrent()||Resolve(item.ref)!=item.object)return false;
    if(!MineSlot(currentPlayer,item.object,present))return false;
    if(present)return true;
    reinterpret_cast<PickupNotifyFn>(GameAddress::At(executable,0x1FFBF0))(reinterpret_cast<void*>(currentPlayer),reinterpret_cast<void*>(item.object));
    if(!SceneCurrent()||Resolve(item.ref)!=item.object||!MineSlot(currentPlayer,item.object,present)||!present)return false;
    // Preserve the mission's normal placement notifications after registration.
    std::uintptr_t control=0,table=0,placed=0,hitmanPlaced=0;
    if(!Read(currentData+0xA48,control)||!Geom(control)||!Read(control,table)||
       !Read(table+0xE8,placed)||!InImage(placed))return true;
    reinterpret_cast<PickupNotifyFn>(placed)(reinterpret_cast<void*>(control),reinterpret_cast<void*>(item.object));
    // OnBombPlaced may replace mission control or transition the scene. The
    // native completion also reloads data+A48 between these two callbacks.
    if(!SceneCurrent()||!Read(currentData+0xA48,control)||!Geom(control)||!Read(control,table)||
       !Read(table+0x184,hitmanPlaced)||!InImage(hitmanPlaced))return true;
    reinterpret_cast<SlipFn>(hitmanPlaced)(reinterpret_cast<void*>(control));
    return true;
}
void NotifyPickup(const Item& item) {
    if(!SceneCurrent()||Resolve(item.ref)!=item.object)return;
    bool registered=false;
    if(item.type==ItemPolicy::Bomb&&MineSlot(currentPlayer,item.object,registered)&&registered)
        reinterpret_cast<PickupNotifyFn>(GameAddress::At(executable,0x1FC5C0))(reinterpret_cast<void*>(currentPlayer),reinterpret_cast<void*>(item.object));
    if(!SceneCurrent()||!Current(item.ref,item.object))return;
    std::uintptr_t control{},table{},entry{};
    if(Read(currentData+0xA48,control)&&control&&Geom(control)&&Read(control,table)&&
       Read(table+(item.weapon?0x174u:0x178u),entry)&&InImage(entry))
        reinterpret_cast<PickupNotifyFn>(entry)(reinterpret_cast<void*>(control),reinterpret_cast<void*>(item.object));
    std::uint32_t owner=0;
    if(!item.ammo&&SceneCurrent()&&Current(item.ref,item.object)&&
       Read(item.object+0x58,owner)&&owner==currentPlayerRef&&Contains(Inventory(currentPlayer),item.ref)){
        // ZHitmanActionPickupItem (610B20..610B9C) completes owned weapons
        // and general items through 5FB720: HitmanPickupItem, then ItemWatch
        // (5DBFB0). AddItem + OnHitmanPickupItem alone leaves the GMS
        // receiver unaware of mission consumables and their actions hidden.
        // Ammo uses its own merge/collection lifecycle, without this callback.
        // Split weapon aggregates can retain an unowned source for scripts;
        // only the acquired inventory instance enters native completion.
        if(item.type==ItemPolicy::Darts)++dartPickupNotifications;
        reinterpret_cast<PickupNotifyFn>(GameAddress::At(executable,0x1FB720))(reinterpret_cast<void*>(currentPlayer),reinterpret_cast<void*>(item.object));
    }
}
// COLI layout is verified in ZTreeGroup::ChkLineColi 4FD330 and the native
// aim segment 65AFE0. A private bounded query avoids mutating its cached ray.
struct Collision {
    float origin[3]{},delta[3]{},point[3]{},fraction=1;
    unsigned metadata[5]{};std::uint32_t ref=0;
    float triangle[9]{};unsigned char enabled=1,padding[3]{};
};
static_assert(sizeof(Collision)==0x68&&offsetof(Collision,ref)==0x3C,"COLI ABI");
using CollisionFn=bool(__thiscall*)(void*,Collision*,int,int,int,bool,bool);
float Distance2(const float* a,const float* b);
bool SurfacePose(const Context& context,int hand,Transform& output) {
    if(hand<0||hand>1||!context.hand[hand].valid||context.hand[hand].type!=ItemPolicy::Bomb||
       !PoseValid(context.pickupWorld[hand])||!Vtable(currentRoot,0x264,0xFD330))return false;
    const auto& wrist=context.pickupWorld[hand];
    float nearest=.35f*throwUnits,normal[3]{};
    bool found=false;
    for(int x=-1;x<=1;++x)for(int y=-1;y<=1;++y)for(int z=-1;z<=1;++z){
        if(!x&&!y&&!z)continue;
        const float inverse=1.f/std::sqrt(float(x*x+y*y+z*z));
        float direction[3]{},end[3]{},origin[3]{};
        for(unsigned a=0;a<3;++a){
            direction[a]=(wrist.basis[a]*x+wrist.basis[3+a]*y+wrist.basis[6+a]*z)*inverse;
            origin[a]=wrist.position[a];end[a]=origin[a]+direction[a]*.35f*throwUnits;
        }
        for(unsigned pass=0;pass<6;++pass){
        Collision query{};
        for(unsigned a=0;a<3;++a){query.origin[a]=origin[a];query.delta[a]=end[a]-origin[a];}
        // Use the native thrown-projectile collision mask (5BF01A), which
        // includes geometry omitted by the camera aim's mask2, such as doors.
        // Both static/dynamic sets participate; foreign actors/items still fail.
        if(!reinterpret_cast<CollisionFn>(GameAddress::At(executable,0xFD330))(reinterpret_cast<void*>(currentRoot),&query,0,0x16,-1,true,true)||
           !query.ref||!Finite(query.point,3)||!std::isfinite(query.fraction)||query.fraction<0||query.fraction>1)break;
        const auto hit=Resolve(query.ref);
        // A held mine/player collider must not hide the wall immediately
        // beyond it. Continue this bounded segment only past our own geometry.
        if(hit&&(hit==context.player||hit==context.hand[0].object||hit==context.hand[1].object)){
            float progress=0;
            for(unsigned a=0;a<3;++a){origin[a]=query.point[a]+direction[a]*.5f;progress+=(origin[a]-wrist.position[a])*direction[a];}
            if(progress>=.35f*throwUnits)break;
            continue;
        }
        if(!Geom(hit)||hit==context.player||Derived(hit,0x59BF50)||Derived(hit,0x5B11E0)||
           Vtable(hit,0x6AC,0x232330))break;
        const float distance=std::sqrt(Distance2(wrist.position,query.point));
        if(!std::isfinite(distance)||distance>nearest)break;
        float next[3]{};
        using NormalFn=void(__thiscall*)(void*,float*);
        reinterpret_cast<NormalFn>(GameAddress::At(executable,0xF5780))(&query,next);
        reinterpret_cast<NormalFn>(GameAddress::At(executable,0xE6950))(reinterpret_cast<void*>(hit),next);
        if(!Finite(next,3))break;
        float length=0,dot=0;for(unsigned a=0;a<3;++a){length+=next[a]*next[a];dot+=next[a]*query.delta[a];}
        if(length<.5f||length>1.5f)break;
        const float factor=(dot>0?-1.f:1.f)/std::sqrt(length);
        for(unsigned a=0;a<3;++a){normal[a]=next[a]*factor;output.position[a]=query.point[a]+normal[a]*1.5f;}
        nearest=distance;found=true;break;
        }
    }
    if(!found)return false;
    // Mine's local up is its mounting-face normal; retain controller heading
    // projected onto the wall rather than snapping to the actor's old pose.
    float forward[3]{},length=0;
    for(unsigned candidate=0;candidate<3&&length<.01f;++candidate){
        float dot=0;for(unsigned a=0;a<3;++a)dot+=wrist.basis[3*candidate+a]*normal[a];
        length=0;for(unsigned a=0;a<3;++a){forward[a]=wrist.basis[3*candidate+a]-normal[a]*dot;length+=forward[a]*forward[a];}
    }
    if(length<.01f)return false;
    for(unsigned a=0;a<3;++a){output.basis[a]=forward[a]/std::sqrt(length);output.basis[3+a]=normal[a];}
    const auto* f=output.basis;const auto* u=output.basis+3;
    output.basis[6]=u[1]*f[2]-u[2]*f[1];output.basis[7]=u[2]*f[0]-u[0]*f[2];output.basis[8]=u[0]*f[1]-u[1]*f[0];
    output.valid=true;return PoseValid(output);
}
bool Busy(std::uintptr_t player) {
    if(NativeHostageAction::Owns(executable,player,[](std::uintptr_t at,auto& value){return Read(at,value);}))return false;
    std::uintptr_t manager{},action{};int id{};
    return !Read(player+0x17C,manager)||(manager&&(!Read(manager+4,action)||(action&&(!Read(action+4,id)||id!=0))));
}
bool InventoryNativeIdle(std::uintptr_t player){
    std::uintptr_t manager=0,action=0,owner=0,queue=0,freeStack=0;unsigned allocated=0,words=0,freeCount=0,freeWords=0;
    if(!Read(player+0x17C,manager))return false;
    if(!manager)return true;
    if(!Read(manager+4,action)||action||!Read(manager+8,owner)||owner!=player||!Read(manager+0xC,queue))return false;
    // Player constructs ZLnkActionQueue, not the base dispatcher. Its +0C
    // LINKREFTAB owns queued actions before +04 becomes the current action.
    // Constructor 5EC2A0 -> 653C00 and LINKREFTAB 42FF50 verify this layout.
    if(!queue)return true;
    if(!Read(queue+0x14,allocated)||allocated>64||!Read(queue+0x18,words)||words!=3||!Read(queue+0x24,freeStack))return false;
    // LINKREFTAB keeps its allocated slots after RemoveAction. Its real Count
    // subtracts FreeStack::Count; testing allocated==0 held the VR input lease
    // forever after the first completed put/get, despite no current action.
    if(freeStack&&(!Read(freeStack+0x14,freeCount)||freeCount>allocated||
       !Read(freeStack+0x18,freeWords)||freeWords!=1))return false;
    return allocated==freeCount;
}
bool InventoryLease(std::uintptr_t player){return animatedInventory.player==player&&animatedInventory.scene==currentRoot;}
bool QueuedInventoryKeeps(std::uint32_t ref){
    return ref&&((inventoryEquip.ref==ref&&!inventoryEquip.stow)||
        inventoryHands.desired[0]==ref||inventoryHands.desired[1]==ref);
}
void Attach(std::uintptr_t player,int hand,std::uint32_t ref) {
    reinterpret_cast<AttachFn>(GameAddress::At(executable,(hand?0x2006F0:0x200760)))(reinterpret_cast<void*>(player),ref);
    if(hand!=0||!ref)return;
    // Native bone32 GetMainMatPos adds the weapon's L Hand Attacher, which
    // is the authored SUPPORT grip on long guns. In VR either hand may own
    // the trigger. Keep bone32/ownership, but register the canonical bone31
    // item transform. This runs after AttachItem on the safe gameplay phase.
    std::uint32_t owner=0,held=0,bone=0;unsigned char active=0;std::uintptr_t modifier=0;
    if(!Read(player+0x50,owner)||!Read(player+0x328,held)||held!=ref||
       !Read(player+0x32C,active)||active!=1||!Read(player+0x330,bone)||bone!=32||
       !Read(player+0x84,modifier)||!modifier)return;
    const auto item=Describe(ref,owner,Inventory(player));
    if(!item.valid||!item.twoHanded||!ItemPolicy::Firearm(item.type)||!Vtable(item.object,0x26C,0x111760))return;
    Transform trigger{};using MainPoseFn=void(__thiscall*)(void*,float*,float*,unsigned);
    reinterpret_cast<MainPoseFn>(GameAddress::At(executable,0x111760))(reinterpret_cast<void*>(item.object),trigger.basis,trigger.position,31);
    trigger.valid=true;if(!PoseValid(trigger))return;
    unsigned count=0;if(!Read(modifier+0x14,count)||count>12)return;
    for(unsigned i=0;i<count;++i){const auto entry=modifier+0x18+i*0x38;std::uint32_t reference=0,attachedBone=0;
        if(!Read(entry,reference)||!Read(entry+4,attachedBone))return;
        if(reference!=ref||attachedBone!=32)continue;
        SIZE_T written=0;WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(entry+8),trigger.basis,48,&written);return;
    }
}
void Slip(std::uintptr_t player,int hand) {
    reinterpret_cast<SlipFn>(GameAddress::At(executable,(hand?0x11C490:0x11C4B0)))(reinterpret_cast<void*>(player));
}
bool State(std::uintptr_t object,int state) {
    std::uintptr_t table{},entry{};
    // ZHM3ItemBomb (vtable 7991E4, RTTI 9B1548) overrides SetState at
    // 64AAD0 to update visibility, then delegates to the weapon implementation.
    if(!Read(object,table)||!Read(table+0x25C,entry)||
       (entry!=GameAddress::At(executable,0x114000)&&entry!=GameAddress::At(executable,0x114C70)&&entry!=GameAddress::At(executable,0x24AAD0)))return false;
    return reinterpret_cast<StateFn>(entry)(reinterpret_cast<void*>(object),state,nullptr);
}
void SetRoot(std::uintptr_t object,const Transform& pose) {
    reinterpret_cast<SetPoseFn>(GameAddress::At(executable,0xE69A0))(reinterpret_cast<void*>(object),pose.basis,pose.position);
}
bool Current(std::uint32_t ref,std::uintptr_t object) { return object&&Resolve(ref)==object; }
struct LadderGrip {
    std::uintptr_t player=0,scene=0,object=0;
    std::uint64_t generation=0;
    std::uint32_t ref=0,tick=0,calibration=0;
    bool attempted=false;
} ladderGrip;
constexpr unsigned WireGroundHidden=0x800u;
bool SendWireMessage(std::uintptr_t player,unsigned ref,std::uintptr_t object,bool active){
    std::uintptr_t sys=0,engine=0;
    if(player!=currentPlayer||!SceneCurrent()||!Current(ref,object)||!Derived(object,0x59BF50)||
       !Vtable(player,0x12C,0xE77C0)||!Read(GameAddress::At(executable,0x420820),sys)||!sys||
       !Read(sys+GameLayout::SystemEngineOffset(),engine)||!engine||!Vtable(engine,0x78,0x5EE90))return false;
    using Symbol=unsigned(__thiscall*)(void*,const char*,unsigned,const char*,unsigned);
    const unsigned message=reinterpret_cast<Symbol>(GameAddress::At(executable,0x5EE90))(reinterpret_cast<void*>(engine),
        active?"MSG_ACTIVATEPIANOWIRE":"MSG_DEACTIVATEPIANOWIRE",0,"vr-wire",1);
    if(!message||message==~0u||!SceneCurrent()||!Current(ref,object))return false;
    using Send=void(__thiscall*)(void*,unsigned,unsigned,void*);
    reinterpret_cast<Send>(GameAddress::At(executable,0xE77C0))(reinterpret_cast<void*>(player),ref,message,nullptr);
    return true;
}
void RestoreWireGround(){
    const auto saved=wireGround;wireGround={};std::uintptr_t ground=0,geometry=0;
    if(saved.ref&&saved.addedHide&&saved.generation==sceneGeneration&&saved.scene==currentRoot&&saved.player==currentPlayer&&
       Current(saved.ref,saved.object)&&Read(saved.object+0x124,ground)&&ground==saved.ground&&
       Read(ground+4,geometry)&&geometry==saved.geometry)
        reinterpret_cast<FlagsFn>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geometry),0,WireGroundHidden);
}
void FoldWire(std::uintptr_t player,const Item& item){
    if(item.type!=ItemPolicy::FiberWire)return;
    const bool prepared=wireVisual.ref==item.ref&&wireVisual.object==item.object;
    const bool hiddenGround=wireGround.ref==item.ref&&wireGround.object==item.object;
    if(!prepared&&!hiddenGround)return;
    // Native put and detach must see the folded item. Prepared children are
    // independent geometry and can survive a change of hand attachment.
    if(SendWireMessage(player,item.ref,item.object,false)){
        if(prepared)wireVisual={};
        if(hiddenGround)RestoreWireGround();
    }
}
bool TransferHeldItem(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,const Item& item,int hand){
    const int source=1-hand;
    FoldWire(player,item);
    Slip(player,source);
    if(!Current(item.ref,item.object))return false;
    Attach(player,hand,item.ref);
    std::uint32_t after[2]{},owner=0;
    if(Current(item.ref,item.object)&&Hands(player,after)&&after[hand]==item.ref&&!after[source]&&
       Read(item.object+0x58,owner)&&owner==playerRef&&Contains(inventory,item.ref))return true;
    if(Current(item.ref,item.object)&&Hands(player,after)){
        if(after[hand]==item.ref)Slip(player,hand);
        if(!after[source])Attach(player,source,item.ref);
    }
    return false;
}

bool PreserveLadderGrip(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,
                        const Geometry& geometry,std::uint32_t (&held)[2]){
    const auto read=[](auto at,auto& value){return Read(at,value);};
    const auto movement=NativeTraversalMovement::Read(executable,player,read);
    const auto now=GetTickCount();
    auto& grip=ladderGrip;
    if(!geometry.retainLeftInventoryItem||geometry.inventorySelecting||InventoryLease(player)||
       (movement!=NativeTraversalMovement::Kind::Ladder&&movement!=NativeTraversalMovement::Kind::None)){
        grip={};return true;
    }
    if(grip.player!=player||grip.scene!=currentRoot||grip.generation!=sceneGeneration||
       grip.calibration!=geometry.calibration)grip={};
    if(movement==NativeTraversalMovement::Kind::None){
        if(!held[0]||held[1]||geometry.actionBusy){grip={};return true;}
        if(grip.ref!=held[0]||grip.attempted){
            const auto item=Describe(held[0],playerRef,inventory);
            const auto object=item.valid&&item.inInventory&&item.stowable&&!item.twoHanded&&!item.ammo?item.object:0;
            grip={player,currentRoot,object,sceneGeneration,held[0],now,geometry.calibration};
        }
        if(grip.ref)grip.tick=now;
        return true;
    }
    if(!grip.object||!grip.ref||now-grip.tick>100){grip={};return true;}
    if(held[0]==grip.ref&&!held[1]){grip.tick=now;return true;}
    if(grip.attempted||held[0]||held[1]!=grip.ref||!SceneCurrent()||Busy(player))return true;
    // The native mount can move an offhand weapon to the empty right
    // slot. Restore the held grip before the idle right controller sees
    // the item and issues a drop. A real release has already reset this lease.
    const auto item=Describe(grip.ref,playerRef,inventory);
    unsigned state=0,owner=0;
    if(!item.valid||item.object!=grip.object||!item.inInventory||!item.stowable||item.twoHanded||item.ammo||
       !Read(item.object+0x4C,state)||state!=1||!Read(item.object+0x58,owner)||owner!=playerRef){
        grip={};return true;
    }
    grip.attempted=true;
    TransferHeldItem(player,playerRef,inventory,item,0);
    return SceneCurrent()&&Hands(player,held);
}
float Distance2(const float* a,const float* b) {float result=0;for(int i=0;i<3;++i){const float d=a[i]-b[i];result+=d*d;}return result;}
bool RenderReleasePose(const Context& context,int hand,std::uint32_t ref,Transform& pose){
    if(context.heldRef[hand]!=ref||!PoseValid(context.heldWorld[hand])||
       Distance2(context.heldWorld[hand].position,context.wristWorld[hand].position)>1.44f*throwUnits*throwUnits)return false;
    pose=context.heldWorld[hand];return true;
}
bool ReleaseClearance(const Context& context,int hand,std::uintptr_t object,Transform& pose){
    std::uintptr_t base=0;float center[3]{},size[3]{};
    if(!Read(object+4,base)||!base||!Read(base+0x30,center)||!Read(base+0x40,size)||
       !Finite(center,3)||!Finite(size,3))return false;
    for(unsigned a=0;a<3;++a)if(size[a]<0||size[a]>2*throwUnits||std::fabs(center[a])>2*throwUnits)return false;
    if(size[0]+size[1]+size[2]<.001f*throwUnits)return false;
    float lift=0;
    // Short vertical probes at the actual item's OBB corners. Never sweep
    // outwards from the actor, snap a distant object onto a table, or change
    // a thrown trajectory. Correct at most 3 cm of shallow surface overlap.
    for(unsigned corner=0;corner<8;++corner){float point[3]{},start[3]{},end[3]{};
        for(unsigned a=0;a<3;++a){point[a]=pose.position[a];
            for(unsigned c=0;c<3;++c)point[a]+=(center[c]+((corner&(1u<<c))?size[c]:-size[c]))*pose.basis[(2-c)*3+a];
            start[a]=end[a]=point[a];}
        start[1]+=.04f*throwUnits;end[1]-=.01f*throwUnits;
        HandContact::Hit hit{};
        if(!TraceHandContact(context.player,start,end,hit,context.hand[hand].ref)||hit.normal[1]<.65f)continue;
        const float correction=hit.point[1]+.005f*throwUnits-point[1];
        if(correction>0&&correction<=.03f*throwUnits)lift=std::max(lift,correction);
    }
    pose.position[1]+=lift;return lift>0;
}
float PickupReach(const Item& item){
    return item.weapon&&ItemPolicy::Firearm(item.type)?InteractionFocus::WeaponPickupReachMeters:InteractionFocus::FloorPickupReachMeters;
}
float PickupLimit2(const Item& item){
    const float reach=PickupReach(item)*throwUnits;
    return item.weapon&&ItemPolicy::Firearm(item.type)?reach*reach:std::max(pickupDistanceSquared,reach*reach);
}
float GrabDistance2(const Item& item,const float* point){
    float nearest[3]{};
    std::copy_n(item.world.position,3,nearest);
    if(item.extended){
        if(item.gripSockets){
            if(Distance2(item.grabEnd,point)<Distance2(nearest,point))std::copy_n(item.grabEnd,3,nearest);
        }else{
            float axis[3]{},length=0,dot=0;
            for(int a=0;a<3;++a){axis[a]=item.grabEnd[a]-nearest[a];length+=axis[a]*axis[a];dot+=(point[a]-nearest[a])*axis[a];}
            const float fraction=length>0?std::clamp(dot/length,0.f,1.f):0;
            for(int a=0;a<3;++a)nearest[a]+=fraction*axis[a];
        }
    }
    return Distance2(nearest,point);
}
float WeaponPickupDistance2(const Item& item,const Transform& wrist,float palm[3]){
    if(!wrist.valid)return INFINITY;
    for(unsigned a=0;a<3;++a)palm[a]=wrist.position[a]+throwUnits*(.04f*wrist.basis[6+a]+.018f*wrist.basis[a]);
    if(!item.pickupMesh.valid)return GrabDistance2(item,palm);
    const auto& mesh=item.pickupMesh;
    float nearest[3]{};
    std::copy_n(mesh.position,3,nearest);
    for(unsigned q=0;q<3;++q){
        const float* axis=mesh.basis+(2-q)*3;
        float local=0;for(unsigned a=0;a<3;++a)local+=(palm[a]-mesh.position[a])*axis[a];
        const float point=item.pickupCenter[q]+std::clamp(local-item.pickupCenter[q],-item.pickupHalf[q],item.pickupHalf[q]);
        for(unsigned a=0;a<3;++a)nearest[a]+=axis[a]*point;
    }
    return Distance2(nearest,palm);
}
float PickupDistance2(const Item& item,const Transform& wrist){
    if(!item.weapon||!ItemPolicy::Firearm(item.type))return GrabDistance2(item,wrist.position);
    float palm[3]{};
    return WeaponPickupDistance2(item,wrist,palm);
}
float WeaponPickupScore(const Item& item,const Transform& wrist,const float direction[3],float reach){
    float palm[3]{};
    const float distanceSquared=WeaponPickupDistance2(item,wrist,palm);
    const float limit=reach*throwUnits;
    if(distanceSquared>limit*limit)return -1;
    const auto& mesh=item.pickupMesh;
    float start[3]{},end[3]{},hit[3]{};
    std::copy_n(item.world.position,3,start);
    std::copy_n(item.extended?item.grabEnd:item.world.position,3,end);
    if(mesh.valid){
        const auto longAxis=std::max_element(item.pickupHalf,item.pickupHalf+3)-item.pickupHalf;
        for(unsigned a=0;a<3;++a){
            float center=mesh.position[a];
            for(unsigned i=0;i<3;++i)center+=item.pickupCenter[i]*mesh.basis[(2-i)*3+a];
            const float half=item.pickupHalf[longAxis]*mesh.basis[(2-longAxis)*3+a];
            start[a]=center-half;end[a]=center+half;
        }
    }
    const float directionLength2=direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2];
    const bool pointing=Finite(direction,3)&&directionLength2>.25f;
    const float radius=InteractionFocus::WeaponAimRadius((palm[1]-item.world.position[1])/throwUnits,
        pointing&&direction[1]<0?-direction[1]/std::sqrt(directionLength2):0.f);
    const float rayHit=mesh.valid&&pointing&&InteractionFocus::RayBox(palm,direction,mesh.basis,mesh.position,
        item.pickupCenter,item.pickupHalf,limit,hit)?std::sqrt(Distance2(hit,palm))/throwUnits:-1;
    auto aim=mesh.valid&&pointing&&rayHit<0?
        InteractionFocus::WeaponBox(palm,direction,mesh.basis,mesh.position,item.pickupCenter,item.pickupHalf,limit,radius*throwUnits):
        InteractionFocus::WeaponRay(palm,direction,start,end,limit);
    if(aim.along>=0){aim.along/=throwUnits;aim.side/=throwUnits;}
    return InteractionFocus::WeaponScore(std::sqrt(distanceSquared)/throwUnits,std::sqrt(Distance2(palm,item.world.position))/throwUnits,
        aim,rayHit,reach,pointing,radius);
}
template<std::size_t N> bool NamedGeometry(std::uintptr_t object,const char (&expected)[N]){
    std::uintptr_t locator=0,owned=0,name=0;
    char title[N]{};
    return Read(object+4,locator)&&locator&&Read(locator+0x60,owned)&&owned==object&&
        Read(locator+0x6C,name)&&Read(name,title)&&!std::memcmp(title,expected,N);
}
bool RememberBriefingTemplate(std::uintptr_t object){
    if(!NamedGeometry(object,"Item_MobilePhone_01")||!Derived(object,0x59BF30))return false;
    const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
    if(!ref||Resolve(ref)!=object)return false;
    briefingTemplate=ref;
    return true;
}
void FindBriefingTemplate(std::uintptr_t object){
    if(RememberBriefingTemplate(object)||!NamedGeometry(object,"Ground_MobilePhone_01"))return;
    std::uintptr_t locator=0;
    if(!Read(object+4,locator))return;
    // The inventory/ground primitives are children of the authored template.
    for(unsigned depth=0;depth<4&&locator;++depth){
        std::uintptr_t owner=0;
        if(!Read(locator+0x50,locator)||!Read(locator+0x60,owner))return;
        if(RememberBriefingTemplate(owner))return;
    }
}
void ScanPortableDevices(std::uintptr_t pool,std::uintptr_t locators){
    if(deviceScan.pool!=locators)deviceScan={locators};
    if(deviceScan.finished||briefingTemplate)return;
    unsigned count=0,stride=0;
    if(!Read(pool+4,stride)||stride!=0x70||!Read(pool+8,count)||count>0x10000)return;
    if(deviceScan.next>=count){deviceScan.finished=true;return;}
    struct Slot {unsigned char prefix[0x60];std::uintptr_t object;unsigned flags,primitive;std::uintptr_t name;};
    static_assert(sizeof(Slot)==0x70,"native locator pool ABI");
    Slot slots[128];
    const auto length=std::min(count-deviceScan.next,unsigned(std::size(slots)));
    if(!Read(locators+deviceScan.next*stride,slots,length*stride))return;
    for(unsigned i=0;i<length;++i){
        const auto& slot=slots[i];char initial=0;
        if(!slot.object||!slot.name||!Read(slot.name,initial))continue;
        // Templates live in the reference pool even if their resource group
        // is outside the active world tree (such as M04 and the hideout).
        if(!briefingTemplate&&initial=='I')RememberBriefingTemplate(slot.object);
    }
    deviceScan.next+=length;deviceScan.finished=deviceScan.next>=count;
}
void ScanScene(std::uintptr_t root) {
    const DWORD now=GetTickCount();
    // Keep the last complete snapshot usable while discovering the next one.
    // Previously this traversed the entire level synchronously every second.
    LARGE_INTEGER started{},frequency{};QueryPerformanceCounter(&started);QueryPerformanceFrequency(&frequency);
    const auto elapsed=[&](){LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);
        return frequency.QuadPart?static_cast<unsigned long>((tick.QuadPart-started.QuadPart)*1000000/frequency.QuadPart):0ul;};
    std::uintptr_t buffer{},pool{},locators{};
    if(!Read(GameAddress::At(executable,kRefBuffer),buffer)||!buffer||
        !Read(buffer+0xC,pool)||!pool||!Read(pool+0xC,locators)||!locators)return;
    ScanPortableDevices(pool,locators);
    const bool changed=scannedRoot!=root||sceneLocators!=locators||scanGeneration!=sceneGeneration;
    ClothesWorld::cache.Begin(root,sceneGeneration);TraversalWorld::cache.Begin(root,sceneGeneration);
    if(!changed&&!sceneScan.Active()&&now-sceneTick<1000)return;
    if(changed){
        sceneTick=0;
        sceneCount=sceneCursor=0;sceneRefreshTick=now-24;std::fill(std::begin(sceneItems),std::end(sceneItems),Item{});
        scannedRoot=root;sceneLocators=locators;scanGeneration=sceneGeneration;
        sceneScan.Start(0,0);scanItems=0;scanActive=false;
    }
    if(!sceneScan.Active()){
        if(!Derived(root,0x572984)||!Read(GameAddress::At(executable,0x572984),scanGroupId)||!Read(GameAddress::At(executable,0x572988),scanGroupMask)||
           !Read(GameAddress::At(executable,0x59BF50),scanItemId)||!Read(GameAddress::At(executable,0x59BF54),scanItemMask)||
           !scanGroupId||!scanGroupMask||!scanItemId||!scanItemMask)return;
        // The native class and mask are shared by all locators in this sweep.
        std::uint32_t clothes[2]{};
        const bool clothesKnown=Read(GameAddress::At(executable,0x5ADCA8),clothes);
        scanClothesId=clothesKnown?clothes[0]:0;
        scanClothesMask=clothesKnown?clothes[1]:0;
        sceneScan.Start(root,locators);
    }
    float playerBasis[9]{},playerPoint[3]{};
    bool readPlayer=false,playerValid=false;
    const auto steps=sceneScan.Advance(128,
        [](std::uintptr_t group,std::uintptr_t& first){return Read(group+0x3C,first);},
        [](std::uintptr_t locator,std::uintptr_t& object,std::uint16_t& next){
            struct Link {std::uint16_t pad,next;std::uintptr_t object;} link{};
            if(!Read(locator+0x5C,link))return false;object=link.object;next=link.next;return true;
        },
        [&](std::uintptr_t object){
            SceneItemScan::Node node{};std::uint32_t id=0;if(!ObjectId(object,id))return node;
            if(!briefingTemplate&&!sceneTick)FindBriefingTemplate(object);
            node.group=(id&scanGroupMask)==scanGroupId;
            // Native IsClothes (5B4350) uses this exact class/mask pair.
            // Observe piles independently of the screen's frontmost body.
            if(scanClothesId&&scanClothesMask&&(id&scanClothesMask)==scanClothesId){
                const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
                if(ref&&Resolve(ref)==object)ClothesWorld::cache.Observe(ref);
            }
            if((id&scanItemMask)!=scanItemId&&Vtable(object,0x100,0xE6FC0)){
                float basis[9]{},point[3]{};
                const auto reader=[](auto at,auto& v){return Read(at,v);};
                if(!readPlayer){readPlayer=true;playerValid=ReadActorWorldRoot(currentPlayer,reader,playerBasis,playerPoint);}
                if(playerValid&&ReadActorWorldRoot(object,reader,basis,point,false)&&Distance2(point,playerPoint)<800.f*800.f){
                    bool traversal=false;
                    NativeActionEvents::Each(executable,object,reader,[&](auto event){unsigned type=0;
                        if(Read(event+0x30,type)&&TraversalWorld::Type(type)&&Vtable(event,0x90,0x12B5E0))traversal=true;});
                    if(traversal){const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
                        if(ref&&Resolve(ref)==object)TraversalWorld::cache.Observe(ref);}
                }
            }
            if((id&scanItemMask)==scanItemId){
                const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
                if(ref&&Resolve(ref)==object)node.ref=ref;
            }
            return node;
        },[&](){return elapsed()<500;});
    if(!sceneScan.Active()){
        const auto count=sceneScan.Count();
        if(!sceneCount&&count)sceneRefreshTick=now-24;
        sceneCount=count;for(std::size_t i=0;i<sceneCount;++i)sceneRefs[i]=sceneScan.Ref(i);
        sceneTick=now;++scanCompleted;scanItems=static_cast<unsigned long>(sceneCount);
    }
    scanActive=sceneScan.Active();scanLastSteps=static_cast<unsigned long>(steps);++scanSlices;
    const auto duration=elapsed();scanLastUs=duration;
    if(duration>scanMaxUs.load())scanMaxUs=duration;
}
void RestoreRackMauser(const Item& item){
    if(item.type!=ItemPolicy::Mauser||(!item.pickable&&!item.inInventory)||!Current(item.ref,item.object))return;
    uintptr_t locator=0,name=0,ground=0,mesh=0,parent=0,owner=0;
    unsigned state=0,flags=0,meshFlags=0;
    constexpr char rackName[]="Items!Weapons!Gun!Mauser";
    char label[sizeof(rackName)]{};
    if(!Read(item.object+0x4C,state)||state!=1||!Read(item.object+4,locator)||!locator||
       !Read(locator+0x6C,name)||!Read(name,label)||_strnicmp(label,rackName,sizeof(label))||
       !Read(item.object+0x124,ground)||!Geom(ground)||!Read(ground+4,mesh)||!mesh||
       !Read(mesh+0x50,parent)||parent!=locator||!Read(mesh+0x60,owner)||owner!=ground||
       !Read(locator+0x3C,flags)||!Read(mesh+0x3C,meshFlags))return;
    // The stock material is already bound to the correct diffuse texture.
    // Once this rack instance is usable, clear the inherited hidden bits.
    constexpr unsigned hidden=0x800u;
    using FlagsFn=void(__thiscall*)(void*,unsigned,unsigned);
    const auto display=reinterpret_cast<FlagsFn>(GameAddress::At(executable,0x33FC0));
    if(flags&hidden)display(reinterpret_cast<void*>(locator),0,hidden);
    if(meshFlags&hidden)display(reinterpret_cast<void*>(mesh),0,hidden);
}

void Candidate(Context& context,std::uint32_t ref,std::uintptr_t inventory) {
    for(std::size_t i=0;i<context.candidateCount;++i)if(context.candidates[i].ref==ref)return;
    auto item=Describe(ref,context.playerRef,inventory);
    if(!item.pickable)return;
    RestoreRackMauser(item);
    // Native commits share this configurable limit; distant objects cannot be
    // selected. Firearms pointed at by a free hand can survive a full list.
    item.pickupReach=PickupReach(item);
    const float proximity=std::min(PickupDistance2(item,context.pickupWorld[0]),PickupDistance2(item,context.pickupWorld[1]));
    if(!std::isfinite(proximity)||proximity>PickupLimit2(item))return;
    item.pickupRank=proximity;
    if(item.weapon&&ItemPolicy::Firearm(item.type)){
        float best=INFINITY;
        for(unsigned h=0;h<2;++h){
            if(context.hand[h].ref||!(item.pickupHands&(1u<<h)))continue;
            const float score=WeaponPickupScore(item,context.pickupWorld[h],context.pickupDirection[h],item.pickupReach);
            item.weaponPickupScore[h]=score;
            if(score>=0)best=std::min(best,score);
        }
        if(std::isfinite(best))item.pickupRank=best*best*throwUnits*throwUnits;
    }
    if(context.candidateCount<MaxCandidates){context.candidates[context.candidateCount++]=item;return;}
    std::size_t farthest=0;
    for(std::size_t i=1;i<MaxCandidates;++i)
        if(context.candidates[i].pickupRank>context.candidates[farthest].pickupRank)farthest=i;
    if(item.pickupRank<context.candidates[farthest].pickupRank)context.candidates[farthest]=item;
}
double NativeTime() {LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);return frequency.QuadPart?double(now.QuadPart)/frequency.QuadPart:0;}
void ClearMotion(){transport.Reset();locomotionMotion.Reset();for(int h=0;h<2;++h){motion[h].Reset();rotationMotion[h].Reset();motionRefs[h]=0;pendingThrows[h]={};}for(auto& item:pendingReleases)item={};for(auto& item:catchable)item={};for(auto& flight:flights)flight={};motionCalibration=0;}
// Supported EXE: CRigidBody embeds its CPS at +34. The native integrator
// 56D880 subtracts (int[7FE568] * float[781C10]) * dt^2 from each movable
// particle's Y before 575EB9 runs constraints and 575F23 handles collisions.
// Correct that displacement only for exact recently thrown instances. Never
// rewrite global gravity, previous positions, spin, or a caught item's pose.
void AssistFlight(std::uintptr_t particleSystem,float elapsed) {
    const float gravityScale=throwGravityScale.load();
    if(!enabled||!throwsEnabled||gameThread!=GetCurrentThreadId()||gravityScale>=1)return;
    for(auto& flight:flights){
        if(!flight.ref||particleSystem!=flight.body+0x34)continue;
        std::uintptr_t table=0,bodyOwner=0,particles=0;unsigned owner=1,state=0;unsigned char flags=0;int count=0,gravity=0;float factor=0,massLimit=0;
        const bool owned=flight.geometry?
            (!SceneCurrent()||Contains(Inventory(currentPlayer),flight.ref)):
            (!Read(flight.object+0x58,owner)||owner||!Read(flight.object+0x4C,state)||state!=1);
        if(flight.generation!=generation||NativeTime()>=flight.until||!Current(flight.ref,flight.object)||owned||
           Find(flight.object,"QRigidBody")!=flight.body||!Read(flight.body,table)||table!=GameAddress::At(executable,0x381D24)||
           !Read(flight.body+0x24,bodyOwner)||bodyOwner!=flight.object||!Read(flight.body+0xE8,flags)||
           !Read(particleSystem+4,particles)||!particles||!Read(particleSystem+0x10,count)||count!=5||
           !Read(GameAddress::At(executable,0x3FE568),gravity)||!Read(GameAddress::At(executable,0x381C10),factor)||!Read(GameAddress::At(executable,0x381B10),massLimit)||
           !std::isfinite(massLimit)||massLimit<=0){
            flight={};return;
        }
        if(!(flags&2u))return;
        const float correction=ThrowMotion::GravityCorrection(float(gravity)*factor,elapsed,gravityScale);
        if(correction==0)return;
        float positions[4][3]{};
        using ParticleFn=void(__thiscall*)(void*,int,float*);
        for(int i=1;i<=4;++i){
            float mass=0;
            if(!Read(particles+i*0x34+0x30,mass)||!std::isfinite(mass)||mass<0||mass>=massLimit){flight={};return;}
            reinterpret_cast<ParticleFn>(GameAddress::At(executable,0x16DBB0))(reinterpret_cast<void*>(particleSystem),i,positions[i-1]);
            if(!Finite(positions[i-1],3)){flight={};return;}
            positions[i-1][1]+=correction;
        }
        for(int i=1;i<=4;++i)
            reinterpret_cast<ParticleFn>(GameAddress::At(executable,0x16DB80))(reinterpret_cast<void*>(particleSystem),i,positions[i-1]);
        return;
    }
}
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_REF_GUARD_TEST)
using IntegrateFn=void(__thiscall*)(void*,float);
IntegrateFn originalIntegrate=nullptr;
bool throwHookInstalled=false;
void __fastcall IntegrateThrow(void* particleSystem,void*,float elapsed){
    originalIntegrate(particleSystem,elapsed);
    AssistFlight(reinterpret_cast<std::uintptr_t>(particleSystem),elapsed);
}
bool QueueThrowHook(NativeHookBatch& hooks){
    if(throwHookInstalled)return true;
    auto target=reinterpret_cast<void*>(GameAddress::At(executable,0x16D880));
    return hooks.Add(target,reinterpret_cast<void*>(&IntegrateThrow),reinterpret_cast<void**>(&originalIntegrate));
}
#endif
void ApplyPendingReleases(const Context& context,double now){
    for(auto& pending:pendingReleases){
        if(!pending.ref)continue;
        unsigned owner=1,state=0;
        if(pending.generation!=context.generation||!context.gameplay||now-pending.released>.15||
           !Current(pending.ref,pending.object)||!Read(pending.object+0x58,owner)||owner||
           !Read(pending.object+0x4C,state)||state!=1){++releaseBodiesExpired;pending={};continue;}
        if(context.busy)continue;
        const auto body=Find(pending.object,"QRigidBody");
        std::uintptr_t table=0,bodyOwner=0,particles=0;int count=0;unsigned char flags=0;float center[3]{};
        if(!body||!Read(body,table)||table!=GameAddress::At(executable,0x381D24)||
           !Read(body+0x24,bodyOwner)||bodyOwner!=pending.object||
           !Read(body+0xE8,flags)||!(flags&1)||!Read(body+0x38,particles)||!particles||
           !Read(body+0x44,count)||count!=5||!Read(body+0x74,center)||!Finite(center,3))continue;
        // PerformDrop's actor-to-item sweep has already completed. Restore the
        // actual rendered root AND rebuild the native body's current/previous
        // particles from that root (574D30, also used by its native reset event).
        // Moving only the mesh would snap back at the next physics update.
        auto released=pending.pose;
        const float carrier[]{pending.carrierVelocity.x,pending.carrierVelocity.y,pending.carrierVelocity.z};
        ElevatorTransport::Carrier liveCarrier{};float delta[3]{};
        if(pending.carrierRef&&ElevatorTransport::FromRef(pending.carrierRef,[](auto at,auto& value){return Read(at,value);},[](unsigned ref){return Resolve(ref);},liveCarrier)&&
           ElevatorTransport::Displacement(pending.carrierPose,liveCarrier,delta))
            for(unsigned a=0;a<3;++a)released.position[a]+=delta[a];
        SetRoot(pending.object,released);
        reinterpret_cast<SlipFn>(GameAddress::At(executable,0x174D30))(reinterpret_cast<void*>(body));
        Velocity stopped{};std::memcpy(stopped.mat,released.basis,36);std::memcpy(stopped.oldMat,released.basis,36);
        std::memcpy(stopped.pos,released.position,12);std::memcpy(stopped.oldPos,released.position,12);
        // Clear the actor's drop impulse, but retain vertical transport. A
        // stationary hand inside a moving elevator is not stationary in world space.
        reinterpret_cast<SlipFn>(GameAddress::At(executable,0x1743F0))(reinterpret_cast<void*>(body));
        unsigned elevatorRef=0;
        // Native 575ACB already transports both particle positions when +EC
        // names an elevator. Add an inherited impulse only for an unattached body.
        const bool carried=Read(body+0xEC,elevatorRef)&&elevatorRef&&elevatorRef==pending.carrierRef;
        const float base[]{pending.bodyVelocity.x,pending.bodyVelocity.y,pending.bodyVelocity.z};
        for(unsigned a=0;a<3;++a)stopped.oldPos[a]-=(base[a]+(carried?0:carrier[a]))*throwUnits*pending.step;
        reinterpret_cast<VelocityFn>(GameAddress::At(executable,0x174340))(reinterpret_cast<void*>(body),&stopped);
        ++releaseBodiesSynced;pending={};
    }
}
void RestoreRelease(const Context& context,std::uint32_t ref,std::uintptr_t object,const Transform& pose,bool rigid){
    SetRoot(object,pose);
    if(!rigid)return;
    const auto now=NativeTime();
    auto& pending=pendingReleases[releaseCursor++%4];pending={ref,object,context.generation,now,pose};
    pending.carrierVelocity={transport.velocity[0],transport.velocity[1],transport.velocity[2]};
    pending.carrierRef=transport.previous.ref;pending.carrierPose=transport.previous;
    pending.bodyVelocity=locomotionMotion.Velocity(now,0,10,1,.10);
    LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);
    if(havePrevious&&frequency.QuadPart)pending.step=float(std::clamp(now-double(previousTime.QuadPart)/frequency.QuadPart,.002,.05));
    ApplyPendingReleases(context,now);
}
void ApplyPendingThrows(const Context& context,double now,double elapsed) {
    for(auto& pending:pendingThrows){
        if(!pending.ref)continue;
        unsigned owner=1,state=0;
        if(pending.generation!=context.generation||!context.gameplay||now-pending.released>.15||
           !Current(pending.ref,pending.object)||!Read(pending.object+0x58,owner)||owner||
           !Read(pending.object+0x4C,state)||state!=1){++throwExpired;pending={};continue;}
        if(context.busy)continue;
        bool waiting=false;for(const auto& release:pendingReleases)if(release.ref==pending.ref&&release.object==pending.object)waiting=true;
        if(waiting)continue; // Apply the measured impulse only after the release origin is synchronized.
        const auto body=Find(pending.object,"QRigidBody");if(!body)continue;
        const auto released=Matrix(pending.object,0xE6990);if(!released.valid){pending={};continue;}
        Velocity velocity{};std::memcpy(velocity.mat,pending.basis,sizeof(velocity.mat));
        ThrowMotion::PreviousRotation(pending.basis,pending.angular,float(std::clamp(elapsed,.002,.05)),velocity.oldMat);
        std::memcpy(velocity.pos,released.position,12);std::memcpy(velocity.oldPos,released.position,12);
        const float displacement=throwUnits*float(std::clamp(elapsed,.002,.05));
        reinterpret_cast<SlipFn>(GameAddress::At(executable,0x1743F0))(reinterpret_cast<void*>(body));
        unsigned carrierRef=0;const bool carried=Read(body+0xEC,carrierRef)&&carrierRef&&carrierRef==pending.carrierRef;
        const auto impulse=ThrowMotion::CarrierVelocity(pending.velocity,pending.carrierVelocity,carried);
        velocity.oldPos[0]-=impulse.x*displacement;
        velocity.oldPos[1]-=impulse.y*displacement;
        velocity.oldPos[2]-=impulse.z*displacement;
        reinterpret_cast<VelocityFn>(GameAddress::At(executable,0x174340))(reinterpret_cast<void*>(body),&velocity);
        auto& flight=flights[flightCursor++%16];flight={pending.ref,pending.object,body,pending.generation,now+4};
        flight.sample=now;flight.pose=released;
#if !defined(INTERACTION_GAME_TEST)
        if(throwDamageEnabled)flight.shape=PhysicalMelee::ThrownShape(pending.object);
#endif
        lastThrowSpeed=std::hypot(std::hypot(pending.velocity.x,pending.velocity.y),pending.velocity.z);
        ++throwApplied;pending={};
    }
}
void TickThrownHits(const Context& context,double now){
    for(auto& flight:flights){
        if(!flight.ref||flight.impacted)continue;
        unsigned owner=1,state=0;unsigned char flags=0;std::uintptr_t bodyOwner=0;
        if(flight.generation!=context.generation||now>=flight.until||!Current(flight.ref,flight.object)||
           (!flight.geometry&&(!Read(flight.object+0x58,owner)||owner||!Read(flight.object+0x4C,state)||state!=1))||
           (flight.geometry&&Contains(Inventory(context.player),flight.ref))||Find(flight.object,"QRigidBody")!=flight.body||
           !Read(flight.body+0x24,bodyOwner)||bodyOwner!=flight.object||!Read(flight.body+0xE8,flags)){
            flight.sample=0;continue;
        }
        // Consume the interval that ended in a stop before discarding it.
        if(!(flags&2)&&!flight.sample)continue;
        const auto pose=Matrix(flight.object,0xE6990);if(!PoseValid(pose)){flight.sample=0;continue;}
        const double dt=now-flight.sample;
        if(flight.sample&&dt>=.002&&dt<=.1&&context.gameplay&&!context.busy){
#if !defined(INTERACTION_GAME_TEST)
            if(throwDamageEnabled&&PhysicalMelee::ThrownContact(context,flight.ref,flight.object,flight.geometry,
                flight.pose,pose,float(dt),flight.shape))flight.impacted=true;
#endif
        }
        flight.sample=flags&2?now:0;flight.pose=pose;
    }
}
void ScheduleThrow(const Context& context,int hand,std::uintptr_t object,double elapsed,const Transform& pose,
                   ThrowMotion::Vec velocity,double sampleTime,bool nativeKnife) {
    if(velocity.x==0&&velocity.y==0&&velocity.z==0)return;
    const auto angular=rotationMotion[hand].Velocity(sampleTime,pose.basis);
    const auto now=NativeTime();
    catchable[catchCursor++%4]={context.hand[hand].ref,object,context.generation,now+4};
#if !defined(INTERACTION_GAME_TEST)
    if(nativeKnife){
        const auto world=ThrowMotion::CarrierVelocity(velocity,{transport.velocity[0],transport.velocity[1],transport.velocity[2]},false);
        const float nativeVelocity[3]{world.x*throwUnits,world.y*throwUnits,world.z*throwUnits};
        if(NativeKnifeThrow::Begin(object,context.hand[hand].ref,context.player,context.playerRef,
                nativeVelocity,9.81f*throwUnits*throwGravityScale.load(),pose.position)){
            lastThrowSpeed=std::hypot(std::hypot(velocity.x,velocity.y),velocity.z);++throwApplied;return;
        }
        // Creation is independently guarded. Preserve a physical release if
        // the native projectile adapter cannot take this particular item.
        reinterpret_cast<DropFn>(GameAddress::At(executable,0x11E7A0))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object),true,false);
        if(Current(context.hand[hand].ref,object))RestoreRelease(context,context.hand[hand].ref,object,pose,true);
    }
#else
    (void)nativeKnife;
#endif
    pendingThrows[hand]={context.hand[hand].ref,object,context.generation,now,velocity,angular};
    std::memcpy(pendingThrows[hand].basis,pose.basis,sizeof(pose.basis));
    pendingThrows[hand].carrierVelocity={transport.velocity[0],transport.velocity[1],transport.velocity[2]};
    pendingThrows[hand].carrierRef=transport.previous.ref;
    // Some items register QRigidBody on a later engine update. Retain the
    // measured release impulse briefly instead of silently losing the throw.
    ApplyPendingThrows(context,now,elapsed);
}
void SetWeaponCount(std::uintptr_t object,int count) {
    using Fn=void(__thiscall*)(void*,int);
    reinterpret_cast<Fn>(GameAddress::At(executable,0x2D1350))(reinterpret_cast<void*>(object),count);
}
void Unown(std::uintptr_t object,std::uintptr_t root) {
    using Fn=void(__thiscall*)(void*,std::uint32_t,void*,bool,bool);
    reinterpret_cast<Fn>(GameAddress::At(executable,0x1113E0))(reinterpret_cast<void*>(object),0,reinterpret_cast<void*>(root),false,false);
}
bool SameScene(const Context& context) {
    std::uintptr_t data=0,player=0,root=0;std::uint32_t ref=0;
    return Read(GameAddress::At(executable,kData),data)&&data==currentData&&Read(data+0xA40,player)&&player==context.player&&
        Identity(player,root,ref)&&root==currentRoot&&ref==context.playerRef;
}
// Native inventory/reload paths can put pooled rounds into an ordinary custom
// pistol. Keep its actual magazine bounded and preserve the excess in reserve.
bool NormalizeIndependentMagazine(const Context& context,std::uintptr_t inventory,std::uint32_t ref){
    const auto object=Resolve(ref);unsigned char proxy=1,operations[4]{},chamber=0;int count=0,cheat=0;
    std::uint32_t owner=0;std::uintptr_t activePair=0;
    // +A0 is the latched FireEnd request; it can remain set while idle after
    // firing. Only reload/chamber/fire activity (+A1..A3) owns ammunition.
    if(!object||!Read(context.player+0x113C,activePair)||activePair||
       !Read(object+0x58,owner)||owner!=context.playerRef||!Contains(inventory,ref)||
       !Read(object+0x120,proxy)||proxy||!Vtable(object,0x2F8,0x10FA20)||
       !Read(object+0xA0,operations)||operations[1]||operations[2]||operations[3]||
       !Read(GameAddress::At(executable,0x59BF28),cheat)||cheat||!Read(object+0x94,count)||!Read(object+0x98,chamber))return true;
    using TypeFn=int(__cdecl*)(void*);using CapacityFn=int(__thiscall*)(void*);
    using ReserveFn=int(__thiscall*)(void*,void*);using SetReserveFn=void(__thiscall*)(void*,void*,int);
    if(reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(object))!=2)return true;
    const int capacity=reinterpret_cast<CapacityFn>(GameAddress::At(executable,0x10FA20))(reinterpret_cast<void*>(object));
    if(!SameScene(context)||!Current(ref,object))return false;
    if(capacity<1||capacity>100||count>10000)return true;
    const int bounded=std::clamp(count,0,capacity+(chamber?1:0));
    if(bounded==count)return true;
    const auto reserve=reinterpret_cast<ReserveFn>(GameAddress::At(executable,0x1FD990));
    const auto setReserve=reinterpret_cast<SetReserveFn>(GameAddress::At(executable,0x1FDAA0));
    const int oldReserve=reserve(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object));
    if(!SameScene(context)||!Current(ref,object))return false;
    const int excess=count>bounded?count-bounded:0;
    if(oldReserve<0||oldReserve>10000-excess)return true;
    setReserve(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object),oldReserve+excess);
    if(!SameScene(context)||!Current(ref,object))return false;
    if(reserve(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object))!=oldReserve+excess){
        if(SameScene(context)&&Current(ref,object))setReserve(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object),oldReserve);
        return SameScene(context);
    }
    SetWeaponCount(object,bounded);
    if(!bounded)reinterpret_cast<void(__thiscall*)(void*,bool)>(GameAddress::At(executable,0x10FAE0))(reinterpret_cast<void*>(object),false);
    return SameScene(context)&&Current(ref,object);
}
// Only factory-created ordinary instances enter this cleanup path. Cached
// native dual proxies and the source mission item are never destroyed here.
bool DiscardFresh(const Context& context,std::uintptr_t inventory,IndependentWeapon::Instance& fresh,bool& ammoCleared) {
    ammoCleared=false;
    if(!fresh.ref){ammoCleared=true;return true;}
    const auto ours=[&] {
        std::uint32_t owner=0;
        return SameScene(context)&&Current(fresh.ref,fresh.object)&&Read(fresh.object+0x58,owner)&&
            (!owner||owner==context.playerRef);
    };
    if(!ours())return false;
    // Erase only freshly manufactured rounds before attempting detach/delete.
    // Even a failed cleanup must never leave a second copy of the source ammo.
    SetWeaponCount(fresh.object,0);
    using ChamberFn=void(__thiscall*)(void*,bool);
    reinterpret_cast<ChamberFn>(GameAddress::At(executable,0x10FAE0))(reinterpret_cast<void*>(fresh.object),false);
    int count=-1;unsigned char chamber=1;
    if(!Read(fresh.object+0x94,count)||count||!Read(fresh.object+0x98,chamber)||chamber)return false;
    ammoCleared=true;
    std::uint32_t held[2]{};
    if(!Hands(context.player,held))return false;
    for(int h=0;h<2;++h)if(held[h]==fresh.ref)Slip(context.player,h);
    if(!ours()||!Hands(context.player,held)||
       held[0]==fresh.ref||held[1]==fresh.ref)return false;
    if(Contains(inventory,fresh.ref))
        reinterpret_cast<RemoveFn>(GameAddress::At(executable,0x1C5780))(reinterpret_cast<void*>(inventory),fresh.ref);
    if(!ours()||Contains(inventory,fresh.ref)||
       !Hands(context.player,held)||held[0]==fresh.ref||held[1]==fresh.ref)return false;
    if(!State(fresh.object,2)||!ours())return false;
    Unown(fresh.object,currentRoot);
    if(!ours()||!Hands(context.player,held)||
       held[0]==fresh.ref||held[1]==fresh.ref)return false;
    return IndependentWeapon::Destroy(fresh);
}
bool PickupSilverballerAggregate(const Context& context,const Command& command,const Item& source,
                                std::uintptr_t inventory,const std::uint32_t (&held)[2],bool inventoryOnly=false) {
    ++pairSplitAttempts;lastPairSplitFailure=1;
    struct Failure {bool ok=false;~Failure(){if(!ok)++pairSplitFailed;}} failure;
    int total=0;std::uint32_t templateRef=0,owner=0;std::uintptr_t templateObject=0;
    if(!source.weapon||source.type!=3||
       (inventoryOnly?(!source.inInventory||held[0]==source.ref||held[1]==source.ref):(!source.pickable||source.inInventory))||
       !Read(source.object+0x94,total)||total<0||total>202||
       !Read(source.object+0x50,templateRef)||!(templateObject=Resolve(templateRef))||
       !Read(source.object+0x58,owner)||owner!=(inventoryOnly?context.playerRef:0)||!PoseValid(source.world))return false;
    // 5EC630 maps the aggregate template to the player's physical type2
    // template. No cached children from player+1144 are moved into inventory.
    using TemplateFn=std::uintptr_t(__thiscall*)(void*,void*);
    const auto physicalTemplate=reinterpret_cast<TemplateFn>(GameAddress::At(executable,0x1EC630))(
        reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(templateObject));
    IndependentWeapon::Snapshot snapshot{};
    if(!IndependentWeapon::CaptureTemplate(physicalTemplate,snapshot))return false;
    // Native 604AC0/5FF2A0 routes type3 through two children; ordinary
    // single Silverballers are type2 and never enter this conversion.
    // The native pair allocator balances the two magazines. Preserve the raw
    // aggregate count, including chamber rounds; never draw reserve ammunition.
    const int count[2]{(total+1)/2,total/2};
    IndependentWeapon::Instance fresh[2]{};
    bool sourceHidden=false,sourceRemoved=false;
    const auto sourceUnchanged=[&] {
        int currentCount=-1,state=0;std::uint32_t currentOwner=0,currentTemplate=0;
        return SameScene(context)&&Current(source.ref,source.object)&&Read(source.object+0x94,currentCount)&&currentCount==total&&
            Read(source.object+0x4C,state)&&state==(inventoryOnly?2:1)&&Read(source.object+0x58,currentOwner)&&
            currentOwner==(inventoryOnly?context.playerRef:0)&&
            Read(source.object+0x50,currentTemplate)&&currentTemplate==templateRef;
    };
    const auto rollback=[&] {
        bool noFreshAmmo=true,cleaned=true;
        for(auto& item:fresh){bool ammoCleared=false;
            cleaned=DiscardFresh(context,inventory,item,ammoCleared)&&cleaned;
            noFreshAmmo=ammoCleared&&noFreshAmmo;
        }
        std::uint32_t sourceOwner=0;
        const bool recoverSource=SameScene(context)&&Current(source.ref,source.object)&&
            Read(source.object+0x58,sourceOwner)&&(!sourceOwner||(inventoryOnly&&sourceOwner==context.playerRef));
        if(sourceHidden&&!recoverSource)cleaned=false;
        if(noFreshAmmo&&recoverSource&&sourceHidden){
            SetWeaponCount(source.object,total);State(source.object,inventoryOnly?2:1);SetRoot(source.object,source.world);
            if(inventoryOnly&&sourceRemoved&&!Contains(inventory,source.ref)){
                const auto restored=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(
                    reinterpret_cast<void*>(inventory),source.ref));
                cleaned=restored==source.object&&SameScene(context)&&Current(source.ref,source.object)&&
                    Contains(inventory,source.ref)&&cleaned;
            }
        }
        if(!cleaned||!noFreshAmmo)lastPairSplitFailure=6;
        return false;
    };
    lastPairSplitFailure=2;
    for(int i=0;i<2;++i){snapshot.count=count[i];snapshot.chamber=count[i]>0;
        if(!IndependentWeapon::Create(snapshot,fresh[i]))return rollback();}
    if(!sourceUnchanged())return rollback();
    lastPairSplitFailure=3;
    // Both copies become genuine inventory entries. The spare remains hidden
    // until independently selected; acquiring a pair never ejects it on the floor.
    for(int i=0;i<2;++i){
        const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(
            reinterpret_cast<void*>(inventory),fresh[i].ref));
        if(added!=fresh[i].object||!SameScene(context)||!Current(fresh[i].ref,fresh[i].object)||
           !Contains(inventory,fresh[i].ref)||!State(fresh[i].object,2))return rollback();
        const auto acquired=Describe(fresh[i].ref,context.playerRef,inventory);
        if(!acquired.valid||!acquired.inInventory||acquired.type!=2)return rollback();
    }
    std::uint32_t after[2]{};
    if(!inventoryOnly){
        if(!State(fresh[0].object,1)||!SameScene(context)||!Current(fresh[0].ref,fresh[0].object))return rollback();
        Attach(context.player,command.hand,fresh[0].ref);
    }
    lastPairSplitFailure=4;
    const auto expected=[&](int h){return !inventoryOnly&&h==command.hand?fresh[0].ref:held[h];};
    if(!SameScene(context)||!Hands(context.player,after)||after[0]!=expected(0)||after[1]!=expected(1))return rollback();
    for(int i=0;i<2;++i){int state=0;std::uint32_t own=0;
        if(!Current(fresh[i].ref,fresh[i].object)||!Read(fresh[i].object+0x4C,state)||
           state!=(!inventoryOnly&&i==0?1:2)||!Read(fresh[i].object+0x58,own)||own!=context.playerRef||
           !Contains(inventory,fresh[i].ref))return rollback();
    }
    lastPairSplitFailure=5;
    for(int i=0;i<2;++i){int liveCount=-1;unsigned char chamber=0;
        if(!Current(fresh[i].ref,fresh[i].object)||!Read(fresh[i].object+0x94,liveCount)||liveCount!=count[i]||
           !Read(fresh[i].object+0x98,chamber)||bool(chamber)!=(count[i]>0))return rollback();}
    // Retain the source REF for mission scripts, but consume its world model
    // and ammunition only after both replacement instances are fully verified.
    if(!sourceUnchanged())return rollback();
    sourceHidden=true;
    if(!State(source.object,2)||!SameScene(context)||!Current(source.ref,source.object))return rollback();
    int sourceState=0;
    if(!Read(source.object+0x4C,sourceState)||sourceState!=2)return rollback();
    if(inventoryOnly){
        sourceRemoved=true;
        reinterpret_cast<RemoveFn>(GameAddress::At(executable,0x1C5780))(reinterpret_cast<void*>(inventory),source.ref);
        std::uint32_t sourceOwner=0;
        if(!SameScene(context)||!Current(source.ref,source.object)||Contains(inventory,source.ref)||
           !Read(source.object+0x58,sourceOwner)||(sourceOwner&&sourceOwner!=context.playerRef))return rollback();
        Unown(source.object,currentRoot);
        std::uint32_t retiredOwner=1;
        if(!Current(source.ref,source.object)||!Read(source.object+0x58,retiredOwner)||retiredOwner)return rollback();
    }
    SetWeaponCount(source.object,0);
    int remaining=-1;
    if(!Read(source.object+0x94,remaining)||remaining||!SameScene(context)||
       !Hands(context.player,after)||after[0]!=expected(0)||after[1]!=expected(1))return rollback();
    if(!inventoryOnly)NotifyPickup(source);
    ++pairSplitAccepted;lastPairSplitFailure=0;failure.ok=true;
    return true;
}
void NormalizeStoredPair(const Context& context,std::uintptr_t inventory,const std::uint32_t (&held)[2]) {
    const DWORD now=GetTickCount();
    if(context.busy||!context.supported||!context.gameplay||pairRecovery.blocked||
       (storedPairScanAt&&static_cast<LONG>(now-storedPairScanAt)<0))return;
    if(held[0]||held[1])return; // Never disturb another live item to prepare a loadout.
    storedPairScanAt=now+500;
    std::uintptr_t activePair=0;if(!Read(context.player+0x113C,activePair)||activePair)return;
    std::uint32_t refs[4096]{};std::size_t count=0;
    if(!References(inventory+0x50,refs,4096,count))return;
    for(std::size_t i=0;i<count;++i){
        if(refs[i]==held[0]||refs[i]==held[1])continue;
        const auto item=Describe(refs[i],context.playerRef,inventory);int state=0;
        if(!item.valid||!item.inInventory||!item.weapon||item.type!=3||!Read(item.object+0x4C,state)||(state!=1&&state!=2))continue;
        ++pairSplitAttempts;
        const auto result=IndependentWeaponPair::NormalizeStored(context.player,context.playerRef,inventory,currentRoot,item.ref);
        if(result==IndependentWeaponPair::Result::Accepted){++pairSplitAccepted;lastPairSplitFailure=0;}
        else if(result==IndependentWeaponPair::Result::RecoveryFailed){++pairSplitFailed;lastPairSplitFailure=8;pairRecovery.Block();}
        else if(result==IndependentWeaponPair::Result::Failed){++pairSplitFailed;lastPairSplitFailure=7;}
        break; // At most one allocation transaction per scan.
    }
}
// The native inventory may holster the right hand before its Close callback.
// Keep the pre-menu instance separately from the post-close grip receipt.
bool RetainInventoryRight(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,
                          std::uint32_t (&held)[2],const Geometry& geometry,bool gameplay){
    if(InventoryLease(player)||!InventoryNativeIdle(player)){rightInventoryRetention.Clear();restoreInventoryRight=false;return true;}
    auto& keep=rightInventoryRetention;const DWORD now=GetTickCount();
    if(geometry.inventorySelecting&&!keep.selecting){
        auto item=held[1]?Describe(held[1],playerRef,inventory):Item{};
        if(!item.valid&&keep.previous.ref&&now-keep.observed<=250)item=keep.previous;
        if(item.valid&&item.inInventory&&!item.ammo){keep.saved=item;keep.until=now+2500;}
    }
    keep.selecting=geometry.inventorySelecting;
    if(keep.saved.ref){
        if(geometry.inventorySelecting)keep.until=now+2500;
        auto item=Describe(keep.saved.ref,playerRef,inventory);
        if(static_cast<LONG>(now-keep.until)>=0||!item.valid||item.object!=keep.saved.object||!item.inInventory||
           held[0]==item.ref||(held[1]&&held[1]!=item.ref)){keep.saved={};restoreInventoryRight=false;}
        else if(restoreInventoryRight&&!geometry.inventorySelecting&&gameplay&&!geometry.actionBusy&&!Busy(player)){
            int state=0;const auto left=held[0];
            const auto owned=[&]{std::uint32_t owner=0;return SceneCurrent()&&Current(item.ref,item.object)&&
                Read(item.object+0x58,owner)&&owner==playerRef&&Contains(inventory,item.ref);};
            if(owned()&&Read(item.object+0x4C,state)&&state==2&&State(item.object,1)&&owned()){
                Attach(player,1,item.ref);
                std::uint32_t after[2]{};
                if(owned()&&Hands(player,after)&&after[0]==left&&after[1]==item.ref){
                    held[0]=after[0];held[1]=after[1];inventoryCancelHeld[1]=item.ref;
                }else if(owned()&&Hands(player,after)&&!after[1])State(item.object,2);
            }
            keep.saved={};restoreInventoryRight=false;
            if(!SceneCurrent()||!Hands(player,held))return false;
        }
    }
    if(gameplay&&!geometry.inventorySelecting&&held[1]){
        const auto item=Describe(held[1],playerRef,inventory);
        if(item.valid&&item.inInventory){keep.previous=item;keep.observed=now;}
    }
    return true;
}
bool RetainInventoryLeft(std::uintptr_t player,std::uint32_t playerRef,std::uintptr_t inventory,
                         std::uint32_t (&held)[2],const Geometry& geometry,bool gameplay) {
    if(InventoryLease(player)||!InventoryNativeIdle(player)){inventoryRetention.Clear();return true;}
    auto& keep=inventoryRetention;const DWORD now=GetTickCount();
    if(!geometry.retainLeftInventoryItem&&!geometry.retainIndependentLeftWeapon){keep.Clear();return true;}
    if(geometry.inventorySelecting&&!keep.selecting){
        Item item=held[0]?Describe(held[0],playerRef,inventory):Item{};
        // The worker can report opening one native update after the menu has
        // already holstered the hand. Reuse only the immediately preceding
        // observed exact instance, then revalidate its native ownership below.
        if(!item.valid&&keep.previous.ref&&now-keep.observed<=250)item=keep.previous;
        if(item.valid&&item.inInventory&&!item.ammo){keep.saved=item;keep.until=now+2500;}
    }
    keep.selecting=geometry.inventorySelecting;
    if(keep.saved.ref){
        if(geometry.inventorySelecting)keep.until=now+2500;
        auto item=Describe(keep.saved.ref,playerRef,inventory);
        if(static_cast<LONG>(now-keep.until)>=0||!item.valid||item.object!=keep.saved.object||!item.inInventory||
           held[1]==item.ref||(held[0]&&held[0]!=item.ref))keep.saved={};
        else if(!geometry.inventorySelecting&&gameplay&&!geometry.actionBusy&&!Busy(player)&&!held[0]){
            int state=0;
            if(!Read(item.object+0x4C,state)||state!=2){keep.saved={};}
            else {
                // Restore only a hidden exact inventory object. No allocation,
                // AddItem, world pickup, or replacement of a new left hand.
                const auto right=held[1];
                const auto owned=[&]{std::uint32_t owner=0;return SceneCurrent()&&Current(item.ref,item.object)&&
                    Read(item.object+0x58,owner)&&owner==playerRef&&Contains(inventory,item.ref);};
                if(owned()&&State(item.object,1)&&owned())Attach(player,0,item.ref);
                std::uint32_t after[2]{};
                if(owned()&&Hands(player,after)&&after[0]==item.ref&&after[1]==right){
                    held[0]=after[0];held[1]=after[1];
                }else if(owned()&&Hands(player,after)&&!after[0])State(item.object,2);
                keep.saved={}; // One native attempt; a refusal is not a retry loop.
                if(!SceneCurrent()||!Hands(player,held))return false;
            }
        }
    }
    if(gameplay&&!geometry.inventorySelecting&&held[0]){
        const auto item=Describe(held[0],playerRef,inventory);
        if(item.valid&&item.inInventory){keep.previous=item;keep.observed=now;}
    }
    return true;
}
bool SuppressNativeLeftDrop(std::uintptr_t player) {
    const auto& guard=independentLeftGuard;
    if(!guard.armed||!enabled.load()||inTick||GetCurrentThreadId()!=gameThread.load()||
       player!=guard.player||GetTickCount()-guard.tick>100||!SceneCurrent())return false;
    // Native item selection (3/4) can directly discard the opposite long gun
    // before installing a pocket/drop action. It must retain the same physical
    // ownership as idle and pending discard. Reload (7/8) and scripts keep
    // their native ownership; +A1/+A2 below cover unlinked reload transitions.
    std::uintptr_t manager=0,action=0;int id=0;
    if(!Read(player+0x17C,manager)||(manager&&(!Read(manager+4,action)||
       (action&&(!Read(action+4,id)||(id!=0&&id!=3&&id!=4&&id!=5&&id!=6&&id!=9&&id!=10))))))return false;
    std::uint32_t refs[2]{};
    if(!Hands(player,refs)||!refs[0]||!refs[1]||refs[0]==refs[1]||
       refs[0]!=guard.refs[0]||refs[1]!=guard.refs[1])return false;
    const auto inventory=Inventory(player);
    const auto left=Describe(refs[0],currentPlayerRef,inventory);
    const auto right=Describe(refs[1],currentPlayerRef,inventory);
    if(!left.valid||!right.valid||!left.weapon||!right.weapon||(!left.twoHanded&&!right.twoHanded)||
       !left.inInventory||!right.inInventory)return false;
    for(const auto& item:{left,right}){
        unsigned char reload=0,chamber=0;
        if(!Read(item.object+0xA1,reload)||!Read(item.object+0xA2,chamber)||reload||chamber)return false;
    }
    return true;
}
bool SuppressNativeLeftAction(std::uintptr_t player,int action,std::uint32_t ref){
    // 5286C0 requests left pocket=5 or left drop=9; 528740 requests right
    // pocket=6 or right drop=10. Long guns select drop, not pocket.
    const int hand=(action==5||action==9)?0:(action==6||action==10)?1:-1;
    // These wrappers pass ref=0 to mean the current hand slot. The shared
    // guard revalidates both exact live references before accepting that.
    return hand>=0&&(!ref||ref==independentLeftGuard.refs[hand])&&SuppressNativeLeftDrop(player);
}
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
void TraceDrop(const char* stage,std::uintptr_t player,std::uintptr_t object,std::uintptr_t caller,bool blocked){
    static const auto path=RuntimePaths::TraceFromFile(RuntimePaths::ModuleFile(reinterpret_cast<const void*>(&TraceDrop)),L"weapon-drop-trace.jsonl");
    if(path.empty())return;
    if(player!=currentPlayer||!enabled.load()||dropTraceEvents.load()>=512)return;
    const auto event=dropTraceEvents.fetch_add(1);if(event>=512)return;
    std::uint32_t refs[2]{},owners[2]{},states[2]{},ref=0;unsigned char active[2]{},reload[2]{},chamber[2]{};
    std::uintptr_t bodies[2]{},manager=0,action=0;unsigned id=0;
    unsigned objectOwner=0,objectState=0;
    if(object){Read(object+0x58,objectOwner);Read(object+0x4C,objectState);}
    Read(player+0x17C,manager);if(manager&&Read(manager+4,action)&&action)Read(action+4,id);
    for(int h=0;h<2;++h){
        const auto slot=player+(h?0x348:0x2C8);Read(slot+0x60,refs[h]);Read(slot+0x64,active[h]);
        const auto item=Resolve(refs[h]);if(item){Read(item+0x58,owners[h]);Read(item+0x4C,states[h]);Read(item+0xA1,reload[h]);Read(item+0xA2,chamber[h]);bodies[h]=Find(item,"QRigidBody");}
        if(item==object)ref=refs[h];
    }
    FILE* file=RuntimePaths::OpenLog(path);if(!file)return;
    std::fprintf(file,"{\"event\":%lu,\"tick\":%lu,\"stage\":\"%s\",\"callerRva\":%u,\"blocked\":%s,\"inTick\":%s,\"armed\":%s,\"guardAge\":%lu,\"action\":%u,\"ref\":%u,\"slots\":[%u,%u],\"active\":[%u,%u],\"owners\":[%u,%u],\"states\":[%u,%u],\"reload\":[%u,%u],\"chamber\":[%u,%u],\"rigidBodies\":[%s,%s],\"object\":%u,\"objectOwner\":%u,\"objectState\":%u}\n",
        event,GetTickCount(),stage,static_cast<unsigned>(caller-executable),blocked?"true":"false",inTick?"true":"false",
        independentLeftGuard.armed?"true":"false",GetTickCount()-independentLeftGuard.tick,id,ref,refs[0],refs[1],active[0],active[1],owners[0],owners[1],states[0],states[1],reload[0],reload[1],chamber[0],chamber[1],bodies[0]?"true":"false",bodies[1]?"true":"false",static_cast<unsigned>(object),objectOwner,objectState);
    std::fclose(file);
}
using NativeLeftDropFn=void(__thiscall*)(void*,bool);
NativeLeftDropFn originalLeftDrop=nullptr;
bool leftDropHookInstalled=false;
NativeLeftDropFn originalRightDrop=nullptr;
bool rightDropHookInstalled=false;
using NativeActionFn=void(__thiscall*)(void*,int,std::uint32_t);
NativeActionFn originalItemAction=nullptr;
bool itemActionHookInstalled=false;
void __fastcall GuardNativeItemAction(void* player,void*,int action,std::uint32_t ref){
    if((!inTick&&InventoryLease(reinterpret_cast<std::uintptr_t>(player))&&action>=5&&action<=8)||
       SuppressNativeLeftAction(reinterpret_cast<std::uintptr_t>(player),action,ref)){
        const int hand=(action&1)?0:1;
        ++blockedDiscardActions[hand];lastBlockedDiscard[hand]=static_cast<unsigned>(action);
    }else originalItemAction(player,action,ref);
}
[[maybe_unused]] bool QueueItemActionHook(NativeHookBatch& hooks){
    if(itemActionHookInstalled)return true;
    const unsigned char prefix[]{0x8b,0x44,0x24,0x08,0x53,0x56,0x57,0x50,0x8b,0xf1};
    unsigned char actual[sizeof(prefix)]{};auto target=reinterpret_cast<void*>(GameAddress::At(executable,0x11B940));
    if(!Read(reinterpret_cast<std::uintptr_t>(target),actual,sizeof(actual))||!GameSignature::MatchAddress(reinterpret_cast<std::uintptr_t>(target),actual,prefix,sizeof(prefix)))return false;
    return hooks.Add(target,reinterpret_cast<void*>(&GuardNativeItemAction),reinterpret_cast<void**>(&originalItemAction));
}
__attribute__((noinline)) void __fastcall GuardNativeLeftDrop(void* player,void*,bool silent) {
    // 5EC1E0 clears the left slot, starts physics and sends pickup/UI/audio
    // notifications. Prevent the whole operation, not a drop/pickup loop.
    const bool blocked=SuppressNativeLeftDrop(reinterpret_cast<std::uintptr_t>(player));
    TraceDrop("left",reinterpret_cast<std::uintptr_t>(player),0,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),blocked);
    if(blocked){
        ++blockedNativeDrops[0];
        lastNativeDropCaller[0]=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-executable);
    }else originalLeftDrop(player,silent);
}
bool QueueLeftDropHook(NativeHookBatch& hooks){
    if(leftDropHookInstalled)return true;
    const unsigned char prefix[]{0x56,0x8b,0xf1,0x8a,0x86,0x46,0x13,0,0};
    unsigned char actual[sizeof(prefix)]{};
    auto target=reinterpret_cast<void*>(GameAddress::At(executable,0x1EC1E0));
    if(!Read(reinterpret_cast<std::uintptr_t>(target),actual,sizeof(actual))||!GameSignature::MatchAddress(reinterpret_cast<std::uintptr_t>(target),actual,prefix,sizeof(prefix)))return false;
    return hooks.Add(target,reinterpret_cast<void*>(&GuardNativeLeftDrop),reinterpret_cast<void**>(&originalLeftDrop));
}
__attribute__((noinline)) void __fastcall GuardNativeRightDrop(void* player,void*,bool silent) {
    // 601270 is the mirrored high-level discard: it clears the right slot
    // BEFORE PerformDrop. Guard this entry, not the later physics notification.
    const bool blocked=SuppressNativeLeftDrop(reinterpret_cast<std::uintptr_t>(player));
    TraceDrop("right",reinterpret_cast<std::uintptr_t>(player),0,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),blocked);
    if(blocked){
        ++blockedNativeDrops[1];
        lastNativeDropCaller[1]=static_cast<unsigned>(reinterpret_cast<std::uintptr_t>(__builtin_return_address(0))-executable);
    }else originalRightDrop(player,silent);
}
bool QueueRightDropHook(NativeHookBatch& hooks){
    if(rightDropHookInstalled)return true;
    const unsigned char prefix[]{0x56,0x8b,0xf1,0x8a,0x86,0x45,0x13,0,0};
    unsigned char actual[sizeof(prefix)]{};
    auto target=reinterpret_cast<void*>(GameAddress::At(executable,0x201270));
    if(!Read(reinterpret_cast<std::uintptr_t>(target),actual,sizeof(actual))||!GameSignature::MatchAddress(reinterpret_cast<std::uintptr_t>(target),actual,prefix,sizeof(prefix)))return false;
    return hooks.Add(target,reinterpret_cast<void*>(&GuardNativeRightDrop),reinterpret_cast<void**>(&originalRightDrop));
}
DropFn originalPerformDrop=nullptr;
using RawItemFn=void*(__thiscall*)(void*);
RawItemFn originalLeftItem=nullptr;
bool leftFireIsolationInstalled=false;
__attribute__((noinline)) void* __fastcall IsolateLeftFromNativeFire(void* player,void*){
    // Actual trace: 631120 reads the left item at 631150, clears its slot
    // at 631207, clears owner at 631219, then drops at 631229. Hiding only
    // this selection from native fire prevents ALL of those side effects.
    // Inventory, rendering, own firing and every other caller see the real item.
    const auto caller=reinterpret_cast<std::uintptr_t>(__builtin_return_address(0));
    if(caller==GameAddress::At(executable,0x231156)&&SuppressNativeLeftDrop(reinterpret_cast<std::uintptr_t>(player))){
        ++blockedNativeDrops[0];lastNativeDropCaller[0]=0x231156;return nullptr;
    }
    return originalLeftItem(player);
}
bool QueueLeftFireIsolation(NativeHookBatch& hooks){
    if(leftFireIsolationInstalled)return true;
    const unsigned char prefix[]{0x81,0xc1,0xc8,0x02,0,0};unsigned char actual[sizeof(prefix)]{};
    auto target=reinterpret_cast<void*>(GameAddress::At(executable,0x11C130));
    if(!Read(reinterpret_cast<std::uintptr_t>(target),actual,sizeof(actual))||!GameSignature::MatchAddress(reinterpret_cast<std::uintptr_t>(target),actual,prefix,sizeof(prefix)))return false;
    return hooks.Add(target,reinterpret_cast<void*>(&IsolateLeftFromNativeFire),reinterpret_cast<void**>(&originalLeftItem));
}
__attribute__((noinline)) void __fastcall GuardPerformDrop(void* player,void*,void* item,bool rigid,bool silent){
    const auto actor=reinterpret_cast<std::uintptr_t>(player),object=reinterpret_cast<std::uintptr_t>(item);
    int protectedHand=-1;
    if(actor==currentPlayer){
        ++performDropCalls;
        if(SuppressNativeLeftDrop(actor))for(int h=0;h<2;++h)
            if(object&&Resolve(independentLeftGuard.refs[h])==object)protectedHand=h;
        TraceDrop("perform-before",actor,object,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),protectedHand>=0);
    }
    if(protectedHand>=0){++blockedPerformDrops[protectedHand];return;}
    originalPerformDrop(player,item,rigid,silent);
    TraceDrop("perform-after",actor,object,reinterpret_cast<std::uintptr_t>(__builtin_return_address(0)),false);
}
bool QueuePerformDropHook(NativeHookBatch& hooks){
    if(performDropHookReady.load())return true;
    // Install verified the full supported prefix before any detour. The first
    // instruction is also checked here so an existing hook is never replaced.
    const unsigned char prefix[]{0xb8,0x70,0xc9,0,0};unsigned char actual[sizeof(prefix)]{};
    auto target=reinterpret_cast<void*>(GameAddress::At(executable,0x11E7A0));
    if(!Read(reinterpret_cast<std::uintptr_t>(target),actual,sizeof(actual))||!GameSignature::MatchAddress(reinterpret_cast<std::uintptr_t>(target),actual,prefix,sizeof(prefix)))return false;
    return hooks.Add(target,reinterpret_cast<void*>(&GuardPerformDrop),reinterpret_cast<void**>(&originalPerformDrop));
}
struct DiscardHooks {bool left=false,right=false,perform=false,fire=false,actions=false;};
DiscardHooks QueueDiscardHooks(NativeHookBatch& hooks,bool withActions){
    return {QueueLeftDropHook(hooks),QueueRightDropHook(hooks),QueuePerformDropHook(hooks),
            QueueLeftFireIsolation(hooks),withActions&&QueueItemActionHook(hooks)};
}
void PublishDiscardHooks(const DiscardHooks& hooks){
    leftDropHookInstalled=hooks.left;
    rightDropHookInstalled=hooks.right;
    nativeDropHookReady[0]=hooks.left;
    nativeDropHookReady[1]=hooks.right;
    performDropHookReady=hooks.perform;
    leftFireIsolationInstalled=hooks.fire;
    itemActionHookInstalled=hooks.actions;
    discardActionHookReady=hooks.actions;
}

#endif
struct CatchImpact {
    std::uint32_t ref=0;std::uintptr_t object=0,body=0;unsigned short count=0;bool committed=false;
    explicit CatchImpact(const Item& item):ref(item.ref),object(item.object){
        // CRigidBody::UpdateImpactSound 574E90 drains +E0 after physics
        // integration. A caught exact instance must not replay queued impacts
        // when Inventory::Add unlinks its rigid body from the world.
        if(item.inInventory||!RecentlyThrown(ref,object))return;
        body=Find(object,"QRigidBody");std::uintptr_t table=0,owner=0;
        if(!body||!Read(body,table)||table!=GameAddress::At(executable,0x381D24)||!Read(body+0x24,owner)||owner!=object||
           !Read(body+0xE0,count)||count>64){body=0;return;}
        const unsigned short zero=0;SIZE_T written=0;
        if(!WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(body+0xE0),&zero,sizeof(zero),&written)||written!=sizeof(zero))body=0;
    }
    ~CatchImpact(){
        if(committed||!body||!Current(ref,object)||Find(object,"QRigidBody")!=body)return;
        std::uint32_t owner=1;std::uintptr_t table=0;
        if(Read(object+0x58,owner)&&!owner&&Read(body,table)&&table==GameAddress::At(executable,0x381D24)){
            SIZE_T written=0;WriteProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(body+0xE0),&count,sizeof(count),&written);
        }
    }
};
bool KeepsInventoryRef(std::uint32_t ref,const std::uint32_t* protectedRefs){
    return QueuedInventoryKeeps(ref)||(protectedRefs&&(ref==protectedRefs[0]||ref==protectedRefs[1]));
}
DuplicateStow ReconcileWeaponStorage(const Context& context,const Item& item,std::uintptr_t inventory,
                                     const std::uint32_t (&held)[2],const std::uint32_t* protectedRefs,std::uint32_t shoulderOccupant){
    if(!item.weapon)return DuplicateStow::Unique;
    WeaponStorageKey key{};
    std::uint32_t refs[4096]{};std::size_t count=0;
    if(!ReadWeaponStorageKey(item,key)||!References(inventory+0x50,refs,4096,count))return DuplicateStow::Refused;
    const unsigned limit=ItemPolicy::Firearm(item.type)?2u:1u;
    unsigned copies=0,stored=0;
    bool sameShoulder=false;
    // Keep both physical hands usable even with a full inventory. A stow
    // counts the other hand and both shoulders before granting a new copy.
    for(std::size_t i=0;i<count;++i){
        const auto ref=refs[i];refs[i]=0;
        if(!ref||ref==item.ref)continue;
        const auto object=Resolve(ref);int state=0;
        const bool occupiesDestination=ref==shoulderOccupant;
        if(!object||!MatchesStoredWeapon(item,object,context.playerRef,key,occupiesDestination)||!Read(object+0x4C,state))continue;
        if(ref==held[0]||ref==held[1]){++copies;continue;}
        if(state!=2)continue;
        refs[i]=ref;++copies;++stored;
        sameShoulder|=occupiesDestination;
    }
    // Keep the firearm already on this shoulder and credit the incoming copy.
    if(!sameShoulder&&copies<limit)return DuplicateStow::Unique;
    if(QueuedInventoryKeeps(item.ref))return sameShoulder?DuplicateStow::Refused:DuplicateStow::Unique;
    const auto result=ConvertDuplicate(context,item,inventory,key);
    if(result!=DuplicateStow::Converted||stored<=limit)return result;
    // A save can already contain excess stored copies. Preserve queued draws
    // and any shoulder slots first, then retire further copies in list order.
    unsigned kept=0;
    for(unsigned pass=0;pass<3;++pass)for(std::size_t i=0;i<count&&SameScene(context);++i){
        const auto ref=refs[i];if(!ref)continue;
        const unsigned priority=KeepsInventoryRef(ref,protectedRefs)?0u:IsHolstered(ref)?1u:2u;
        if(priority!=pass)continue;
        if(kept<limit||!pass){++kept;continue;}
        const auto peer=Describe(ref,context.playerRef,inventory);
        if(peer.valid&&peer.inInventory)ConvertDuplicate(context,peer,inventory,key);
    }
    return result;
}
bool DropShoulderItem(const Context& context,const Item& item,std::uintptr_t inventory,unsigned side){
    auto pose=context.bodyWorld;
    if(!PoseValid(pose)||!context.headWorld.valid||!Finite(context.headWorld.position,3))return false;
    for(unsigned a=0;a<3;++a)pose.position[a]=context.headWorld.position[a]+throwUnits*
        ((side?.32f:-.32f)*pose.basis[6+a]-.12f*pose.basis[a]-.22f*pose.basis[3+a]);
    const auto player=reinterpret_cast<void*>(context.player);
    const auto object=reinterpret_cast<void*>(item.object);
    if(!reinterpret_cast<CanDropFn>(GameAddress::At(executable,0x1EC270))(player,object))return false;
    HandContact::Hit hit{};
    const bool blocked=TraceHandContact(context.player,context.headWorld.position,pose.position,hit,item.ref);
    if(!SameScene(context)||!Current(item.ref,item.object)||!State(item.object,1)||!SameScene(context)||!Current(item.ref,item.object))return false;
    SetRoot(item.object,pose);
    reinterpret_cast<DropFn>(GameAddress::At(executable,0x11E7A0))(player,object,true,false);
    std::uint32_t owner=0;
    int state=0;
    if(!SameScene(context)||!Current(item.ref,item.object)||!Read(item.object+0x58,owner)||!Read(item.object+0x4C,state))return false;
    const bool listed=Contains(inventory,item.ref);
    if(!owner&&state==1&&!listed){
        if(!blocked)RestoreRelease(context,item.ref,item.object,pose,true);
        return true;
    }
    if(owner==context.playerRef&&listed)State(item.object,2);
    return false;
}
bool ReplaceShoulderItem(const Context& context,const Item& item,std::uintptr_t inventory,unsigned side,bool useOtherShoulder){
    const auto previous=shoulderItems[side];
    if(!previous||previous==item.ref)return true;
    const auto old=Describe(previous,context.playerRef,inventory);
    int state=0;
    if(!old.valid||!old.inInventory||!Read(old.object+0x4C,state)||state!=2){ForgetHolstered(previous);return true;}
    const auto other=1-side;
    if(useOtherShoulder){
        const auto occupant=Describe(shoulderItems[other],context.playerRef,inventory);
        int otherState=0;
        if(!occupant.valid||!occupant.inInventory||!Read(occupant.object+0x4C,otherState)||otherState!=2){
            ForgetHolstered(shoulderItems[other]);
            RememberHolstered(other,previous,true);
            return true;
        }
    }
    if(!DropShoulderItem(context,old,inventory,side))return false;
    ForgetHolstered(previous);
    return SameScene(context)&&Current(item.ref,item.object);
}
bool FinalizeStowed(const Context& context,const Item& item,std::uintptr_t inventory,int slot,bool transfer=false,
                    const std::uint32_t* protectedRefs=nullptr,int holsterSlot=-1,bool useOtherShoulder=false){
    std::uint32_t refs[2]{},owner=0;int state=0;
    if(!SameScene(context)||!Current(item.ref,item.object)||!Hands(context.player,refs)||refs[0]==item.ref||refs[1]==item.ref||
       !Read(item.object+0x58,owner)||owner!=context.playerRef||!Read(item.object+0x4C,state)||state!=2||!Contains(inventory,item.ref)||
       holsterSlot>1)return false;
    const bool longWeapon=holsterSlot>=0&&ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size);
    const auto shoulderOccupant=longWeapon?shoulderItems[holsterSlot]:0u;
    const auto result=!ItemPolicy::Briefcase(item.type)&&!ItemPolicy::LargeMelee(item.type)&&(!transfer||ItemPolicy::Firearm(item.type))?
        ReconcileWeaponStorage(context,item,inventory,refs,protectedRefs,shoulderOccupant):DuplicateStow::Unique;
    if(result!=DuplicateStow::Unique)return result==DuplicateStow::Converted;
    if(holsterSlot>=0){
        if(longWeapon&&!ReplaceShoulderItem(context,item,inventory,unsigned(holsterSlot),useOtherShoulder))return false;
        for(auto& ref:storedRefs)if(ref==item.ref)ref=0;
        RememberHolstered(unsigned(holsterSlot),item.ref,longWeapon);
    }else if(!transfer)storedRefs[slot]=item.ref;
    return true;
}
void HideCaseContents(std::uintptr_t player,const Item& boxItem,const std::uint32_t held[2]);
bool StowHeld(const Context& context,const Item& item,int hand,std::uintptr_t inventory,int slot,const std::uint32_t* protectedRefs=nullptr,
              int holsterSlot=-1,bool returnToWheel=false,bool useOtherShoulder=false){
    std::uint32_t before[2]{},after[2]{};
    const bool shoulderItem=ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size);
    if(returnToWheel&&shoulderItem&&holsterSlot<0)holsterSlot=hand;
    const bool shoulder=holsterSlot>=0&&holsterSlot<2&&shoulderItem;
    if(!item.valid||!item.inInventory||(ItemPolicy::Briefcase(item.type)&&!shoulder)||
       (!shoulder&&(ItemPolicy::LongWeapon(item.type,item.weapon,item.twoHanded,item.size)||(!returnToWheel&&(!item.stowable||item.size!=0))))||
       !Hands(context.player,before)||before[hand]!=item.ref)return false;
    FoldWire(context.player,item);
    if((item.weapon&&!ItemPolicy::Briefcase(item.type)&&!State(item.object,1))||!State(item.object,2))return false;
    Slip(context.player,hand);
    if(Hands(context.player,after)&&!after[hand]&&after[1-hand]==before[1-hand]&&
       FinalizeStowed(context,item,inventory,slot,returnToWheel,protectedRefs,holsterSlot,useOtherShoulder)){
        if(ItemPolicy::Briefcase(item.type))HideCaseContents(context.player,item,after);
        return true;
    }
    if(SameScene(context)&&Current(item.ref,item.object)&&Hands(context.player,after)&&
       (!after[hand]||after[hand]==item.ref)&&State(item.object,1)&&!after[hand]){
        Attach(context.player,hand,item.ref);
    }
    return false;
}
bool StowAfterResume(Context& context,const Geometry& geometry,std::uintptr_t inventory,std::uint32_t (&held)[2]){
    if(!geometry.resumeGripTracking||context.busy||geometry.inventorySelecting)return true;
    const unsigned known=(geometry.knownGrips&~utilityResume)|(geometry.utilityKnownGrips&utilityResume);
    const unsigned pressed=(geometry.pressedGrips&~utilityResume)|(geometry.utilityPressedGrips&utilityResume);
    int slots[2]{0,1};
    unsigned bulky=0;
    for(unsigned h=0;h<2;++h){
        const unsigned bit=1u<<h;
        const auto& item=context.hand[h];
        if(resumeProtected[h]!=held[h]||(pressed&bit))resumeProtected[h]=0;
        if(!held[h]||(pressed&bit)){resumeStow&=~bit;utilityResume&=~bit;continue;}
        if(!(resumeStow&bit))continue;
        if(!(known&bit)){context.resumeProtectedHands|=bit;continue;}
        if(ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size)){
            // The starting loadout equips its case in the engine's right hand.
            if(h==1&&(resumeStow&StartingLoadout)&&ItemPolicy::Briefcase(item.type))slots[h]=0;
            bulky|=1u<<slots[h];
        }
    }
    for(unsigned h=0;h<2;++h){
        const unsigned bit=1u<<h;
        if(!(resumeStow&bit)||!(known&bit))continue;
        const auto item=context.hand[h];
        const bool shoulder=ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size);
        const bool returnToWheel=(utilityResume&bit)&&!shoulder;
        resumeStow&=~bit;utilityResume&=~bit;
        if(!item.stowable&&!shoulder){
            resumeProtected[h]=item.ref;
            continue;
        }
        const bool otherShoulderAvailable=!(bulky&(1u<<(1-slots[h])));
        if(!StowHeld(context,item,h,inventory,h,nullptr,returnToWheel?-1:slots[h],returnToWheel,otherShoulderAvailable))
            resumeProtected[h]=item.ref;
        if(!SameScene(context)||!Hands(context.player,held))return false;
        for(unsigned other=0;other<2;++other){
            context.hand[other]=Describe(held[other],context.playerRef,inventory);
            context.hand[other].ref=held[other];
        }
    }
    if(!(resumeStow&BothHands))resumeStow=0;
    for(unsigned h=0;h<2;++h)if(resumeProtected[h]&&resumeProtected[h]==held[h])context.resumeProtectedHands|=1u<<h;
    return true;
}
bool EquipInventory(const Context& context,std::uint32_t selected,int hand,bool toggle=false,const std::uint32_t* retained=nullptr,bool returnToWheel=false){
    if(!context.gameplay||!context.supported||context.busy||Busy(context.player)||!SceneCurrent())return false;
    const auto inventory=Inventory(context.player);std::uint32_t held[2]{};
    if(!inventory||!Hands(context.player,held))return false;
    const std::uint32_t selectedRefs[2]{selected,0};if(!retained)retained=selectedRefs;
    const auto item=Describe(selected,context.playerRef,inventory);int state=0;
    if(selected&&(!item.valid||!item.inInventory||item.ammo||item.inventoryOnly||!Read(item.object+0x4C,state)||(state!=1&&state!=2)))return false;
    if(held[hand]==selected){
        if(!selected)return true;
        if(!toggle)return true;
        if(!StowHeld(context,item,hand,inventory,hand,retained))return false;
        inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;ClearMotion();return true;
    }
    const int source=held[1-hand]==selected?1-hand:-1;
    // Replacing a concealable item keeps its exact inventory instance. Large
    // weapons use the same native world release as letting go of grip.
    if(held[hand]){
        const auto old=Describe(held[hand],context.playerRef,inventory);
        if(!old.valid||!old.inInventory)return false;
        if(returnToWheel||(old.stowable&&old.size==0)){
            if(!StowHeld(context,old,hand,inventory,hand,retained,-1,returnToWheel))return false;
        }else{
            bool registered=false;if(!old.valid||!old.inInventory||(!reinterpret_cast<CanDropFn>(GameAddress::At(executable,0x1EC270))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(old.object))&&!ItemPolicy::PhysicalReleaseException(old.type))||
                (old.type==ItemPolicy::Bomb&&!MineSlot(context.player,old.object,registered)))return false;
            auto pose=context.wristWorld[hand];RenderReleasePose(context,hand,old.ref,pose);if(!PoseValid(pose))return false;
            FoldWire(context.player,old);
            Slip(context.player,hand);if(!Current(old.ref,old.object))return false;
            SetRoot(old.object,pose);
            reinterpret_cast<DropFn>(GameAddress::At(executable,0x11E7A0))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(old.object),true,false);
            std::uint32_t after[2]{},owner=0;int droppedState=0;
            if(!Current(old.ref,old.object)||!Hands(context.player,after)||after[hand]||after[1-hand]!=held[1-hand]||
               !Read(old.object+0x58,owner)||owner||!Read(old.object+0x4C,droppedState)||droppedState!=1||Contains(inventory,old.ref))return false;
            RestoreRelease(context,old.ref,old.object,pose,true);
            if(ItemPolicy::TrackWorldRelease(old.type)){
                if(!ReleasedToolRef(old.ref,old.object))releasedTools[releasedToolCursor++%4]={old.ref,old.object};
            }
            RegisterMine(old);
        }
    }
    if(!selected){inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;ClearMotion();return true;}
    if(!SceneCurrent()||!Current(selected,item.object)||!Contains(inventory,selected)||!Hands(context.player,held)||held[hand])return false;
    if(source>=0){if(held[source]!=selected)return false;Slip(context.player,source);
        std::uint32_t after[2]{};if(!Current(selected,item.object)||!Hands(context.player,after)||after[source])return false;}
    // Some native doses only define their inventory state (notably the M05
    // adrenaline template). They can still occupy the verified hand slot.
    if(!State(item.object,1)&&!(ItemPolicy::SelfUse(item.type)&&state==2&&Current(selected,item.object))){
        if(source>=0&&SceneCurrent()&&Current(selected,item.object)){
            std::uint32_t after[2]{};if(Hands(context.player,after)&&!after[source])Attach(context.player,source,selected);
        }
        return false;
    }
    Attach(context.player,hand,selected);
    std::uint32_t after[2]{};
    if(!SceneCurrent()||!Current(selected,item.object)||!Hands(context.player,after)||after[hand]!=selected||
       after[1-hand]!=(source>=0?0:held[1-hand])){
        if(SceneCurrent()&&Current(selected,item.object)&&Hands(context.player,after)){
            if(after[hand]==selected)Slip(context.player,hand);
            if(source>=0&&!after[source])Attach(context.player,source,selected);else if(source<0)State(item.object,2);
        }
        return false;
    }
    int count=0;unsigned char chamber=0,reloading=1,chambering=1;
    if(hand==0&&item.weapon&&ItemPolicy::Firearm(item.type)&&Vtable(item.object,0x2EC,0x10FAE0)&&
       Read(item.object+0x94,count)&&count>0&&count<=101&&Read(item.object+0x98,chamber)&&!chamber&&Read(item.object+0xA1,reloading)&&!reloading&&
       Read(item.object+0xA2,chambering)&&!chambering){
        using ChamberFn=void(__thiscall*)(void*,bool);reinterpret_cast<ChamberFn>(GameAddress::At(executable,0x10FAE0))(reinterpret_cast<void*>(item.object),true);
    }
    if(ItemPolicy::Briefcase(item.type))HideCaseContents(context.player,item,after);
    for(auto& ref:storedRefs)if(ref==selected)ref=0;
    inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;ClearMotion();return true;
}
bool ValidateInventoryHands(const Context& context,const InventoryHandsReceipt& receipt){
    const auto inventory=Inventory(context.player);std::uint32_t held[2]{};
    if((receipt.sceneEpoch&&receipt.sceneEpoch!=sceneGeneration)||
       !inventory||!Hands(context.player,held)||held[0]!=receipt.held[0]||held[1]!=receipt.held[1]||
       (receipt.desired[0]&&receipt.desired[0]==receipt.desired[1]))return false;
    const bool oneHandOnly=receipt.concealOnly&&NativeHostageAction::Owns(executable,context.player,
        [](std::uintptr_t at,auto& value){return Read(at,value);});
    // Validate both new instances before touching either hand. A stale row
    // cannot leave a successful first selection paired with a foreign second.
    for(unsigned h=0;h<2;++h)if(receipt.desired[h]){
        const auto item=Describe(receipt.desired[h],context.playerRef,inventory);int state=0;
        if(!item.valid||!item.inInventory||item.ammo||item.inventoryOnly||(receipt.exact[h]&&receipt.exact[h]!=item.object)||
           (receipt.concealOnly&&receipt.held[h]!=item.ref&&ItemPolicy::ContextInventoryItem(item.type))||
           (oneHandOnly&&(receipt.changed&(1u<<h))&&!ItemPolicy::ShieldDraw(item.type,item.twoHanded))||
           !Read(item.object+0x4C,state)||(state!=1&&state!=2))return false;
    }
    for(unsigned h=0;h<2;++h)if(held[h]&&held[h]!=receipt.desired[h]&&held[h]!=receipt.desired[1-h]){
        const auto old=Describe(held[h],context.playerRef,inventory);
        if(!old.valid||!old.inInventory)return false;
        if(receipt.returnToWheel&(1u<<h)){
            if(receipt.desired[h]||old.ammo||old.inventoryOnly||ItemPolicy::ContextInventoryItem(old.type)||
               (ItemPolicy::LongWeapon(old.type,old.weapon,old.twoHanded,old.size)&&
                !ItemPolicy::ShoulderItem(old.type,old.weapon,old.twoHanded,old.size)))return false;
            continue;
        }
        if(!old.stowable||old.size!=0){
            if(receipt.concealOnly)return false;
            bool registered=false;
            if((!reinterpret_cast<CanDropFn>(GameAddress::At(executable,0x1EC270))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(old.object))&&
                !ItemPolicy::PhysicalReleaseException(old.type))||(old.type==ItemPolicy::Bomb&&!MineSlot(context.player,old.object,registered)))return false;
            auto pose=context.wristWorld[h];RenderReleasePose(context,h,old.ref,pose);if(!PoseValid(pose))return false;
        }
    }
    return true;
}
using InventoryActionFn=void(__thiscall*)(void*,int,std::uint32_t);
InventoryActionFn InventoryActionEntry(std::uintptr_t player){
    std::uintptr_t table=0,entry=0;unsigned char opcode=0;std::int32_t offset=0;
    if(!Read(player,table)||!Read(table+0x410,entry)||!entry)return nullptr;
    const auto implementation=GameAddress::At(executable,0x11B940);
    // Steam has no address-map entry for the tiny player forwarding thunk
    // (legacy 5EC320). Validate its real destination instead of comparing its
    // slot against At(1EC320)==0 and silently falling back to instant equip.
    if(entry!=implementation&&(!Read(entry,opcode)||opcode!=0xE9||!Read(entry+1,offset)||
       entry+5+offset!=implementation))return nullptr;
    return reinterpret_cast<InventoryActionFn>(entry);
}
void FinishInventoryAnimation(const Context& context);

// The native IK hand stores its held REF separately from the bone modifier.
// An authored action can leave a visual attachment without a matching slot.
bool CaseAttachment(std::uintptr_t player,std::uint32_t ref,std::uintptr_t& base,unsigned& bone){
    std::uintptr_t modifier=0;unsigned count=0;
    if(!Read(player+0x84,modifier)||!modifier||!Read(modifier+0x14,count)||count>12||
       !Read(Resolve(ref)+4,base)||!base)return false;
    for(unsigned i=0;i<count;++i){
        std::uint32_t attached=0;const auto entry=modifier+0x18+i*0x38;
        if(!Read(entry,attached))return false;
        const auto attachedObject=Resolve(attached);
        std::uintptr_t locator=0;
        if(attached==ref||(attachedObject&&Read(attachedObject+4,locator)&&locator==base))return Read(entry+4,bone);
    }
    return false;
}
void DetachCaseGeometry(std::uintptr_t player,std::uint32_t ref,std::uintptr_t object){
    std::uintptr_t base=0;unsigned bone=0,flags=0;
    if(!Read(object+4,base)||!base||!Read(base+0x3C,flags))return;
    if(CaseAttachment(player,ref,base,bone)&&Vtable(player,0x250,0x116520)){
        using Detach=void(__thiscall*)(void*,void*,unsigned);
        reinterpret_cast<Detach>(GameAddress::At(executable,0x116520))(reinterpret_cast<void*>(player),
            reinterpret_cast<void*>(base),bone);
    }
    // SlipItem and DetachBaseGeomFromBone also release owner drawing. Some
    // suitcase clips leave that flag set after removing their temporary bone.
    constexpr unsigned char entry[]{0x8A,0x44,0x24,0x04,0x84,0xC0,0x74,0x0F};
    unsigned char actual[sizeof(entry)]{};
    const auto setOwnerDraw=GameAddress::At(executable,0x34640);
    if((flags&0x200000u)&&Read(setOwnerDraw,actual)&&!std::memcmp(actual,entry,sizeof(entry)))
        reinterpret_cast<void(__thiscall*)(void*,bool)>(setOwnerDraw)(reinterpret_cast<void*>(base),false);
}
bool ReadCaseContents(std::uintptr_t box,std::uint32_t (&refs)[16],std::size_t& count){
    std::uintptr_t contents=0;
    count=0;
    return NativeBriefcase(box)&&Read(box+0x8C,contents)&&(!contents||References(contents,refs,std::size(refs),count));
}
constexpr unsigned HiddenCaseGeometry=0x800u;
struct PackedCaseGeometry {
    std::uintptr_t box=0,object=0;
    std::uint32_t boxRef=0,ref=0;
    std::uint64_t scene=0;
    std::uintptr_t hidden[3]{};
};
PackedCaseGeometry packedCaseGeometry[32]{};
void CaseDisplayFlags(std::uintptr_t locator,unsigned add,unsigned remove){
    if(!GameAddress::At(executable,0x33FC0))return;
    using Flags=void(__thiscall*)(void*,unsigned,unsigned);
    reinterpret_cast<Flags>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(locator),add,remove);
}
void HidePackedModel(PackedCaseGeometry& entry,std::uintptr_t model){
    std::uintptr_t locator=0,owner=0;unsigned flags=0;
    if(!model||model==entry.box||!Read(model+4,locator)||!locator||!Read(locator+0x60,owner)||owner!=model||
       !Read(locator+0x3C,flags)||(flags&HiddenCaseGeometry))return;
    for(auto& hidden:entry.hidden)if(!hidden||hidden==locator){
        CaseDisplayFlags(locator,HiddenCaseGeometry,0);hidden=locator;return;
    }
}
void RestoreUnpackedGeometry(const Context& context,const std::uint32_t held[2]){
    for(auto& entry:packedCaseGeometry){
        if(!entry.ref)continue;
        if(entry.scene!=context.sceneGeneration||!Current(entry.ref,entry.object)){entry={};continue;}
        std::uint32_t refs[16]{};std::size_t count=0;
        if(entry.ref!=held[0]&&entry.ref!=held[1]&&Current(entry.boxRef,entry.box)){
            if(!ReadCaseContents(entry.box,refs,count)||std::find(refs,refs+count,entry.ref)!=refs+count)continue;
        }
        for(auto locator:entry.hidden){
            std::uintptr_t owner=0,live=0;unsigned flags=0;
            if(locator&&Read(locator+0x60,owner)&&owner&&Read(owner+4,live)&&live==locator&&
               Read(locator+0x3C,flags)&&(flags&HiddenCaseGeometry))CaseDisplayFlags(locator,0,HiddenCaseGeometry);
        }
        entry={};
    }
}
void HideCaseContents(std::uintptr_t player,const Item& boxItem,const std::uint32_t held[2]){
    const auto box=boxItem.object;const auto boxRef=boxItem.ref;
    std::uint32_t refs[16]{};std::size_t count=0;
    if(!Current(boxRef,box)||!ReadCaseContents(box,refs,count))return;
    for(std::size_t i=0;i<count;++i){
        const auto ref=refs[i];
        const auto object=Resolve(ref);
        if(!object||ref==boxRef||ref==held[0]||ref==held[1])continue;
        const auto item=Describe(ref,0,0);
        if(!item.valid||!Current(ref,object))continue;
        DetachCaseGeometry(player,ref,object);
        int state=0;
        if(Current(ref,object)&&Read(object+0x4C,state)&&state!=2)State(object,2);
        if(!Current(ref,object))continue;
        PackedCaseGeometry* lease=nullptr;
        for(auto& entry:packedCaseGeometry){
            if(entry.scene==sceneGeneration&&entry.ref==ref&&entry.object==object){lease=&entry;break;}
            if(!lease&&(!entry.ref||entry.scene!=sceneGeneration))lease=&entry;
        }
        if(!lease)continue;
        if(lease->scene!=sceneGeneration||lease->ref!=ref||lease->object!=object)*lease={box,object,boxRef,ref,sceneGeneration,{}};
        lease->box=box;lease->boxRef=boxRef;
        // SetState(2) is a no-op when the rifle already has that state. The
        // model can still be visible if a previous clip enabled owner drawing.
        HidePackedModel(*lease,object);
        std::uint32_t main=0;
        if(Read(object+0x5C,main)&&main)HidePackedModel(*lease,Resolve(main));
        std::uintptr_t ground=0;
        if(ItemPolicy::Firearm(item.type)&&Read(object+0x124,ground))HidePackedModel(*lease,ground);
    }
}
void ShowHeldCase(std::uintptr_t player,const Item& item,unsigned hand){
    if(!item.valid||!Current(item.ref,item.object)||!NativeBriefcase(item.object,item.type))return;
    std::uintptr_t base=0,owner=0;unsigned bone=0,flags=0,state=0;
    if(!Read(item.object+0x4C,state)||state!=1||!Read(item.object+4,base)||!base||
       !Read(base+0x60,owner)||owner!=item.object)return;
    const unsigned desired=hand?31:32;
    const bool attached=CaseAttachment(player,item.ref,base,bone);
    if((!attached||bone!=desired)&&Vtable(player,0x24C,0x116510)&&Vtable(item.object,0x26C,0x111760)){
        if(attached)DetachCaseGeometry(player,item.ref,item.object);
        Transform grip{};grip.valid=true;
        using MainPose=void(__thiscall*)(void*,float*,float*,unsigned);
        reinterpret_cast<MainPose>(GameAddress::At(executable,0x111760))(reinterpret_cast<void*>(item.object),grip.basis,grip.position,desired);
        if(PoseValid(grip)){
            using AttachGeometry=void(__thiscall*)(void*,void*,unsigned,const float*,const float*);
            reinterpret_cast<AttachGeometry>(GameAddress::At(executable,0x116510))(reinterpret_cast<void*>(player),
                reinterpret_cast<void*>(base),desired,grip.basis,grip.position);
        }
    }
    if(!Read(base+0x3C,flags))return;
    constexpr unsigned hidden=0x400u|0x800u|0x2000u;
    if(flags&hidden)CaseDisplayFlags(base,0,flags&hidden);
    const auto states=NativeInventoryTemplate::Read(item.object,Resolve,[](std::uintptr_t address,void* buffer,std::size_t size){
        return Read(address,buffer,size);
    });
    for(unsigned i=0;i<states.count;++i){
        const auto& state=states.entries[i];
        std::uintptr_t parent=0;
        if(!(state.state&1)||!Read(state.locator+0x50,parent)||parent!=base||!Read(state.locator+0x3C,flags))continue;
        if(flags&hidden)CaseDisplayFlags(state.locator,0,flags&hidden);
        break;
    }
}
void RefreshHeldCaseModels(const Context& context,const std::uint32_t held[2]){
    static std::uint64_t scene=0;
    static std::uint32_t previous[2]{},last=0;
    const auto now=GetTickCount();
    if(scene==context.sceneGeneration&&previous[0]==held[0]&&previous[1]==held[1]&&now-last<125)return;
    RestoreUnpackedGeometry(context,held);
    for(unsigned h=0;h<2;++h){
        const auto& item=context.hand[h];
        if(!ItemPolicy::Briefcase(item.type))continue;
        HideCaseContents(context.player,item,held);
        ShowHeldCase(context.player,item,h);
    }
    last=now;scene=context.sceneGeneration;previous[0]=held[0];previous[1]=held[1];
}
void FinishCaseTransfer(const Context& context,std::uintptr_t inventory,std::uint32_t (&held)[2]){
    const auto receipt=caseTake;
    if(!receipt.box)return;
    const auto age=GetTickCount()-receipt.tick;
    if(receipt.player!=context.player||receipt.scene!=sceneGeneration||age>receipt.timeout||
       !Current(receipt.ref,receipt.object)||!Current(receipt.boxRef,receipt.box)){caseTake={};return;}
    if(age<200||!InventoryNativeIdle(context.player)||Busy(context.player))return;
    std::uint32_t refs[16]{};std::size_t count=0;
    if(!ReadCaseContents(receipt.box,refs,count))return;
    const bool packed=std::find(refs,refs+count,receipt.ref)!=refs+count;
    const int hand=held[1]==receipt.ref?1:held[0]==receipt.ref?0:-1;
    caseTake={};
    if(packed){
        if(hand>=0)Slip(context.player,hand);
        DetachCaseGeometry(context.player,receipt.ref,receipt.object);
        State(receipt.object,2);
        Hands(context.player,held);
        return;
    }

    if(receipt.pack){
        if(hand<0)DetachCaseGeometry(context.player,receipt.ref,receipt.object);
        return;
    }
    const auto item=Describe(receipt.ref,context.playerRef,inventory);
    std::uint32_t owner=0;
    if(!item.valid||!Read(receipt.object+0x58,owner)||(owner&&owner!=context.playerRef))return;
    const int receiver=hand>=0?hand:held[1]==0?1:held[0]==0?0:-1;
    if(receiver<0){
        // A foreign item acquired while the clip finished stays in its hand.
        DetachCaseGeometry(context.player,receipt.ref,receipt.object);
        return;
    }
    if(!item.inInventory){
        const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(
            reinterpret_cast<void*>(inventory),receipt.ref));
        if(added!=receipt.object||!Current(receipt.ref,receipt.object)||!Contains(inventory,receipt.ref))return;
    }
    std::uintptr_t base=0;unsigned bone=0;
    if(hand<0||!CaseAttachment(context.player,receipt.ref,base,bone)){
        if(hand<0)DetachCaseGeometry(context.player,receipt.ref,receipt.object);
        else Slip(context.player,receiver);
        if(!Hands(context.player,held)||held[receiver]||!State(receipt.object,1))return;
        Attach(context.player,receiver,receipt.ref);
    }else{
        unsigned state=0;
        if(Read(receipt.object+0x4C,state)&&state!=1)State(receipt.object,1);
    }
    if(Hands(context.player,held)&&held[receiver]==receipt.ref)
        quickGripItems[receiver]={receipt.ref,receipt.object,sceneGeneration};
}

void PublishInventoryOutcome(const InventoryHandsReceipt& receipt,const std::uint32_t held[2]){
    const bool quickCommit=receipt.concealOnly&&held[0]==receipt.desired[0]&&held[1]==receipt.desired[1];
    for(unsigned h=0;h<2;++h){
        // A successful wheel selection returns both exact attachments to
        // physical Grip, including the hand that kept its original item.
        const bool physical=receipt.concealOnly&&held[h]&&held[h]==receipt.desired[h]&&
            (quickCommit||held[h]!=receipt.held[h])&&receipt.exact[h]&&Current(held[h],receipt.exact[h]);
        if(physical){
            auto& saved=quickGripItems[h];
            const bool fromStorage=(receipt.fromStorage&(1u<<h))||
                (saved.ref==held[h]&&saved.object==receipt.exact[h]&&saved.scene==sceneGeneration&&saved.fromStorage);
            saved={held[h],receipt.exact[h],sceneGeneration,fromStorage};
        }
        inventoryCancelHeld[h]=physical?0:held[h];
    }
    ++inventoryCancelSerial;
    if(!inventoryCancelSerial)++inventoryCancelSerial;
}
// The player forwards RunLnkAction into ZLnkActionQueue. AddAction can return
// before Execute starts; retain our source lease until current AND queue empty.
bool AnimateInventoryHands(const Context& context,const InventoryHandsReceipt& receipt){
    // A held Grip is already the wheel's equip animation. Native draw and
    // put can take ownership of both hands and start a scripted reload.
    if(receipt.concealOnly||!inventoryAnimations||animatedInventory.player||!ValidateInventoryHands(context,receipt)||
       !InventoryNativeIdle(context.player)||!InventoryActionEntry(context.player))return false;
    // Existing instances move directly between hands. Native put callbacks
    // must never target a hand we detach as part of a transfer or swap.
    for(unsigned h=0;h<2;++h)if(receipt.desired[h]&&receipt.desired[h]==receipt.held[1-h])return false;
    std::uint32_t held[2]{};if(!Hands(context.player,held))return false;
    // Non-concealable items still drop at their real pose. Transfers of large
    // items detach without dropping so the destination can draw that instance.
    for(unsigned h=0;h<2;++h)if(held[h]&&held[h]!=receipt.desired[h]){
        const auto old=Describe(held[h],context.playerRef,Inventory(context.player));
        if(!old.stowable||old.size!=0){
            if(held[h]==receipt.desired[1-h])Slip(context.player,h);
            else if(!EquipInventory(context,0,h))return false;
        }
    }
    inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;
    menuHands={};
    animatedInventory=receipt;animatedInventory.tick=GetTickCount();animatedInventoryStep=0;animatedInventoryPending=-1;
    ClearMotion();FinishInventoryAnimation(context);return true;
}
void FinishInventoryAnimation(const Context& context){
    if(!animatedInventory.player)return;
    if(animatedInventory.player!=context.player||animatedInventory.scene!=currentRoot||!SceneCurrent()){
        animatedInventory={};return;
    }
    if(context.busy||!InventoryNativeIdle(context.player))return;
    std::uint32_t held[2]{};if(!Hands(context.player,held))return;
    const auto finish=[&]{
        PublishInventoryOutcome(animatedInventory,held);
        animatedInventory={};animatedInventoryPending=-1;ClearMotion();
    };
    if(animatedInventoryPending>=0){
        const unsigned step=static_cast<unsigned>(animatedInventoryPending),h=step/2;
        const bool draw=(step&1u)!=0;
        const auto expected=draw?animatedInventory.desired[h]:0;
        if(held[h]!=expected){finish();return;}
        if(!draw&&animatedInventory.held[h]){
            const auto old=Describe(animatedInventory.held[h],context.playerRef,Inventory(context.player));
            if(!old.valid||!FinalizeStowed(context,old,Inventory(context.player),h,
                false,animatedInventory.desired,animatedInventory.holsterSlot)){finish();return;}
        }
        animatedInventoryPending=-1;
    }
    // A pause or focus loss can outlive any wall-clock timeout. Queue/current
    // ownership and exact hand state, rather than elapsed time, end the lease.
    while(animatedInventoryStep<4){
        const auto step=animatedInventoryStep++,h=step/2;const bool draw=(step&1u)!=0;
        if(animatedInventory.held[h]==animatedInventory.desired[h])continue;
        const auto ref=draw?animatedInventory.desired[h]:held[h];
        if(!ref)continue;
        const auto item=Describe(ref,context.playerRef,Inventory(context.player));
        if(!item.valid||!item.inInventory||(draw&&held[h])){finish();return;}
        if(!draw&&(!item.stowable||item.size!=0))continue;
        if(!draw&&(item.type==ItemPolicy::FiberWire||ItemPolicy::CompactSmg(item.type))){
            if(!StowHeld(context,item,h,Inventory(context.player),h,animatedInventory.desired,animatedInventory.holsterSlot)||
               !Hands(context.player,held)){finish();return;}
            continue;
        }
        const auto action=InventoryActionEntry(context.player);if(!action){finish();return;}
        animatedInventoryPending=static_cast<int>(step);
        action(reinterpret_cast<void*>(context.player),5+static_cast<int>(h)+(draw?2:0),draw?ref:0);
        return;
    }
    // Native callbacks have completed. Check the actual references before
    // handing a quick draw back to the physical grip state machine.
    if(held[0]==animatedInventory.desired[0]&&held[1]==animatedInventory.desired[1]){
        for(unsigned h=0;h<2;++h){
            if(held[h]&&h==0&&held[h]!=animatedInventory.held[h]){
                const auto item=Describe(held[h],context.playerRef,Inventory(context.player));
                if(item.valid&&item.twoHanded)Attach(context.player,h,held[h]);
                int count=0;unsigned char chamber=0,reloading=1,chambering=1;
                if(item.valid&&item.weapon&&ItemPolicy::Firearm(item.type)&&Vtable(item.object,0x2EC,0x10FAE0)&&
                   Read(item.object+0x94,count)&&count>0&&count<=101&&Read(item.object+0x98,chamber)&&!chamber&&
                   Read(item.object+0xA1,reloading)&&!reloading&&Read(item.object+0xA2,chambering)&&!chambering){
                    using ChamberFn=void(__thiscall*)(void*,bool);
                    reinterpret_cast<ChamberFn>(GameAddress::At(executable,0x10FAE0))(reinterpret_cast<void*>(item.object),true);
                }
            }
        }
    }
    finish();
}
bool EquipInventoryHands(const Context& context,const InventoryHandsReceipt& receipt){
    if(!ValidateInventoryHands(context,receipt))return false;
    const auto inventory=Inventory(context.player);std::uint32_t held[2]{};if(!Hands(context.player,held))return false;
    // Detach transfers first, including swaps, so replacement cannot stow or
    // drop an exact instance that the other hand is about to retain.
    for(unsigned h=0;h<2;++h)if(held[h]&&held[h]==receipt.desired[1-h]&&held[h]!=receipt.desired[h]){
        Slip(context.player,h);
        std::uint32_t after[2]{};if(!Hands(context.player,after)||after[h])return false;
    }
    bool accepted=true;
    for(unsigned h=0;h<2;++h)if(!EquipInventory(context,receipt.desired[h],h,false,receipt.desired,(receipt.returnToWheel&(1u<<h))!=0)){
        accepted=false;break;
    }
    if(!accepted&&SceneCurrent()&&Hands(context.player,held)){
        // Restore only detached original instances that still belong to this
        // inventory. Never resurrect a world-released/non-concealable item.
        for(unsigned h=0;h<2;++h)if(!held[h]&&receipt.held[h]&&held[1-h]!=receipt.held[h]){
            const auto old=Describe(receipt.held[h],context.playerRef,inventory);
            if(old.valid&&old.inInventory&&State(old.object,1)){Attach(context.player,h,old.ref);Hands(context.player,held);}
        }
    }
    if(SceneCurrent()&&Hands(context.player,held))PublishInventoryOutcome(receipt,held);
    return accepted;
}
bool UseHeldDose(const Context& context,const Item& item,int hand,std::uintptr_t inventory,const std::uint32_t held[2]){
    if(!item.inInventory||!ItemPolicy::SelfUse(item.type)||held[hand]!=item.ref)return false;
    // The stock inventory selects a loose dose. Detach this exact instance
    // first, so the native consume branch cannot leave a stale hand reference.
    constexpr unsigned char prefix[]{0x83,0xEC,0x10,0x53,0x55,0x8B,0xE9,0x8A,0x85,0x24,0x14,0,0};
    unsigned char bytes[sizeof(prefix)]{};
    const auto select=GameAddress::At(executable,0x205600);
    if(!select||!Vtable(context.player,0x430,0x205600)||!Read(select,bytes)||
       !GameSignature::Match(0x205600,bytes,prefix,sizeof(bytes)))return false;
    std::uint32_t after[2]{};
    const auto detached=[&]{return SameScene(context)&&Hands(context.player,after)&&!after[hand]&&after[1-hand]==held[1-hand];};
    Slip(context.player,hand);
    if(detached()&&Current(item.ref,item.object)&&State(item.object,2)){
        using Select=void(__thiscall*)(void*,unsigned);
        reinterpret_cast<Select>(select)(reinterpret_cast<void*>(context.player),item.ref);
        if(!SameScene(context))return false;
        // The stock use notification can leave the instance in the native
        // list, e.g. for doses supplied outside the mission's stock flow.
        // Remove only this used receipt, while keeping its hidden object live.
        if(Current(item.ref,item.object)&&Contains(inventory,item.ref))
            reinterpret_cast<RemoveFn>(GameAddress::At(executable,0x1C5780))(reinterpret_cast<void*>(inventory),item.ref);
        return SameScene(context)&&!Contains(inventory,item.ref);
    }
    if(detached()&&Current(item.ref,item.object)&&State(item.object,1))Attach(context.player,hand,item.ref);
    return false;
}
bool Apply(const Context& context,const Command& command,double elapsed,double sampleTime) {
    if(command.kind==Kind::Drop||command.kind==Kind::PlaceMine){++dropAttempts;lastDropFailure=1;}
    if(!enabled.load()||!context.gameplay||!context.supported||context.busy||!command.id||command.id<=lastCommand||
        command.generation!=context.generation||command.player!=context.player||command.hand<0||command.hand>1||!command.ref||
        !PoseValid(context.wristWorld[command.hand])||!PlayerApi(context.player)||!Gameplay(currentData,context.player)||Busy(context.player))return false;
    std::uintptr_t liveData{},livePlayer{},root{};std::uint32_t playerRef{};
    if(!Read(GameAddress::At(executable,kData),liveData)||liveData!=currentData||!Read(liveData+0xA40,livePlayer)||livePlayer!=context.player||
        !Identity(context.player,root,playerRef)||root!=currentRoot||playerRef!=context.playerRef)return false;
    std::uint32_t held[2]{};if(!Hands(context.player,held)||held[0]!=command.expectedHeld[0]||held[1]!=command.expectedHeld[1])return false;
    const auto inventory=Inventory(context.player);if(!inventory)return false;
    const auto item=Describe(command.ref,context.playerRef,inventory);if(!item.valid)return false;
    if(MenuPickupMatches(context,command)&&item.object!=menuPickup.object)return false;
    if(command.kind==Kind::Drop&&ItemPolicy::Binocular(item.type)){
        std::uintptr_t camera=0;int mode=0;
        if(!Read(context.player+0xB50,camera)||!camera||!Read(camera+0xD0,mode)||mode==9)return false;
        // Mode9 cleanup dereferences the left binocular event. Let the scope
        // adapter unwind it on grip release before detaching the item; the
        // normal bounded release retry then creates its world/physics object.
    }
    const auto object=item.object;const int hand=command.hand;
    if(command.kind==Kind::Drop&&ItemPolicy::SelfUse(item.type)&&held[hand]==item.ref){
        int state=0;
        if(Read(item.object+0x4C,state)&&state==2){
            // A dose without world geometry goes back into its inventory slot.
            if(!StowHeld(context,item,hand,inventory,hand,held,-1,true))return false;
            lastCommand=command.id;lastDropFailure=0;++dropAccepted;return true;
        }
    }
    if(command.kind==Kind::UseDose){
        if(!UseHeldDose(context,item,hand,inventory,held))return false;
        lastCommand=command.id;return true;
    }
    if(command.kind==Kind::UseDetonator){
        unsigned count=0;
        if(item.type!=ItemPolicy::Detonator||held[hand]!=command.ref||!item.inInventory||
           !Read(context.player+0x12B8,count)||!count||count>3)return false;
        // Native 5FC340 consumes the same registered list as right-hand Use;
        // its body reads no equipped hand. Validate its raw mine pointers first.
        for(unsigned i=0;i<count;++i){
            std::uintptr_t mine=0;
            if(!Read(context.player+0x12BC+4*i,mine)||!Derived(mine,0x5B1548))return false;
            const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(mine));
            if(!Current(ref,mine))return false;
        }
        using DetonateFn=void(__thiscall*)(void*);
        reinterpret_cast<DetonateFn>(GameAddress::At(executable,0x1FC340))(reinterpret_cast<void*>(context.player));
        lastCommand=command.id;return true;
    }
    if(command.kind==Kind::Pickup){
        if(item.ammo||(item.carryToInventory&&!item.inInventory)) {
            if(!item.pickable||MenuPickupMatches(context,command)||
               GrabDistance2(item,context.pickupWorld[hand].position)>PickupLimit2(item))return false;
            if(item.ammo||(!held[hand]&&(item.pickupHands&(1u<<hand)))){
                const auto module=GetModuleHandleW(L"BloodMoneyReload.dll");
                auto offer=module?reinterpret_cast<SceneAmmoBridge::Offer>(GetProcAddress(module,"BloodMoneyReload_OfferSceneAmmo")):nullptr;
#if defined(INTERACTION_GAME_TEST)
                if(sceneAmmoOfferForTests)offer=sceneAmmoOfferForTests;
#endif
                if(offer){int rounds=0;if(item.ammo&&!Read(object+0x84,rounds))return false;
                    const auto result=offer(static_cast<std::uint32_t>(context.player),item.ref,static_cast<std::uint32_t>(object),rounds,unsigned(hand));
                    if(result==SceneAmmoBridge::Offered::Held){
                        if(!item.ammo)heldPickup={item,context.player,sceneGeneration};
                        lastCommand=command.id;return true;
                    }
                    if(result==SceneAmmoBridge::Offered::Refused||!item.ammo)return false;
                }
            }
            if(!item.ammo&&(held[hand]||ItemPolicy::MissionCollectible(item.type)))return false;
            // Native Inventory::AddItem merges a matching ammo stack, deletes
            // the source in that case, or transfers the exact instance. Never
            // attach ammunition to a weapon hand or recreate its rounds.
            const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(reinterpret_cast<void*>(inventory),command.ref));
            if(!added||!Derived(added,item.ammo?0x59BF60:0x59BF50))return false;
            const auto addedRef=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(added));
            if(!addedRef||Resolve(addedRef)!=added||!Contains(inventory,addedRef))return false;
            if(added==object&&!State(object,2))return false;
            std::uint32_t after[2]{};
            if(!Hands(context.player,after)||after[0]!=held[0]||after[1]!=held[1])return false;
            if(Current(command.ref,object))NotifyPickup(item);
            lastCommand=command.id;return true;
        }
        if(held[hand]||!(item.pickupHands&(1u<<hand)))return false;
        const bool stored=command.ref==storedRefs[0]||command.ref==storedRefs[1]||IsHolstered(command.ref);
        std::uint32_t state{},owner{};if(!Read(object+0x4C,state)||!Read(object+0x58,owner))return false;
        const bool draw=stored&&item.inInventory&&state==2&&owner==context.playerRef;
        if(!draw){
            if(!item.pickable)return false;
            if(!MenuPickupMatches(context,command)){
                const auto& wrist=context.pickupWorld[hand];
                if(item.weapon&&ItemPolicy::Firearm(item.type)){
                    if(WeaponPickupScore(item,wrist,context.pickupDirection[hand],PickupReach(item))<0)return false;
                }else if(PickupDistance2(item,wrist)>PickupLimit2(item))return false;
            }
        }
        if(!draw&&item.weapon&&item.type==3){
            if(!PickupSilverballerAggregate(context,command,item,inventory,held))return false;
            lastCommand=command.id;return true;
        }
        const auto oldRoot=RecoverableMelee(command.ref,object)?item.world:Matrix(object,0xE6990);if(!oldRoot.valid)return false;
        CatchImpact caught(item);
        int incomingRounds=0;unsigned char incomingChamber=0;
        const bool loadedPickup=!draw&&item.weapon&&ItemPolicy::Firearm(item.type)&&
            Vtable(object,0x2F4,0x2D1350)&&Vtable(object,0x2EC,0x10FAE0)&&
            Read(object+0x94,incomingRounds)&&incomingRounds>0&&incomingRounds<=101&&
            Read(object+0x98,incomingChamber)&&incomingChamber<=1;
        const auto restore=[&]{if(Current(command.ref,object)){if(draw)State(object,2);else{SetRoot(object,oldRoot);reinterpret_cast<DropFn>(GameAddress::At(executable,0x11E7A0))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object),true,false);
            if(Current(command.ref,object))RestoreRelease(context,command.ref,object,oldRoot,true);}}};
        if(!draw){
#if !defined(INTERACTION_GAME_TEST)
            // Detach an embedded VR projectile from its native actor model
            // before Inventory::Add changes the item's owner and parent.
            if(RecoverableMelee(command.ref,object)){
                if(!NativeKnifeThrow::PreparePickup(command.ref,object))return false;
                SetRoot(object,oldRoot);
            }
#endif
            const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(reinterpret_cast<void*>(inventory),command.ref));
            if(added!=object||!Current(command.ref,object)||!Contains(inventory,command.ref)){restore();return false;}
        }
        if(!State(object,1)){restore();return false;}
        Attach(context.player,hand,command.ref);
        std::uint32_t after[2]{},newOwner{};
        const bool ok=Current(command.ref,object)&&Hands(context.player,after)&&after[hand]==command.ref&&after[1-hand]==held[1-hand]&&
            Read(object+0x58,newOwner)&&newOwner==context.playerRef&&Contains(inventory,command.ref);
        if(!ok){
            // Revert a failed attach using the native detach/drop path. Never
            // delete an item or recreate it from its template to roll back.
            if(Current(command.ref,object)){
                if(Hands(context.player,after)&&after[hand]==command.ref)Slip(context.player,hand);
                if(draw)State(object,2);else {SetRoot(object,oldRoot);reinterpret_cast<DropFn>(GameAddress::At(executable,0x11E7A0))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object),true,false);
                    if(Current(command.ref,object))RestoreRelease(context,command.ref,object,oldRoot,true);}
            }
            return false;
        }
        for(auto& ref:storedRefs)if(ref==command.ref)ref=0;
        ForgetHolstered(command.ref);
        caught.committed=true;
        int roundsAfterPickup=0;
        if(loadedPickup&&Read(object+0x94,roundsAfterPickup)&&roundsAfterPickup==0){
            using SetCount=void(__thiscall*)(void*,int);using SetChamber=void(__thiscall*)(void*,bool);
            reinterpret_cast<SetCount>(GameAddress::At(executable,0x2D1350))(reinterpret_cast<void*>(object),incomingRounds);
            reinterpret_cast<SetChamber>(GameAddress::At(executable,0x10FAE0))(reinterpret_cast<void*>(object),incomingChamber!=0);
        }
        // Vanilla weapon control primes the right gun during equip. A loaded
        // VR left-only pickup never passes that path. Native count already
        // includes the chamber round: initialize its chamber without adding
        // or removing ammunition, only on this verified acquisition.
        int count=0;unsigned char chamber=0,reloading=1,chambering=1;
        if(hand==0&&item.weapon&&ItemPolicy::Firearm(item.type)&&Vtable(object,0x2EC,0x10FAE0)&&
           Read(object+0x94,count)&&count>0&&count<=101&&Read(object+0x98,chamber)&&!chamber&&
           Read(object+0xA1,reloading)&&!reloading&&Read(object+0xA2,chambering)&&!chambering){
            using ChamberFn=void(__thiscall*)(void*,bool);
            reinterpret_cast<ChamberFn>(GameAddress::At(executable,0x10FAE0))(reinterpret_cast<void*>(object),true);
        }
        if(ItemPolicy::Briefcase(item.type))HideCaseContents(context.player,item,after);
        if(!draw&&item.ref!=briefingItem)NotifyPickup(item);
    }else if(command.kind==Kind::Transfer){
        const int source=1-hand;
        if(held[hand]||held[source]!=command.ref||!item.inInventory||item.ammo||
           std::min(GrabDistance2(item,context.pickupWorld[hand].position),
               Distance2(context.pickupWorld[source].position,context.pickupWorld[hand].position))>6400.f)return false;
        if(!TransferHeldItem(context.player,context.playerRef,inventory,item,hand))return false;
    }else if(command.kind==Kind::Stow){
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
        TraceDrop("vr-stow",context.player,object,executable,false);
#endif
        if(command.storagePocket< -1||command.storagePocket>1||command.holsterSlot< -1||command.holsterSlot>1||
           (command.holsterSlot>=0&&!command.animateStow))return false;
        const bool shoulderItem=command.holsterSlot>=0&&ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size);
        if(held[hand]!=command.ref||!item.inInventory||(!shoulderItem&&(!item.stowable||item.size!=0)))return false;
        int slot=command.storagePocket>=0?command.storagePocket:hand;
        // Pockets remember their most recent weapon for physical drawing.
        // Earlier stowed instances remain in the real inventory/menu.
        if(command.storagePocket<0){if(storedRefs[slot]&&storedRefs[slot]!=command.ref)slot=1-slot;
            // Pockets are shortcuts, not inventory capacity. Older exact
            // items remain selectable in the native inventory.
        }
        bool started=false;
        if(command.animateStow&&!shoulderItem){
            InventoryHandsReceipt receipt{};
            receipt.player=context.player;receipt.scene=root;receipt.changed=1u<<hand;
            std::memcpy(receipt.held,held,sizeof(held));std::memcpy(receipt.desired,held,sizeof(held));
            receipt.desired[hand]=0;receipt.holsterSlot=command.holsterSlot;
            started=AnimateInventoryHands(context,receipt);
        }
        if(!started&&!StowHeld(context,item,hand,inventory,slot,nullptr,command.holsterSlot))return false;
    }else if(command.kind==Kind::Drop||command.kind==Kind::PlaceMine){
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
        TraceDrop("vr-release",context.player,object,executable,false);
#endif
        lastDropFailure=2;
        if(held[hand]!=command.ref||!item.inInventory)return false;
        const bool nativeDrop=reinterpret_cast<CanDropFn>(GameAddress::At(executable,0x1EC270))(
            reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object));
        if(!nativeDrop&&!ItemPolicy::PhysicalReleaseException(item.type))return false;
        // Attached geometry roots can still contain the old floor pickup pose.
        // Prefer the post-IK rendered attachment; retain solved-wrist fallback.
        bool registered=false;
        if(item.type==ItemPolicy::Bomb&&!MineSlot(context.player,object,registered))return false;
        const bool placing=command.kind==Kind::PlaceMine;
        // Native Drop can take longer than the controller history's freshness
        // window. Use the same release sample before and after that call.
        const bool blade=ItemPolicy::Piercing(item.type);
        const auto releaseMotion=motion[hand].Velocity(sampleTime,0,throwMaximum,1,.10);
        bool gentle=!command.throwMotion||ThrowMotion::GentleRelease(releaseMotion);
        auto measured=!placing&&!gentle&&throwsEnabled?
            motion[hand].Velocity(sampleTime,throwMinimum,throwMaximum,throwGain,.10):ThrowMotion::Vec{};
        const bool broad=ItemPolicy::BroadProp(item.type);
        if(!placing&&command.throwMotion&&throwsEnabled&&(blade||broad)&&
           (gentle||ThrowMotion::GentleRelease(measured))){
            const auto flick=motion[hand].ShortSwing(sampleTime,throwMaximum,std::max(.30f,throwMinimum/throwGain));
            if(!ThrowMotion::GentleRelease(flick)){
                measured={flick.x*throwGain,flick.y*throwGain,flick.z*throwGain};
                gentle=false;
            }
        }
        ThrowMotion::Vec launch{};
        if(!placing&&!gentle&&throwsEnabled){
            // A recognised knife throw needs enough carry at close range.
            // Apply the same minimum to both ways of recognising the release.
            if(blade||broad){
                const float speed=std::hypot(measured.x,measured.y,measured.z);
                const float minimum=blade?2.2f:1.35f;
                if(speed>0&&speed<minimum){
                    const float scale=minimum/speed;
                    measured={measured.x*scale,measured.y*scale,measured.z*scale};
                }
            }
            const auto swing=ThrowMotion::Assist(measured,throwUpwardGain,throwMaximum);
            if(swing.x!=0||swing.y!=0||swing.z!=0)
                launch=ThrowMotion::CarrierVelocity(swing,locomotionMotion.Velocity(sampleTime,0,10,1,.10),false);
        }
        bool nativeKnife=false;
#if !defined(INTERACTION_GAME_TEST)
        if(nativeImpactThrowsEnabled&&(launch.x!=0||launch.y!=0||launch.z!=0)&&
           (!throwDamageEnabled||PhysicalMeleeLogic::Weapon(item.type)==PhysicalMeleeLogic::Family::Blade)&&NativeKnifeThrow::Eligible(object)){
            nativeKnife=true;
        }
#endif
        auto pose=context.wristWorld[hand];float offsetLength2=0;
        if(command.releaseBasisValid){std::memcpy(pose.basis,command.releaseBasis,sizeof(pose.basis));if(!PoseValid(pose))return false;}
        for(int a=0;a<3;++a){
            if(!std::isfinite(command.releaseOffset[a]))return false;
            offsetLength2+=command.releaseOffset[a]*command.releaseOffset[a];
            pose.position[a]+=command.releaseOffset[a];
        }
        if(offsetLength2>1.44f*throwUnits*throwUnits)return false;
        const bool rendered=!placing&&RenderReleasePose(context,hand,command.ref,pose);
        if(!PoseValid(pose)||(placing&&!SurfacePose(context,hand,pose)))return false;
        if(!placing&&gentle)ReleaseClearance(context,hand,object,pose);
        lastDropFailure=3;
#if !defined(INTERACTION_GAME_TEST)
        if(nativeKnife)NativeKnifeThrow::PrepareRelease(object,command.ref,context.player,context.playerRef);
#endif
        FoldWire(context.player,item);
        Slip(context.player,hand);if(!Current(command.ref,object))return false;
        // PerformDrop sweeps this pose outwards from the actor and may replace
        // it. Native ownership/events still run; restore mesh and physics below.
        SetRoot(object,pose);
        reinterpret_cast<DropFn>(GameAddress::At(executable,0x11E7A0))(reinterpret_cast<void*>(context.player),reinterpret_cast<void*>(object),!placing&&!nativeKnife,false);
        std::uint32_t after[2]{},owner{},state{};
        const bool ok=Current(command.ref,object)&&Hands(context.player,after)&&!after[hand]&&after[1-hand]==held[1-hand]&&
            Read(object+0x58,owner)&&!owner&&Read(object+0x4C,state)&&state==1&&!Contains(inventory,command.ref);
        if(!ok){lastDropFailure=4;return false;}
        RestoreRelease(context,command.ref,object,pose,!placing&&!nativeKnife);
        if(rendered)++renderReleases;
        ++dropAccepted;lastDropFailure=0;
        if(ItemPolicy::TrackWorldRelease(item.type)){
            if(!ReleasedToolRef(item.ref,object))releasedTools[releasedToolCursor++%4]={item.ref,object};
        }
        // The release already happened; retain the truthful ownership ACK if
        // an unexpected native registration failure occurs, and diagnose it.
        if(!RegisterMine(item))lastDropFailure=5;
        if(!placing&&!gentle&&throwsEnabled&&SceneCurrent())ScheduleThrow(context,hand,object,elapsed,pose,launch,sampleTime,nativeKnife);
    }else return false;
    lastCommand=command.id;return true;
}
bool PrefixMatches(const Prefix& prefix) {
    const std::size_t length=std::strlen(prefix.hex)/2;unsigned char actual[32]{};
    if(length>sizeof(actual)||!Read(GameAddress::At(executable,prefix.rva),actual,length))return false;
    const auto nibble=[](char c)->unsigned{return c>='0'&&c<='9'?c-'0':c-'a'+10;};
    for(std::size_t i=0;i<length;++i)if(unsigned(actual[i])!=GameSignature::Byte(prefix.rva+i,(nibble(prefix.hex[i*2])<<4)|nibble(prefix.hex[i*2+1])))return false;
    return true;
}
} // namespace

bool Install(std::uintptr_t exeBase) {
    if(installed.load())return exeBase==executable;
    if(!exeBase)return false;
    executable=exeBase;
#if !defined(INTERACTION_GAME_TEST)
    IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS32 nt{};wchar_t path[32768]{};char hash[65]{};
    if(!Read(exeBase,dos)||dos.e_magic!=IMAGE_DOS_SIGNATURE||dos.e_lfanew<=0||dos.e_lfanew>0x100000||
        !Read(exeBase+dos.e_lfanew,nt)||nt.Signature!=IMAGE_NT_SIGNATURE||nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_I386||
        !GameProfile::HeaderMatches(nt)||
        !GetModuleFileNameW(reinterpret_cast<HMODULE>(exeBase),path,32768)||!HashFile(path,hash)||!GameProfile::SupportedHash(hash))return false;
#endif
    for(const auto& prefix:prefixes)if(!PrefixMatches(prefix))return false;
    // Initialize before the reference guard patches Resolve on the first Tick.
    // A rejected factory disables only aggregate conversion; all ordinary
    // interactions retain their independently verified adapter path.
    IndependentWeapon::Initialize(exeBase);
    IndependentWeaponPair::Initialize(exeBase);
    installed=true;return true;
}
void ConfigureNativeImpactThrows(bool active){nativeImpactThrowsEnabled=active;}
void ConfigureThrowDamage(bool active){throwDamageEnabled=active;}
void ConfigureBladeRecovery(bool active){recoverBladesEnabled=active;}
void ConfigureThrows(bool active,float units,float minimum,float maximum,float gain,float upwardGain){
    throwsEnabled=active;throwUnits=units;throwMinimum=minimum;throwMaximum=maximum;throwGain=gain;throwUpwardGain=upwardGain;
}
void ConfigureThrowGravity(float scale){throwGravityScale=std::isfinite(scale)?std::clamp(scale,.2f,1.f):1.f;}
bool RegisterThrownGeometry(std::uintptr_t player,std::uint32_t ref,std::uintptr_t object){
    if(!installed.load()||!enabled.load()||!throwsEnabled||
       gameThread.load()!=GetCurrentThreadId()||player!=currentPlayer||!priorGameplay||!SceneCurrent()||
       !Current(ref,object)||!Geom(object)||Contains(Inventory(player),ref))return false;
    const auto body=Find(object,"QRigidBody");
    std::uintptr_t table=0,owner=0,particles=0;unsigned char flags=0;int count=0;
    if(!body||!Read(body,table)||table!=GameAddress::At(executable,0x381D24)||
       !Read(body+0x24,owner)||owner!=object||!Read(body+0xE8,flags)||!(flags&2u)||
       !Read(body+0x38,particles)||!particles||!Read(body+0x44,count)||count!=5)return false;
    // Re-registering an exact body refreshes one receipt, rather than evicting
    // unrelated guns. Suspended/caught/destroyed bodies fail the integrator gate.
    Flight* slot=nullptr;
    for(auto& flight:flights)if(flight.ref==ref&&flight.object==object){slot=&flight;break;}
    if(!slot)slot=&flights[flightCursor++%16];
    const auto pose=Matrix(object,0xE6990);if(!PoseValid(pose))return false;
    const auto now=NativeTime();*slot={ref,object,body,generation,now+4,true};
    slot->sample=now;slot->pose=pose;
#if !defined(INTERACTION_GAME_TEST)
    if(throwDamageEnabled)slot->shape=PhysicalMelee::ThrownShape(object);
#endif
    return true;
}
void ConfigurePickup(float radius){if(std::isfinite(radius)&&radius>=.03f&&radius<=1.2f)pickupDistanceSquared=radius*radius*throwUnits*throwUnits;}
void ConfigureInventoryAnimations(bool value){inventoryAnimations=value;}
bool InventoryAnimationPending(std::uintptr_t who){
    return enabled&&installed&&GetCurrentThreadId()==gameThread.load()&&who==currentPlayer&&SceneCurrent()&&
        (InventoryLease(who)||!InventoryNativeIdle(who));
}
bool UpdateWireVisual(const Context& context,bool ready){
    if(!inTick||GetCurrentThreadId()!=gameThread.load()||!SameScene(context))return false;
    if(wireVisualScene!=context.sceneGeneration){wireVisual={};wireGround={};wireVisualScene=context.sceneGeneration;}
    std::uintptr_t manager=0,action=0,table=0;
    const bool garrote=context.busy&&Read(context.player+0x17C,manager)&&manager&&Read(manager+4,action)&&action&&
       Read(action,table)&&table==GameAddress::At(executable,NativeMeleeAction::GarroteTable)&&
       NativeMeleeAction::Owned(executable,context.player,action,[](auto at,auto& value){return Read(at,value);});
    const bool safe=context.gameplay&&!context.busy;
    auto item=context.hand[context.hand[0].type==ItemPolicy::FiberWire?0:1];
    if(garrote&&!item.ref&&wireGround.ref&&Current(wireGround.ref,wireGround.object)){
        unsigned owner=0;if(Read(wireGround.object+0x58,owner)&&owner==context.playerRef){
            item.ref=wireGround.ref;item.object=wireGround.object;item.type=ItemPolicy::FiberWire;}}
    if(safe&&wireGround.ref&&((!ready&&!garrote)||wireGround.ref!=item.ref||wireGround.object!=item.object))RestoreWireGround();
    // The normal ground is a folded, one-hand mesh. The active left/right
    // handles and wire are separate sibling geometries with native OwnDraw
    // callbacks. Enabling them without hiding this ground renders TWO wires;
    // deactivating them (the .119 regression) hides the correct long wire.
    // Never hide the item root: that would also hide its active children.
    std::uintptr_t ground=0,geometry=0,root=0,first=0,buffer=0,pool=0,locators=0;std::uint32_t flags=0,capacity=0,stride=0;
    const bool assets=[&]{
        if((!ready&&!garrote)||item.type!=ItemPolicy::FiberWire||!item.ref||!Current(item.ref,item.object))return false;
        std::uintptr_t groundParent=0,groundOwner=0;
        if(!Read(item.object+0x124,ground)||!ground||!Read(ground+4,geometry)||!geometry||
           !Vtable(ground,0xA8,0xE69C0)||!Read(geometry+0x3C,flags)||!Read(item.object+4,root)||!root||
           geometry==root||!Read(geometry+0x50,groundParent)||groundParent!=root||!Read(geometry+0x60,groundOwner)||groundOwner!=ground||
           !Read(item.object+0x3C,first)||!Read(GameAddress::At(executable,kRefBuffer),buffer)||!Read(buffer+0xC,pool)||!pool||
           !Read(pool+4,stride)||stride!=0x70||!Read(pool+8,capacity)||!capacity||capacity>65535||!Read(pool+0xC,locators)||!locators)return false;
        // 4E6FC0 finds ExGeomData components (Inventory/QRigidBody), not child
        // geometry. Checking these names there always failed in the real game,
        // leaving Ground01 visible and enabling a second procedural wire.
        unsigned parts=0;std::uintptr_t visited[32]{};unsigned count=0;
        for(auto node=first;node;){std::uintptr_t parent=0,name=0,child=0;char text[64]{};std::uint16_t next=0;
            if(count==32||node<locators||(node-locators)%stride||(node-locators)/stride>=capacity)return false;
            for(unsigned i=0;i<count;++i)if(visited[i]==node)return false;visited[count++]=node;
            if(!Read(node+0x50,parent)||parent!=root||!Read(node+0x6C,name)||!Read(name,text)||!std::memchr(text,0,sizeof(text))||
               !Read(node+0x60,child)||!child||!Read(node+0x5E,next)||next>capacity)return false;
            const char* names[]{"WireActive_Part_01","HandleActive_Part_Left_01","HandleActive_Part_Right_01"};
            for(unsigned i=0;i<3;++i)if(!std::strcmp(text,names[i])){
                std::uintptr_t childGeometry=0;if(node==geometry||!Read(child+4,childGeometry)||childGeometry!=node||!Vtable(child,0xA8,0xE69C0))return false;
                parts|=1u<<i;
            }
            node=next?locators+std::uintptr_t(next-1)*stride:0;
        }
        return parts==7;
    }();
    // A paused menu/unsafe action also defers native deactivation. Retain its
    // hide lease until the same safe frame can deactivate the active parts.
    if(!assets&&!garrote&&safe)RestoreWireGround();
    // Stock strangulation owns activation/deactivation. Keep the folded mesh
    // hidden throughout the attack, and reacquire prepared parts on completion.
    if(garrote)wireVisual={};
    else wireVisual.Tick(context.player,currentRoot,item.type==ItemPolicy::FiberWire?item.ref:0,item.object,
        ready&&assets,safe,[&](unsigned ref,std::uintptr_t object,bool active){
        return SendWireMessage(context.player,ref,object,active);
    });
    if(!assets||(!garrote&&(wireVisual.ref!=item.ref||wireVisual.object!=item.object)))return false;
    if(!wireGround.ref)wireGround={item.ref,item.object,ground,geometry,currentRoot,context.player,context.sceneGeneration,false};
    if(!(flags&WireGroundHidden)){reinterpret_cast<FlagsFn>(GameAddress::At(executable,0x33FC0))(reinterpret_cast<void*>(geometry),WireGroundHidden,0);wireGround.addedHide=true;}
    return true;
}
bool ReadItemName(const Context& context,std::uint32_t ref,wchar_t (&name)[64]){
    name[0]=0;
    if(!inTick||!enabled||GetCurrentThreadId()!=gameThread.load()||context.player!=currentPlayer||
       context.generation!=generation||!context.supported||!context.gameplay||!SameScene(context))return false;
    const auto item=Describe(ref,context.playerRef,Inventory(context.player));
    return item.valid&&Current(ref,item.object)&&ItemCaption::Get(executable,item.type,name,[](auto at,auto& value){return Read(at,value);});
}
bool ReadHolsterName(const Context& context,unsigned side,wchar_t (&name)[64]){
    name[0]=0;
    if(side>1||context.hand[side].ref||!inTick||!enabled||GetCurrentThreadId()!=gameThread.load()||
       context.player!=currentPlayer||context.generation!=generation||!context.supported||!context.gameplay||!SameScene(context))return false;
    const auto& holster=context.holstered[side];
    if(!holster.valid||!holster.ref||!holster.inInventory||!Current(holster.ref,holster.object))return false;
    struct Caption {std::uint64_t scene=0;int type=-1;wchar_t name[64]{};};
    static thread_local Caption cached[2];
    auto& caption=cached[side];
    if(caption.scene!=context.sceneGeneration||caption.type!=holster.type||!caption.name[0]){
        caption={context.sceneGeneration,holster.type,{}};
        if(!ItemCaption::Get(executable,holster.type,caption.name,[](auto at,auto& value){return Read(at,value);}))return false;
    }
    std::memcpy(name,caption.name,sizeof(name));
    return true;
}
static void ReadFirearmAmmo(std::uintptr_t player,const Item& item,int& loaded,int& reserve){
    if(!item.weapon||!ItemPolicy::Firearm(item.type)||!Vtable(item.object,0x2F0,0x10FA00)||
       !Vtable(item.object,0x2EC,0x10FAE0)||!Vtable(item.object,0x254,0x111220))return;
    int magazine=-1;if(!Read(item.object+0x94,magazine)||magazine<0||magazine>10000)return;
    using ReserveFn=int(__thiscall*)(void*,void*);
    const int available=reinterpret_cast<ReserveFn>(GameAddress::At(executable,0x1FD990))(
        reinterpret_cast<void*>(player),reinterpret_cast<void*>(item.object));
    loaded=magazine;
    if(available>=0&&available<=10000)reserve=available;
}
bool ReadDisplayItem(const Context& context,unsigned hand,DisplayItem& out){
    out={};if(hand>1||!inTick||!enabled||GetCurrentThreadId()!=gameThread.load()||context.player!=currentPlayer||
        context.generation!=generation||!context.supported||!context.gameplay||!SameScene(context))return false;
    std::uint32_t refs[2]{};if(!Hands(context.player,refs)||refs[hand]!=context.hand[hand].ref)return false;
    const auto& item=context.hand[hand];if(!item.valid||!item.ref||!Current(item.ref,item.object))return false;
    out.type=item.type;
    const auto read=[](std::uintptr_t at,auto& value){return Read(at,value);};
    ItemCaption::Get(executable,item.type,out.name,read);
    ReadFirearmAmmo(context.player,item,out.ammo,out.reserve);
    return true;
}
bool SweepPDA(const Context& context,const float start[3],const float end[3],bool& collided,float& fraction,float normal[3]){
    collided=false;fraction=1;
    if(!inTick||!enabled||GetCurrentThreadId()!=gameThread.load()||context.player!=currentPlayer||
       context.generation!=generation||!SameScene(context)||!Vtable(currentRoot,0x264,0xFD330)||!Finite(start,3)||!Finite(end,3))return false;
    std::uint32_t held[2]{};if(!Hands(context.player,held))return false;
    const auto left=Resolve(held[0]),right=Resolve(held[1]);float origin[3],direction[3],length=0;
    for(unsigned a=0;a<3;++a){origin[a]=start[a];direction[a]=end[a]-start[a];length+=direction[a]*direction[a];}
    length=std::sqrt(length);if(length<.00001f)return true;if(length>100000)return false;
    for(auto& d:direction)d/=length;
    for(unsigned pass=0;pass<8;++pass){Collision q{};
        for(unsigned a=0;a<3;++a){q.origin[a]=origin[a];q.delta[a]=end[a]-origin[a];}
        if(!reinterpret_cast<CollisionFn>(GameAddress::At(executable,0xFD330))(reinterpret_cast<void*>(currentRoot),&q,0,0x16,-1,true,true))return true;
        if(!q.ref||!Finite(q.point,3)||!std::isfinite(q.fraction)||q.fraction<0||q.fraction>1)return false;
        const auto object=Resolve(q.ref);if(!Geom(object))return false;
        if(object==context.player||object==left||object==right){float progressed=0;
            for(unsigned a=0;a<3;++a){origin[a]=q.point[a]+direction[a]*.05f;progressed+=(origin[a]-start[a])*direction[a];}
            if(progressed>=length)return true;continue;
        }
        using NormalFn=void(__thiscall*)(void*,float*);
        reinterpret_cast<NormalFn>(GameAddress::At(executable,0xF5780))(&q,normal);
        reinterpret_cast<NormalFn>(GameAddress::At(executable,0xE6950))(reinterpret_cast<void*>(object),normal);
        if(!Finite(normal,3))return false;float n=0,along=0,dot=0;
        for(unsigned a=0;a<3;++a){n+=normal[a]*normal[a];along+=(q.point[a]-start[a])*direction[a];dot+=normal[a]*direction[a];}
        n=std::sqrt(n);if(n<.5f||n>1.5f||along<-.01f||along>length+.01f)return false;
        for(unsigned a=0;a<3;++a)normal[a]*=(dot>0?-1.f:1.f)/n;
        collided=true;fraction=std::clamp(along/length,0.f,1.f);return true;
    }
    return false;
}
bool CanPlaceMine(const Context& context,int hand) {
    Transform pose{};
    return inTick&&enabled.load()&&GetCurrentThreadId()==gameThread.load()&&context.player==currentPlayer&&
        context.generation==generation&&context.gameplay&&context.supported&&!context.busy&&SurfacePose(context,hand,pose);
}
void InventoryPreview(std::uintptr_t who,bool restore){
    if(!enabled||!installed||who!=currentPlayer||GetCurrentThreadId()!=gameThread.load()||!SceneCurrent())return;
    if(InventoryLease(who)||!InventoryNativeIdle(who))return;
    const auto inventory=Inventory(who);std::uint32_t held[2]{};
    if(!inventory||!Hands(who,held))return;
    if(!restore){
        if(menuHands.active&&menuHands.player==who&&menuHands.scene==currentRoot)return;
        menuHands={};menuHands.player=who;menuHands.scene=currentRoot;menuHands.active=true;
        for(unsigned h=0;h<2;++h)if(held[h])menuHands.item[h]=Describe(held[h],currentPlayerRef,inventory);
        // Init can follow a vanilla right-to-left shield transfer. Recover
        // only the immediately preceding exact gameplay observations.
        const auto now=GetTickCount();
        if(rightInventoryRetention.previous.ref&&now-rightInventoryRetention.observed<=250&&
           held[0]==rightInventoryRetention.previous.ref&&!held[1]){
            menuHands.item[1]=rightInventoryRetention.previous;
            menuHands.item[0]=now-inventoryRetention.observed<=250?inventoryRetention.previous:Item{};
        }
        return;
    }
    if(!menuHands.active||menuHands.player!=who||menuHands.scene!=currentRoot)return;
    for(unsigned h=0;h<2;++h){const auto& item=menuHands.item[h];
        if(item.ref){const auto live=Describe(item.ref,currentPlayerRef,inventory);
            if(!live.valid||live.object!=item.object||!live.inInventory){menuHands={};return;}}
        if(held[h]&&held[h]!=menuHands.item[0].ref&&held[h]!=menuHands.item[1].ref){menuHands={};return;}
    }
    for(unsigned h=0;h<2;++h)if(held[h]&&held[h]!=menuHands.item[h].ref){Slip(who,h);held[h]=0;}
    for(unsigned h=0;h<2;++h){const auto& item=menuHands.item[h];
        if(item.ref&&!held[h]&&SceneCurrent()&&Current(item.ref,item.object)&&State(item.object,1))Attach(who,h,item.ref);}
    inventoryRetention.saved={};rightInventoryRetention.saved={};restoreInventoryRight=false;
}
void CancelInventory(std::uintptr_t who){
    if(InventoryAnimationPending(who)){
        // Cancelling a newer UI choice cannot detach the older clip's source
        // or publish a half-completed hand snapshot to the grip controller.
        menuHands={};inventoryEquip={};inventoryHands={};inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;return;
    }
    InventoryPreview(who,true);menuHands={};
    if(enabled&&installed&&who==currentPlayer&&GetCurrentThreadId()==gameThread.load()&&SceneCurrent()&&Hands(who,inventoryCancelHeld)){
        ++inventoryCancelSerial;if(!inventoryCancelSerial)++inventoryCancelSerial;inventoryEquip={};inventoryHands={};restoreInventoryRight=true;
    }
}
bool QueueMenuPickup(std::uintptr_t who,std::uintptr_t owner,std::uintptr_t event,int hand){
    if(!enabled||GetCurrentThreadId()!=gameThread.load()||who!=currentPlayer||hand<0||hand>1||!SceneCurrent())return false;
    const auto inventory=Inventory(who);if(!inventory)return false;
    std::uintptr_t attached=0;if(event)Read(event+0x24,attached);
    for(auto object:{owner,event,attached})if(Geom(object)&&Vtable(object,0x100,0xE6FC0)){
        const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
        if(!ref||!Current(ref,object))continue;
        const auto item=Describe(ref,currentPlayerRef,inventory);
        if(!item.valid||!item.pickable||item.carryToInventory||item.inInventory||!(item.pickupHands&(1u<<hand))||
           NativeBriefcase(object,item.type))continue;
        menuPickup={who,currentRoot,object,ref,hand,GetTickCount(),sceneGeneration};return true;
    }
    return false;
}
bool ReadMenuPickup(const Context& context,Item& item,int& hand){
    item={};hand=-1;
    if(!inTick||GetCurrentThreadId()!=gameThread.load()||!menuPickup.ref)return false;
    if(context.player!=menuPickup.player||currentRoot!=menuPickup.scene||sceneGeneration!=menuPickup.sceneEpoch||GetTickCount()-menuPickup.tick>2000||
       !Current(menuPickup.ref,menuPickup.object)){menuPickup={};return false;}
    if(!context.gameplay||!context.supported||context.busy)return false;
    item=Describe(menuPickup.ref,context.playerRef,Inventory(context.player));
    if(!item.valid||!item.pickable||item.inInventory||item.carryToInventory){menuPickup={};return false;}
    hand=menuPickup.hand;return true;
}
bool QueueInventoryEquip(std::uintptr_t who,std::uint32_t ref,int hand){
    if(!enabled||!installed||GetCurrentThreadId()!=gameThread.load()||who!=currentPlayer||hand<0||hand>1||!ref||!SceneCurrent())return false;
    InventoryPreview(who,true);menuHands={};
    const auto item=Describe(ref,currentPlayerRef,Inventory(who));std::uint32_t held[2]{};
    if(!item.valid||!item.inInventory||item.ammo||item.inventoryOnly||!Hands(who,held))return false;
    restoreInventoryRight=false;rightInventoryRetention.saved={};
    inventoryHands={};inventoryEquip={who,currentRoot,ref,{held[0],held[1]},hand,GetTickCount()};
    inventoryEquip.deferred=InventoryLease(who)||!InventoryNativeIdle(who);return true;
}
bool QueueInventoryToggle(std::uintptr_t who,std::uint32_t ref,[[maybe_unused]] int hand){
    if(!QueueInventoryEquip(who,ref,1))return false;
    inventoryEquip.toggle=true;
    inventoryEquip.stow=ref==(InventoryLease(who)?animatedInventory.desired[1]:inventoryEquip.held[1]);return true;
}
static void InventoryDisplayItem(const Item& item,VRInventoryUI::Item& out){
    out={};
    out.ref=item.ref;out.type=item.type;
    ItemCaption::Get(executable,item.type,out.name,[](auto at,auto& value){return Read(at,value);});
    if(item.ref==briefingItem&&item.type==ItemPolicy::MobilePhone){
        out.flags|=VRInventoryUI::Briefing;
        if(!out.name[0])lstrcpynW(out.name,L"PHONE",std::size(out.name));
    }
    if(ItemPolicy::SelfUse(item.type)){
        out.flags|=VRInventoryUI::SelfUse|VRInventoryUI::Equippable|VRInventoryUI::Stowable;
        if(!out.name[0])lstrcpynW(out.name,item.type==ItemPolicy::Painkillers?L"Painkillers":L"Adrenaline",std::size(out.name));
        return;
    }
    if(item.inventoryOnly||ItemPolicy::ContextInventoryItem(item.type))return;
    if(!item.ammo)out.flags|=VRInventoryUI::Equippable;
    if(item.stowable)out.flags|=VRInventoryUI::Stowable;
    if(item.twoHanded)out.flags|=VRInventoryUI::TwoHanded;
    if(item.weapon&&ItemPolicy::Firearm(item.type)){
        out.flags|=VRInventoryUI::Firearm;
        std::uint32_t templateRef=0;std::uintptr_t table=0,fn=0;
        if(Read(item.object+0x50,templateRef)){
            const auto templ=Resolve(templateRef);
            if(templ&&Read(templ,table)&&Read(table+0x2B0,fn)&&
               (fn==GameAddress::At(executable,0x10F440)||fn==GameAddress::At(executable,0x24A000)||fn==GameAddress::At(executable,0x24A740))&&
               Vtable(templ,0x2A8,0x10F450)){
                using Query=bool(__thiscall*)(void*);
                if(reinterpret_cast<Query>(fn)(reinterpret_cast<void*>(templ))&&
                   reinterpret_cast<Query>(GameAddress::At(executable,0x10F450))(reinterpret_cast<void*>(templ)))out.flags|=VRInventoryUI::Optic;
            }
        }
    }else if(item.weapon&&(PhysicalMeleeLogic::Weapon(item.type)!=PhysicalMeleeLogic::Family::None||
             item.type==ItemPolicy::FiberWire||item.type==ItemPolicy::StunGun))out.flags|=VRInventoryUI::Melee;
}
bool ReadInventoryItem(std::uintptr_t who,std::uint32_t ref,VRInventoryUI::Item& out){
    out={};
    if(!enabled||!installed||who!=currentPlayer||GetCurrentThreadId()!=gameThread.load()||!SceneCurrent())return false;
    const auto item=Describe(ref,currentPlayerRef,Inventory(who));
    if(!item.valid||!item.inInventory)return false;
    InventoryDisplayItem(item,out);return true;
}
bool BriefingPhoneAllowsUtilities(std::uintptr_t who){
    if(who!=currentPlayer||!briefingTemplate||!SceneCurrent())return true;
    std::uint32_t held[2]{};
    return briefingItem&&Hands(who,held)&&(held[0]==briefingItem||held[1]==briefingItem);
}
void PrepareBriefingPhone(std::uintptr_t who){
    if(!enabled||!installed||who!=currentPlayer||GetCurrentThreadId()!=gameThread.load()||!SceneCurrent()||
       InventoryLease(who)||!InventoryNativeIdle(who)||Busy(who))return;
    if(briefingItem&&Resolve(briefingItem))return;
    if(!briefingTemplate&&!RememberBriefingTemplate(Find(currentRoot,"Item_MobilePhone_01")))return;
    const auto type=Resolve(briefingTemplate),inventory=Inventory(who);
    if(!inventory||!Derived(type,0x59BF30))return;
    std::uint32_t refs[4096]{};std::size_t count=0;
    if(!References(inventory+0x50,refs,std::size(refs),count))return;
    for(std::size_t i=0;i<count;++i){
        unsigned source=0;
        if(Read(Resolve(refs[i])+0x50,source)&&source==briefingTemplate){briefingItem=refs[i];return;}
    }
    // Use the native template and item factory so the phone owns normal mesh,
    // attachment and rigid-body resources. The mission's prop remains untouched.
    using Factory=void*(__thiscall*)(void*,void*,unsigned,bool,bool);
    const auto destroy=GameAddress::At(executable,0xE5D20);
    if(!destroy||!PrefixMatches({0xE5D20,"568bf185f6743a"}))return;
    const auto object=reinterpret_cast<std::uintptr_t>(reinterpret_cast<Factory>(GameAddress::At(executable,0x114100))(
        reinterpret_cast<void*>(type),reinterpret_cast<void*>(currentRoot),0x4954454d,false,false));
    if(!Derived(object,0x59BF50))return;
    const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
    unsigned source=0,owner=0;
    if(!ref||!Current(ref,object)||!Read(object+0x50,source)||source!=briefingTemplate||!Read(object+0x58,owner)||owner)return;
    const auto description=Describe(ref,currentPlayerRef,inventory);
    if(description.valid&&description.type==ItemPolicy::MobilePhone&&State(object,2)&&SceneCurrent()&&Current(ref,object)){
        const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(reinterpret_cast<void*>(inventory),ref));
        if(added==object&&Current(ref,object)&&Contains(inventory,ref)){briefingItem=ref;return;}
    }
    if(SceneCurrent()&&Current(ref,object)&&Read(object+0x58,owner)&&!owner)
        reinterpret_cast<void(__thiscall*)(void*)>(destroy)(reinterpret_cast<void*>(object));
}
bool ReadQuickInventory(std::uintptr_t who,QuickInventory& out){
    out={};
    if(!enabled||!installed||who!=currentPlayer||GetCurrentThreadId()!=gameThread.load()||!SceneCurrent()||
       InventoryLease(who)||!InventoryNativeIdle(who)||Busy(who))return false;
    const auto inventory=Inventory(who);
    std::uint32_t refs[4096]{};
    std::size_t count=0;
    if(!inventory||!Hands(who,out.held)||!References(inventory+0x50,refs,std::size(refs),count))return false;
    out.player=who;out.scene=currentRoot;out.sceneEpoch=sceneGeneration;
    const bool holdingShield=NativeHostageAction::Owns(executable,who,[](auto at,auto& value){return Read(at,value);});
    for(unsigned h=0;h<2;++h)if(out.held[h])out.blockedMask|=1u<<h;
    out.entries.reserve(count);
    for(std::size_t i=0;i<count;++i){
        const auto item=Describe(refs[i],currentPlayerRef,inventory,true);
        int state=0;
        if(!item.valid||!item.inInventory||item.ammo||!Read(item.object+0x4C,state)||(state!=1&&state!=2))continue;
        const bool firearm=ItemPolicy::Firearm(item.type);
        if(state==2&&item.weapon&&(firearm||PhysicalMeleeLogic::Weapon(item.type)!=PhysicalMeleeLogic::Family::None)&&
           !ItemPolicy::Briefcase(item.type)&&!ItemPolicy::BroadProp(item.type)){
            std::uintptr_t table=0;
            if(Read(item.object,table)&&(table==GameAddress::At(executable,0x3985CC)||table==GameAddress::At(executable,0x39AC7C))&&
               !NativeWeaponArt::Ground(executable,item.object,[](auto address,auto& value){return Read(address,value);})){
                // Some custom weapons have only an assembled model. Check
                // that source before dropping a model-less cheat entry from the list.
                NativeInventoryMesh::Model preview;
                const NativeInventoryMesh::Source source{executable,currentRoot,
                    reinterpret_cast<NativeInventoryMesh::ResolveRef>(GameAddress::At(executable,0xE5BE0))};
                if(!NativeInventoryMesh::Read(source,item.object,firearm,[](auto address,void* output,std::size_t size){
                    SIZE_T read=0;return address&&ReadProcessMemory(GetCurrentProcess(),reinterpret_cast<void*>(address),output,size,&read)&&read==size;
                },preview))continue;
            }
        }
        auto& entry=out.entries.emplace_back();
        InventoryDisplayItem(item,entry.item);entry.object=item.object;
        ReadFirearmAmmo(who,item,entry.loaded,entry.reserve);
        entry.dropsToWorld=ItemPolicy::LongWeapon(item.type,item.weapon,item.twoHanded,item.size)&&
            !ItemPolicy::ShoulderItem(item.type,item.weapon,item.twoHanded,item.size);
        if(holdingShield&&!ItemPolicy::ShieldDraw(item.type,item.twoHanded))entry.item.flags&=~VRInventoryUI::Equippable;
        for(unsigned h=0;h<2;++h)if(out.held[h]==item.ref&&(item.stowable||ItemPolicy::Briefcase(item.type)||ItemPolicy::LargeMelee(item.type)))out.blockedMask&=~(1u<<h);
    }
    return !out.entries.empty();
}
bool QueueQuickInventory(std::uintptr_t who,const QuickInventory& snapshot,const std::uint32_t refs[2],unsigned changed,unsigned returnMask){
    if(!refs||!changed||(changed&~3u)||(returnMask&~changed)||!enabled||!installed||
       GetCurrentThreadId()!=gameThread.load()||who!=currentPlayer||who!=snapshot.player||
       currentRoot!=snapshot.scene||sceneGeneration!=snapshot.sceneEpoch||!SceneCurrent()||
       InventoryLease(who)||!InventoryNativeIdle(who)||Busy(who)||inventoryHands.changed||inventoryEquip.ref||menuHands.active)return false;
    for(unsigned h=0;h<2;++h)if(bool(changed&(1u<<h))!=(refs[h]!=snapshot.held[h]))return false;
    InventoryHandsReceipt receipt{who,currentRoot,{refs[0],refs[1]},{snapshot.held[0],snapshot.held[1]},changed,GetTickCount()};
    receipt.sceneEpoch=snapshot.sceneEpoch;receipt.concealOnly=true;
    for(unsigned h=0;h<2;++h){
        const unsigned bit=1u<<h;
        if((returnMask&bit)&&!refs[h]&&snapshot.held[h])receipt.returnToWheel|=bit;
    }
    if(changed&snapshot.blockedMask&~receipt.returnToWheel)return false;
    for(unsigned h=0;h<2;++h)if(refs[h]){
        const auto end=snapshot.entries.end();
        const auto entry=std::find_if(snapshot.entries.begin(),end,[&](const auto& candidate){return candidate.item.ref==refs[h];});
        if(entry!=end){
            if(refs[h]!=snapshot.held[h]&&!(entry->item.flags&VRInventoryUI::Equippable))return false;
            receipt.exact[h]=entry->object;
        }else if(refs[h]==snapshot.held[h])receipt.exact[h]=Resolve(refs[h]);
        else return false;
        int state=0;
        if(refs[h]!=snapshot.held[h]&&Read(receipt.exact[h]+0x4C,state)&&state==2)receipt.fromStorage|=1u<<h;
    }
    Context context{};context.player=who;context.playerRef=currentPlayerRef;
    if(!ValidateInventoryHands(context,receipt))return false;
    inventoryHands=receipt;return true;
}
bool QueueInventoryHands(std::uintptr_t who,const std::uint32_t refs[2],unsigned changed){
    if(!refs||!changed||(changed&~3u)||!enabled||!installed||GetCurrentThreadId()!=gameThread.load()||
       who!=currentPlayer||!SceneCurrent()||(refs[0]&&refs[0]==refs[1]))return false;
    InventoryPreview(who,true);menuHands={};
    const auto inventory=Inventory(who);std::uint32_t held[2]{};
    if(!inventory||!Hands(who,held))return false;
    for(unsigned h=0;h<2;++h){
        if(!(changed&(1u<<h))&&refs[h]!=held[h])return false;
        if(refs[h]){const auto item=Describe(refs[h],currentPlayerRef,inventory);int state=0;
            if(!item.valid||!item.inInventory||item.ammo||item.inventoryOnly||!Read(item.object+0x4C,state)||(state!=1&&state!=2))return false;}
    }
    inventoryEquip={};inventoryHands={who,currentRoot,{refs[0],refs[1]},{held[0],held[1]},changed,GetTickCount()};
    inventoryHands.deferred=InventoryLease(who)||!InventoryNativeIdle(who);
    restoreInventoryRight=false;rightInventoryRetention.saved={};return true;
}
static bool HandTraceScene(std::uintptr_t player){
    return installed&&GetCurrentThreadId()==gameThread.load()&&player==currentPlayer&&SceneCurrent()&&
        Vtable(currentRoot,0x264,0xFD330);
}
struct HeldContactItems {
    std::uint32_t contained[2][24]{};
    std::size_t count[2]{};
    std::uint32_t cakeProxy=0;
    bool sampled=false,cakeContainer=false;
    bool Contains(std::uintptr_t left,std::uintptr_t right,std::uint32_t ref,std::uintptr_t object){
        if(!ref||(!left&&!right))return false;
        if(!sampled){
            sampled=true;
            const std::uintptr_t held[]{left,right};
            for(unsigned hand=0;hand<2;++hand){
                std::uintptr_t contents=0;
                if(Derived(held[hand],0x59BF50)){
                    using Type=int(__cdecl*)(void*);
                    const auto type=reinterpret_cast<Type>(GameAddress::At(executable,0x2186E0));
                    cakeContainer=cakeContainer||ItemPolicy::CakeContainer(type(reinterpret_cast<void*>(held[hand])));
                }
                if(Vtable(held[hand],0x2C8,0x24B970)&&Read(held[hand]+0x8C,contents)){
                    // Container contents can be independent collision objects.
                    // Read the exact list instead of ignoring nearby world props.
                    if(!References(contents,contained[hand],std::size(contained[hand]),count[hand]))count[hand]=0;
                }
            }
        }
        for(unsigned h=0;h<2;++h)if(std::find(contained[h],contained[h]+count[h],ref)!=contained[h]+count[h])return true;
        // A New Life registers the cake's collision proxy separately from
        // the crate's item list. It can report an intersection at the palm
        // on every sweep as the cake is transported with the crate.
        if(cakeContainer&&cakeProxy!=ref&&NamedGeometry(object,"Ground_CakeHack_01_00"))cakeProxy=ref;
        return cakeProxy==ref;
    }
};
static bool HeldChild(std::uintptr_t object,std::uintptr_t left,std::uintptr_t right){
    if(!object||(!left&&!right))return false;
    std::uintptr_t node=0;
    if(!Read(object+4,node))return false;
    for(unsigned depth=0;node&&depth<5;++depth){
        std::uintptr_t parent=0,owner=0;
        if(!Read(node+0x50,parent)||!parent||parent==node||!Read(parent+0x60,owner))return false;
        if(owner&&(owner==left||owner==right))return true;
        node=parent;
    }
    return false;
}
struct VisualPropContact {
    std::uintptr_t object=0;
    bool loose=false;
    bool Skip(std::uintptr_t candidate,std::uintptr_t locator){
        if(!candidate)return false;
        if(candidate==object)return loose;
        object=candidate;loose=false;
        float half[3]{};
        if(!Read(locator+0x40,half)||!Finite(half,3)||*std::min_element(half,half+3)<0||
           *std::max_element(half,half+3)>.27f*throwUnits)return false;
        if(Derived(object,0x59BF50)){
            using Type=int(__cdecl*)(void*);
            const auto itemType=reinterpret_cast<Type>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(object));
            if(itemType>=0x73&&itemType<=0x7B)return loose=true; // loose bottle variants
        }
        const auto body=Find(object,"QRigidBody");
        std::uintptr_t table=0,owner=0;
        return loose=body&&Read(body,table)&&table==GameAddress::At(executable,0x381D24)&&
            Read(body+0x24,owner)&&owner==object;
    }
};
static bool TraceHandRay(std::uintptr_t root,std::uintptr_t player,std::uintptr_t left,std::uintptr_t right,
                         HeldContactItems& heldItems,const float start[3],const float end[3],HandContact::Hit& output,
                         std::uint32_t ignoredRef=0,std::uint32_t captiveRef=0,VisualPropContact* props=nullptr){
    if(!Finite(start,3)||!Finite(end,3))return false;
    float origin[3],direction[3];std::memcpy(origin,start,sizeof(origin));
    for(unsigned a=0;a<3;++a)direction[a]=end[a]-start[a];
    const float length=std::sqrt(HandContact::Dot(direction,direction));
    if(!std::isfinite(length)||length<.001f||length>3*throwUnits||!HandContact::Unit(direction))return false;
    for(unsigned pass=0;pass<8;++pass){
        Collision hit{};for(unsigned a=0;a<3;++a){hit.origin[a]=origin[a];hit.delta[a]=end[a]-origin[a];}
        if(!reinterpret_cast<CollisionFn>(GameAddress::At(executable,0xFD330))(reinterpret_cast<void*>(root),&hit,0,0x16,-1,true,true)||
           !Finite(hit.point,3)||!std::isfinite(hit.fraction)||hit.fraction<0||hit.fraction>1)return false;
        const auto object=hit.ref?Resolve(hit.ref):0;
        if(hit.ref&&!Geom(object))return false;
        std::uintptr_t locator=0;
        if((object&&(object==player||object==left||object==right))||(ignoredRef&&hit.ref==ignoredRef)||
           heldItems.Contains(left,right,hit.ref,object)||HeldChild(object,left,right)||
           (props&&object&&hit.ref!=captiveRef&&Read(object+4,locator)&&props->Skip(object,locator))){
            float progressed=0;for(unsigned a=0;a<3;++a){origin[a]=hit.point[a]+direction[a]*.005f*throwUnits;progressed+=(origin[a]-start[a])*direction[a];}
            if(progressed>=length)return false;continue;
        }
        float along=0;for(unsigned a=0;a<3;++a)along+=(hit.point[a]-start[a])*direction[a];
        if(along<0||along>length)return false;
        HandContact::Hit result{};std::memcpy(result.point,hit.point,sizeof(result.point));
        result.captive=captiveRef&&hit.ref==captiveRef;
        using NormalFn=void(__thiscall*)(void*,float*);
        reinterpret_cast<NormalFn>(GameAddress::At(executable,0xF5780))(&hit,result.normal);
        // Native object triangles report their normal in object space.
        if(object&&!result.captive)
            reinterpret_cast<NormalFn>(GameAddress::At(executable,0xE6950))(reinterpret_cast<void*>(object),result.normal);
        if(!HandContact::Unit(result.normal))for(unsigned a=0;a<3;++a)result.normal[a]=-direction[a];
        if(HandContact::Dot(result.normal,direction)>0){
            // A hand whose tracking resumed inside a collider must be able
            // to exit it. Skip its outward face, then test the remaining ray.
            float progressed=0;for(unsigned a=0;a<3;++a){origin[a]=hit.point[a]+direction[a]*.005f*throwUnits;progressed+=(origin[a]-start[a])*direction[a];}
            if(progressed>=length)return false;continue;
        }
        output=result;return true;
    }
    return false;
}
bool TraceHandContact(std::uintptr_t player,const float start[3],const float end[3],HandContact::Hit& output,std::uint32_t ignoredRef){
    std::uint32_t held[2]{};
    if(!HandTraceScene(player)||!Hands(player,held))return false;
    HeldContactItems contents;
    return TraceHandRay(currentRoot,player,Resolve(held[0]),Resolve(held[1]),contents,start,end,output,ignoredRef);
}
bool ConstrainHandContact(std::uintptr_t player,int hand,float wrist[3],float rotation[9],float forward[3],float up[3],float reach,float units,std::uint32_t now,float* pitchDegrees,const float* shoulder,std::uint32_t pairedRef,const HandContact::CaptiveBody* body){
    if(pitchDegrees)*pitchDegrees=0;
    if(hand<0||hand>1||!HandTraceScene(player))return false;
    static HandContact::State state[2];static std::uint64_t scene=0;static std::uintptr_t who=0;
    if(scene!=generation||who!=player){state[0]=state[1]={};scene=generation;who=player;}
    static std::uint32_t paired[2]{};
    if(paired[hand]!=pairedRef){state[hand]={};paired[hand]=pairedRef;}
    static InteractionBridge::ReadState read=nullptr;
    if(!read)if(const auto reload=GetModuleHandleW(L"BloodMoneyReload.dll"))
        read=reinterpret_cast<InteractionBridge::ReadState>(GetProcAddress(reload,"BloodMoneyReload_GetInteractionState"));
    if(read){
        InteractionBridge::State reload{};
        if(read(&reload)&&reload.enabled&&now-reload.tick<=100&&(reload.ownedMask&(1u<<hand))){state[hand]={};return false;}
    }
    std::uint32_t refs[2]{};if(!Hands(player,refs))return false;
    static std::uint32_t equipped[2]{};
    if(equipped[hand]!=refs[hand]){state[hand]={};equipped[hand]=refs[hand];}
    const auto root=currentRoot;
    std::uintptr_t held[2]{};
    held[hand]=refs[hand]?Resolve(refs[hand]):0;
    // Positive model reach comes from the registered firearm attachment.
    const bool firearm=held[hand]&&(reach>0||(pairedRef&&Derived(held[hand],0x59BF58)));
    const bool besideCaptive=firearm&&pairedRef;
    const float barrelReach=firearm?(reach>0?reach:.23f*units):0;
    float toolOffset[3]{};bool tool=false;
#if !defined(INTERACTION_GAME_TEST)
    if(!firearm&&shoulder&&Derived(held[hand],0x59BF50)){
        using TypeFn=int(__cdecl*)(void*);
        const auto type=reinterpret_cast<TypeFn>(GameAddress::At(executable,0x2186E0))(reinterpret_cast<void*>(held[hand]));
        using Family=PhysicalMeleeLogic::Family;
        const auto family=PhysicalMeleeLogic::Weapon(type);
        if(family!=Family::None&&family!=Family::GunButt)
            tool=PhysicalMelee::WallTip(player,generation,hand,refs[hand],held[hand],now,rotation,toolOffset);
    }
#endif
    bool otherResolved=false;
    HeldContactItems contents;
    VisualPropContact props;
    // The caller carries an actual supporting wrist through this correction
    // as a rigid pair. A long gun in either hand must not disable collision
    // for both hands, including an independently held pistol in the other.
    HandContact::Pose pose{};std::memcpy(pose.position,wrist,sizeof(pose.position));std::memcpy(pose.rotation,rotation,sizeof(pose.rotation));
    std::memcpy(pose.forward,forward,sizeof(pose.forward));std::memcpy(pose.up,up,sizeof(pose.up));
    const bool changed=HandContact::Apply(state[hand],pose,units,barrelReach,now,
        [&](const float* a,const float* b,HandContact::Hit& h){
            // The engine's collision and normal queries read the scene. A
            // wrist sweep and its barrel probes share the same held objects.
            if(!otherResolved){held[1-hand]=refs[1-hand]?Resolve(refs[1-hand]):0;otherResolved=true;}
            const bool sceneHit=TraceHandRay(root,player,held[0],held[1],contents,a,b,h,besideCaptive?0:pairedRef,
                besideCaptive?pairedRef:0,&props);
            HandContact::Hit torso{};
            if(besideCaptive&&body&&body->Trace(a,b,torso)&&
               (!sceneHit||HandContact::Distance(a,torso.point)<HandContact::Distance(a,h.point))){
                h=torso;return true;
            }
            return sceneHit;
        },shoulder,tool?toolOffset:nullptr,besideCaptive,body);
    if(pitchDegrees)*pitchDegrees=state[hand].pitch*57.2957795f;
    if(changed){std::memcpy(wrist,pose.position,sizeof(pose.position));std::memcpy(rotation,pose.rotation,sizeof(pose.rotation));
        std::memcpy(forward,pose.forward,sizeof(pose.forward));std::memcpy(up,pose.up,sizeof(pose.up));}
    return changed;
}
bool ConstrainVisual(std::uintptr_t player,const float shoulder[3],float wrist[3],const float direction[3],float reach,float units,std::uint32_t ignoredRef){
    if(!installed||!enabled||GetCurrentThreadId()!=gameThread.load()||player!=currentPlayer||!SceneCurrent()||
       !Vtable(currentRoot,0x264,0xFD330)||!Finite(shoulder,3)||!Finite(wrist,3)||!Finite(direction,3)||
       !std::isfinite(units)||units<=0||!std::isfinite(reach)||reach<0||reach>1.5f*units)return false;
    std::uint32_t held[2]{};if(!Hands(player,held))return false;
    const auto left=Resolve(held[0]),right=Resolve(held[1]);
    HeldContactItems contents;
    VisualPropContact props;
    auto stop=[&](float point[3]){
        float delta[3];for(unsigned a=0;a<3;++a)delta[a]=point[a]-shoulder[a];
        if(HandContact::Dot(delta,delta)<.0001f*units*units||!HandContact::Unit(delta))return false;
        HandContact::Hit hit{};
        if(!TraceHandRay(currentRoot,player,left,right,contents,shoulder,point,hit,ignoredRef,0,&props))return false;
        const float safe=std::max(0.f,HandContact::Distance(shoulder,hit.point)-.04f*units);
        for(unsigned a=0;a<3;++a)point[a]=shoulder[a]+delta[a]*safe;
        return true;
    };
    bool stopped=stop(wrist);
    const float length=std::sqrt(direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2]);
    if(reach>0&&length>.5f&&length<1.5f){float tip[3],original[3];
        for(unsigned a=0;a<3;++a)tip[a]=original[a]=wrist[a]+direction[a]*reach/length;
        if(stop(tip)){for(unsigned a=0;a<3;++a)wrist[a]+=tip[a]-original[a];stop(wrist);stopped=true;}
    }
    return stopped;
}
void SetEnabled(bool value) {if(enabled.exchange(value)!=value)++enableEpoch;}
namespace {
RuntimeCost::Counter nativeCost[NativeCostCount];
class NativeTickCost {
    NativeCostSection section=NativeSetup;
    std::uint64_t start=RuntimeCost::Now();
public:
    void Next(NativeCostSection next){
        const auto now=RuntimeCost::Now();
        if(section<NativeCostCount)nativeCost[section].Record(now-start,now);
        section=next;
        start=now;
    }
    ~NativeTickCost(){if(section<NativeCostCount){const auto now=RuntimeCost::Now();nativeCost[section].Record(now-start,now);}}
};
}
void ReadCostSpikes(NativeCostSection section,RuntimeCost::Spikes& output){
    if(section<NativeCostCount)nativeCost[section].ReadSpikes(output);
}
void Tick(std::uintptr_t player,FrameFn frame,CommitFn commit,void* user,const Geometry* supplied) {
    if(!installed.load()||!frame||inTick)return;
    NativeTickCost timing;
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_REF_GUARD_TEST)
    // Reload validates the untouched resolver before registering this shared
    // player update callback. Queue every verified interaction hook together.
    if(!referenceGuardInstalled){
        timing.Next(NativeHookSetup);
        NativeHookBatch hooks;
        if(!QueueReferenceGuard(hooks))return;
        const bool throwReady=QueueThrowHook(hooks);
#if !defined(INTERACTION_GAME_TEST)
        const auto discard=QueueDiscardHooks(hooks,true);
#endif
        if(!hooks.Enable())return;
        referenceGuardInstalled=true;
        throwHookInstalled=throwReady;
#if !defined(INTERACTION_GAME_TEST)
        PublishDiscardHooks(discard);
        NativeKnifeThrow::Install(executable);
        CarriedWeaponSight::Install();
#endif
        timing.Next(NativeSetup);
    }
#endif
    std::uintptr_t data{},live{},sys{},root{};std::uint32_t nativeFrame{},playerRef{};
    if(!Read(GameAddress::At(executable,kData),data)||!data||!Read(data+0xA40,live)||live!=player||!PlayerApi(player)||
        !Read(GameAddress::At(executable,kSys),sys)||!sys||!Read(sys+0x48,nativeFrame)||!Identity(player,root,playerRef)){++rejected;return;}
    const DWORD thread=GetCurrentThreadId();unsigned long expected=0;gameThread.compare_exchange_strong(expected,thread);
    if(gameThread.load()!=thread){++rejected;return;}
    inTick=true;struct Guard{~Guard(){inTick=false;}}guard;
    committedHandsId=0;committedHands[0]=committedHands[1]={};
    const auto epoch=enableEpoch.load();
    const bool changedEpoch=epoch!=lastEpoch;
    const bool changedScene=data!=currentData||player!=currentPlayer||root!=currentRoot||playerRef!=currentPlayerRef;
    if(changedScene){++sceneGeneration;briefingTemplate=briefingItem=0;deviceScan={};heldPickup={};for(auto& tool:releasedTools)tool={};releasedToolCursor=0;
#if !defined(INTERACTION_GAME_TEST)
        NativeKnifeThrow::ResetRecovery();
#endif
    }
    if(changedScene||changedEpoch){menuHands={};inventoryCancelHeld[0]=inventoryCancelHeld[1]=0;inventoryEquip={};inventoryHands={};animatedInventory={};++generation;haveFrame=false;havePrevious=false;lastCommand=0;ResetStorage();pairRetryAt=storedPairScanAt=0;pairRecovery={};inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;ClearMotion();}
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
    if(changedScene||changedEpoch)CarriedWeaponSight::Reset();
#endif
    currentData=data;currentPlayer=player;currentRoot=root;currentPlayerRef=playerRef;lastEpoch=epoch;
    const bool gameplay=enabled.load()&&!(supplied&&supplied->utilityOpen)&&Gameplay(data,player);
    if(gameplay!=priorGameplay){++generation;havePrevious=false;lastCommand=0;priorGameplay=gameplay;ClearMotion();}
    if(haveFrame&&nativeFrame==lastFrame)return;
    haveFrame=true;lastFrame=nativeFrame;++ticks;
    reportedPlayer=player;reportedGeneration=generation;
    Context context{};context.player=player;context.generation=generation;context.sceneGeneration=sceneGeneration;context.gameFrame=nativeFrame;context.gameThread=thread;context.gameplay=gameplay;
    timing.Next(NativeLoadout);
    std::uint32_t refs[2]{};std::uintptr_t inventory{};
    const auto geometry=supplied?*supplied:(gameplay?NativeGeometry(player):Geometry{});
    bool haveHands=enabled.load()&&Hands(player,refs)&&(inventory=Inventory(player));
    if(geometry.resumeGripTracking&&enabled.load()){
        if(changedScene)resumeStow=BothHands|StartingLoadout;
        if(!gameplay||geometry.actionBusy||Busy(player))resumeStow|=BothHands;
        if(lastUtilitySequence!=geometry.utilitySequence){
            lastUtilitySequence=geometry.utilitySequence;
            if((!changedScene&&!changedEpoch)||geometry.utilityOpen){utilityResume=BothHands;resumeStow=BothHands;}
        }
    }
    if(haveHands&&gameplay&&geometry.retainLeftInventoryItem)
        haveHands=PreserveLadderGrip(player,playerRef,inventory,geometry,refs);
    else ladderGrip={};
    independentLeftGuard={player,{refs[0],refs[1]},GetTickCount(),
        haveHands&&gameplay&&geometry.retainIndependentLeftWeapon&&!geometry.inventorySelecting};
    if(haveHands)haveHands=RetainInventoryRight(player,playerRef,inventory,refs,geometry,gameplay);
    if(haveHands)haveHands=RetainInventoryLeft(player,playerRef,inventory,refs,geometry,gameplay);
    else inventoryRetention.Clear();
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
    if(!haveHands)CarriedWeaponSight::Reset();
#endif
    // SceneCurrent also includes the enabled gate. Disabled ticks must still
    // publish their inert context and reject queued commands via Commit;
    // returning here would leave the consumer's last successful ACK active.
    if(enabled.load()&&!SceneCurrent()){inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;ClearMotion();havePrevious=false;return;}
    // Native loadout ownership is ready before controller calibration/poses.
    // Cached pair children are not independent inventory items yet; normalize
    // them before Describe and the VR interaction support gate inspect them.
    if(gameplay&&haveHands){
        context.playerRef=playerRef;
        std::uintptr_t nativePair=0;
        const DWORD pairNow=GetTickCount();
        const bool pairRecoveryAllowed=pairRecovery.Observe(refs);
        if(!Busy(player)&&!geometry.actionBusy&&pairRecoveryAllowed&&Read(player+0x113C,nativePair)&&nativePair&&
           (!pairRetryAt||static_cast<LONG>(pairNow-pairRetryAt)>=0)){
            ++pairSplitAttempts;
            const auto result=IndependentWeaponPair::Normalize(player,playerRef,inventory,root,refs);
            if(result==IndependentWeaponPair::Result::Accepted){++pairSplitAccepted;lastPairSplitFailure=0;pairRetryAt=0;}
            else if(result==IndependentWeaponPair::Result::Failed){++pairSplitFailed;lastPairSplitFailure=7;pairRetryAt=pairNow+250;}
            else if(result==IndependentWeaponPair::Result::RecoveryFailed){++pairSplitFailed;lastPairSplitFailure=8;pairRecovery.Block();}
            // A failed native operation may have made a partial change. Always
            // reread actual attachments before gesture and firing arbitration.
            if(!SameScene(context)){ClearMotion();havePrevious=false;return;}
            if(!Hands(player,refs)){
                haveHands=false;
            }else pairRecovery.Observe(refs);
        }
        if(haveHands&&!Busy(player)&&!geometry.actionBusy&&!InventoryLease(player)&&InventoryNativeIdle(player)){
            for(int h=0;h<2;++h)if(refs[h]&&!NormalizeIndependentMagazine(context,inventory,refs[h])){
                ClearMotion();havePrevious=false;return;
            }
        }
        Context loadout=context;
        loadout.playerRef=playerRef;loadout.supported=true;
        loadout.busy=Busy(player)||geometry.actionBusy||InventoryLease(player)||!InventoryNativeIdle(player);
        if(haveHands){
            NormalizeStoredPair(loadout,inventory,refs);
            // Stored preparation briefly draws native proxies. Even a refused
            // cleanup must publish actual attachments, never the old empty refs.
            if(!SameScene(context)||!Hands(player,refs)){ClearMotion();havePrevious=false;return;}
        }
    }
    if(gameplay&&haveHands){
        context.playerRef=playerRef;
        FinishCaseTransfer(context,inventory,refs);
        context.bodyWorld=geometry.bodyWorld;context.headWorld=geometry.headWorld;context.calibration=geometry.calibration;
        for(int hand=0;hand<2;++hand) {
            const bool physical=PoseValid(geometry.pickupWorld[hand])&&
                Distance2(geometry.pickupWorld[hand].position,context.headWorld.position)<=62500.f;
            context.pickupWorld[hand]=physical?geometry.pickupWorld[hand]:geometry.wristWorld[hand];
            if(physical)std::copy_n(geometry.pickupDirection[hand],3,context.pickupDirection[hand]);
        }
        for(int hand=0;hand<2;++hand){context.wristWorld[hand]=geometry.wristWorld[hand];context.hand[hand]=Describe(refs[hand],context.playerRef,inventory);context.hand[hand].ref=refs[hand];
            context.heldWorld[hand]=geometry.heldWorld[hand];context.heldRef[hand]=geometry.heldRef[hand];}
        context.supported=context.playerRef&&PoseValid(context.bodyWorld)&&PoseValid(context.headWorld)&&
            PoseValid(context.wristWorld[0])&&PoseValid(context.wristWorld[1])&&(!refs[0]||context.hand[0].valid)&&(!refs[1]||context.hand[1].valid);
        context.busy=Busy(player)||!context.supported||geometry.actionBusy;
        if(animatedInventory.player){
            FinishInventoryAnimation(context);
            if(!SameScene(context)||!Hands(player,refs)){ClearMotion();havePrevious=false;return;}
            for(unsigned h=0;h<2;++h){context.hand[h]=Describe(refs[h],playerRef,inventory);context.hand[h].ref=refs[h];}
        }
        context.busy=context.busy||InventoryLease(player)||!InventoryNativeIdle(player);
        if(!SameScene(context)){ClearMotion();havePrevious=false;return;}
        if(inventoryHands.changed&&!InventoryLease(player)&&InventoryNativeIdle(player)){
            if(inventoryHands.deferred&&InventoryNativeIdle(player)){
                for(unsigned h=0;h<2;++h)if(!(inventoryHands.changed&(1u<<h)))inventoryHands.desired[h]=refs[h];
                std::memcpy(inventoryHands.held,refs,sizeof(refs));inventoryHands.tick=GetTickCount();inventoryHands.deferred=false;
            }
            const auto receipt=inventoryHands;
            if(receipt.player!=player||receipt.scene!=root||GetTickCount()-receipt.tick>2000||
               refs[0]!=receipt.held[0]||refs[1]!=receipt.held[1])inventoryHands={};
            else if(context.supported&&!context.busy){
                inventoryHands={};
                if(receipt.concealOnly||!AnimateInventoryHands(context,receipt))EquipInventoryHands(context,receipt);
                if(!SceneCurrent()||!Hands(player,refs)){ClearMotion();havePrevious=false;return;}
                for(unsigned h=0;h<2;++h){context.hand[h]=Describe(refs[h],playerRef,inventory);context.hand[h].ref=refs[h];}
            }
        }
        if(inventoryEquip.ref&&!InventoryLease(player)&&InventoryNativeIdle(player)){
            if(inventoryEquip.deferred&&InventoryNativeIdle(player)){
                std::memcpy(inventoryEquip.held,refs,sizeof(refs));inventoryEquip.tick=GetTickCount();inventoryEquip.deferred=false;
            }
            const auto receipt=inventoryEquip;
            if(receipt.player!=player||receipt.scene!=root||GetTickCount()-receipt.tick>2000||
               refs[0]!=receipt.held[0]||refs[1]!=receipt.held[1])inventoryEquip={};
            else if(context.supported&&!context.busy){
                inventoryEquip={};
                InventoryHandsReceipt choice{};choice.player=receipt.player;choice.scene=receipt.scene;choice.tick=receipt.tick;
                std::memcpy(choice.held,receipt.held,sizeof(choice.held));std::memcpy(choice.desired,receipt.held,sizeof(choice.desired));
                choice.desired[receipt.hand]=receipt.stow?0:receipt.ref;
                if(!receipt.stow&&choice.desired[1-receipt.hand]==receipt.ref)choice.desired[1-receipt.hand]=0;
                for(unsigned h=0;h<2;++h)if(choice.held[h]!=choice.desired[h])choice.changed|=1u<<h;
                if(!choice.changed||!AnimateInventoryHands(context,choice))EquipInventoryHands(context,choice);
                if(!SceneCurrent()||!Hands(player,refs)){ClearMotion();havePrevious=false;return;}
                for(unsigned h=0;h<2;++h){context.hand[h]=Describe(refs[h],playerRef,inventory);context.hand[h].ref=refs[h];}
            }
        }
        context.busy=context.busy||Busy(player)||InventoryLease(player)||!InventoryNativeIdle(player);
        if(!StowAfterResume(context,geometry,inventory,refs)){ClearMotion();havePrevious=false;return;}
        if(!context.busy){
            RefreshHeldCaseModels(context,refs);
            for(const auto& item:context.hand)RestoreRackMauser(item);
        }
        context.inventoryCancelSerial=inventoryCancelSerial;
        context.inventoryCancelHeld[0]=inventoryCancelHeld[0];context.inventoryCancelHeld[1]=inventoryCancelHeld[1];
        if(caseTake.ref&&(caseTake.player!=player||caseTake.scene!=sceneGeneration||
            GetTickCount()-caseTake.tick>caseTake.timeout||!Current(caseTake.ref,caseTake.object)))caseTake={};
        for(unsigned h=0;h<2;++h){
            auto& drawn=quickGripItems[h];
            if(caseTake.ref&&!caseTake.box&&context.hand[h].valid&&caseTake.ref==context.hand[h].ref&&caseTake.object==context.hand[h].object){
                drawn={caseTake.ref,caseTake.object,sceneGeneration};caseTake={};
            }
            if(drawn.scene!=sceneGeneration||drawn.ref!=context.hand[h].ref||drawn.object!=context.hand[h].object)drawn={};
            if(drawn.ref)context.quickGripHands|=1u<<h;
        }
        const auto readStored=[&](std::uint32_t& ref,Item& result){
            if(!ref)return;
            auto item=Describe(ref,context.playerRef,inventory);
            std::uint32_t state{};
            if(item.valid&&item.inInventory&&Read(item.object+0x4C,state)&&state==2&&refs[0]!=ref&&refs[1]!=ref){
                item.pickable=true;result=item;
            }else ref=0;
        };
        for(const auto ref:refs)if(ref)ForgetHolstered(ref);
        for(unsigned slot=0;slot<2;++slot){
            readStored(storedRefs[slot],context.stored[slot]);
            auto& holster=holsteredRefs[slot];
            while(!holster.empty()){
                const auto ref=holster.back();
                readStored(holster.back(),context.holstered[slot]);
                if(holster.back())break;
                holster.pop_back();
                if(shoulderItems[slot]==ref)shoulderItems[slot]=0;
            }
        }
        timing.Next(NativeNearby);
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
        CarriedWeaponSight::Refresh(inventory,playerRef,refs);
#endif
        std::uintptr_t nearTable{};std::uint32_t candidates[4096]{};std::size_t count{};
        if(Read(player+0x3C8,nearTable)&&nearTable&&References(nearTable,candidates,4096,count)){
            for(std::size_t i=0;i<count;++i)Candidate(context,candidates[i],inventory);
        }
        for(const auto& tool:releasedTools)if(tool.ref&&Current(tool.ref,tool.object))Candidate(context,tool.ref,inventory);
        if(briefingItem&&briefingItem!=refs[0]&&briefingItem!=refs[1])Candidate(context,briefingItem,inventory);
#if !defined(INTERACTION_GAME_TEST)
        // Embedded items can lack the stock pickup action and near-table
        // entry. These bounded exact-instance receipts have no flight timeout.
        std::uint32_t melee[64]{};
        const auto meleeCount=recoverBladesEnabled?NativeKnifeThrow::RecoveryRefs(melee,64):0;
        for(std::size_t i=0;i<meleeCount;++i)Candidate(context,melee[i],inventory);
#endif
        // Moving thrown items may not yet enter the native near table, and a
        // cached held item is not marked pickable. Revalidate exact recent
        // throws immediately so a grip can catch them before they settle.
        for(const auto& item:catchable)if(item.ref&&item.generation==context.generation&&NativeTime()<item.until)
            Candidate(context,item.ref,inventory);
        timing.Next(NativeSceneRefresh);
        ScanScene(root);
        // Give background item metadata a time budget as well as a count
        // limit. Near-table pickups and exact throws already run above.
        const auto now=GetTickCount();
        if(sceneCount&&now-sceneRefreshTick>=24){
            sceneRefreshTick=now;
            const auto refreshUntil=RuntimeCost::Now()+500;
            for(std::size_t n=0;n<std::min(sceneCount,std::size_t(16));++n){
                sceneCursor%=sceneCount;const auto i=sceneCursor++;
                sceneItems[i]=Describe(sceneRefs[i],context.playerRef,inventory);
                if(sceneItems[i].pickable)RestoreRackMauser(sceneItems[i]);
                if(RuntimeCost::Now()>=refreshUntil)break;
            }
        }
        for(std::size_t i=0;i<sceneCount;++i){
            const auto& item=sceneItems[i];if(item.ref!=sceneRefs[i]||!item.pickable)continue;
            if(std::min(PickupDistance2(item,context.pickupWorld[0]),PickupDistance2(item,context.pickupWorld[1]))<=PickupLimit2(item))
                Candidate(context,item.ref,inventory);
        }
    }
    timing.Next(NativeMotion);
    LARGE_INTEGER now{},frequency{};QueryPerformanceCounter(&now);QueryPerformanceFrequency(&frequency);
    const double elapsed=havePrevious&&frequency.QuadPart?static_cast<double>(now.QuadPart-previousTime.QuadPart)/frequency.QuadPart:0;
    const double clock=frequency.QuadPart?double(now.QuadPart)/frequency.QuadPart:0;
    if(context.calibration!=motionCalibration){ClearMotion();motionCalibration=context.calibration;}
    ElevatorTransport::Carrier carrier{};
    if(context.gameplay&&context.supported)ReadPlayerCarrier(player,carrier);
    const auto previousCarrier=transport;transport.Update(carrier,clock,throwUnits);
    if(!transport.Same(previousCarrier)){for(auto& history:motion)history.Reset();locomotionMotion.Reset();}
    float body[]{context.bodyWorld.position[0]/throwUnits,context.bodyWorld.position[1]/throwUnits,context.bodyWorld.position[2]/throwUnits};
    float relativeBody[]{body[0],body[1],body[2]};transport.Relative(relativeBody,throwUnits);
    locomotionMotion.Add(clock,{relativeBody[0],relativeBody[1],relativeBody[2]},context.supported&&context.gameplay&&!context.busy&&PoseValid(context.bodyWorld));
    ApplyPendingReleases(context,clock);
    ApplyPendingThrows(context,clock,elapsed);
    TickThrownHits(context,clock);
    for(int h=0;h<2;++h){
        if(motionRefs[h]!=context.hand[h].ref){motion[h].Reset();rotationMotion[h].Reset();motionRefs[h]=context.hand[h].ref;}
        const auto& pose=PoseValid(context.pickupWorld[h])?context.pickupWorld[h]:context.wristWorld[h];
        motion[h].Add(clock,ThrowMotion::Relative({pose.position[0]/throwUnits,pose.position[1]/throwUnits,pose.position[2]/throwUnits},{body[0],body[1],body[2]}),
            context.supported&&context.gameplay&&!context.busy&&context.hand[h].valid&&PoseValid(pose));
        const auto& orientation=context.heldRef[h]==context.hand[h].ref&&PoseValid(context.heldWorld[h])?context.heldWorld[h]:pose;
        rotationMotion[h].Add(clock,orientation.basis,context.supported&&context.gameplay&&!context.busy&&context.hand[h].valid&&PoseValid(orientation));
    }
    timing.Next(NativeCostCount);
    Command command{};frame(context,command,user);
    if(command.kind!=Kind::None){
        timing.Next(NativeCommand);
        const bool menuSelection=MenuPickupMatches(context,command);
        const bool accepted=Apply(context,command,elapsed,clock);
        if(menuSelection)menuPickup={};
        if(accepted){
            if((command.hand==0&&command.kind!=Kind::Pickup)||command.kind==Kind::Transfer)inventoryRetention.Clear();
            ++committed;std::uint32_t finalRefs[2]{};
            if(SameScene(context)&&Hands(player,finalRefs)){
                const auto finalInventory=Inventory(player);bool valid=finalInventory!=0;
#if !defined(INTERACTION_GAME_TEST) || defined(INTERACTION_DROP_GUARD_TEST)
                CarriedWeaponSight::Refresh(finalInventory,playerRef,finalRefs,true);
#endif
                for(int h=0;h<2;++h){
                    committedHands[h]=Describe(finalRefs[h],context.playerRef,finalInventory);
                    valid=valid&&(!finalRefs[h]||committedHands[h].valid);
                }
                if(valid)committedHandsId=command.id;
            }
        }else ++rejected;
        if(commit)commit(command.id,accepted,user);
    }
    previousTime=now;havePrevious=context.supported;
}
bool ReadPlayerCarrier(std::uintptr_t player,ElevatorTransport::Carrier& carrier){
    carrier={};
    return enabled.load(std::memory_order_relaxed)&&
        ElevatorTransport::Hero(player,[](auto at,auto& value){return Read(at,value);},[](unsigned ref){return Resolve(ref);},carrier);
}
bool ReadOutline(std::uint32_t ref,PickupOutlineBridge::Item& out){
    out={};if(!inTick||!enabled||GetCurrentThreadId()!=gameThread.load()||!SceneCurrent())return false;
    // ZHM3Actor::GetObjectId (6386D0) reads the RTTI at 9B11E0. The
    // classification is unchanged by death: even generic Use hints must not
    // turn live actors or corpses into selected pickup geometry.
    const auto object=Resolve(ref);if(!Geom(object)||Derived(object,0x5B11E0))return false;
    const auto pose=Matrix(object,0xE6990);if(!pose.valid||Resolve(ref)!=object)return false;
    out.ref=ref;out.object=static_cast<std::uint32_t>(object);
    std::memcpy(out.basis,pose.basis,sizeof(out.basis));std::memcpy(out.position,pose.position,sizeof(out.position));return true;
}
Stats Snapshot(){Stats out{installed.load(),enabled.load(),ticks.load(),rejected.load(),committed.load(),gameThread.load(),reportedPlayer.load(),reportedGeneration.load(),guardedReferences.load(),lastGuardedReference.load()};
    out.sceneScanSlices=scanSlices;out.sceneScanCompleted=scanCompleted;out.sceneScanLastUs=scanLastUs;out.sceneScanMaxUs=scanMaxUs;
    out.sceneScanLastSteps=scanLastSteps;out.sceneScanItems=scanItems;out.sceneScanActive=scanActive;
    for(unsigned i=0;i<NativeCostCount;++i)out.nativeCost[i]=nativeCost[i].Snapshot();
    out.discardActionHookReady=discardActionHookReady;
    out.performDropHookReady=performDropHookReady;out.performDropCalls=performDropCalls;out.dropTraceEvents=dropTraceEvents;
    for(int h=0;h<2;++h)out.blockedPerformDrops[h]=blockedPerformDrops[h];
    for(int h=0;h<2;++h){out.nativeDropHookReady[h]=nativeDropHookReady[h];out.blockedNativeDrops[h]=blockedNativeDrops[h];out.lastNativeDropCaller[h]=lastNativeDropCaller[h];}
    for(int h=0;h<2;++h){out.blockedDiscardActions[h]=blockedDiscardActions[h];out.lastBlockedDiscard[h]=lastBlockedDiscard[h];}
    out.dropAttempts=dropAttempts;out.dropAccepted=dropAccepted;out.throwApplied=throwApplied;out.throwExpired=throwExpired;
    out.renderReleases=renderReleases;out.releaseBodiesSynced=releaseBodiesSynced;out.releaseBodiesExpired=releaseBodiesExpired;
    out.dartPickupNotifications=dartPickupNotifications;
    out.lastDropFailure=lastDropFailure;out.lastThrowSpeed=lastThrowSpeed;
#if !defined(INTERACTION_GAME_TEST)
    const auto knives=NativeKnifeThrow::Snapshot();out.knifeStarted=knives.started;out.knifeRejected=knives.rejected;
    out.knifeUpdates=knives.updates;out.knifeCaught=knives.caught;
#endif
    out.pairSplitAttempts=pairSplitAttempts;out.pairSplitAccepted=pairSplitAccepted;out.pairSplitFailed=pairSplitFailed;
    out.lastPairSplitFailure=lastPairSplitFailure;return out;}
bool GripOnlyWorldPickup(std::uintptr_t object){
    if(!executable||!Derived(object,0x59BF50))return false;
    if(Derived(object,0x59BF58)||Derived(object,0x59BF60))return true;
    std::uint32_t owner=0,state=0;
    if(!Read(object+0x58,owner)||owner||!Read(object+0x4C,state)||state!=1)return false;
    if(NativeBriefcase(object))return true;
    const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
    return Current(ref,object)&&Describe(ref,currentPlayerRef,0).carryToInventory;
}
void TrackCaseTransfer(std::uintptr_t player,std::uintptr_t box,std::uintptr_t rifle,bool pack){
    caseTake={};
    TrackCaseTake(player,rifle,true);
    if(caseTake.player!=player||caseTake.object!=rifle||!NativeBriefcase(box))return;
    const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(box));
    if(Current(ref,box)){caseTake.box=box;caseTake.boxRef=ref;caseTake.pack=pack;}
}
void TrackCaseTake(std::uintptr_t player,std::uintptr_t object,bool animated){
    if(player!=currentPlayer||GetCurrentThreadId()!=gameThread.load()||!SceneCurrent()||!Derived(object,0x59BF50))return;
    const auto ref=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(object));
    // W2000's assembly can keep ordinary gameplay suspended for ten seconds.
    if(ref&&Current(ref,object))caseTake={player,object,sceneGeneration,ref,GetTickCount(),animated?15000u:4000u};
}
bool CollectSceneAmmo(std::uintptr_t player,std::uint32_t ref,int holsterSlot){
    if(!installed.load()||!enabled.load()||gameThread.load()!=GetCurrentThreadId()||player!=currentPlayer||!priorGameplay||!SceneCurrent()||
       !Gameplay(currentData,player)||Busy(player)||InventoryLease(player)||!InventoryNativeIdle(player))return false;
    const auto inventory=Inventory(player);
    if(!inventory)return false;
    const bool acquired=heldPickup.item.ref==ref&&heldPickup.player==player&&heldPickup.sceneEpoch==sceneGeneration;
    const auto item=acquired?heldPickup.item:Describe(ref,currentPlayerRef,inventory);
    if(!item.valid||item.inInventory||(!acquired&&(!item.ammo||!item.pickable)))return false;
    // The authored pickup event may disappear while the item is carried.
    // Its grip receipt, exact scene instance and current ownership authorize collection.
    std::uint32_t owner=0,state=0;
    if(!Current(ref,item.object)||!Read(item.object+0x58,owner)||owner||
       !Read(item.object+0x4C,state)||state!=1)return false;
    const auto added=reinterpret_cast<std::uintptr_t>(reinterpret_cast<AddFn>(GameAddress::At(executable,0x1C5400))(reinterpret_cast<void*>(inventory),ref));
    if(!added||!SceneCurrent()||!Derived(added,item.ammo?0x59BF60:0x59BF50)||(!item.ammo&&added!=item.object))return false;
    const auto addedRef=reinterpret_cast<RefFn>(GameAddress::At(executable,0xE5BC0))(reinterpret_cast<void*>(added));
    if(!addedRef||Resolve(addedRef)!=added||!Contains(inventory,addedRef))return false;
    if(acquired)heldPickup={};
    if(added==item.object&&Read(added+0x4C,state)&&state!=2)State(added,2);
    if(!item.ammo&&item.stowable&&holsterSlot>=0&&holsterSlot<2&&Read(added+0x4C,state)&&state==2)
        RememberHolstered(unsigned(holsterSlot),addedRef);
    if(SceneCurrent()&&Current(ref,item.object))NotifyPickup(item);
    return true;
}
void ForgetScenePickup(std::uintptr_t player,std::uint32_t ref){
    if(gameThread.load()==GetCurrentThreadId()&&heldPickup.player==player&&
       heldPickup.sceneEpoch==sceneGeneration&&heldPickup.item.ref==ref)heldPickup={};
}
bool ReadCommittedHands(std::uint64_t commandId,Item (&hands)[2]) {
    if(!inTick||gameThread.load()!=GetCurrentThreadId()||!commandId||commandId!=committedHandsId)return false;
    hands[0]=committedHands[0];hands[1]=committedHands[1];return true;
}
#if defined(INTERACTION_GAME_TEST)
void ApplyThrowGravityForTests(std::uintptr_t particleSystem,float elapsed){AssistFlight(particleSystem,elapsed);}
void ObserveThrownHitsForTests(){Context context{};context.player=currentPlayer;context.generation=generation;TickThrownHits(context,NativeTime());}
bool SuppressNativeLeftDropForTests(std::uintptr_t player){return SuppressNativeLeftDrop(player);}
bool SuppressNativeLeftActionForTests(std::uintptr_t player,int action,std::uint32_t ref){return SuppressNativeLeftAction(player,action,ref);}
#if defined(INTERACTION_DROP_GUARD_TEST)
bool InstallNativeDiscardHooksForTests(){
    NativeHookBatch batch;
    const auto hooks=QueueDiscardHooks(batch,false);
    if(!hooks.left||!hooks.right||!hooks.perform||!hooks.fire||!batch.Enable())return false;
    PublishDiscardHooks(hooks);
    return true;
}
bool InstallCarriedWeaponSightForTests(){return CarriedWeaponSight::Install();}
#endif
void SetSceneAmmoOfferForTests(SceneAmmoBridge::Offer offer){sceneAmmoOfferForTests=offer;}
void ResetForTests(){recoverBladesEnabled=true;menuPickup={};heldPickup={};menuHands={};inventoryHands={};animatedInventory={};inventoryAnimations=false;sceneScan.Start(0,0);scannedRoot=sceneLocators=0;scanGeneration=0;sceneCount=sceneCursor=0;sceneTick=0;scanSlices=scanCompleted=scanLastUs=scanMaxUs=scanLastSteps=scanItems=0;scanActive=false;sceneAmmoOfferForTests=nullptr;installed=false;enabled=false;ticks=0;rejected=0;committed=0;gameThread=0;enableEpoch=0;reportedPlayer=0;reportedGeneration=0;executable=0;currentPlayer=0;currentData=0;currentRoot=0;currentPlayerRef=0;generation=0;sceneGeneration=0;lastCommand=0;committedHandsId=0;committedHands[0]=committedHands[1]={};pairSplitAttempts=pairSplitAccepted=pairSplitFailed=0;lastPairSplitFailure=0;pairRetryAt=storedPairScanAt=0;pairRecovery={};inventoryRetention.Clear();rightInventoryRetention.Clear();restoreInventoryRight=false;for(auto& tool:releasedTools)tool={};releasedToolCursor=0;lastFrame=0;ResetStorage();lastEpoch=0;haveFrame=false;priorGameplay=false;havePrevious=false;ClearMotion();releaseCursor=0;renderReleases=releaseBodiesSynced=releaseBodiesExpired=0;dartPickupNotifications=0;dropAttempts=dropAccepted=throwApplied=throwExpired=0;lastDropFailure=0;lastThrowSpeed=0;}
#endif
} // namespace InteractionGame
